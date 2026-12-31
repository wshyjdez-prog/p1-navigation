package p1.nav.app

import android.app.Application
import android.content.Context
import android.graphics.Region
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Outline
import androidx.compose.ui.graphics.asAndroidPath
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import p1.nav.core.Bounds
import p1.nav.core.Dataset
import p1.nav.core.Favorite
import p1.nav.core.Fix
import p1.nav.core.GeoPoint
import p1.nav.core.MatchedPosition
import p1.nav.core.Place
import p1.nav.core.Route
import p1.nav.core.RouteModes
import p1.nav.core.TileInfo
import p1.nav.core.VectorTiles
import p1.nav.core.routeChoices
import kotlin.math.sqrt

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], application = Application::class)
class AppPartsTest {
    private val context: Context get() = RuntimeEnvironment.getApplication()
    private object Reverse : TokenVault {
        override fun seal(text: String) = text.reversed()
        override fun open(sealed: String) = sealed.reversed()
    }

    @Test fun settingsArePersistedAndTokenIsSealed() {
        val first = SettingsRepository(context, Reverse)
        first.update { it.copy(address = "https://a.example", token = "my-secret-token", dark = true, lightTheme = "forest", darkTheme = "ink", simulate = true, routeMode = RouteModes.FEWER_SIGNALS, guidance = false, datasetId = "hubei", favorites = listOf(Favorite("家", GeoPoint(30.0, 114.0)))) }
        assertEquals(first.settings.value, SettingsRepository(context, Reverse).settings.value)
        val stored = context.getSharedPreferences("settings", Context.MODE_PRIVATE)
        assertFalse(stored.all.values.any { "my-secret-token" in it.toString() })
        assertFalse("my-secret-token" in first.settings.value.toString())
        // 1.0.0 只保存了是否行车。
        stored.edit().remove("routeMode").putBoolean("driving", false).commit()
        assertEquals(RouteModes.GENERAL, SettingsRepository(context, Reverse).settings.value.routeMode)
        stored.edit().putBoolean("driving", true).commit()
        assertEquals(RouteModes.SHORTEST, SettingsRepository(context, Reverse).settings.value.routeMode)
        first.update { it.copy(token = "") }
        assertFalse(stored.contains("token"))
    }

    @Test @GraphicsMode(GraphicsMode.Mode.NATIVE) fun cornersAreContinuousAndConcentric() {
        assertEquals(ContinuousShape(16.dp), Shapes.inside(10.dp))
        assertEquals(ContinuousShape(10.dp), Shapes.inside(24.dp))
        for (density in listOf(1f, 2.75f)) for (size in listOf(Size(360f, 150f), Size(60f, 67f), Size(80f, 56f), Size(300f, 40f))) for (shape in listOf(ContinuousShape(26.dp), ContinuousShape(14.dp), ContinuousShape(34.dp, 0.dp))) {
            val at = "$shape $size $density"
            val path = (shape.createOutline(size, LayoutDirection.Ltr, Density(density)) as Outline.Generic).path
            val box = path.getBounds()
            assertTrue("$at $box", box.left > -0.01f && box.top > -0.01f && box.right < size.width + 0.01f && box.bottom < size.height + 0.01f)
            assertEquals(at, size.width, box.width, 0.01f)
            // 角平分线上与普通圆角重合。
            val radius = minOf(shape.top.value, size.minDimension / 2 / density) * density
            val cut = radius * (1 - sqrt(0.5f))
            val area = Region().apply { setPath(path.asAndroidPath(), Region(0, 0, size.width.toInt(), size.height.toInt())) }
            assertTrue(at, area.contains((cut + 1.5f).toInt(), (cut + 1.5f).toInt()))
            if (cut >= 2.5f) assertFalse(at, area.contains((cut - 1.5f).toInt(), (cut - 1.5f).toInt()))
        }
    }

