package p1.nav.core

import okhttp3.HttpUrl
import okhttp3.HttpUrl.Companion.toHttpUrlOrNull

/** 服务器地址。不加密的 HTTP 只用于本机（调试通道 `adb reverse`），其他地址必须是 HTTPS。 */
class ServerAddress private constructor(val url: HttpUrl) {
    /** 接口地址，以 `/api/v1/` 结尾。 */
    val api: HttpUrl = url.newBuilder().addPathSegments("api/v1/").build()

    /** 本机地址，即经 `adb reverse` 的调试通道。 */
    val isLocal get() = url.host in local

    override fun toString() = url.toString().trimEnd('/')
    override fun equals(other: Any?) = other is ServerAddress && other.url == url
    override fun hashCode() = url.hashCode()

    /** 只有发往这台服务器接口的请求才能带令牌。 */
    fun owns(target: HttpUrl) =
        target.scheme == url.scheme && target.host == url.host && target.port == url.port && target.encodedPath.startsWith(api.encodedPath)

    companion object {
        const val DEFAULT = "http://127.0.0.1:8090"
        private val local = setOf("127.0.0.1", "localhost", "::1")

        /** 地址无效时抛出 [IllegalArgumentException]，消息可直接显示。 */
        fun parse(text: String): ServerAddress {
            val trimmed = text.trim().trimEnd('/')
            require(trimmed.isNotEmpty()) { "请填写服务器地址" }
            val host = trimmed.substringAfter("://").substringBefore('/').substringBeforeLast(':').trim('[', ']')
            val full = if ("://" in trimmed) trimmed else (if (host in local || trimmed in local) "http://" else "https://") + trimmed
            val url = requireNotNull(full.toHttpUrlOrNull()) { "服务器地址无法识别，例如 https://maps.example.com" }
            require(url.isHttps || url.host in local) { "除本机地址外，必须使用 https:// 开头的地址" }
            require(url.username.isEmpty() && url.password.isEmpty() && url.query == null && url.fragment == null) { "地址中不能包含账号、参数或 #" }
            // 复制接口网址时常会带上 /api/v1。
            val path = url.encodedPath.trimEnd('/').removeSuffix("/api/v1").trimEnd('/')
            return ServerAddress(url.newBuilder().encodedPath("$path/").build())
        }
    }
}
