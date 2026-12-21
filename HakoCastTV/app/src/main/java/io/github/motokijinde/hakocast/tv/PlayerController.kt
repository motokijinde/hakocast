package io.github.motokijinde.hakocast.tv

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableDoubleStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.media3.common.AudioAttributes
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.PlaybackException
import androidx.media3.common.Player
import androidx.media3.common.TrackSelectionOverride
import androidx.media3.common.Tracks
import androidx.media3.exoplayer.ExoPlayer
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** 再生の状態と操作。画面からは、ここの値を読んで表示する */
class PlayerController(context: Context, private val api: Api, private val scope: CoroutineScope) {
    val player: ExoPlayer = ExoPlayer.Builder(context).build().apply {
        setAudioAttributes(AudioAttributes.Builder().setUsage(C.USAGE_MEDIA).setContentType(C.AUDIO_CONTENT_TYPE_MOVIE).build(), true)
        // 字幕はアプリ側で選ぶ
        trackSelectionParameters = trackSelectionParameters.buildUpon().setTrackTypeDisabled(C.TRACK_TYPE_TEXT, true).build()
    }

    var video by mutableStateOf<VideoItem?>(null)
        private set
    var detail by mutableStateOf<VideoDetail?>(null)
        private set
    var isPlaying by mutableStateOf(false)  // ユーザーが再生を望んでいるか。読み込み待ちの間も true
        private set
    var isBuffering by mutableStateOf(false)
        private set
    var hasEnded by mutableStateOf(false)
        private set
    var errorMessage by mutableStateOf<String?>(null)
        private set
    var position by mutableDoubleStateOf(0.0)
        private set
    var duration by mutableDoubleStateOf(0.0)
        private set
    var sprite by mutableStateOf<SpriteSheet?>(null)
        private set
    var nextVideo by mutableStateOf<VideoItem?>(null)  // 同じフォルダの次の動画
        private set
    var quality by mutableStateOf(StreamQuality.ORIGINAL)
        private set
    var audio by mutableStateOf<Int?>(null)
        private set
    var subtitle by mutableStateOf<SubtitleChoice>(SubtitleChoice.Off)
        private set
    /** 視聴位置が保存されるたびに増える。一覧の更新に使う */
    var historyVersion by mutableIntStateOf(0)
        private set

    private val prefs = context.getSharedPreferences("player", Context.MODE_PRIVATE)
    private var session: StreamSession? = null
    private var previousDetail: VideoDetail? = null  // 次の動画へ進んだとき、音声と字幕の選択を引き継ぐために使う
    private var loading: Job? = null
    private var extras: Job? = null
    private var nextSearch: Job? = null
    private var isNextKnown = false
    private var isReady = false       // 開始位置への移動まで終わり、再生位置を信用できる状態
    private var recoveries = 0
    private var recoveredAt = 0.0
    private var waitingSince: Long? = null
    private var lastSaved = 0L
    private var lastProbed = 0L
    private var saving: Job? = null

    init {
        quality = StreamQuality.entries.firstOrNull { it.value == prefs.getString("quality", null) } ?: StreamQuality.ORIGINAL
        player.addListener(object : Player.Listener {
            override fun onPlaybackStateChanged(state: Int) = stateChanged()
            override fun onIsPlayingChanged(playing: Boolean) = stateChanged()
            override fun onPlayerError(error: PlaybackException) = recover()
            override fun onTracksChanged(tracks: Tracks) = selectTextSubtitle()
        })
        scope.launch {
            while (isActive) {
                delay(250)
                tick()
            }
        }
        scope.launch {
            while (isActive) {
                delay(1_000)
                watch()
            }
        }
    }

    // ---- 開始と終了

    fun open(v: VideoItem) {
        if (video?.id == v.id && errorMessage == null) return
        audio = null
        subtitle = SubtitleChoice.Off
        start(v, inheriting = null)
    }

    fun playNext() {
        nextVideo?.let { start(it, inheriting = detail) }
    }

    private fun start(v: VideoItem, inheriting: VideoDetail?) {
        saveProgress()
        extras?.cancel()
        nextSearch?.cancel()
        isNextKnown = false
        video = v
        previousDetail = inheriting
        detail = null
        sprite = null
        nextVideo = null
        recoveries = 0
        position = 0.0
        duration = v.durationSec
        isPlaying = true
        load(at = null)
        nextSearch = scope.launch { findNext(v) }
        extras = scope.launch { sprite = api.sprite(v) }
    }