    @Test fun navigationLightRisesFromTheEdge() {
        val pixels = beamPixels(120, 60, androidx.compose.ui.graphics.Color.White)
        fun alpha(x: Int, y: Int) = pixels[y * 120 + x] ushr 24
        fun width(y: Int) = (0 until 120).count { alpha(it, y) > alpha(60, y) / 2 }
        assertTrue(width(3) > width(56) * 1.4)
        assertTrue(alpha(60, 56) > 4 * alpha(60, 3) && alpha(60, 3) > 0)
        assertEquals(0, alpha(2, 50))
        for (y in 0 until 60) for (x in 0 until 60) assertEquals(alpha(x, y), alpha(119 - x, y))
    }

    @Test fun mapStyleAndContent() {
        val city = Dataset("city", "测试城", bounds = Bounds(30.0, 114.0, 31.0, 115.0), tiles = TileInfo(0, 18, revision = "r-1"))
        val url = "http://127.0.0.1:8090/api/v1/tiles/city/{z}/{x}/{y}"
        fun layers(style: JsonObject) = style["layers"]!!.jsonArray.map { it.jsonObject }.associateBy { it["id"]!!.jsonPrimitive.content }
        fun shown(style: JsonObject) = layers(style).filter { (_, l) -> l["layout"]?.jsonObject?.get("visibility")?.jsonPrimitive?.content != "none" }.keys
        // 1.0.0 的服务端没有 3D 数据：即使选了 3D，也照样显示带文字的底图。
        val old = Json.parseToJsonElement(MapStyle.style(city, MapUrls("$url.png", "$url.png?names=false"), LightColors, city = true)).jsonObject
        val tiles = old["sources"]!!.jsonObject["tiles"]!!.jsonObject
        assertEquals("[114.0,30.0,115.0,31.0]", tiles["bounds"].toString())
        val flat = listOf("land", "tiles", "accuracy", "route-others", "route-edge", "route", "route-arrows", "here", "vehicle", "marks")
        assertEquals(flat, layers(old).keys.toList())
        assertEquals(flat.toSet(), shown(old))

        val new = city.copy(vectorTiles = VectorTiles(0, 16, "r-v1.1", "建筑来源"))
        for (on in listOf(false, true)) {
            val style = Json.parseToJsonElement(MapStyle.style(new, MapUrls("$url.png", "$url.png?names=false", "$url.mvt"), LightColors, on)).jsonObject
            // 建筑画在路线上面，地名、车辆和起终点又在建筑上面。
            assertEquals(listOf("land", "tiles", "plain", "accuracy", "route-others", "route-edge", "route", "route-arrows", "buildings", "names", "here", "vehicle", "marks"), layers(style).keys.toList())
            assertEquals(if (on) layers(style).keys - "tiles" else flat.toSet(), shown(style))
            assertEquals("vector", style["sources"]!!.jsonObject["city"]!!.jsonObject["type"]!!.jsonPrimitive.content)
            assertEquals("16", style["sources"]!!.jsonObject["city"]!!.jsonObject["maxzoom"].toString())
        }
        assertEquals(setOf("tiles", "plain", "buildings", "names"), MapStyle.visibility(true).keys)
        assertTrue("building" in MapStyle.names(driving = true).toString() && "building" !in MapStyle.names(driving = false).toString())
        assertFalse("tiles" in Json.parseToJsonElement(MapStyle.style(null, null, DarkColors)).jsonObject["sources"]!!.jsonObject)

        val p = GeoPoint(30.5, 114.5)
        fun icons(json: String) = Json.parseToJsonElement(json).jsonObject["features"]!!.jsonArray.map { it.jsonObject["properties"]!!.jsonObject["icon"]!!.jsonPrimitive.content }
        val fix = Fix(p, 1, 20.0)
        assertEquals(listOf("here", "end"), icons(MapStyle.marks(Place("我的位置", p, isHere = true), Place("终点", p), fix, false)))
        assertEquals(listOf("start"), icons(MapStyle.marks(Place("起点", p), null, fix, true)))
        assertEquals(listOf("vehicle"), icons(MapStyle.vehicle(p, 90.0)))
        assertEquals(emptyList<String>(), icons(MapStyle.vehicle(null)))
        assertTrue("[114.5,30.5]" in MapStyle.marks(null, Place("终点", p), null, false)) // 经度在前
        assertEquals(1, Json.parseToJsonElement(MapStyle.accuracy(fix)).jsonObject["features"]!!.jsonArray.size)
        assertEquals(0, Json.parseToJsonElement(MapStyle.accuracy(fix.copy(accuracyMeters = null))).jsonObject["features"]!!.jsonArray.size)
    }

