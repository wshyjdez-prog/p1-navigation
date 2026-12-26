package p1.nav.core

import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeoutOrNull
import org.junit.Assume.assumeTrue
import java.io.File
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.Executors
import kotlin.concurrent.thread

const val TOKEN = "android-test-token-0123456789-abcdefgh"

/** 测试城市：n×n 的路网（约 100 米一格），用现有的导入和发布程序做成服务端的数据。 */
object TestCity {
    private const val N = 24
    fun cross(row: Int, column: Int) = GeoPoint(30.59 + row * 0.0009, 114.30 + column * 0.00105)

    private val build = System.getenv("P1_BUILD_DIR")?.let(::File)
    val server get() = build!!.resolve("src/server/p1-map-server")

    val data: File by lazy {
        assumeTrue("没有设置 P1_BUILD_DIR，跳过需要真实服务端的测试", build != null)
        val dir = kotlin.io.path.createTempDirectory("p1-android-test").toFile().apply { Runtime.getRuntime().addShutdownHook(Thread { deleteRecursively() }) }
        val osm = dir.resolve("city.osm").apply { writeText(osm()) }
        val imported = run(build!!.resolve("src/data/import/p1-import-cli"), osm.path, dir.resolve("import").path)
        val cache = Regex("\"cachePath\":\"([^\"]+)\"").find(imported)?.groupValues?.get(1) ?: error(imported)
        run(build.resolve("src/server/p1-map-publish"), "--data-dir", dir.resolve("data").path, "--source", cache, "--id", "city", "--name", "测试城")
        dir.resolve("data")
    }

    /** 发布一份内容不同的新版本，编号不变。 */
    fun publishAgain(data: File) {
        val dir = kotlin.io.path.createTempDirectory("p1-android-new").toFile()
        try {
            val osm = dir.resolve("city.osm").apply { writeText(osm().replace("测试加油站0", "新的加油站")) }
            val cache = Regex("\"cachePath\":\"([^\"]+)\"").find(run(build!!.resolve("src/data/import/p1-import-cli"), osm.path, dir.path))!!.groupValues[1]
            run(build.resolve("src/server/p1-map-publish"), "--data-dir", data.path, "--source", cache, "--id", "city", "--name", "测试城", "--replace")
        } finally {
            dir.deleteRecursively()
        }
    }

    private fun run(program: File, vararg args: String): String {
        val p = ProcessBuilder(program.path, *args).redirectErrorStream(true).start()
        val out = p.inputStream.bufferedReader().readText()
        check(p.waitFor() == 0) { "$program: $out" }
        return out
    }

    private fun osm() = buildString {
        append("<osm version=\"0.6\">")
        for (r in 0 until N) for (c in 0 until N) cross(r, c).let { append("<node id=\"${1 + r * N + c}\" lat=\"${"%.7f".format(it.latitude)}\" lon=\"${"%.7f".format(it.longitude)}\">${if (r in 2..7) "<tag k=\"highway\" v=\"traffic_signals\"/>" else ""}</node>") }
        for (i in 0 until 20) append(
            "<node id=\"${9000 + i}\" lat=\"${30.5905 + i * 0.0004}\" lon=\"${114.3012 + i * 0.0003}\"><tag k=\"amenity\" v=\"${if (i % 2 == 0) "fuel" else "parking"}\"/>" +
                "<tag k=\"name\" v=\"测试${if (i % 2 == 0) "加油站" else "停车场"}$i\"/></node>",
        )
        append("<node id=\"9050\" lat=\"30.6050\" lon=\"114.3150\"><tag k=\"tourism\" v=\"museum\"/><tag k=\"name\" v=\"江汉博物館\"/></node>")
        listOf(30.5902 to 114.3002, 30.5902 to 114.3006, 30.5906 to 114.3006, 30.5906 to 114.3002).forEachIndexed { i, (lat, lon) -> append("<node id=\"${9200 + i}\" lat=\"$lat\" lon=\"$lon\"/>") }
        append("<node id=\"9100\" lat=\"30.6400\" lon=\"114.3000\"/><node id=\"9101\" lat=\"30.6400\" lon=\"114.3010\"/>")
        fun way(id: Int, nodes: List<Int>, name: String, kind: String) {
            append("<way id=\"$id\">")
            nodes.forEach { append("<nd ref=\"$it\"/>") }
            append("<tag k=\"highway\" v=\"$kind\"/><tag k=\"name\" v=\"$name\"/>")
            if (kind == "secondary") append("<tag k=\"lanes\" v=\"6\"/><tag k=\"turn:lanes:forward\" v=\"left|through|through;right\"/><tag k=\"turn:lanes:backward\" v=\"left|through|through;right\"/>")
            append("</way>")
        }
        val kinds = listOf("residential", "secondary", "tertiary")
        for (r in 0 until N) way(100 + r, (0 until N).map { 1 + r * N + it }, "东西${r}路", kinds[r % 3])
        for (c in 0 until N) way(200 + c, (0 until N).map { 1 + it * N + c }, "南北${c}街", kinds[(c + 1) % 3])
        way(300, listOf(9100, 9101), "孤立路", "residential") // 与主路网不相连，用于“没有路线”
        append("<way id=\"400\"><nd ref=\"9200\"/><nd ref=\"9201\"/><nd ref=\"9202\"/><nd ref=\"9203\"/><nd ref=\"9200\"/><tag k=\"building\" v=\"yes\"/><tag k=\"name\" v=\"测试大楼\"/><tag k=\"height\" v=\"60\"/></way>")
        append("</osm>")
    }
}

/** 独立进程的真实服务端。 */
class TestServer(private val data: File = TestCity.data, private vararg val args: String) : AutoCloseable {
    var port = 0
        private set
    private var process: Process? = null
    private val cache = kotlin.io.path.createTempDirectory("p1-android-cache").toFile()

