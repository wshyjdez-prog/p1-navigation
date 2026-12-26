package p1.nav.core

import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.delay
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test
import p1.nav.core.TestCity.cross
import kotlin.system.measureTimeMillis

/** 一个正在模拟行驶的客户端，记录会话给出的一切。 */
internal class Trip(val api: ApiClient, scope: CoroutineScope, val route: Route, query: RouteQuery, useRouteId: Boolean = true) : NavigationSession.Listener {
    val spoken = mutableListOf<String>()
    val routes = mutableListOf<Route>()
    val problems = mutableListOf<String>()
    var arrived = false
    var callbacks = 0
    val car = SimulatedVehicle(route, 1_700_000_000_000)
    val session = NavigationSession(api, scope, route.routeId.takeIf { useRouteId }, query, true, this)

    // 匹配成功的位置会先于 processedSequence 更新，两者有一个变化就算处理完。
    private fun seen() = maxOf(session.snapshot?.processedSequence ?: 0, session.position?.sequence ?: 0)

    /** 走一步，等服务端处理完这个点。断网时不等。 */
    suspend fun step(waitMs: Long = 3_000) {
        val before = seen()
        session.offer(car.advance())
        val end = System.nanoTime() + waitMs * 1_000_000
        while (!arrived && problems.isEmpty() && seen() <= before && System.nanoTime() < end) delay(2)
    }

    suspend fun until(what: String, steps: Int = 400, done: () -> Boolean) {
        repeat(steps) {
            if (done()) return
            step()
        }
        throw AssertionError("$steps 步内没有：$what；${session.snapshot}；$problems")
    }

    override fun onChanged() { callbacks++ }
    override fun onRouteReplaced(route: Route) {
        callbacks++
        routes += route
        car.follow(route)
    }
    override fun onAnnouncement(announcement: Announcement) {
        callbacks++
        spoken += announcement.text
    }
    override fun onRerouteFailed(message: String) {
        callbacks++
        problems += message
    }
    override fun onArrived() {
        callbacks++
        arrived = true
    }
    override fun onFailed(reason: String) {
        callbacks++
        problems += reason
    }
}

class NavigationSessionTest {
    private suspend fun CoroutineScope.trip(api: ApiClient, from: GeoPoint, to: GeoPoint, useRouteId: Boolean = true): Trip {
        val query = RouteQuery("city", from, to, "driving")
        return Trip(api, this, api.route(query), query, useRouteId)
    }

    @Test fun drivesToTheEnd() = TestServer().use { server ->
        onMain {
            val trip = trip(server.client(), cross(1, 1), cross(8, 12))
            trip.until("到达") { trip.arrived }
            assertEquals("您已到达目的地，本次导航结束", trip.spoken.last())
            assertEquals(trip.spoken.size, trip.spoken.toSet().size)
            assertTrue(trip.spoken.any { "转" in it })
            assertTrue(trip.problems.toString(), trip.problems.isEmpty() && trip.routes.isEmpty())
            assertTrue(distanceMeters(trip.session.position!!.at, cross(8, 12)) < 60)
            val callbacks = trip.callbacks
            delay(500)
            assertEquals(callbacks, trip.callbacks)
        }
    }

    @Test fun reroutesAndChangesDestination() = TestServer().use { server ->
        onMain {
            val trip = trip(server.client(), cross(1, 1), cross(1, 20))
            trip.until("开始匹配") { trip.session.position != null }
            repeat(10) { trip.step() }
            trip.car.moveTo(cross(6, 8)) // 离开路线约 500 米
            trip.until("偏航后重算", 60) { trip.routes.isNotEmpty() }
            assertTrue(trip.spoken.toString(), trip.spoken.any { "偏离" in it })
            assertTrue(distanceMeters(trip.routes.last().polyline.last(), cross(1, 20)) < 20)
            repeat(5) { trip.step() }
            val before = trip.routes.size
            trip.session.reroute(cross(20, 10))
            trip.until("换目的地", 60) { trip.routes.size > before }
            assertTrue(distanceMeters(trip.routes.last().polyline.last(), cross(20, 10)) < 20)
            trip.until("到达新的目的地") { trip.arrived }
            assertTrue(distanceMeters(trip.session.position!!.at, cross(20, 10)) < 60)
        }
    }

    @Test fun rerouteThatCannotSucceed() = TestServer().use { server ->
        onMain {
            val trip = trip(server.client(), cross(1, 1), cross(1, 20))
            trip.until("开始匹配") { trip.session.position != null }
            trip.session.reroute(GeoPoint(30.6400, 114.3005)) // 与主路网不相连
            waitFor("说明失败") { trip.problems.isNotEmpty() }
            trip.problems.clear()
            assertTrue(trip.routes.isEmpty())
            trip.until("仍按原路线行驶", 5) { trip.session.snapshot!!.status == "navigating" }
            trip.session.stop()
        }
    }