    private suspend fun findNext(v: VideoItem) {
        repeat(3) { attempt ->
            if (attempt > 0) delay(2_000)
            val videos = runCatching { api.browse(v.rootId, v.dir).videos }.getOrNull() ?: return@repeat
            val i = videos.indexOfFirst { it.id == v.id }
            if (i >= 0 && i + 1 < videos.size) nextVideo = videos[i + 1]
            isNextKnown = true
            return
        }
    }

    /** 再生が終わったとき。次の動画をまだ確認できていなければ、確認できるまで待つ */
    private fun advance() {
        if (isNextKnown) return playNext()
        val v = video ?: return
        val search = nextSearch
        scope.launch {
            search?.join()
            if (!isNextKnown && video?.id == v.id) findNext(v)
            if (hasEnded && video?.id == v.id) playNext()
        }
    }

    fun close() {
        saveProgress()
        loading?.cancel()
        extras?.cancel()
        nextSearch?.cancel()
        unload()
        val old = session
        session = null
        video = null
        isPlaying = false
        old?.let { scope.launch { api.deleteSession(it.sessionId) } }
    }

    fun retry() {
        recoveries = 0
        isPlaying = true
        load(at = if (detail == null) null else position)
    }

    private fun unload() {
        player.stop()
        player.clearMediaItems()
        isReady = false
        hasEnded = false
        waitingSince = null
        errorMessage = null
    }

    /** 新しい再生セッションを作って読み込む。at が null なら、サーバーに保存された位置から */
    private fun load(at: Double?) {
        val v = video ?: return
        val previous = loading
        previous?.cancel()
        unload()
        isBuffering = true
        at?.let { position = it }
        loading = scope.launch {
            previous?.join()  // 前の読み込みが作ったセッションを、確実に片付けてから始める
            // 同時変換数の上限にかからないよう、先に古いセッションを終える
            session?.let {
                session = null
                withContext(NonCancellable) { api.deleteSession(it.sessionId) }
            }
            try {
                var start = at ?: 0.0
                if (detail == null) {
                    val d = api.detail(v.id)
                    detail = d
                    inheritSelection(d)
                    if (at == null) start = d.resumePosition
                }
                position = start
                val s = api.createSession(v.id, quality, audio, subtitle.burnIndex, start)
                if (!isActive) return@launch withContext(NonCancellable) { api.deleteSession(s.sessionId) }
                session = s
                val url = api.url(s.streamUrl) ?: throw ApiError.NotPaired()
                player.setMediaItem(MediaItem.fromUri(url), (start * 1000).toLong())
                player.prepare()
                player.playWhenReady = isPlaying
                waitingSince = System.currentTimeMillis()
                isReady = true
            } catch (e: kotlinx.coroutines.CancellationException) {
                throw e
            } catch (e: Exception) {
                fail(e.message ?: "再生できません。")
            }
        }
    }

    /** 前の動画と同じ構成のトラックがあれば選択を引き継ぎ、なければ初期状態に戻す */
    private fun inheritSelection(new: VideoDetail) {
        val old = previousDetail ?: return
        previousDetail = null
        fun same(index: Int, a: List<TrackInfo>, b: List<TrackInfo>): Boolean {
            val x = a.firstOrNull { it.streamIndex == index } ?: return false
            val y = b.firstOrNull { it.streamIndex == index } ?: return false
            return x.language == y.language && x.isText == y.isText
        }
        audio?.let { if (!same(it, old.audioTracks, new.audioTracks)) audio = null }
        when (val s = subtitle) {
            SubtitleChoice.Off -> {}
            is SubtitleChoice.Text -> if (!same(s.index, old.subtitleTracks, new.subtitleTracks)) subtitle = SubtitleChoice.Off
            is SubtitleChoice.Burn -> if (!same(s.index, old.subtitleTracks, new.subtitleTracks)) subtitle = SubtitleChoice.Off
        }
    }

    /** セッションが失われた場合（サーバーの再起動など）に、現在位置から作り直す */
    private fun recover() {
        if (video == null || errorMessage != null) return
        if (recoveries >= 2) return fail("再生を続けられませんでした。")
        recoveries++
        recoveredAt = position
        load(at = position)
    }

    private fun fail(message: String) {
        unload()
        isBuffering = false
        isPlaying = false
        errorMessage = message
    }

    // ---- 操作

    fun togglePlay() = if (isPlaying) pause() else play()

