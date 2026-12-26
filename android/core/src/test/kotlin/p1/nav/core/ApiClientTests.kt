package p1.nav.core

import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.joinAll
import kotlinx.coroutines.launch
import mockwebserver3.Dispatcher
import mockwebserver3.MockResponse
import mockwebserver3.MockWebServer
import mockwebserver3.RecordedRequest
import okhttp3.OkHttpClient
import okhttp3.Protocol
import okhttp3.Request
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.net.InetAddress
import java.util.concurrent.TimeUnit
import kotlin.system.measureTimeMillis

/** 服务端不正常时的表现，用模拟的回答。 */
class BadServerTest {
    private fun withServer(vararg responses: MockResponse, block: suspend (MockWebServer, ApiClient) -> Unit) = onMain(20_000) {
        MockWebServer().use { server ->
            server.start(InetAddress.getByName("127.0.0.1"), 0)
            responses.forEach(server::enqueue)
            block(server, ApiClient(ServerAddress.parse("http://127.0.0.1:${server.port}"), TOKEN))
        }
    }

    private fun answer(code: Int, body: String, vararg headers: String) =
        MockResponse.Builder().code(code).body(body).apply { headers.toList().chunked(2).forEach { (k, v) -> addHeader(k, v) } }.build()

    @Test fun errorsAreExplained() = withServer(
        answer(429, """{"error":{"code":"RATE_LIMITED","message":"请求过于频繁","requestId":"x","retryable":true}}""", "Retry-After", "3"),
        answer(502, "<html>Bad gateway</html>"),
        answer(200, "不是 JSON"),
        answer(200, """{"service":"other","apiVersion":"1"}"""),
        answer(200, """{"service":"p1-map-server","apiVersion":"2"}"""),
        answer(200, """{"service":"p1-map-server","apiVersion":"1","status":"ok","serverTimeMs":1,"newField":{"a":1}}"""),
    ) { _, api ->
        failure { api.health() }.let {
            assertEquals("RATE_LIMITED", it.code)
            assertEquals(3000, it.retryAfterMs)
            assertTrue(it.retryable)
        }
        failure { api.health() }.let { assertTrue(it.code == null && "502" in it.message) }
        assertTrue("无法识别" in failure { api.health() }.message)
        assertTrue("不是本项目" in failure { api.health() }.message)
        assertTrue("版本" in failure { api.health() }.message)
        assertEquals("ok", api.health().status)
    }

    /** 令牌只发给所填的服务器；跳转到别处不跟随。 */
    @Test fun tokenStaysHere() = withServer(answer(302, "", "Location", "http://127.0.0.1:1/steal"), answer(200, "{}"), answer(200, "{}")) { server, api ->
        assertTrue("302" in failure { api.health() }.message)
        assertEquals("Bearer $TOKEN", server.takeRequest().headers["Authorization"])
        MockWebServer().use { other ->
            other.start(InetAddress.getByName("127.0.0.1"), 0)
            other.enqueue(answer(200, "{}"))
            api.http.newCall(Request.Builder().url(other.url("/api/v1/tiles/a.png")).build()).execute().close()
            assertNull(other.takeRequest().headers["Authorization"])
        }
        api.http.newCall(Request.Builder().url("http://127.0.0.1:${server.port}/elsewhere").build()).execute().close()
        assertNull(server.takeRequest().headers["Authorization"])
        api.http.newCall(Request.Builder().url("http://127.0.0.1:${server.port}/api/v1/tiles/city/1/1/1.png").build()).execute().close()
        assertNotNull(server.takeRequest().headers["Authorization"])
    }

