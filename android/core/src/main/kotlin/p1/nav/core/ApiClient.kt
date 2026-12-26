package p1.nav.core

import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.serialization.DeserializationStrategy
import kotlinx.serialization.SerializationException
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import okhttp3.Call
import okhttp3.Callback
import okhttp3.Dispatcher
import okhttp3.HttpUrl
import okhttp3.Interceptor
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody.Companion.toRequestBody
import okhttp3.Response
import java.io.IOException
import java.io.InterruptedIOException
import java.util.concurrent.TimeUnit
import kotlin.coroutines.resume
import kotlin.coroutines.resumeWithException

/**
 * 请求失败。[message] 可直接显示给用户。
 * [code] 是服务端的错误码；为 null 说明没有收到服务端的回答（断网、超时）或内容无法识别。
 */
class ApiException(message: String, val code: String? = null, val retryable: Boolean = false, val retryAfterMs: Long = 0, cause: Throwable? = null) :
    Exception(message, cause) {
    override val message: String get() = super.message!!
}

internal val json = Json {
    ignoreUnknownKeys = true // 接口约定：客户端忽略不认识的字段
    explicitNulls = true
}

/** p1-map-server 的接口。所有请求都不阻塞调用者；取消协程就取消请求。 */
class ApiClient(val address: ServerAddress, private val token: String?, base: OkHttpClient = OkHttpClient()) {
    init {
        // 其他字符不能写进请求头，会让网络线程抛出异常，应用随之退出。
        require(token.isNullOrEmpty() || token.all { it in '!'..'~' }) { "访问令牌里有空格、中文或全角字符，请重新填写" }
    }

    /** 令牌只发给 [address]，也不跟随跳转。 */
    internal val http: OkHttpClient = base.newBuilder()
        .connectTimeout(5, TimeUnit.SECONDS)
        .readTimeout(65, TimeUnit.SECONDS) // 总时限由每个请求的 callTimeout 决定
        .pingInterval(10, TimeUnit.SECONDS) // 只用于 HTTP/2：唯一的连接不通时及时发现并换新的
        .followRedirects(false)
        .addInterceptor(Interceptor { chain ->
            val request = chain.request()
            if (token.isNullOrEmpty() || !address.owns(request.url)) chain.proceed(request)
            else chain.proceed(request.newBuilder().header("Authorization", "Bearer $token").build())
        })
        .dispatcher(Dispatcher().apply { maxRequestsPerHost = 16 })
        .build()

    /**
     * 地图控件取瓦片用。排队与其他请求分开：一次要很多张图时，定位和规划不用等它们。
     * 不限总时间，只限连续 20 秒没有数据：网络慢时一次取十几张图，都要很久才能收完。
     */
    val tiles: OkHttpClient = http.newBuilder().dispatcher(Dispatcher().apply { maxRequestsPerHost = 12 }).readTimeout(20, TimeUnit.SECONDS).build()

    suspend fun health(): Health {
        val health = get(Health.serializer(), "health", timeoutMs = QUICK_MS)
        if (health.service != "p1-map-server") throw ApiException("这个地址不是本项目的地图服务器")
        if (health.apiVersion != "1") throw ApiException("服务器的接口版本是 ${health.apiVersion}，本应用只支持版本 1")
        return health
    }

    suspend fun datasets(): List<Dataset> = get(DatasetList.serializer(), "datasets", timeoutMs = QUICK_MS).datasets

    /** 地图控件用的瓦片网址，其中 {z}/{x}/{y} 由控件替换。[names] 为 false 时底图不带文字，用于倾斜的地图。 */
    fun tileTemplate(dataset: Dataset, dark: Boolean, names: Boolean = true): String {
        val size = if (512 in dataset.tiles.sizes) 512 else dataset.tiles.sizes.max()
        return "${address.api}tiles/${dataset.id}/{z}/{x}/{y}.png?theme=${if (dark) "dark" else "light"}&size=$size${if (names) "" else "&names=false"}&v=${dataset.tiles.revision}"
    }

    /** 3D 建筑和地名；服务端不支持时为 null。 */
    fun vectorTemplate(dataset: Dataset): String? = dataset.vectorTiles?.let { "${address.api}tiles/${dataset.id}/{z}/{x}/{y}.mvt?v=${it.revision}" }

    suspend fun searchPois(datasetId: String, query: String?, category: String?, origin: GeoPoint, limit: Int = 30): PoiPage =
        post(PoiPage.serializer(), "datasets/$datasetId/pois/search", json.encodeToString(PoiQuery(query, category, origin, limit)), 15_000)

    /** 附近的地点名称，由近到远，用作语音识别的词表。 */
    suspend fun placeNames(datasetId: String, origin: GeoPoint, limit: Int = 3000): List<String> =
        post(PlaceNames.serializer(), "datasets/$datasetId/pois/names", json.encodeToString(PlaceNamesQuery(origin, limit)), 15_000).names

    suspend fun route(query: RouteQuery): Route = post(Route.serializer(), "routes", json.encodeToString(query), ROUTE_MS)

