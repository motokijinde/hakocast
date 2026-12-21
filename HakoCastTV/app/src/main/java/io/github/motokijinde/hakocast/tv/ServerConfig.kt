package io.github.motokijinde.hakocast.tv

import android.content.Context
import android.net.Uri
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.channels.awaitClose
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.callbackFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.flowOn
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import java.net.ConnectException
import java.net.Inet4Address
import java.net.InetSocketAddress
import java.net.Socket
import java.util.UUID

data class ServerConfig(val id: String, val host: String, val port: Int, val token: String) {
    val baseUrl: String get() = "http://$host:$port"

    companion object {
        fun create(id: String, host: String, port: Int, token: String): ServerConfig? {
            val validId = runCatching { UUID.fromString(id) }.isSuccess
            val validToken = token.length >= 32 && token.all { it in 'a'..'z' || it in 'A'..'Z' || it in '0'..'9' }
            return if (validId && isLocalAddress(host) && port in 1..65535 && validToken) ServerConfig(id, host, port, token) else null
        }

        /** `hakocast://pair?id=…&host=…&port=…&token=…`。ほかのアプリからも送れるため、内容を検証する */
        fun from(uri: Uri): ServerConfig? {
            if (uri.scheme?.lowercase() != "hakocast" || uri.host != "pair") return null
            fun value(name: String) = uri.getQueryParameters(name).singleOrNull()
            return create(value("id") ?: return null, value("host") ?: return null, value("port")?.toIntOrNull() ?: return null, value("token") ?: return null)
        }

        /** 家庭内ネットワークの IPv4 アドレスだけを許可し、インターネット上のサーバーへは接続しない */
        fun isLocalAddress(host: String): Boolean {
            val parts = host.split(".").map { it.toIntOrNull() ?: return false }
            if (parts.size != 4 || parts.any { it !in 0..255 }) return false
            val (a, b) = parts
            return a == 10 || (a == 172 && b in 16..31) || (a == 192 && b == 168)
        }
    }
}

/** 同じ Wi-Fi で見つかった HakoCast Server。name は PC の名前 */
data class FoundServer(val name: String, val id: String, val host: String, val port: Int)

/** 接続先。番号でのペアリング、adb で送った URL、探し直したアドレスで上書きする */
class ConfigStore(context: Context) {
    private val prefs = context.getSharedPreferences("server", Context.MODE_PRIVATE)
    private val nsd = context.getSystemService(NsdManager::class.java)
    private val searching = Mutex()
    private var lastSearch = 0L

    var config by mutableStateOf(load())
        private set

    private fun load(): ServerConfig? = ServerConfig.create(
        prefs.getString("id", null) ?: return null, prefs.getString("host", null) ?: return null,
        prefs.getInt("port", 0), prefs.getString("token", null) ?: return null,
    )

    fun save(c: ServerConfig) {
        prefs.edit().putString("id", c.id).putString("host", c.host).putInt("port", c.port).putString("token", c.token).apply()
        config = c
    }

    /** ペアリングが解除されていたとき。c と同じトークンを使っているときだけ消す（探し直してアドレスが変わっていてもよい） */
    fun forget(c: ServerConfig) {
        if (config?.id != c.id || config?.token != c.token) return
        prefs.edit().clear().apply()
        config = null
    }

    /** サーバーの IP アドレスが変わったとき、同じ ID のサーバーを探し直す。見つからないか、変わっていなければ null */
    suspend fun rediscover(): ServerConfig? = searching.withLock {
        val current = config ?: return null
        if (System.currentTimeMillis() - lastSearch < 10_000) return null
        val found = withTimeoutOrNull(5_000) { servers().first { it.id == current.id } }
        lastSearch = System.currentTimeMillis()
        val moved = found?.let { ServerConfig.create(current.id, it.host, it.port, current.token) }
        if (moved == null || moved == current || config != current) return null
        save(moved)
        moved
    }

    /** 同じ Wi-Fi 内の HakoCast Server（_hakocast._tcp）を探し、見つかるたびに流す。止めるまで探し続ける */
    fun servers(): Flow<FoundServer> = callbackFlow {
        val queue = ArrayDeque<NsdServiceInfo>()
        var resolving = false

        // 古い Android では、同時に1つしか解決できない。通知は別のスレッドから届くため、queue で排他する
        fun next() {
            val info = synchronized(queue) {
                if (resolving) return
                queue.removeFirstOrNull()?.also { resolving = true }
            } ?: return
            @Suppress("DEPRECATION")
            nsd.resolveService(info, object : NsdManager.ResolveListener {
                override fun onResolveFailed(s: NsdServiceInfo, code: Int) {
                    synchronized(queue) { resolving = false }
                    next()
                }

                override fun onServiceResolved(s: NsdServiceInfo) {
                    synchronized(queue) { resolving = false }
                    val id = s.attributes["id"]?.toString(Charsets.UTF_8)
                    @Suppress("DEPRECATION")
                    val host = s.host
                    if (id != null && runCatching { UUID.fromString(id) }.isSuccess && host is Inet4Address &&
                        ServerConfig.isLocalAddress(host.hostAddress!!)) {
                        trySend(FoundServer(serviceName(s.serviceName), id, host.hostAddress!!, s.port))
                    }
                    next()
                }
            })
        }

        val listener = object : NsdManager.DiscoveryListener {
            override fun onDiscoveryStarted(type: String) {}
            override fun onDiscoveryStopped(type: String) {}
            override fun onStartDiscoveryFailed(type: String, code: Int) { close() }
            override fun onStopDiscoveryFailed(type: String, code: Int) {}
            override fun onServiceLost(s: NsdServiceInfo) {}
            override fun onServiceFound(s: NsdServiceInfo) {
                synchronized(queue) { queue.addLast(s) }
                next()
            }
        }
        nsd.discoverServices("_hakocast._tcp", NsdManager.PROTOCOL_DNS_SD, listener)
        awaitClose { runCatching { nsd.stopServiceDiscovery(listener) } }
    }.flowOn(Dispatchers.IO)

    /** Android によっては、名前の空白などが「\032」のような形で届く */
    private fun serviceName(raw: String) = Regex("""\\(\d{3})""").replace(raw) { it.groupValues[1].toInt().toChar().toString() }
}

/** PC の配信が止まったかどうかを調べる。接続を断られたら true（配信をオフにしたときや、サーバーを終了したとき）。
 *  Wi-Fi が途切れたときや PC のスリープ中は返事がなく、断られたことにはならない */
suspend fun isServingRefused(c: ServerConfig): Boolean = withContext(Dispatchers.IO) {
    try {
        Socket().use { it.connect(InetSocketAddress(c.host, c.port), 2_000) }
        false
    } catch (e: ConnectException) {
        e.message?.contains("ECONNREFUSED") == true
    } catch (e: Exception) {
        false
    }
}
