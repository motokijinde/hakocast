package io.github.motokijinde.hakocast.tv

import android.content.Intent
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveableStateHolder
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.lifecycle.lifecycleScope
import androidx.tv.material3.Button
import androidx.tv.material3.MaterialTheme
import androidx.tv.material3.Surface
import androidx.tv.material3.SurfaceDefaults
import androidx.tv.material3.Text
import androidx.tv.material3.darkColorScheme
import kotlinx.coroutines.delay

private sealed interface Screen {
    val key: String

    data object Home : Screen { override val key = "home" }
    data object Search : Screen { override val key = "search" }
    data object Pair : Screen { override val key = "pair" }
    data class Library(val rootId: Long, val rootName: String, val dir: String) : Screen { override val key = "library $rootId/$dir" }
}

class MainActivity : ComponentActivity() {
    private lateinit var store: ConfigStore
    private lateinit var api: Api
    private lateinit var player: PlayerController
    private var pairing by mutableStateOf<ServerConfig?>(null)  // 確認中の接続先

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        store = ConfigStore(applicationContext)
        api = Api(store)
        player = PlayerController(applicationContext, api, lifecycleScope)
        handle(intent)
        setContent {
            MaterialTheme(colorScheme = darkColorScheme()) {
                androidx.compose.material3.MaterialTheme(colorScheme = androidx.compose.material3.darkColorScheme()) {
                    Surface(Modifier.fillMaxSize(), colors = SurfaceDefaults.colors(containerColor = Color(0xFF0E101A), contentColor = Color.White)) {
                        App(api, player)
                        pairing?.let { PairingDialog(it, onAccept = { accept(it) }, onCancel = { pairing = null }) }
                    }
                }
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        handle(intent)
    }

    /** adb から送られた `hakocast://pair?…` */
    private fun handle(intent: Intent?) {
        val uri = intent?.data ?: return
        val c = ServerConfig.from(uri) ?: return
        if (c != store.config) pairing = c
    }

    private fun accept(c: ServerConfig) {
        pairing = null
        player.close()
        store.save(c)
    }

    override fun onStop() {
        super.onStop()
        player.pause()  // TV のホーム画面に戻ったら止める
    }

    override fun onDestroy() {
        super.onDestroy()
        player.close()
        player.player.release()
    }
}

@Composable
private fun App(api: Api, player: PlayerController) {
    val stack = remember { mutableStateListOf<Screen>(Screen.Home) }
    val cache = remember { mutableStateMapOf<String, Any>() }
    val states = rememberSaveableStateHolder()
    val config = api.store.config

    // 接続先が変わったら、ホームからやり直す
    LaunchedEffect(config) {
        cache.clear()
        api.forgetImages()
        stack.retainAll { it == Screen.Home }
        if (config == null) player.close()
    }

    if (config == null) return PairingScreen(api, onPaired = {})

    if (player.video != null) {
        PlayerScreen(player, onClose = player::close)
        return
    }

    BackHandler(stack.size > 1) { stack.removeAt(stack.lastIndex) }
    val screen = stack.last()
    val history = player.historyVersion
    val open: (VideoItem) -> Unit = player::open
    Box(Modifier.fillMaxSize()) {
        states.SaveableStateProvider(screen.key) {
            when (screen) {
                Screen.Home -> HomeScreen(api, cache, history, open, { stack.add(Screen.Library(it.id, it.name, "")) }, { stack.add(Screen.Search) },
                    { stack.add(Screen.Pair) })
                Screen.Pair -> PairingScreen(api) { if (stack.size > 1) stack.removeAt(stack.lastIndex) }
                Screen.Search -> SearchScreen(api, open)
                is Screen.Library -> LibraryScreen(api, cache, history, screen.rootId, screen.rootName, screen.dir, open) {
                    stack.add(Screen.Library(screen.rootId, screen.rootName, it))
                }
            }
        }
    }
}

@Composable
private fun PairingDialog(c: ServerConfig, onAccept: () -> Unit, onCancel: () -> Unit) {
    val focus = remember { FocusRequester() }
    Dialog(onCancel) {
        Surface(Modifier.width(520.dp), colors = SurfaceDefaults.colors(containerColor = Color(0xFF222433), contentColor = Color.White)) {
            Column(Modifier.padding(32.dp)) {
                Text("この PC に接続しますか？", style = MaterialTheme.typography.headlineSmall)
                Text("接続先：${c.host}\n自分の PC から送った場合だけ、接続してください。", Modifier.padding(top = 12.dp), color = Color.LightGray)
                Row(Modifier.padding(top = 24.dp), horizontalArrangement = Arrangement.spacedBy(16.dp)) {
                    Button(onAccept, Modifier.focusRequester(focus)) { Text("接続する") }
                    Button(onCancel) { Text("キャンセル") }
                }
            }
        }
    }
    LaunchedEffect(c) {
        delay(50)
        runCatching { focus.requestFocus() }
    }
}
