package io.github.motokijinde.hakocast.tv

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.tv.material3.Border
import androidx.tv.material3.Button
import androidx.tv.material3.Card
import androidx.tv.material3.CardDefaults
import androidx.tv.material3.MaterialTheme
import androidx.tv.material3.Text
import kotlinx.coroutines.delay

/** 画面の左右と上下は、テレビで切れないよう余白を空ける */
val screenPadding = PaddingValues(horizontal = 48.dp, vertical = 27.dp)

/** 一覧に戻ったとき、前に選んでいた項目を選び直す */
class FocusMemory(private val saved: androidx.compose.runtime.MutableState<String?>) {
    val requester = FocusRequester()
    var key: String?
        get() = saved.value
        set(v) {
            saved.value = v
        }

    fun Modifier.remembered(itemKey: String): Modifier =
        (if (itemKey == key) focusRequester(requester) else this).onFocusChanged { if (it.isFocused) key = itemKey }
}

@Composable
fun rememberFocusMemory(): FocusMemory {
    val saved = rememberSaveable { mutableStateOf<String?>(null) }
    return remember { FocusMemory(saved) }
}

/** 一覧ができたら、覚えている項目（なければ firstKey）を選ぶ */
@Composable
fun RestoreFocus(memory: FocusMemory, firstKey: String?) {
    LaunchedEffect(firstKey) {
        if (firstKey == null) return@LaunchedEffect
        if (memory.key == null) memory.key = firstKey
        // 配置が終わるのを待ってから選ぶ。覚えていた項目がなくなっていたら、先頭を選ぶ
        repeat(2) {
            delay(50)
            if (runCatching { memory.requester.requestFocus() }.isSuccess) return@LaunchedEffect
            memory.key = firstKey
        }
    }
}

@Composable
fun Message(title: String, detail: String? = null, action: Pair<String, () -> Unit>? = null, secondary: Pair<String, () -> Unit>? = null) {
    val focus = remember { FocusRequester() }
    Column(Modifier.fillMaxSize().padding(screenPadding), horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.Center) {
        Text(title, style = MaterialTheme.typography.headlineSmall)
        detail?.let { Text(it, Modifier.padding(top = 12.dp), color = Color.LightGray, style = MaterialTheme.typography.bodyLarge) }
        action?.let { (label, run) ->
            Row(Modifier.padding(top = 24.dp), horizontalArrangement = Arrangement.spacedBy(16.dp)) {
                Button(run, Modifier.focusRequester(focus)) { Text(label) }
                secondary?.let { (label2, run2) -> Button(run2) { Text(label2) } }
            }
            LaunchedEffect(Unit) { runCatching { focus.requestFocus() } }
        }
    }
}

@Composable
fun Thumbnail(api: Api, video: VideoItem, modifier: Modifier = Modifier) {
    val image by produceState<android.graphics.Bitmap?>(null, video.cacheKey) { value = api.thumbnail(video) }
    Box(modifier.background(Color(0xFF222433))) {
        image?.let { Image(it.asImageBitmap(), null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop) }
    }
}

private val cardBorder = Border(BorderStroke(3.dp, Color.White), shape = RoundedCornerShape(8.dp))

@Composable
fun VideoCard(api: Api, video: VideoItem, onClick: () -> Unit, modifier: Modifier = Modifier, width: androidx.compose.ui.unit.Dp? = 200.dp) {
    Column((if (width != null) Modifier.width(width) else Modifier.fillMaxWidth())) {
        Card(onClick, modifier.fillMaxWidth().aspectRatio(16f / 9), shape = CardDefaults.shape(RoundedCornerShape(8.dp)),
            border = CardDefaults.border(focusedBorder = cardBorder)) {
            Box(Modifier.fillMaxSize()) {
                Thumbnail(api, video, Modifier.fillMaxSize())
                Text(timeLabel(video.durationSec), Modifier.align(Alignment.BottomEnd).padding(6.dp)
                    .background(Color.Black.copy(alpha = 0.75f), RoundedCornerShape(4.dp)).padding(horizontal = 4.dp),
                    style = MaterialTheme.typography.labelSmall, color = Color.White)
                if (video.progress > 0 && !video.isCompleted) {
                    Box(Modifier.align(Alignment.BottomStart).fillMaxWidth().height(4.dp).background(Color.White.copy(alpha = 0.3f))) {
                        Box(Modifier.fillMaxHeight().fillMaxWidth(video.progress.toFloat()).background(Color(0xFFFF453A)))
                    }
                }
            }
        }
        Text(video.title, Modifier.padding(top = 6.dp), maxLines = 2, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodySmall)
        if (video.isCompleted) Text("視聴済み", style = MaterialTheme.typography.labelSmall, color = Color.Gray)
    }
}

