package io.github.motokijinde.hakocast.tv

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.util.LruCache
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder

sealed class ApiError(message: String) : Exception(message) {
    class NotPaired : ApiError("接続先の PC が設定されていません。PC とペアリングしてください。")
    class Unauthorized : ApiError("ペアリングが解除されています。もう一度 PC とペアリングしてください。")
    class Unreachable : ApiError("PC に接続できません。HakoCast Server の配信が ON で、同じネットワークに接続しているか確認してください。")
    class ServerOutdated : ApiError("HakoCast Server のバージョンが古いため、接続できません。HakoCast Server を更新してください。")
    class AppOutdated : ApiError("アプリのバージョンが古いため、接続できません。アプリを更新してください。")
    class Server(message: String) : ApiError(message)
}

class Api(val store: ConfigStore) {
    private class Response(val status: Int, val body: ByteArray)

    private val images = object : LruCache<String, Bitmap>((Runtime.getRuntime().maxMemory() / 8).toInt()) {
        override fun sizeOf(key: String, value: Bitmap) = value.byteCount
    }

    suspend fun home(): HomeData {
        val j = json(get("/api/home"))
        val folders = j.getJSONArray("folders").let { a ->
            (0 until a.length()).map { a.getJSONObject(it).run { RootFolder(getLong("id"), getString("name"), optBoolean("online")) } }
        }
        return HomeData(VideoItem.list(j.optJSONArray("continue_watching")), VideoItem.list(j.optJSONArray("recently_added")),
            folders.sortedWith(compareBy(naturalOrder) { it.name }))
    }

    suspend fun browse(root: Long, dir: String): BrowsePage {
        val j = json(get("/api/browse", mapOf("root_id" to root.toString(), "dir" to dir)))
        val dirs = j.optJSONArray("directories").let { a -> (0 until (a?.length() ?: 0)).map { a!!.getString(it) } }
        return BrowsePage(j.optBoolean("online", true), dirs.sortedWith(naturalOrder), sorted(VideoItem.list(j.optJSONArray("videos"))))
    }

    suspend fun search(q: String): List<VideoItem> = sorted(VideoItem.list(json(get("/api/search", mapOf("q" to q))).optJSONArray("videos")))

    private fun sorted(videos: List<VideoItem>) = videos.sortedWith(compareBy(naturalOrder) { it.fileName })

    suspend fun detail(id: Long): VideoDetail {
        val j = json(get("/api/videos/$id"))
        return VideoDetail(j.optDouble("position_sec", 0.0), j.optBoolean("is_completed"),
            TrackInfo.list(j.optJSONArray("audio_tracks")), TrackInfo.list(j.optJSONArray("subtitle_tracks")))
    }

    suspend fun createSession(id: Long, quality: StreamQuality, audio: Int?, burnSubtitle: Int?, start: Double): StreamSession {
        val body = JSONObject().put("quality", quality.value).put("start_sec", start)
        audio?.let { body.put("audio", it) }
        burnSubtitle?.let { body.put("burn_sub", it) }
        val j = json(send("/api/videos/$id/sessions", method = "POST", body = body).body)
        return StreamSession(j.getString("session_id"), j.getString("stream_url"))
    }

    suspend fun deleteSession(id: String) {
        runCatching { send("/api/sessions/$id", method = "DELETE", rediscovers = false) }
    }

    suspend fun saveProgress(id: Long, position: Double) {
        runCatching { send("/api/videos/$id/progress", method = "POST", body = JSONObject().put("position_sec", position), rediscovers = false) }
    }

    /** PC に表示した6桁の番号で、トークンを受け取る */
    suspend fun pair(server: FoundServer, code: String): ServerConfig {
        val base = "http://${server.host}:${server.port}"
        val r = perform(base, null, "/api/pair", emptyMap(), "POST", JSONObject().put("code", code), PAIRING_SERVER_VERSION)
        val j = json(r.body)
        val id = j.optString("server_id")
        if (id != server.id) throw ApiError.Server("PC からの応答を読み取れませんでした。")
        return ServerConfig.create(id, server.host, server.port, j.optString("token")) ?: throw ApiError.Server("PC からの応答を読み取れませんでした。")
    }

    fun url(path: String): String? = store.config?.let { it.baseUrl + path }

    // 差し替え前の画像が返らないよう、URL に cacheKey を付ける
    suspend fun thumbnail(v: VideoItem): Bitmap? {
        images.get(v.cacheKey)?.let { return it }
        val data = generated("/api/videos/${v.id}/thumbnail", mapOf("v" to v.cacheKey)) ?: return null
        val b = withContext(Dispatchers.Default) { BitmapFactory.decodeByteArray(data, 0, data.size) } ?: return null
        images.put(v.cacheKey, b)
        return b
    }