    @Test fun routesOnTheMap() {
        val line = listOf(GeoPoint(30.5, 114.5), GeoPoint(30.6, 114.6))
        val shortest = Route("city", RouteModes.SHORTEST, 900.0, line)
        val quick = Route("city", RouteModes.FASTEST, 1000.0, line)
        fun drawn(route: Route?, routes: List<Route>, showOthers: Boolean = true) = Json.parseToJsonElement(MapStyle.routes(route, routeChoices(routes.associateBy { it.mode }), showOthers, LightColors)).jsonObject["features"]!!.jsonArray
            .map { f -> f.jsonObject["properties"]!!.jsonObject.let { it["main"]!!.jsonPrimitive.content to it["color"]!!.jsonPrimitive.content } }
        // 选中的最后画；颜色与路线卡相同。
        assertEquals(listOf("false" to "#1264DD", "true" to "#7A4FD0"), drawn(shortest, listOf(shortest, quick)))
        // 行驶中只画正在走的。
        assertEquals(listOf("true" to "#7A4FD0"), drawn(shortest, listOf(shortest, quick), showOthers = false))
        // 走法相同的合成一条，用第一种模式的颜色。
        val same = quick.copy(mode = RouteModes.FEWER_SIGNALS)
        assertEquals(listOf("true" to "#1264DD"), drawn(same, listOf(quick, same)))
        // 行驶中换了新路线，没有其他可比较的。
        assertEquals(listOf("true" to "#7A4FD0"), drawn(shortest, emptyList()))
        assertEquals(emptyList<Any>(), drawn(null, listOf(quick)))
    }

    /** 3D 只在看得到建筑的比例倾斜，边界上不来回切换。 */
    @Test fun tiltsOnlyWhereBuildingsAre() {
        assertTrue(tilts(true, 16.0, false) && tilts(true, 15.9, true) && tilts(true, 18.0, true))
        assertFalse(tilts(true, 15.9, false) || tilts(true, 15.7, true) || tilts(false, 18.0, true))
    }

    @Test fun vehicleMovesSmoothly() {
        val motion = VehicleMotion()
        fun at(metres: Double, bearing: Double?, sequence: Long) = MatchedPosition(30.5, 114.5 + metres / 95_800, bearing, 10.0, sequence = sequence)
        fun east(now: Long) = (motion.pose(now)!!.at.longitude - 114.5) * 95_800
        assertEquals(null, motion.pose(0))
        motion.move(at(0.0, 350.0, 1), 1000)
        assertEquals(0.0, east(1000), 0.01)
        motion.move(at(10.0, 10.0, 2), 2000)
        assertEquals(0.0, east(2000), 0.01)
        assertEquals(5.0, east(2500), 0.1)
        assertEquals(10.0, motion.pose(2500)!!.bearing, 0.01) // 从 350° 到 10° 走近的一边
        assertEquals(0.0, motion.pose(2250)!!.bearing, 0.01)
        assertEquals(10.0, east(9000), 0.1) // 没有新位置就停住，不向前推测
        // 还没走完就来了新位置：从现在的地方接着走，没有方向时保持原来的。
        motion.move(at(20.0, null, 3), 9000)
        motion.move(at(30.0, null, 4), 9500)
        assertTrue("${east(9500)}", east(9500) in 10.0..20.0)
        assertEquals(10.0, motion.pose(9600)!!.bearing, 0.01)
        motion.move(at(5000.0, 90.0, 5), 10_500) // 移到别处：直接到位
        assertEquals(5000.0, east(10_500), 1.0)
        motion.clear()
        assertEquals(null, motion.pose(11_000))
    }