    /** 没有回应时按时限失败；取消协程会立即中断请求。 */
    @Test fun timeoutAndCancel() = withServer(
        MockResponse.Builder().headersDelay(30, TimeUnit.SECONDS).build(), MockResponse.Builder().headersDelay(30, TimeUnit.SECONDS).build(),
    ) { server, api ->
        coroutineScope {
            val request = launch { api.health() }
            delay(300)
            assertTrue(measureTimeMillis { request.cancel(); joinAll(request) } < 200)
            val error: ApiException
            val ms = measureTimeMillis { error = failure { api.health() } }
            assertTrue("$ms", ms in 7_000..9_500)
            assertTrue(error.retryable && error.code == null)
        }
        assertEquals(2, server.requestCount)
    }

    /** 网络变化后旧连接不通、也不报错：一次请求超时后就换新连接，不能逐个试完所有旧连接。 */
    @Test fun leavesStalledConnections() = stalled(Protocol.HTTP_1_1)

    /** HTTPS 代理常用的 HTTP/2 只有一个连接，长轮询一直占着它。 */
    @Test fun leavesStalledHttp2Connection() = stalled(Protocol.H2_PRIOR_KNOWLEDGE)

    private fun stalled(protocol: Protocol) = onMain(60_000) {
        MockWebServer().use { server ->
            server.protocols = listOf(protocol)
            server.dispatcher = object : Dispatcher() {
                override fun dispatch(request: RecordedRequest): MockResponse {
                    val wait = "events" in request.target
                    val body = if (wait) """{"serverTimeMs":1,"events":[],"lastSequence":0}""" else """{"service":"p1-map-server","apiVersion":"1"}"""
                    return MockResponse.Builder().headersDelay(if (wait) 60_000 else 200, TimeUnit.MILLISECONDS).body(body).build()
                }
            }
            server.start(InetAddress.getByName("127.0.0.1"), 0)
            Relay { server.port }.use { relay ->
                val api = ApiClient(ServerAddress.parse("http://127.0.0.1:${relay.port}"), null, OkHttpClient.Builder().protocols(listOf(protocol)).build())
                List(5) { async { api.health() } }.awaitAll()
                val waiting = launch { runCatching { api.events("n_1", 0, 20_000) } }
                delay(300)
                relay.stall()
                val ms = measureTimeMillis { while (runCatching { api.health() }.isFailure) delay(100) }
                println("$protocol 恢复用时 $ms 毫秒")
                assertTrue("$ms", ms < 22_000)
                waiting.cancel()
            }
        }
    }

    /** 网络慢时，瓦片只要还在收数据就继续等，否则每次都从头再来，永远取不全。 */
    @Test fun slowTilesAreNotAbandoned() {
        val tiles = ApiClient(ServerAddress.parse("127.0.0.1:1"), null).tiles
        assertEquals(0, tiles.callTimeoutMillis)
        assertEquals(20_000, tiles.readTimeoutMillis)
    }

    /** 令牌里混入中文、全角字符或换行时说明原因；写进请求头会让网络线程抛出异常，应用随之退出。 */
    @Test fun unusableTokenIsExplained() {
        for (token in listOf("密码", "ａｂｃ", "abc\ndef", "a b")) {
            val problem = runCatching { ApiClient(ServerAddress.parse("127.0.0.1:1"), token) }.exceptionOrNull()
            assertTrue(token, problem is IllegalArgumentException && "令牌" in problem.message!!)
        }
        ApiClient(ServerAddress.parse("127.0.0.1:1"), "Abc-123_~.+/=")
    }

    @Test fun nobodyListening() = onMain {
        val port = java.net.ServerSocket(0).use { it.localPort }
        val e = failure { ApiClient(ServerAddress.parse("127.0.0.1:$port"), null).health() }
        assertTrue(e.code == null && e.retryable && "连接不上" in e.message)
    }
}