    suspend fun sprite(v: VideoItem): SpriteSheet? {
        val query = mapOf("v" to v.cacheKey)
        val info = generated("/api/videos/${v.id}/sprite.json", query) ?: return null
        val data = generated("/api/videos/${v.id}/sprite.jpg", query) ?: return null
        val j = runCatching { JSONObject(String(info)) }.getOrNull() ?: return null
        val image = withContext(Dispatchers.Default) { BitmapFactory.decodeByteArray(data, 0, data.size) } ?: return null
        return SpriteSheet(j.getDouble("interval_sec"), j.getInt("count"), j.getInt("columns"), j.getInt("tile_width"), j.getInt("tile_height"), image)
    }

    fun forgetImages() = images.evictAll()

    // 生成が終わるまで（202 の間）待つ
    private suspend fun generated(path: String, query: Map<String, String>): ByteArray? {
        repeat(60) {
            val r = try {
                send(path, query, rediscovers = false)
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                return null
            }
            if (r.status == 200) return r.body
            delay(2_000)
        }
        return null
    }

    private suspend fun get(path: String, query: Map<String, String> = emptyMap()) = send(path, query).body

    private fun json(data: ByteArray): JSONObject =
        runCatching { JSONObject(String(data)) }.getOrElse { throw ApiError.Server("PC からの応答を読み取れませんでした。") }

    private suspend fun send(path: String, query: Map<String, String> = emptyMap(), method: String = "GET", body: JSONObject? = null,
                             rediscovers: Boolean = true): Response {
        val c = store.config ?: throw ApiError.NotPaired()
        return try {
            try {
                perform(c.baseUrl, c.token, path, query, method, body)
            } catch (e: ApiError.Unreachable) {
                if (!rediscovers) throw e
                val moved = store.rediscover() ?: throw e
                perform(moved.baseUrl, moved.token, path, query, method, body)
            }
        } catch (e: ApiError.Unauthorized) {
            store.forget(c)  // ペアリングの画面に戻る
            throw e
        }
    }

    private suspend fun perform(base: String, token: String?, path: String, query: Map<String, String>, method: String, body: JSONObject?,
                                minServer: Int = MIN_SERVER_VERSION): Response =
        withContext(Dispatchers.IO) {
            // 空白は "+"、"+" は "%2B" になり、サーバーの読み方と合う
            val q = query.entries.joinToString("&") { "${it.key}=${URLEncoder.encode(it.value, "UTF-8")}" }
            val conn = URL(base + path + if (q.isEmpty()) "" else "?$q").openConnection() as HttpURLConnection
            try {
                conn.connectTimeout = 8_000
                conn.readTimeout = 8_000
                conn.requestMethod = method
                token?.let { conn.setRequestProperty("Authorization", "Bearer $it") }
                if (body != null) {
                    conn.doOutput = true
                    conn.setRequestProperty("Content-Type", "application/json")
                    conn.outputStream.use { it.write(body.toString().toByteArray()) }
                }
                val status = conn.responseCode
                val data = (if (status < 400) conn.inputStream else conn.errorStream)?.use { it.readBytes() } ?: ByteArray(0)
                fun version(name: String) = conn.getHeaderField(name)?.toIntOrNull()
                version("X-HakoCast-Api")?.let { if (it < minServer) throw ApiError.ServerOutdated() }
                version("X-HakoCast-Min-App")?.let { if (API_VERSION < it) throw ApiError.AppOutdated() }
                if (status in 200..299) return@withContext Response(status, data)
                if (status == 401) throw ApiError.Unauthorized()
                val message = runCatching { JSONObject(String(data)).getJSONObject("error").getString("message") }.getOrNull()
                throw ApiError.Server(message ?: "エラーが発生しました（$status）")
            } catch (e: IOException) {
                throw ApiError.Unreachable()
            } finally {
                conn.disconnect()
            }
        }

    companion object {
        /** 通信の内容を変えたら上げる。サーバー側の kApiVersion（http_server.cpp）と共通の番号 */
        private const val API_VERSION = 2
        /** これより古いサーバーでは動かなくなる変更をしたときだけ上げる */
        private const val MIN_SERVER_VERSION = 1
        /** 番号でのペアリング（/api/pair）ができるサーバー */
        private const val PAIRING_SERVER_VERSION = 2
    }
}
