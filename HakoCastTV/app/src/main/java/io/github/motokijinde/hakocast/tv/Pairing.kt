package io.github.motokijinde.hakocast.tv

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.tv.material3.Button
import androidx.tv.material3.MaterialTheme
import androidx.tv.material3.Text
import kotlinx.coroutines.launch

/** 同じ Wi-Fi の PC を選び、PC に表示した6桁の番号を入力する */
@Composable
fun PairingScreen(api: Api, onPaired: () -> Unit) {
    var selected by remember { mutableStateOf<FoundServer?>(null) }
    BackHandler(selected != null) { selected = null }
    selected?.let { return CodeEntry(api, it, onPaired) }

    val servers = remember { mutableStateListOf<FoundServer>() }
    var round by remember { mutableIntStateOf(0) }
    LaunchedEffect(round) {
        servers.clear()
        api.store.servers().collect { s ->
            val i = servers.indexOfFirst { it.id == s.id }
            if (i >= 0) servers[i] = s else servers.add(s)
        }
    }
    val first = remember { FocusRequester() }
    val retry = remember { FocusRequester() }
    Column(Modifier.fillMaxSize().padding(screenPadding)) {
        Text("PC とペアリング", style = MaterialTheme.typography.headlineMedium)
        Text("PC の HakoCast Server のメニューから「TV とペアリング…」を開き、ここに表示された PC の名前を選んでください。",
            Modifier.padding(top = 12.dp), color = Color.LightGray, style = MaterialTheme.typography.bodyLarge)
        Column(Modifier.padding(top = 24.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            if (servers.isEmpty()) Text("同じ Wi-Fi の PC を探しています…", color = Color.Gray)
            servers.forEachIndexed { i, s ->
                FolderCard(s.name, { selected = s }, Modifier.width(420.dp).let { if (i == 0) it.focusRequester(first) else it }, s.host)
            }
            Button({ round++ }, Modifier.padding(top = 12.dp).focusRequester(retry)) { Text("探し直す") }
        }
        Text("見つからないときは、PC と TV が同じ Wi-Fi（同じルーター）につながっていて、HakoCast Server の配信が ON になっているか確かめてください。",
            Modifier.padding(top = 24.dp), color = Color.Gray)
    }
    // 最初に見つかった PC に移る。まだなければ「探し直す」
    LaunchedEffect(servers.isEmpty()) { runCatching { if (servers.isEmpty()) retry.requestFocus() else first.requestFocus() } }
}

@Composable
private fun CodeEntry(api: Api, server: FoundServer, onPaired: () -> Unit) {
    var code by remember { mutableStateOf("") }
    var error by remember { mutableStateOf<String?>(null) }
    var busy by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()
    val keyboard = LocalSoftwareKeyboardController.current
    val field = remember { FocusRequester() }
    fun submit() {
        if (code.length != 6 || busy) return
        busy = true
        error = null
        keyboard?.hide()
        scope.launch {
            try {
                api.store.save(api.pair(server, code))
                onPaired()
            } catch (e: ApiError) {
                error = e.message
                code = ""
            } finally {
                busy = false
            }
        }
    }
    Column(Modifier.fillMaxSize().padding(screenPadding)) {
        Text("「${server.name}」とペアリング", style = MaterialTheme.typography.headlineMedium)
        Text("PC に表示されている6桁の番号を、リモコンの数字ボタンか画面のキーボードで入力してください。",
            Modifier.padding(top = 12.dp), color = Color.LightGray, style = MaterialTheme.typography.bodyLarge)
        Row(Modifier.padding(top = 24.dp)) {
            androidx.compose.material3.OutlinedTextField(
                code, { v -> code = v.filter(Char::isDigit).take(6); if (code.length == 6) submit() },
                Modifier.width(320.dp).focusRequester(field), enabled = !busy, singleLine = true,
                textStyle = TextStyle(fontSize = 40.sp, letterSpacing = 8.sp),
                placeholder = { androidx.compose.material3.Text("000000", fontSize = 40.sp, letterSpacing = 8.sp) },
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.NumberPassword, imeAction = ImeAction.Done),
                keyboardActions = KeyboardActions(onDone = { submit() }),
            )
        }
        when {
            busy -> Text("確認しています…", Modifier.padding(top = 16.dp), color = Color.LightGray)
            error != null -> Text(error!!, Modifier.padding(top = 16.dp), color = Color(0xFFFF8A80), style = MaterialTheme.typography.bodyLarge)
        }
    }
    LaunchedEffect(busy) { if (!busy) runCatching { field.requestFocus() } }
}
