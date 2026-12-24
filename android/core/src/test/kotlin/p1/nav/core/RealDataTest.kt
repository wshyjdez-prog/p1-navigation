package p1.nav.core

import kotlinx.coroutines.delay
import okhttp3.Request
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import kotlin.math.PI
import kotlin.math.asinh
import kotlin.math.tan

/** 用真实地图（湖北、新加坡）走完一次导航，并记录客户端看到的耗时。需要 P1_REAL_DATASET_DIR。 */
class RealDataTest {
    private fun List<Double>.at(q: Double) = sorted()[((size - 1) * q).toInt()]
    private fun summary(name: String, ms: List<Double>) = println("$name：中位 %.1f，P95 %.1f，最慢 %.1f 毫秒，样本 %d".format(ms.at(0.5), ms.at(0.95), ms.max(), ms.size))
    private suspend fun timed(block: suspend () -> Unit): Double {
        val began = System.nanoTime()
        block()
        return (System.nanoTime() - began) / 1e6
    }

    private fun run(id: String, from: GeoPoint, to: GeoPoint, off: GeoPoint) {
        val data = System.getenv("P1_REAL_DATASET_DIR")?.let(::File)
        assumeTrue("没有设置 P1_REAL_DATASET_DIR", data != null && System.getenv("P1_BUILD_DIR") != null)
        TestServer(data!!).use { server ->
            onMain(110_000) {
                val api = server.client()
                val city = api.datasets().single { it.id == id }
                val template = api.tileTemplate(city, dark = false)
                fun fetch(z: Int, x: Int, y: Int) = api.tiles.newCall(Request.Builder().url(template.replace("{z}", "$z").replace("{x}", "$x").replace("{y}", "$y")).build()).execute().use { it.body.bytes(); it.code }
                waitFor("底图准备好", 60_000) { fetch(6, 0, 0) != 503 }
                val tiles = (12..17).flatMap { z ->
                    val n = 1 shl z
                    val x = ((from.longitude + 180) / 360 * n).toInt()
                    val y = ((1 - asinh(tan(from.latitude * PI / 180)) / PI) / 2 * n).toInt()
                    (-1..1).flatMap { dx -> (-1..1).map { dy -> timed { assertEquals(200, fetch(z, x + dx, y + dy)) } } }
                }
                summary("$id 底图 512 像素首次绘制", tiles)
                val query = RouteQuery(id, from, to, "driving")
                lateinit var route: Route
                summary("$id 规划", (1..8).map { timed { route = api.route(query) } })
                assertEquals(route.polyline, api.route(query).polyline)
                val trip = Trip(api, this, route, query)
                val steps = mutableListOf<Double>()
                trip.until("开始匹配", 60) { trip.session.position != null }
                repeat(40) { steps += timed { trip.step() } }
                trip.car.moveTo(off)
                trip.until("偏航后重算", 90) {
                    // 车停着没有行驶方向，自动重算可能被拒绝：主动规划，与 Navigator 的做法相同。
                    if (trip.problems.remove("当前位置无法正向接入重算路线")) trip.session.reroute()
                    trip.routes.isNotEmpty()
                }
                trip.car.multiplier = 2
                trip.until("到达", 900) {
                    steps += 0.0
                    trip.arrived
                }
                delay(100)
                println("$id 全程 ${distanceText(route.distanceMeters)}，重算 ${trip.routes.size} 次，播报 ${trip.spoken.size} 条：${trip.spoken.take(3)} … ${trip.spoken.last()}")
                summary("$id 定位到匹配位置", steps.filter { it > 0 })
                assertTrue(trip.problems.toString(), trip.problems.isEmpty())
                assertTrue(distanceMeters(trip.session.position!!.at, route.polyline.last()) < 80)
            }
        }
    }

    // 武昌火车站附近 → 武汉大学附近；中途移到旁边的道路
    @Test fun hubei() = run("hubei", GeoPoint(30.5290, 114.3160), GeoPoint(30.5370, 114.3560), GeoPoint(30.5400, 114.3300))

    // 新加坡市区
    @Test fun singapore() = run("singapore", GeoPoint(1.2900, 103.8500), GeoPoint(1.3100, 103.8650), GeoPoint(1.3000, 103.8480))
}
