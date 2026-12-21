package io.github.motokijinde.hakocast.tv

import android.view.KeyEvent as AndroidKeyEvent
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.nativeKeyCode
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.type
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.media3.ui.AspectRatioFrameLayout
import androidx.media3.ui.PlayerView
import androidx.tv.material3.Button
import androidx.tv.material3.ListItem
import androidx.tv.material3.MaterialTheme
import androidx.tv.material3.Text
import kotlinx.coroutines.delay

private enum class Menu(val title: String) { AUDIO("音声"), SUBTITLE("字幕"), QUALITY("画質") }

private class Option(val label: String, val selected: Boolean, val choose: () -> Unit)

@Composable
fun PlayerScreen(c: PlayerController, onClose: () -> Unit) {
    var controls by remember { mutableStateOf(true) }
    var menu by remember { mutableStateOf<Menu?>(null) }
    var scrub by remember { mutableStateOf<Double?>(null) }  // 左右キーで選んでいる移動先
    var input by remember { mutableIntStateOf(0) }           // 操作するたびに増やし、自動で隠すまでの時間を延ばす
    var swallowsUp by remember { mutableStateOf(false) }
    val root = remember { FocusRequester() }
    val bar = remember { FocusRequester() }

    fun step(forward: Boolean, repeat: Int) {
        val amount = if (repeat > 10) 60.0 else if (repeat > 0) 30.0 else 10.0  // 押し続けると速くなる
        scrub = ((scrub ?: c.position) + if (forward) amount else -amount).coerceIn(0.0, maxOf(c.duration - 1, 0.0))
    }

    BackHandler {
        when {
            menu != null -> menu = null
            controls && c.errorMessage == null -> controls = false
            else -> onClose()
        }
    }

    // 選んだ位置で少し止まったら、そこへ移動する
    LaunchedEffect(scrub) {
        val target = scrub ?: return@LaunchedEffect
        delay(800)
        c.seek(target)
        scrub = null
    }
    LaunchedEffect(controls, input, c.isPlaying, menu, scrub) {
        if (controls && c.isPlaying && menu == null && scrub == null) {
            delay(5_000)
            controls = false
        }
    }
    LaunchedEffect(controls, menu) {
        delay(50)
        runCatching { if (!controls) root.requestFocus() else if (menu == null) bar.requestFocus() }
    }
    // 再生が止まったり終わったりしたら、操作できるように表示する
    LaunchedEffect(c.isPlaying, c.errorMessage) { if (!c.isPlaying) controls = true }

    Box(Modifier.fillMaxSize().background(Color.Black).focusRequester(root).focusable().onPreviewKeyEvent { e ->
        val code = e.key.nativeKeyCode
        if (e.type == KeyEventType.KeyUp) {
            val swallowed = swallowsUp
            swallowsUp = false
            return@onPreviewKeyEvent swallowed
        }
        input++
        when (code) {
            AndroidKeyEvent.KEYCODE_MEDIA_PLAY_PAUSE -> c.togglePlay()
            AndroidKeyEvent.KEYCODE_MEDIA_PLAY -> c.play()
            AndroidKeyEvent.KEYCODE_MEDIA_PAUSE -> c.pause()
            AndroidKeyEvent.KEYCODE_MEDIA_FAST_FORWARD -> { controls = true; step(true, e.nativeKeyEvent.repeatCount) }
            AndroidKeyEvent.KEYCODE_MEDIA_REWIND -> { controls = true; step(false, e.nativeKeyEvent.repeatCount) }
            AndroidKeyEvent.KEYCODE_MEDIA_NEXT -> c.playNext()
            AndroidKeyEvent.KEYCODE_MEDIA_STOP -> onClose()
            else -> {
                if (controls || c.errorMessage != null) return@onPreviewKeyEvent false
                // 隠れているときは、どのキーでもまず操作パネルを出す
                when (code) {
                    AndroidKeyEvent.KEYCODE_DPAD_CENTER, AndroidKeyEvent.KEYCODE_ENTER -> c.togglePlay()
                    AndroidKeyEvent.KEYCODE_DPAD_LEFT -> step(false, 0)
                    AndroidKeyEvent.KEYCODE_DPAD_RIGHT -> step(true, 0)
                    AndroidKeyEvent.KEYCODE_DPAD_UP, AndroidKeyEvent.KEYCODE_DPAD_DOWN -> {}
                    else -> return@onPreviewKeyEvent false
                }
                controls = true
                swallowsUp = true
            }
        }
        true
    }) {
        AndroidView(
            factory = {
                PlayerView(it).apply {
                    useController = false
                    isFocusable = false
                    resizeMode = AspectRatioFrameLayout.RESIZE_MODE_FIT
                    player = c.player
                }
            },
            update = { it.keepScreenOn = c.isPlaying },
            modifier = Modifier.fillMaxSize().focusProperties { canFocus = false },
        )

        if (c.isBuffering && c.errorMessage == null) {
            androidx.compose.material3.CircularProgressIndicator(Modifier.align(Alignment.Center).size(56.dp), color = Color.White)
        }

        val error = c.errorMessage
        if (error != null) {
            Box(Modifier.fillMaxSize().background(Color.Black.copy(alpha = 0.7f))) {
                ErrorPanel(error, c::retry, onClose)
            }
        } else if (controls) {
            Controls(c, scrub, bar, onMenu = { menu = it }, onStep = { forward, repeat -> step(forward, repeat) },
                onCommit = { scrub?.let { c.seek(it) } ?: c.togglePlay(); scrub = null })
        }

        menu?.let { m -> MenuPanel(m, options(c, m), onDone = { menu = null }) }
    }
}