    init { start() }

    fun start() {
        val p = ProcessBuilder(listOf(TestCity.server.path, "--port", "$port", "--data-dir", data.path, "--cache-dir", cache.path, "--quiet", "--requests-per-second", "1000") + args) // 测试比实际行驶快得多
            .redirectErrorStream(true).apply { environment()["P1_SERVER_TOKEN"] = TOKEN }.start()
        process = p
        val lines = p.inputStream.bufferedReader()
        do {
            val address = Regex(":(\\d+)/api/v1").find(lines.readLine() ?: error("服务端没有启动"))
            if (address != null) port = address.groupValues[1].toInt()
        } while (address == null)
        thread(isDaemon = true) { quietly { lines.forEachLine { } } }
    }

    fun kill() {
        process?.destroyForcibly()?.waitFor()
        process = null
    }

    fun client(token: String? = TOKEN, through: Int = port) = ApiClient(ServerAddress.parse("http://127.0.0.1:$through"), token)

    override fun close() {
        process?.destroy()
        process?.waitFor()
        cache.deleteRecursively()
    }
}

private fun quietly(f: () -> Unit) {
    try {
        f()
    } catch (_: java.io.IOException) {
        // 对方已经断开
    }
}

/** 可以随时切断和恢复的网络，并记下客户端发出的全部内容。 */
class Relay(private val target: () -> Int) : AutoCloseable {
    private val listener = ServerSocket(0, 50, InetAddress.getLoopbackAddress())
    val port get() = listener.localPort

    @Volatile var isCut = false
        private set
    private val open = CopyOnWriteArrayList<Socket>()
    private val sentBytes = java.io.ByteArrayOutputStream()
    val sent: String get() = synchronized(sentBytes) { sentBytes.toString(Charsets.UTF_8) }

    /** 连接的批次：[stall] 之前建立的连接不断开，但再也收不到任何数据，例如换了网络或路由器忘记了它。 */
    @Volatile private var batch = 0

    /** 服务端的回答中出现这段文字后立即断网；这份回答仍会送达。 */
    @Volatile var cutAfter: String? = null

    init {
        thread(isDaemon = true) {
            while (true) {
                val a = runCatching { listener.accept() }.getOrNull() ?: break
                if (isCut) { a.close(); continue }
                val b = runCatching { Socket(InetAddress.getLoopbackAddress(), target()) }.getOrNull()
                if (b == null) { a.close(); continue }
                a.tcpNoDelay = true
                b.tcpNoDelay = true
                open += a
                open += b
                pump(a, b, true)
                pump(b, a, false)
            }
        }
    }

    private fun pump(from: Socket, to: Socket, outgoing: Boolean) = thread(isDaemon = true) {
        val mine = batch
        quietly {
            val buffer = ByteArray(65536)
            while (true) {
                val n = from.getInputStream().read(buffer)
                if (n < 0 || (isCut && outgoing)) break
                if (mine != batch) continue
                if (outgoing) synchronized(sentBytes) { sentBytes.write(buffer, 0, n) }
                to.getOutputStream().write(buffer, 0, n)
                to.getOutputStream().flush()
                val mark = cutAfter
                if (!outgoing && mark != null && mark in String(buffer, 0, n)) {
                    isCut = true
                    cutAfter = null
                }
            }
        }
        quietly { from.close() }
        quietly { to.close() }
    }

    fun cut() {
        isCut = true
        open.forEach { quietly { it.close() } }
        open.clear()
    }

    fun restore() { isCut = false }
    fun stall() { batch++ }
    override fun close() {
        cut()
        listener.close()
    }
}

/** 在单线程上运行，与安卓的主线程相同；结束时取消遗留的协程。 */
fun onMain(timeoutMs: Long = 60_000, block: suspend CoroutineScope.() -> Unit) {
    val executor = Executors.newSingleThreadExecutor { Thread(it, "test-main") }
    val dispatcher = executor.asCoroutineDispatcher()
    val scope = CoroutineScope(dispatcher + SupervisorJob())
    try {
        runBlocking(dispatcher) { checkNotNull(withTimeoutOrNull(timeoutMs) { scope.block() }) { "测试超过 $timeoutMs 毫秒" } }
    } finally {
        scope.cancel()
        dispatcher.close()
    }
}

suspend fun waitFor(what: String, timeoutMs: Long = 10_000, condition: () -> Boolean) {
    withTimeoutOrNull(timeoutMs) { while (!condition()) delay(10) } ?: throw AssertionError("$timeoutMs 毫秒内没有等到：$what")
}

suspend fun failure(block: suspend () -> Unit): ApiException = try {
    block()
    throw AssertionError("应当失败")
} catch (e: ApiException) {
    e
}