    suspend fun createSession(request: SessionRequest): Snapshot =
        post(SessionCreated.serializer(), "navigation/sessions", json.encodeToString(request), ROUTE_MS).snapshot

    internal suspend fun upload(session: String, upload: LocationUpload) {
        send(call("navigation/sessions/$session/locations", emptyMap(), json.encodeToString(upload), QUICK_MS))
    }

    internal suspend fun snapshot(session: String, knownRouteRevision: Int, sequence: Long = 0, waitMs: Int = 0): Snapshot {
        val query = buildMap {
            put("knownRouteRevision", "$knownRouteRevision")
            if (waitMs > 0) {
                put("positionSequence", "$sequence")
                put("waitMs", "$waitMs")
            }
        }
        return get(Snapshot.serializer(), "navigation/sessions/$session/snapshot", query, QUICK_MS)
    }

    internal suspend fun events(session: String, after: Long, waitMs: Int): EventPage =
        get(EventPage.serializer(), "navigation/sessions/$session/events", mapOf("after" to "$after", "waitMs" to "$waitMs"), waitMs + 10_000L)

    internal suspend fun act(session: String, action: SessionAction, timeoutMs: Long = QUICK_MS) {
        send(call("navigation/sessions/$session/actions", emptyMap(), json.encodeToString(action), timeoutMs))
    }

    suspend fun understand(query: VoiceQuery): VoiceReply = post(VoiceReply.serializer(), "voice/commands", json.encodeToString(query), 15_000)

    private suspend fun <T> get(type: DeserializationStrategy<T>, path: String, query: Map<String, String> = emptyMap(), timeoutMs: Long): T =
        decode(type, send(call(path, query, null, timeoutMs)))

    private suspend fun <T> post(type: DeserializationStrategy<T>, path: String, body: String, timeoutMs: Long): T =
        decode(type, send(call(path, emptyMap(), body, timeoutMs)))

    private fun <T> decode(type: DeserializationStrategy<T>, body: String): T = try {
        json.decodeFromString(type, body)
    } catch (e: SerializationException) {
        throw ApiException("服务器返回的内容无法识别", cause = e)
    } catch (e: IllegalArgumentException) {
        throw ApiException("服务器返回的内容无法识别", cause = e)
    }

    private fun call(path: String, query: Map<String, String>, body: String?, timeoutMs: Long): Call {
        val url: HttpUrl = address.api.newBuilder().addPathSegments(path).apply { query.forEach { (k, v) -> addQueryParameter(k, v) } }.build()
        val request = Request.Builder().url(url)
        if (body != null) request.post(body.toByteArray().toRequestBody(JSON))
        return http.newCall(request.build()).apply { timeout().timeout(timeoutMs, TimeUnit.MILLISECONDS) }
    }

    private suspend fun send(call: Call): String = suspendCancellableCoroutine { waiting ->
        waiting.invokeOnCancellation { call.cancel() }
        call.enqueue(object : Callback {
            override fun onFailure(call: Call, e: IOException) {
                // 换了网络后，闲置的旧连接可能既不通也不报错；不清掉就会被逐个取用，每次都等到超时。
                if (!waiting.isCancelled) http.connectionPool.evictAll()
                if (waiting.isActive) waiting.resumeWithException(unreachable(e))
            }

            // 在 OkHttp 的线程里读完正文，不占用调用者的线程。
            override fun onResponse(call: Call, response: Response) {
                val result = try {
                    response.use { Result.success(readBody(it)) }
                } catch (e: IOException) {
                    Result.failure(unreachable(e))
                } catch (e: ApiException) {
                    Result.failure(e)
                }
                if (waiting.isActive) result.fold({ waiting.resume(it) }, { waiting.resumeWithException(it) })
            }
        })
    }

    private fun readBody(response: Response): String {
        val source = response.body.source()
        if (source.request(MAX_BYTES + 1)) throw ApiException("服务器返回的内容过大")
        val text = source.readUtf8()
        if (response.isSuccessful) return text
        val detail = runCatching { json.decodeFromString(ErrorBody.serializer(), text).error }.getOrNull()
            ?: throw ApiException("服务器返回了错误 ${response.code}", retryable = response.code >= 500)
        val message = if (detail.code == "UNAUTHORIZED") "令牌缺失或错误，请在设置中检查" else detail.message
        throw ApiException(message, detail.code, detail.retryable, (response.header("Retry-After")?.toLongOrNull() ?: 0) * 1000)
    }

    private fun unreachable(e: IOException) = when (e) {
        is InterruptedIOException -> ApiException("服务器没有及时回应，请稍后再试", retryable = true, cause = e)
        is javax.net.ssl.SSLException -> ApiException("无法与服务器建立安全连接，请检查证书和地址", cause = e)
        else -> ApiException("连接不上服务器，请检查网络和服务器地址", retryable = true, cause = e)
    }

    companion object {
        // docs/server-api.md 第 1.4 节
        internal const val QUICK_MS = 8_000L
        private const val ROUTE_MS = 65_000L
        private const val MAX_BYTES = 32L * 1024 * 1024
        private val JSON = "application/json".toMediaType()
    }
}