/** 对着真实服务端。 */
class ServerTest {
    @Test fun mapSearchAndRoute() = TestServer().use { server ->
        onMain {
            val api = server.client()
            assertEquals("p1-map-server", api.health().service)
            val city = api.datasets().single()
            assertEquals("测试城", city.name)
            assertTrue(city.bounds!!.contains(TestCity.cross(5, 5)))

            // 地图控件用的网址：替换行列号后确实能取到图片，没有令牌则不能。
            var png: ByteArray? = null
            val url = api.tileTemplate(city, dark = true).replace("{z}", "14").replace("{x}", "13394").replace("{y}", "6728")
            waitFor("底图准备好", 20_000) { api.tiles.newCall(Request.Builder().url(url).build()).execute().use { r -> if (r.code == 200) png = r.body.bytes(); r.code != 503 } }
            assertEquals("PNG", String(png!!, 1, 3))
            assertTrue("size=512" in url && "theme=dark" in url)
            // 3D 建筑和地名，以及不带文字的底图。
            val vector = city.vectorTiles!!
            assertTrue(vector.minZoom == 0 && vector.maxZoom == 16 && vector.attribution.isNotEmpty())
            var building = ByteArray(0)
            val vectorUrl = api.vectorTemplate(city)!!.replace("{z}", "16").replace("{x}", "53575").replace("{y}", "26914")
            waitFor("3D 建筑准备好", 20_000) { api.tiles.newCall(Request.Builder().url(vectorUrl).build()).execute().use { r -> if (r.code == 200) building = r.body.bytes(); r.code != 503 } }
            assertTrue(String(building).let { "buildings" in it && "min_height" in it && "测试大楼" in it })
            assertNull(api.vectorTemplate(city.copy(vectorTiles = null)))
            fun picture(x: Int, y: Int, names: Boolean) = api.tiles.newCall(
                Request.Builder().url(api.tileTemplate(city, dark = true, names).replace("{z}", "16").replace("{x}", "$x").replace("{y}", "$y")).build(),
            ).execute().use { r -> assertEquals(200, r.code); r.body.bytes() }
            assertTrue((53575..53577).any { x -> (26912..26914).any { y -> !picture(x, y, true).contentEquals(picture(x, y, false)) } })
            assertEquals("UNAUTHORIZED", failure { server.client(token = null).datasets() }.code)
            assertTrue("令牌" in failure { server.client(token = "wrong-token-0123456789-0123456789-abc").datasets() }.message)

            val found = api.searchPois("city", "加油站", null, TestCity.cross(0, 0))
            assertEquals(10, found.pois.size)
            assertEquals(found.pois.sortedBy { it.distanceMeters }, found.pois)
            assertTrue(api.searchPois("city", null, "停车场", TestCity.cross(0, 0)).pois.all { "停车场" in it.name })
            assertTrue(api.searchPois("city", "没有这个地方", null, TestCity.cross(0, 0)).pois.isEmpty())
            assertEquals("INVALID_REQUEST", failure { api.searchPois("city", null, "不存在的类别", TestCity.cross(0, 0)) }.code)

            val query = RouteQuery("city", TestCity.cross(1, 1), TestCity.cross(8, 12), "driving")
            val route = api.route(query)
            assertTrue(route.distanceMeters in 1500.0..2500.0)
            assertEquals(route.distanceMeters, Track(route.polyline).length, 5.0)
            assertNotNull(route.routeId)
            assertEquals("arrive", route.maneuvers.last().type)
            // 各段道路首尾相接，覆盖整条路线。
            assertEquals(0.0, route.roads.first().fromMeters, 0.01)
            assertEquals(route.distanceMeters, route.roads.last().toMeters, 1.0)
            for ((a, b) in route.roads.zipWithNext()) assertEquals(a.toMeters, b.fromMeters, 0.01)
            val lanes = api.route(query.copy(destination = TestCity.cross(10, 12))).roads // 从没有标注的街转到有车道标注的路
            assertTrue(lanes.joinToString(), lanes.any { it.lanes == 6 && it.turnLanes == listOf("left", "through", "through;right") } && lanes.any { it.lanes == null && it.turnLanes.isEmpty() })
            assertEquals("NO_ROUTE", failure { api.route(query.copy(destination = GeoPoint(30.6400, 114.3005))) }.code)
            assertEquals("NO_ROAD_NEARBY", failure { api.route(query.copy(destination = GeoPoint(31.5, 115.5))) }.code)
            assertEquals("DATASET_NOT_FOUND", failure { api.route(query.copy(datasetId = "nowhere")) }.code)
            assertEquals("INVALID_REQUEST", failure { api.route(query.copy(mode = "flying")) }.code)

            // 四种路线模式。
            assertEquals(RouteModes.titles.keys, city.routeModes.toSet())
            val fastest = api.route(query.copy(mode = RouteModes.FASTEST))
            val fewer = api.route(query.copy(mode = RouteModes.FEWER_SIGNALS))
            assertEquals(RouteModes.FEWER_SIGNALS, fewer.mode)
            val (least, shortest, calm) = listOf(fastest, route, fewer).map { it.estimatedSeconds!! }
            assertTrue(least <= shortest + 0.1 && least <= calm + 0.1 && calm <= least * 1.25 + 0.1)
            assertTrue(fewer.signalJunctions!! in 1..fastest.signalJunctions!!)
            val general = api.route(query.copy(mode = RouteModes.GENERAL))
            assertTrue(general.estimatedSeconds == null && general.signalJunctions == null)
            assertEquals("INVALID_REQUEST", failure { api.route(query.copy(origin = GeoPoint(130.0, 114.0))) }.code)

            val many = (0 until 24).map { i -> async { api.route(query.copy(destination = TestCity.cross(8 + i % 4, 12))).distanceMeters } }.awaitAll()
            for (i in many.indices) assertEquals(many[i % 4], many[i], 0.0)
        }
    }