@Composable
fun FolderCard(name: String, onClick: () -> Unit, modifier: Modifier = Modifier, detail: String? = null) {
    Card(onClick, modifier.height(72.dp), shape = CardDefaults.shape(RoundedCornerShape(8.dp)),
        border = CardDefaults.border(focusedBorder = cardBorder)) {
        Column(Modifier.fillMaxSize().padding(horizontal = 16.dp), verticalArrangement = Arrangement.Center) {
            Text(name, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.titleMedium)
            detail?.let { Text(it, style = MaterialTheme.typography.labelSmall, color = Color.Gray) }
        }
    }
}

/** 読み込みの結果。前に読み込んだ内容は、読み直している間も表示しておく */
sealed interface Loaded<out T> {
    data object Loading : Loaded<Nothing>
    data class Done<T>(val value: T) : Loaded<T>
    data class Failed(val message: String) : Loaded<Nothing>
}

@Composable
fun HomeScreen(api: Api, cache: MutableMap<String, Any>, historyVersion: Int, onVideo: (VideoItem) -> Unit,
               onFolder: (RootFolder) -> Unit, onSearch: () -> Unit, onPair: () -> Unit) {
    var state by remember { mutableStateOf((cache["home"] as? HomeData)?.let { Loaded.Done(it) } ?: Loaded.Loading) }
    var attempt by remember { mutableStateOf(0) }
    LaunchedEffect(historyVersion, attempt, api.store.config) {
        state = try {
            Loaded.Done(api.home().also { cache["home"] = it })
        } catch (e: ApiError) {
            if (state is Loaded.Done && e is ApiError.Unreachable) state else Loaded.Failed(e.message ?: "")
        }
    }
    val memory = rememberFocusMemory()
    when (val s = state) {
        Loaded.Loading -> Message("接続しています…")
        is Loaded.Failed -> Message("PC に接続できません", s.message, "もう一度試す" to { attempt++ }, "接続先を変更" to onPair)
        is Loaded.Done -> {
            val home = s.value
            val rows = listOfNotNull(
                ("c" to "続きから再生").takeIf { home.continueWatching.isNotEmpty() }?.let { Triple(it.first, it.second, home.continueWatching) },
                ("r" to "最近追加した動画").takeIf { home.recentlyAdded.isNotEmpty() }?.let { Triple(it.first, it.second, home.recentlyAdded) },
            )
            val firstKey = rows.firstOrNull()?.let { "${it.first}${it.third[0].id}" } ?: home.folders.firstOrNull()?.let { "f${it.id}" } ?: "search"
            LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(vertical = 27.dp), verticalArrangement = Arrangement.spacedBy(20.dp)) {
                item {
                    Row(Modifier.fillMaxWidth().padding(horizontal = 48.dp), verticalAlignment = Alignment.CenterVertically) {
                        Text("HakoCast", style = MaterialTheme.typography.headlineMedium)
                        Spacer(Modifier.weight(1f))
                        Button(onSearch, with(memory) { Modifier.remembered("search") }) { Text("検索") }
                        Button(onPair, with(memory) { Modifier.padding(start = 16.dp).remembered("pair") }) { Text("接続先") }
                    }
                }
                for ((prefix, title, videos) in rows) item(prefix) {
                    Column {
                        Text(title, Modifier.padding(start = 48.dp, bottom = 8.dp), style = MaterialTheme.typography.titleLarge)
                        LazyRow(contentPadding = PaddingValues(horizontal = 48.dp), horizontalArrangement = Arrangement.spacedBy(16.dp)) {
                            items(videos, key = { it.id }) { v ->
                                VideoCard(api, v, { onVideo(v) }, with(memory) { Modifier.remembered("$prefix${v.id}") })
                            }
                        }
                    }
                }
                item("folders") {
                    Column {
                        Text("フォルダ", Modifier.padding(start = 48.dp, bottom = 8.dp), style = MaterialTheme.typography.titleLarge)
                        if (home.folders.isEmpty()) {
                            Text("PC の HakoCast Server で、動画フォルダを追加してください。", Modifier.padding(horizontal = 48.dp), color = Color.Gray)
                        }
                        LazyRow(contentPadding = PaddingValues(horizontal = 48.dp), horizontalArrangement = Arrangement.spacedBy(16.dp)) {
                            items(home.folders, key = { it.id }) { f ->
                                FolderCard(f.name, { onFolder(f) }, with(memory) { Modifier.width(240.dp).remembered("f${f.id}") },
                                    if (f.online) null else "接続されていません")
                            }
                        }
                    }
                }
            }
            RestoreFocus(memory, firstKey)
        }
    }
}