    @Test fun pauseAndStop() = TestServer().use { server ->
        onMain {
            val trip = trip(server.client(), cross(1, 1), cross(8, 12), useRouteId = false)
            trip.until("开始匹配") { trip.session.position != null }
            trip.session.setPaused(true)
            waitFor("服务端已暂停") { trip.session.snapshot!!.paused }
            val shown = trip.session.position
            repeat(3) { trip.step(200) }
            assertEquals(shown, trip.session.position)
            trip.session.setPaused(false)
            waitFor("服务端已继续") { !trip.session.snapshot!!.paused }
            trip.until("继续行驶", 20) { trip.session.position != shown }

            val id = trip.session.id!!
            assertTrue(trip.session.stop())
            val callbacks = trip.callbacks
            waitFor("服务端会话结束") { runCatching { kotlinx.coroutines.runBlocking { trip.api.events(id, 1_000_000, 0) } }.isFailure || trip.callbacks != callbacks }
            trip.session.offer(trip.car.advance())
            delay(500)
            assertEquals(callbacks, trip.callbacks) // 停止后不再有任何回调
        }
    }

    /** 断网：停在最后位置并说明；恢复后接着导航，播报不重复；断网时的暂停会补送。刚收到“到达”就断网也不丢。 */
    @Test fun reconnects() = TestServer().use { server ->
        Relay { server.port }.use { relay ->
            onMain {
                val trip = trip(server.client(through = relay.port), cross(1, 0), cross(12, 16))
                trip.until("开始匹配") { trip.session.position != null }
                repeat(15) { trip.step() }
                val id = trip.session.id
                relay.cut()
                waitFor("显示断网") { trip.session.linkProblem?.contains("正在重连") == true }
                val shown = trip.session.position
                repeat(12) { trip.step(100) }
                assertEquals(shown, trip.session.position)
                trip.session.setPaused(true)
                delay(300)
                relay.restore()
                waitFor("恢复并补送暂停") { trip.session.linkProblem == null && trip.session.snapshot!!.paused }
                trip.session.setPaused(false)
                trip.until("继续行驶", 30) { trip.session.position != shown }
                assertEquals(id, trip.session.id)
                relay.cutAfter = "\"type\":\"arrived\""
                trip.until("到达事件") { relay.isCut || trip.arrived }
                assertFalse(trip.arrived)
                delay(300)
                relay.restore()
                waitFor("到达") { trip.arrived }
                assertEquals("您已到达目的地，本次导航结束", trip.spoken.last())
                assertEquals(trip.spoken.size, trip.spoken.toSet().size)
                assertTrue(trip.problems.toString(), trip.problems.isEmpty())
            }
        }
    }

    /** 网络“假死”（连接没有断开，但收不到数据）：几秒内接着导航，播报也一起恢复，不等长轮询超时。 */
    @Test fun recoversFromStalledNetwork() = TestServer().use { server ->
        Relay { server.port }.use { relay ->
            onMain {
                val trip = trip(server.client(through = relay.port), cross(1, 0), cross(12, 16))
                trip.until("开始匹配") { trip.session.position != null }
                delay(300) // 事件的长轮询已经在等
                relay.stall()
                val shown = trip.session.position
                val spoken = trip.spoken.size
                val ms = measureTimeMillis { trip.until("位置和播报都恢复", 100) { trip.session.linkProblem == null && trip.session.position != shown && trip.spoken.size > spoken } }
                println("网络假死后恢复用时 $ms 毫秒")
                assertTrue("$ms", ms < 16_000)
                assertTrue(trip.problems.toString(), trip.problems.isEmpty())
                trip.session.stop()
            }
        }
    }

    @Test fun serverRestartIsExplained() = TestServer().use { server ->
        onMain {
            val trip = trip(server.client(), cross(1, 1), cross(8, 12))
            trip.until("开始匹配") { trip.session.position != null }
            server.kill()
            waitFor("显示断网") { trip.session.linkProblem != null }
            server.start()
            waitFor("说明导航已结束", 15_000) { trip.problems.isNotEmpty() }
            assertTrue(trip.problems.toString(), "导航已结束" in trip.problems.single())
        }
    }

    @Test fun sessionsAreIsolatedAndLimited() = TestServer(args = arrayOf("--max-sessions", "3")).use { server ->
        onMain {
            val ends = listOf(cross(3, 20), cross(20, 3), cross(12, 12))
            val trips = ends.map { trip(server.client(), cross(1, 1), it) }
            waitFor("都已创建") { trips.all { it.session.id != null } }
            assertEquals(3, trips.map { it.session.id }.toSet().size)
            val extra = trip(server.client(), cross(1, 1), cross(5, 5))
            waitFor("超出上限") { extra.problems.isNotEmpty() }
            assertTrue(extra.problems.single().startsWith("无法开始在线导航"))
            trips[0].car.moveTo(cross(10, 5)) // 只有第一个偏航
            repeat(200) { if (!trips.all { it.arrived }) trips.forEach { if (!it.arrived) it.step() } }
            assertTrue(trips.all { it.arrived })
            assertTrue(trips[0].routes.isNotEmpty() && trips[1].routes.isEmpty() && trips[2].routes.isEmpty())
            for ((trip, end) in trips.zip(ends)) assertTrue(distanceMeters(trip.session.position!!.at, end) < 60)
            trip(server.client(), cross(1, 1), cross(5, 5)).let { next -> // 到达后名额已释放
                waitFor("可以再次创建") { next.session.id != null || next.problems.isNotEmpty() }
                assertNotNull(next.session.id)
                next.session.stop()
            }
        }
    }
}