    fun play() {
        if (video == null) return
        if (errorMessage != null) return retry()
        isPlaying = true
        if (hasEnded) seek(0.0)
        player.playWhenReady = true
    }

    fun pause() {
        isPlaying = false
        player.playWhenReady = false
        saveProgress()
    }

    fun seek(seconds: Double) {
        if (!isReady) return
        val target = seconds.coerceIn(0.0, maxOf(duration - 1, 0.0))
        hasEnded = false
        position = target
        waitingSince = System.currentTimeMillis()
        player.seekTo((target * 1000).toLong())
        player.playWhenReady = isPlaying
        saveProgress()
    }

    fun skip(seconds: Double) = seek(position + seconds)

    fun chooseQuality(q: StreamQuality) {
        if (q == quality) return
        quality = q
        prefs.edit().putString("quality", q.value).apply()
        reload()
    }

    fun chooseAudio(index: Int) {
        if (index == (audio ?: detail?.audioTracks?.firstOrNull()?.streamIndex)) return
        audio = index
        reload()
    }

    fun chooseSubtitle(s: SubtitleChoice) {
        if (s == subtitle) return
        val needsSession = s.burnIndex != subtitle.burnIndex
        subtitle = s
        if (needsSession) reload() else selectTextSubtitle()
    }

    private fun reload() {
        recoveries = 0
        load(at = position)
    }

    /** プレイリストには、トラック一覧と同じ順でテキスト字幕が並ぶ */
    private fun selectTextSubtitle() {
        val groups = player.currentTracks.groups.filter { it.type == C.TRACK_TYPE_TEXT }
        val s = subtitle
        val n = if (s is SubtitleChoice.Text) detail?.subtitleTracks?.filter { it.isText }?.indexOfFirst { it.streamIndex == s.index } ?: -1 else -1
        val b = player.trackSelectionParameters.buildUpon().clearOverridesOfType(C.TRACK_TYPE_TEXT)
        if (n in groups.indices) {
            b.setTrackTypeDisabled(C.TRACK_TYPE_TEXT, false).setOverrideForType(TrackSelectionOverride(groups[n].mediaTrackGroup, 0))
        } else {
            b.setTrackTypeDisabled(C.TRACK_TYPE_TEXT, true)
        }
        val p = b.build()
        if (p != player.trackSelectionParameters) player.trackSelectionParameters = p
    }

    // ---- 状態の監視

    private fun stateChanged() {
        if (!isReady) return
        val state = player.playbackState
        isBuffering = state == Player.STATE_BUFFERING || (state == Player.STATE_IDLE && isPlaying)
        waitingSince = if (isBuffering) waitingSince ?: System.currentTimeMillis() else null
        if (state == Player.STATE_ENDED && !hasEnded) ended()
    }

    private fun ended() {
        hasEnded = true
        position = duration
        isPlaying = false
        saveProgress()
        advance()
    }

    private fun tick() {
        if (!isReady || hasEnded || player.playbackState == Player.STATE_IDLE) return
        val t = player.currentPosition / 1000.0
        if (t.isFinite()) position = minOf(t, duration)
    }

    private fun watch() {
        if (video == null || !isPlaying) return
        val now = System.currentTimeMillis()
        if (waitingSince?.let { now - it > 25_000 } == true && !player.isPlaying) return recover()
        if (recoveries > 0 && position > recoveredAt + 20) recoveries = 0
        if (player.isPlaying && now - lastSaved >= 8_000) saveProgress(updatesLists = false)
        if (isReady && now - lastProbed >= 3_000) stopIfServingStopped()
    }

    /** PC の配信が止まったら、先読み分が残っていても再生を止める */
    private fun stopIfServingStopped() {
        val c = api.store.config ?: return
        val s = session
        lastProbed = System.currentTimeMillis()
        scope.launch {
            if (isServingRefused(c) && s === session && isReady && isPlaying)
                fail("PC からの配信が停止しました。HakoCast Server の配信をオンにすると、続きから再生できます。")
        }
    }

    // ---- 視聴位置の保存

    private fun saveProgress(updatesLists: Boolean = true) {
        val v = video ?: return
        if (!isReady) return
        val p = position
        lastSaved = System.currentTimeMillis()
        val previous = saving
        saving = scope.launch(NonCancellable) {
            previous?.join()  // 古い位置が後から届いて上書きしないよう、順番に送る
            api.saveProgress(v.id, p)
            if (updatesLists) historyVersion++
        }
    }
}