    @Test fun textCommands() = TestServer().use { server ->
        onMain {
            val api = server.client()
            fun query(text: String, destination: GeoPoint? = null) = VoiceQuery(text, "city", null, "driving", TestCity.cross(0, 0), null, destination, null)
            val nearest = api.understand(query("导航到最近的加油站"))
            assertEquals("navigateToNearby", nearest.intent)
            assertFalse(nearest.needsConfirmation)
            assertEquals(listOf("setDestination", "setStart", "startNavigation"), nearest.actions.map { it.type })
            assertTrue(api.understand(query("导航到最近的加油站", TestCity.cross(20, 20))).needsConfirmation)
            assertFalse(api.understand(query("今天天气怎么样")).understood)
            assertEquals("行车", "行车".takeIf { api.understand(query("行车模式")).actions.single().mode == "driving" })
            assertTrue(api.understand(query("放大")).actions.single().zoomIn)
            assertTrue(api.understand(query("夜间模式")).actions.single().dark)
            // 听错了：按读音找到时直接做，来自后面的候选时先问；否定的话不执行。
            assertTrue(api.understand(query("嗯嗯").copy(alternatives = listOf("导航到测试加油站0"))).confirmationPrompt!!.startsWith("你是说导航到测试加油站"))
            assertFalse(api.understand(query("导航到侧试加油占")).needsConfirmation)
            assertFalse(api.understand(query("不要清除路线").copy(alternatives = listOf("清除路线"))).understood)
            assertEquals(listOf("setStart", "setDestination", "planRoute"), api.understand(query("从测试加油站0到测试停车场5")).actions.map { it.type })
            assertEquals("INVALID_REQUEST", failure { api.placeNames("city", TestCity.cross(0, 0), 0) }.code)
            assertEquals(listOf("江汉博物馆"), api.placeNames("city", TestCity.cross(0, 0))) // 只有纯汉字的名称，转为简体
            assertEquals("INVALID_REQUEST", failure { api.understand(query("")) }.code)
            assertEquals("SESSION_NOT_FOUND", failure { api.understand(query("清除路线").copy(sessionId = "n_missing")) }.code)
        }
    }
}