@Composable
fun LibraryScreen(api: Api, cache: MutableMap<String, Any>, historyVersion: Int, rootId: Long, rootName: String, dir: String,
                  onVideo: (VideoItem) -> Unit, onDirectory: (String) -> Unit) {
    val cacheKey = "browse $rootId/$dir"
    var state by remember { mutableStateOf((cache[cacheKey] as? BrowsePage)?.let { Loaded.Done(it) } ?: Loaded.Loading) }
    var attempt by remember { mutableStateOf(0) }
    LaunchedEffect(historyVersion, attempt) {
        state = try {
            Loaded.Done(api.browse(rootId, dir).also { cache[cacheKey] = it })
        } catch (e: ApiError) {
            if (state is Loaded.Done && e is ApiError.Unreachable) state else Loaded.Failed(e.message ?: "")
        }
    }
    val title = if (dir.isEmpty()) rootName else "$rootName / ${dir.replace("/", " / ")}"
    when (val s = state) {
        Loaded.Loading -> Message("読み込んでいます…")
        is Loaded.Failed -> Message("読み込めませんでした", s.message, "もう一度試す" to { attempt++ })
        is Loaded.Done -> when {
            !s.value.online -> Message("フォルダに接続できません", "保存先が PC に接続されていないため、再生できません。", "もう一度試す" to { attempt++ })
            s.value.directories.isEmpty() && s.value.videos.isEmpty() -> Message("動画がありません", "フォルダに動画を追加すると、自動で表示されます。")
            else -> VideoGrid(api, title, s.value.directories, s.value.videos, onVideo, onDirectory)
        }
    }
}

@Composable
fun VideoGrid(api: Api, title: String, directories: List<String>, videos: List<VideoItem>, onVideo: (VideoItem) -> Unit,
              onDirectory: (String) -> Unit) {
    val memory = rememberFocusMemory()
    Column(Modifier.fillMaxSize()) {
        Text(title, Modifier.padding(start = 48.dp, top = 27.dp, end = 48.dp), maxLines = 1, overflow = TextOverflow.Ellipsis,
            style = MaterialTheme.typography.headlineSmall)
        LazyVerticalGrid(GridCells.Fixed(4), Modifier.fillMaxSize(), contentPadding = screenPadding,
            horizontalArrangement = Arrangement.spacedBy(20.dp), verticalArrangement = Arrangement.spacedBy(20.dp)) {
            items(directories, key = { "d$it" }) { d ->
                FolderCard(d.substringAfterLast('/'), { onDirectory(d) }, with(memory) { Modifier.fillMaxWidth().remembered("d$d") })
            }
            items(videos, key = { it.id }) { v ->
                VideoCard(api, v, { onVideo(v) }, with(memory) { Modifier.remembered("v${v.id}") }, width = null)
            }
        }
    }
    RestoreFocus(memory, directories.firstOrNull()?.let { "d$it" } ?: videos.firstOrNull()?.let { "v${it.id}" })
}

@Composable
fun SearchScreen(api: Api, onVideo: (VideoItem) -> Unit) {
    var text by rememberSaveable { mutableStateOf("") }
    var query by rememberSaveable { mutableStateOf("") }
    var state by remember { mutableStateOf<Loaded<List<VideoItem>>?>(null) }
    LaunchedEffect(query) {
        if (query.isEmpty()) return@LaunchedEffect
        state = Loaded.Loading
        state = try { Loaded.Done(api.search(query)) } catch (e: ApiError) { Loaded.Failed(e.message ?: "") }
    }
    val field = remember { FocusRequester() }
    val keyboard = LocalSoftwareKeyboardController.current
    fun run() {
        query = text.trim()
        keyboard?.hide()  // 結果がキーボードに隠れないようにする
    }
    // 入力欄は作り直さない（作り直すと、キーボードがまた出てくる）
    Column(Modifier.fillMaxSize()) {
        androidx.compose.material3.OutlinedTextField(
            text, { text = it }, Modifier.fillMaxWidth().padding(start = 48.dp, end = 48.dp, top = 27.dp).focusRequester(field)
                .onPreviewKeyEvent { e ->
                    // 画面のキーボードの検索ボタンのほか、つないだキーボードの Enter でも検索する
                    val enter = e.key == Key.Enter || e.key == Key.NumPadEnter
                    if (enter && e.type == KeyEventType.KeyUp) run()
                    enter
                },
            placeholder = { androidx.compose.material3.Text("すべてのフォルダから検索") }, singleLine = true,
            keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
            keyboardActions = KeyboardActions(onSearch = { run() }),
        )
        when (val s = state) {
            is Loaded.Done -> if (s.value.isEmpty()) Message("「$query」に一致する動画はありません")
                else VideoGrid(api, "「$query」の検索結果", emptyList(), s.value, onVideo, {})
            is Loaded.Failed -> Message("検索できませんでした", s.message)
            Loaded.Loading -> Message("検索しています…")
            null -> {}
        }
    }
    LaunchedEffect(Unit) { runCatching { field.requestFocus() } }
}