    @Test fun followingCamera() {
        val car = VehicleMotion.Pose(GeoPoint(30.5, 114.5), 90.0)
        val overview = Look(GeoPoint(30.6, 114.6), 12.0, 0.0, 0.0, 0.0, 100.0, 300.0)
        fun FollowCamera.see(now: Long, city: Boolean, speed: Double = 14.0, bottom: Int = 300) = next(car, speed, city, 0, 200, bottom, 1500, now)
        val camera = FollowCamera()
        camera.start(overview, 0)
        // 从原来的视角平滑过渡。
        assertEquals(12.0, camera.see(0, true).zoom, 1e-9)
        val half = camera.see(400, true)
        assertTrue("$half", half.tilt in 20.0..34.0 && half.zoom in 14.0..15.0 && half.bearing in 40.0..50.0)
        val there = camera.see(900, true)
        assertEquals(car.at, there.at)
        assertEquals(CITY_TILT, there.tilt, 0.0)
        assertEquals(90.0, there.bearing, 0.0)
        // 中央在 (top + 高度 - bottom) / 2：车辆位于空白区域四分之三处。
        assertEquals(200 + 0.75 * 1000, (there.top + 1500 - there.bottom) / 2, 0.5)
        // 车速越快看得越远，慢慢变化。
        assertEquals(FollowCamera.zoomAt(14.0, 30.5), there.zoom, 1e-9)
        assertTrue(FollowCamera.zoomAt(0.0, 30.5) > 17.5 && FollowCamera.zoomAt(40.0, 30.5) in 16.0..16.4)
        val faster = camera.see(930, true, speed = 33.0)
        assertTrue(faster.zoom < there.zoom && faster.zoom > FollowCamera.zoomAt(33.0, 30.5) + 0.5)
        // 面板变高时不会跳。
        val moved = camera.see(960, true, bottom = 500)
        assertTrue("${moved.bottom}", moved.bottom in 300.0..330.0)
        // 语音缩小到看不清建筑：回到平面，仍然跟随。
        repeat(3) { camera.zoomBy(-1.0) }
        assertEquals(0.0, camera.see(9000, true).tilt, 1e-3)
        // 平面：正北朝上，保留原来的比例；太远时放大到 16 级。
        camera.start(overview.copy(zoom = 15.0), 10_000)
        camera.see(10_000, false)
        assertEquals(Look(car.at, 15.0, 0.0, 0.0, 0.0, 200.0, 300.0), camera.see(11_000, false))
        camera.start(overview, 20_000)
        camera.see(20_000, false)
        assertEquals(16.0, camera.see(21_000, false).zoom, 1e-9)
        assertTrue(there.isNear(there.copy(zoom = there.zoom + 1e-4)) && !there.isNear(there.copy(bearing = 91.0)))
        assertTrue(there.copy(bearing = 359.99).isNear(there.copy(bearing = 0.01)))
    }

    /** 与 Linux 端 SherpaAsr.cpp 的处理相同。 */
    @Test fun heardTextIsTidied() {
        assertEquals("导航到最近的加油站", SherpaEars.tidy(" 导航 到 最近 的 加油站 "))
        assertEquals("导航到黄鹤楼", SherpaEars.tidy("呃，导航到黄鹤楼啊。"))
        assertEquals("去KFC吃饭", SherpaEars.tidy("去 KFC 吃饭"))
        assertEquals("GOOD MORNING", SherpaEars.tidy("GOOD MORNING"))
        assertEquals("", SherpaEars.tidy("嗯。"))
    }

    @Test fun hotwordsUseTheTokensOfTheModel() {
        val known = "开始导航到黄鹤楼出发从".map { "▁$it" }.toSet()
        // 不认识的字、超出基本平面的字：整个地名跳过；句式取地名前后至少两个字的部分。
        assertEquals("▁开 ▁始 ▁导 ▁航/▁导 ▁航 ▁到/▁出 ▁发/▁黄 ▁鹤 ▁楼", SherpaEars.hotwordsOf(listOf("开始导航", "导航到{}", "从{}出发"), listOf("黄鹤楼", "归元寺", "𠮷黄", ""), known))
        assertEquals("", SherpaEars.hotwordsOf(emptyList(), emptyList(), known))
    }
}