@Composable
private fun ErrorPanel(message: String, retry: () -> Unit, close: () -> Unit) {
    val focus = remember { FocusRequester() }
    Column(Modifier.fillMaxSize().padding(screenPadding), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.Center) {
        Text("再生できません", style = MaterialTheme.typography.headlineSmall)
        Text(message, Modifier.padding(top = 12.dp), color = Color.LightGray)
        Row(Modifier.padding(top = 24.dp), horizontalArrangement = Arrangement.spacedBy(16.dp)) {
            Button(retry, Modifier.focusRequester(focus)) { Text("もう一度試す") }
            Button(close) { Text("閉じる") }
        }
    }
    LaunchedEffect(message) {
        delay(50)
        runCatching { focus.requestFocus() }
    }
}

@Composable
private fun Controls(c: PlayerController, scrub: Double?, bar: FocusRequester, onMenu: (Menu) -> Unit,
                     onStep: (Boolean, Int) -> Unit, onCommit: () -> Unit) {
    val v = c.video ?: return
    val d = c.detail
    Box(Modifier.fillMaxSize()) {
        Box(Modifier.fillMaxWidth().height(140.dp).background(Brush.verticalGradient(listOf(Color.Black.copy(alpha = 0.8f), Color.Transparent))))
        Text(v.title, Modifier.padding(screenPadding), maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.headlineSmall)

        Column(Modifier.align(Alignment.BottomStart).fillMaxWidth()
            .background(Brush.verticalGradient(listOf(Color.Transparent, Color.Black.copy(alpha = 0.85f)))).padding(screenPadding)) {
            val shown = scrub ?: c.position
            val buttons = remember { FocusRequester() }
            SeekBar(c, shown, scrub != null, bar, buttons, onStep, onCommit)
            Row(Modifier.fillMaxWidth().padding(top = 6.dp)) {
                Text(timeLabel(shown), style = MaterialTheme.typography.labelLarge)
                Spacer(Modifier.weight(1f))
                Text(timeLabel(c.duration), style = MaterialTheme.typography.labelLarge, color = Color.LightGray)
            }
            Row(Modifier.padding(top = 12.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Button(c::togglePlay, Modifier.focusRequester(buttons)) { Text(if (c.isPlaying) "一時停止" else if (c.hasEnded) "最初から再生" else "再生") }
                Button({ c.skip(-10.0) }) { Text("10秒戻る") }
                Button({ c.skip(10.0) }) { Text("10秒進む") }
                if (c.nextVideo != null) Button(c::playNext) { Text("次の動画") }
                Spacer(Modifier.width(24.dp))
                if ((d?.audioTracks?.size ?: 0) > 1) Button({ onMenu(Menu.AUDIO) }) { Text("音声") }
                if (d?.subtitleTracks?.isNotEmpty() == true) Button({ onMenu(Menu.SUBTITLE) }) { Text("字幕") }
                if (StreamQuality.entries.count { it.isUseful(v) } > 1) Button({ onMenu(Menu.QUALITY) }) { Text("画質") }
            }
        }
    }
}

@Composable
private fun SeekBar(c: PlayerController, shown: Double, scrubbing: Boolean, focus: FocusRequester, below: FocusRequester, onStep: (Boolean, Int) -> Unit, onCommit: () -> Unit) {
    var focused by remember { mutableStateOf(false) }
    val fraction = if (c.duration > 0) (shown / c.duration).coerceIn(0.0, 1.0).toFloat() else 0f
    BoxWithConstraints(Modifier.fillMaxWidth()) {
        val sheet = c.sprite
        if (scrubbing && sheet != null) {
            val w = 240.dp
            val h = w * sheet.tileHeight / sheet.tileWidth
            val x = (maxWidth - w) * fraction
            SpriteFrame(sheet, shown, Modifier.offset(x = x).padding(bottom = 12.dp).size(w, h).border(2.dp, Color.White, RoundedCornerShape(4.dp)))
        }
    }
    Box(Modifier.fillMaxWidth().height(24.dp).focusRequester(focus).focusProperties { down = below }.onFocusChanged { focused = it.isFocused }.focusable()
        .onKeyEvent { e ->
            if (e.type != KeyEventType.KeyDown) return@onKeyEvent false
            when (e.key.nativeKeyCode) {
                AndroidKeyEvent.KEYCODE_DPAD_LEFT -> onStep(false, e.nativeKeyEvent.repeatCount)
                AndroidKeyEvent.KEYCODE_DPAD_RIGHT -> onStep(true, e.nativeKeyEvent.repeatCount)
                AndroidKeyEvent.KEYCODE_DPAD_CENTER, AndroidKeyEvent.KEYCODE_ENTER -> onCommit()
                else -> return@onKeyEvent false
            }
            true
        }, contentAlignment = Alignment.CenterStart) {
        val thickness = if (focused) 8.dp else 4.dp
        Box(Modifier.fillMaxWidth().height(thickness).background(Color.White.copy(alpha = 0.3f), RoundedCornerShape(4.dp))) {
            Box(Modifier.fillMaxHeight().fillMaxWidth(fraction).background(Color(0xFFFF453A), RoundedCornerShape(4.dp)))
        }
        if (focused) {
            BoxWithConstraints(Modifier.fillMaxWidth()) {
                Box(Modifier.offset(x = maxWidth * fraction - 9.dp).size(18.dp).background(Color.White, RoundedCornerShape(9.dp)))
            }
        }
    }
}

/** シークプレビュー。コマ k は k × 間隔 秒の映像 */
@Composable
private fun SpriteFrame(sheet: SpriteSheet, seconds: Double, modifier: Modifier) {
    val image = remember(sheet) { sheet.image.asImageBitmap() }
    val k = (seconds / sheet.intervalSec).toInt().coerceIn(0, sheet.count - 1)
    Canvas(modifier) {
        drawImage(image, srcOffset = IntOffset(k % sheet.columns * sheet.tileWidth, k / sheet.columns * sheet.tileHeight),
            srcSize = IntSize(sheet.tileWidth, sheet.tileHeight), dstSize = IntSize(size.width.toInt(), size.height.toInt()))
    }
}

private fun options(c: PlayerController, m: Menu): List<Option> {
    val d = c.detail
    val v = c.video
    return when (m) {
        Menu.AUDIO -> d?.audioTracks.orEmpty().let { tracks ->
            val current = c.audio ?: tracks.firstOrNull()?.streamIndex
            tracks.mapIndexed { i, t -> Option(t.label(i + 1), t.streamIndex == current) { c.chooseAudio(t.streamIndex) } }
        }
        Menu.SUBTITLE -> listOf(Option("オフ", c.subtitle == SubtitleChoice.Off) { c.chooseSubtitle(SubtitleChoice.Off) }) +
            d?.subtitleTracks.orEmpty().mapIndexed { i, t ->
                val choice = if (t.isText) SubtitleChoice.Text(t.streamIndex) else SubtitleChoice.Burn(t.streamIndex)
                Option(t.label(i + 1), c.subtitle == choice) { c.chooseSubtitle(choice) }
            }
        Menu.QUALITY -> StreamQuality.entries.filter { v != null && it.isUseful(v) }.map { q -> Option(q.label, c.quality == q) { c.chooseQuality(q) } }
    }
}

@Composable
private fun MenuPanel(m: Menu, options: List<Option>, onDone: () -> Unit) {
    val first = remember { FocusRequester() }
    val selected = options.indexOfFirst { it.selected }.coerceAtLeast(0)
    Box(Modifier.fillMaxSize()) {
        Column(Modifier.align(Alignment.CenterEnd).fillMaxHeight().width(360.dp).background(Color(0xF0181A24)).padding(vertical = 27.dp, horizontal = 24.dp)) {
            Text(m.title, Modifier.padding(bottom = 12.dp), style = MaterialTheme.typography.titleLarge)
            LazyColumn {
                itemsIndexed(options) { i, o ->
                    ListItem(o.selected, {
                        o.choose()
                        onDone()
                    }, headlineContent = { Text(o.label) }, trailingContent = { if (o.selected) Text("✓") },
                        modifier = if (i == selected) Modifier.focusRequester(first) else Modifier)
                }
            }
        }
    }
    LaunchedEffect(m) {
        delay(50)
        runCatching { first.requestFocus() }
    }
}
