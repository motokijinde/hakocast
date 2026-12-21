package io.github.motokijinde.hakocast.tv

import android.graphics.Bitmap
import org.json.JSONArray
import org.json.JSONObject
import java.util.Locale

data class VideoItem(
    val id: Long,
    val rootId: Long,
    val dir: String,
    val fileName: String,
    val title: String,
    val durationSec: Double,
    val width: Int,
    val height: Int,
    val positionSec: Double,
    val isCompleted: Boolean,
    val cacheKey: String,  // 動画ファイルが差し替えられると変わる
) {
    val progress: Double get() = if (durationSec > 0) (positionSec / durationSec).coerceIn(0.0, 1.0) else 0.0

    companion object {
        fun from(j: JSONObject) = VideoItem(
            id = j.getLong("id"),
            rootId = j.getLong("root_id"),
            dir = j.optString("dir"),
            fileName = j.getString("file_name"),
            title = j.getString("title"),
            durationSec = j.optDouble("duration_sec", 0.0),
            width = j.optInt("width"),
            height = j.optInt("height"),
            positionSec = j.optDouble("position_sec", 0.0),
            isCompleted = j.optBoolean("is_completed"),
            cacheKey = j.optString("cache_key"),
        )

        fun list(a: JSONArray?) = (0 until (a?.length() ?: 0)).map { from(a!!.getJSONObject(it)) }
    }
}

data class TrackInfo(val streamIndex: Int, val language: String, val title: String, val isText: Boolean) {
    fun label(number: Int): String {
        val lang = language.takeUnless { it.isEmpty() || it == "und" }?.let(::languageName)
        val parts = listOfNotNull(lang, title.takeIf { it.isNotEmpty() })
        return if (parts.isEmpty()) "トラック $number" else parts.joinToString("・")
    }

    companion object {
        fun list(a: JSONArray?) = (0 until (a?.length() ?: 0)).map {
            val j = a!!.getJSONObject(it)
            TrackInfo(j.getInt("stream_index"), j.optString("language"), j.optString("title"), j.optBoolean("is_text"))
        }
    }
}

/** 動画に入っている言語コードは「jpn」のような3文字のことが多いため、2文字のコードに直してから名前にする */
private fun languageName(code: String): String {
    val two = if (code.length == 3) Locale.getISOLanguages().firstOrNull { Locale.forLanguageTag(it).isO3Language == code } ?: code else code
    return Locale.forLanguageTag(two).getDisplayLanguage(Locale.JAPANESE).ifEmpty { code }
}

data class VideoDetail(val positionSec: Double, val isCompleted: Boolean, val audioTracks: List<TrackInfo>, val subtitleTracks: List<TrackInfo>) {
    /** 続きから再生する位置。見終わった動画と、ほとんど見ていない動画は最初から */
    val resumePosition: Double get() = if (isCompleted || positionSec < 5) 0.0 else positionSec
}

data class RootFolder(val id: Long, val name: String, val online: Boolean)

data class HomeData(val continueWatching: List<VideoItem>, val recentlyAdded: List<VideoItem>, val folders: List<RootFolder>)

data class BrowsePage(val online: Boolean, val directories: List<String>, val videos: List<VideoItem>)

data class StreamSession(val sessionId: String, val streamUrl: String)

class SpriteSheet(val intervalSec: Double, val count: Int, val columns: Int, val tileWidth: Int, val tileHeight: Int, val image: Bitmap)

enum class StreamQuality(val value: String, val label: String) {
    ORIGINAL("original", "オリジナル"), P1080("1080p", "1080p"), P720("720p", "720p"), P480("480p", "480p");

    /** 元の動画より小さくなるものだけ選べる */
    fun isUseful(v: VideoItem): Boolean {
        val short = minOf(v.width, v.height)
        return when (this) {
            ORIGINAL -> true
            P1080 -> short > 1080
            P720 -> short > 720
            P480 -> short > 480
        }
    }
}

sealed interface SubtitleChoice {
    data object Off : SubtitleChoice
    data class Text(val index: Int) : SubtitleChoice  // stream_index
    data class Burn(val index: Int) : SubtitleChoice  // 画像字幕。映像に焼き込む

    val burnIndex: Int? get() = (this as? Burn)?.index
}

fun timeLabel(seconds: Double): String {
    val s = if (seconds.isFinite()) maxOf(0, seconds.toInt()) else 0
    return if (s >= 3600) "%d:%02d:%02d".format(s / 3600, s / 60 % 60, s % 60) else "%d:%02d".format(s / 60, s % 60)
}

/** 「第2話」が「第10話」より先に来るよう、数字の大きさも考慮して並べる */
val naturalOrder = Comparator<String> { a, b ->
    var i = 0
    var j = 0
    while (i < a.length && j < b.length) {
        if (a[i].isDigit() && b[j].isDigit()) {
            val si = i
            val sj = j
            while (i < a.length && a[i].isDigit()) i++
            while (j < b.length && b[j].isDigit()) j++
            val x = a.substring(si, i).trimStart('0')
            val y = b.substring(sj, j).trimStart('0')
            val c = if (x.length != y.length) x.length - y.length else x.compareTo(y)
            if (c != 0) return@Comparator c
        } else {
            val c = a[i].lowercaseChar().compareTo(b[j].lowercaseChar())
            if (c != 0) return@Comparator c
            i++
            j++
        }
    }
    (a.length - i) - (b.length - j)
}
