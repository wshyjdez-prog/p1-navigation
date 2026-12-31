package p1.nav.app

import android.app.Application
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.text.TextLayoutResult
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.assertIsNotSelected
import androidx.compose.ui.test.assertIsOff
import androidx.compose.ui.test.assertIsOn
import androidx.compose.ui.test.assertIsSelected
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onFirst
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextInput
import androidx.compose.ui.test.performTextReplacement
import androidx.test.core.app.ApplicationProvider
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import p1.nav.core.Bounds
import p1.nav.core.Dataset
import p1.nav.core.Drive
import p1.nav.core.Favorite
import p1.nav.core.Fix
import p1.nav.core.GeoPoint
import p1.nav.core.Link
import p1.nav.core.LocationFeed
import p1.nav.core.Maneuver
import p1.nav.core.MatchedPosition
import p1.nav.core.Navigator
import p1.nav.core.NavigatorState
import p1.nav.core.NextManeuver
import p1.nav.core.Notice
import p1.nav.core.Place
import p1.nav.core.RoadSpan
import p1.nav.core.RouteModes
import p1.nav.core.Poi
import p1.nav.core.PoiPage
import p1.nav.core.Route
import p1.nav.core.RouteWarning
import p1.nav.core.Settings
import p1.nav.core.SettingsStore
import p1.nav.core.Speaker
import p1.nav.core.SpeedLimit
import p1.nav.core.SpeechInput
import p1.nav.core.TileInfo
import p1.nav.core.VectorTiles
import p1.nav.core.Voice
import p1.nav.core.VoiceRules
import java.io.File

/** 在电脑上渲染真实的界面代码（不含地图控件）。设置 P1_CAPTURE_DIR 时保存截图。 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35], application = Application::class, qualifiers = "w411dp-h891dp-xhdpi")
class ScreensTest {
    @get:Rule val compose = createComposeRule()

    private val here = GeoPoint(30.5446, 114.3023)
    private val hubei = Dataset("hubei", "湖北", "2026.12.24", 20261224, Bounds(29.0, 108.3, 33.3, 116.1), here, tiles = TileInfo(0, 18, listOf(256, 512), listOf("light", "dark"), "abc-1"), routeModes = RouteModes.titles.keys.toList(), vectorTiles = VectorTiles(0, 16, "abc-v1.1", "部分建筑高度据 3D-GloBFP 估算"))
    private val online = NavigatorState(link = Link.Online, datasets = listOf(hubei, hubei.copy(id = "singapore", name = "新加坡")), dataset = hubei)
    private val end = GeoPoint(30.55, 114.31)
    private val fix = Fix(here, 1, 12.0)
    private val turns = listOf(
        Maneuver(0, "turnLeft", "左转，进入东湖南路", "东湖南路", 410.0), Maneuver(1, "turnRight", "右转，进入楚汉路", "楚汉路", 2100.0),
        Maneuver(2, "slightRight", "靠右，进入中北路", "中北路", 4000.0), Maneuver(3, "arrive", "到达目的地", null, 5230.0),
    )
    private val route = Route("hubei", RouteModes.FEWER_SIGNALS, 5230.0, listOf(here, end), estimatedSeconds = 540.0, signalJunctions = 3, maneuvers = turns, speedLimits = listOf(SpeedLimit(0.0, 5230.0, 60)),
        roads = listOf(RoadSpan(0.0, 100.0), RoadSpan(100.0, 410.0, "中南路", 5, listOf("left", "left;through", "through", "through", "through;right")), RoadSpan(410.0, 5230.0, "东湖南路", 2)))
    private val routes = mapOf(
        RouteModes.FASTEST to route.copy(mode = RouteModes.FASTEST, distanceMeters = 5410.0, estimatedSeconds = 500.0, signalJunctions = 8),
        RouteModes.FEWER_SIGNALS to route,
        RouteModes.SHORTEST to route.copy(mode = RouteModes.SHORTEST, distanceMeters = 4920.0, estimatedSeconds = 600.0, signalJunctions = 11),
    )
    private val planned = online.copy(start = Place("我的位置", here, "当前位置", true), destination = Place("武汉大学医学院实训中心（东湖路校区）", end), here = fix, route = route, routes = routes)
    private val warned = planned.copy(route = route.copy(warnings = listOf(RouteWarning("PASSES_PRIVATE_ACCESS", "路线经过标注为禁止或私有通行的门禁节点"))))
    private val driving = planned.copy(
        drive = Drive(
            simulated = true, preparing = false, position = MatchedPosition(30.5446, 114.3023, 90.0, 13.9, 8.0, 5),
            next = NextManeuver(0, "turnLeft", "左转，进入东湖南路", "东湖南路", "前方210米左转进入东湖南路", 210.0), remainingMeters = 2040.0, remainingSeconds = 245.0,
        ),
    )

    private val turning = driving.copy(drive = driving.drive!!.copy(remainingMeters = 5230.0 - 200))

    private class Store : SettingsStore {
        override val settings = MutableStateFlow(Settings())
        override fun update(change: (Settings) -> Settings) { settings.value = change(settings.value) }
    }

    private val store = Store()
    private val navigator = Navigator(
        CoroutineScope(Dispatchers.Main), store, VoiceRules.parse(File("../../resources/voice/command-rules.json").readText()),
        object : LocationFeed { override fun start(listener: LocationFeed.Listener) = Unit; override fun stop() = Unit },
        object : Speaker { override fun speak(text: String, urgent: Boolean) = Unit; override fun stop() = Unit },
        object : SpeechInput { override fun start(listener: SpeechInput.Listener) = Unit; override fun finish() = Unit; override fun cancel() = Unit },
    )

    private var shown by mutableStateOf<@Composable () -> Unit>({})
    private fun show(content: @Composable () -> Unit) {
        shown = content
        compose.waitForIdle()
    }

    private val insets = mutableListOf<Triple<Int, Int, Int>>()
    private val opened = mutableListOf<Tab>()

    private var toggled = 0

    private fun map(state: NavigatorState, settings: Settings = Settings(), following: Boolean = true, background: String? = null, city: Boolean = false): @Composable () -> Unit = {
        P1Theme(themeOf(settings).colors) {
            MapScreen(state, settings, navigator, MapActions({}, {}, {}, {}, { opened += it }, {}, { toggled++ }) { l, t, b -> insets += Triple(l, t, b) }, following, city) { Backdrop(background, settings.dark) }
        }
    }

    /** 截图用的底图：P1_CAPTURE_MAP 目录中的图片；没有时是纯色。 */
    @Composable
    private fun Backdrop(name: String?, dark: Boolean) {
        val file = System.getenv("P1_CAPTURE_MAP")?.let { File(it, "$name-${if (dark) "dark" else "light"}.png") }?.takeIf { it.exists() }
        if (file == null) Box(Modifier.fillMaxSize().background(LocalP1Colors.current.land))
        else Image(BitmapFactory.decodeFile(file.path).asImageBitmap(), null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
    }

    private fun capture(name: String) {
        val dir = System.getenv("P1_CAPTURE_DIR") ?: return
        File(dir, "$name.png").outputStream().use { compose.onRoot().captureToImage().asAndroidBitmap().compress(Bitmap.CompressFormat.PNG, 100, it) }
    }

    /** 每个可点的控件都够大，并且有文字或读屏名称。 */
    private fun checkControls(name: String) {
        val density = 2f // xhdpi
        val clickable = compose.onAllNodes(SemanticsMatcher.keyIsDefined(SemanticsActions.OnClick)).fetchSemanticsNodes()
        for (node in clickable) {
            val label = node.config.getOrNull(SemanticsProperties.ContentDescription)?.joinToString() ?: node.config.getOrNull(SemanticsProperties.Text)?.joinToString { it.text }
            val box = node.touchBoundsInRoot
            if (box.width == 0f || box.height == 0f) continue // 滚动到屏幕以外
            assertTrue("$name：没有名称的控件 $box", !label.isNullOrBlank() || node.config.contains(SemanticsProperties.EditableText))
            // 滚动到一半的控件按完整大小算。
            val width = maxOf(box.width, node.size.width.toFloat()) / density
            val height = maxOf(box.height, node.size.height.toFloat()) / density
            assertTrue("$name：“$label”太小 $width×$height", width >= 47.5 && height >= 47.5)
        }
    }

    @Test fun mapScreenStates() {
        compose.setContent { shown() }
        val old = hubei.copy(routeModes = listOf(RouteModes.GENERAL, RouteModes.SHORTEST))
        val hours = routes.mapValues { (_, r) -> r.copy(distanceMeters = r.distanceMeters + 80_000, estimatedSeconds = r.estimatedSeconds!! + 4500) }
        val general = route.copy(mode = RouteModes.GENERAL, distanceMeters = 4700.0, estimatedSeconds = 780.0, signalJunctions = null)
        val states = mapOf(
            "connecting" to NavigatorState(),
            "failed" to NavigatorState(link = Link.Failed("连接不上服务器，请检查网络和服务器地址")),
            "idle" to online,
            "place" to online.copy(destination = Place("湖北省博物馆", end, "博物馆"), here = fix),
            "start-only" to online.copy(start = Place("地图上的位置", here)),
            "planning" to planned.copy(route = null, planning = true),
            "comparing" to planned.copy(routes = mapOf(route.mode to route), comparing = true),
            "planned" to planned,
            "planned-warning" to warned,
            // 时间最短与少红绿灯走法相同；另有一般路线。
            "planned-merged" to planned.copy(route = routes[RouteModes.SHORTEST], routes = routes + (RouteModes.FASTEST to route) + (RouteModes.GENERAL to general)),
            "planned-four" to planned.copy(route = general, routes = routes + (RouteModes.GENERAL to general)),
            "planned-hours" to planned.copy(route = hours[RouteModes.FASTEST], routes = hours),
            "planned-old-server" to planned.copy(dataset = old, route = general.copy(estimatedSeconds = null), routes = emptyMap()),
            "no-route" to planned.copy(route = null, routes = emptyMap(), notice = Notice("起点和终点附近没有可以通行的道路", true, 2)),
            "driving" to driving,
            "driving-3d" to turning,
            "city-3d" to online,
            "reconnecting" to driving.copy(drive = driving.drive!!.copy(simulated = false, paused = true, problem = "连接中断，正在重连…")),
            "question" to driving.copy(question = "要把目的地改为武汉站吗？", notice = Notice("“导航到武汉站” · 找到武汉站，距当前位置约9.2公里。要把目的地改为这里吗？", false, 1)),
            "listening" to online.copy(voice = Voice.Listening("导航到最近的")),
            "arrived" to planned.copy(arrived = true),
        )
        for ((name, state) in states) for (dark in listOf(false, true)) {
            val backdrop = when { name.endsWith("3d") -> name; state.drive != null -> "drive"; state.route != null -> "route"; state.destination != null -> "place"; else -> "browse" }
            show(map(state, Settings(dark = dark, simulate = name == "planned-four"), following = name != "reconnecting", background = backdrop, city = name.endsWith("3d")))
            checkControls(name)
            capture("$name-${if (dark) "dark" else "light"}")
        }
        show(map(driving, following = false))
        compose.onNodeWithContentDescription("前方210米左转进入东湖南路").assertIsDisplayed()
        compose.onNodeWithContentDescription("车速 50 公里每小时，限速 60").assertIsDisplayed()
        compose.onNodeWithText("模拟行驶").assertIsDisplayed()
        compose.onNodeWithText("模拟定位", substring = true).assertIsDisplayed()
        compose.onNodeWithContentDescription("回到车辆").assertIsDisplayed()
        show(map(warned))
        compose.onNodeWithText("路线经过标注为禁止或私有通行的门禁节点").assertIsDisplayed()
        compose.onNodeWithText("© OpenStreetMap contributors · 在线地图").assertIsDisplayed()
        // 状态条写明来源，面板里可以切换。
        compose.onAllNodesWithText("真实定位", useUnmergedTree = true).assertCountEquals(2)
        // 地图要避开的上下范围。
        val (left, top, bottom) = insets.last()
        assertEquals(0, left)
        assertTrue("$top $bottom", top > 0 && bottom > 400)
    }

    /** 3D 开关、当前道路和车道。 */
    @Test fun cityLayerRoadAndLanes() {
        compose.setContent { shown() }
        show(map(online))
        compose.onNodeWithContentDescription("3D 城市图层").assertIsOff().performClick()
        assertEquals(1, toggled)
        compose.onNodeWithText("3D-GloBFP", substring = true).assertDoesNotExist()
        show(map(online, city = true))
        compose.onNodeWithContentDescription("3D 城市图层").assertIsOn()
        compose.onNodeWithText("© OpenStreetMap contributors · 在线地图 · 部分建筑高度据 3D-GloBFP 估算").assertIsDisplayed()
        // 1.0.0 的服务端：按钮仍可点，由界面说明原因。
        show(map(online.copy(dataset = hubei.copy(vectorTiles = null))))
        compose.onNodeWithContentDescription("3D 城市图层").assertIsOff().performClick()
        assertEquals(2, toggled)
        show(map(NavigatorState()))
        compose.onNodeWithContentDescription("3D 城市图层").assertDoesNotExist()

        show(map(turning, city = true))
        compose.onNodeWithContentDescription("当前道路：中南路").assertIsDisplayed()
        compose.onNodeWithContentDescription("共 5 条车道，走左起第 1、2 条").assertIsDisplayed()
        // 移开地图后换成“回到车辆”。
        show(map(turning, following = false))
        compose.onNodeWithContentDescription("当前道路：中南路").assertDoesNotExist()
        compose.onNodeWithContentDescription("回到车辆").assertIsDisplayed()
        // 没有名称、没有车道标注的路不显示占位内容。
        show(map(driving.copy(route = route.copy(roads = emptyList()))))
        compose.onNodeWithContentDescription("当前道路", substring = true).assertDoesNotExist()
        compose.onNodeWithContentDescription("条车道", substring = true).assertDoesNotExist()
    }

    /** 路线卡：选中的一张、合并的卡片，点别的卡片就换过去。 */
    @Test fun routeCards() {
        store.settings.value = Settings(routeMode = RouteModes.FEWER_SIGNALS)
        compose.setContent { shown() }
        show(map(planned, store.settings.value))
        compose.onNodeWithContentDescription("少红绿灯，约 9 分钟，5.2 公里，红绿灯 3 个").assertIsSelected()
        compose.onNodeWithContentDescription("时间最短，推荐，约 8 分钟，5.4 公里，红绿灯 8 个").assertIsNotSelected().performClick()
        assertEquals(RouteModes.FASTEST, store.settings.value.routeMode)
        compose.onNodeWithText("楚汉路 · 东湖南路", substring = true).assertDoesNotExist() // 按经过的顺序
        compose.onNodeWithText("东湖南路 · 楚汉路 · 中北路，转向 3 次").assertIsDisplayed()
        // 合并的卡片里已经选中的模式不变。
        show(map(planned.copy(routes = routes + (RouteModes.FASTEST to route))))
        compose.onNodeWithContentDescription("时间最短 · 少红绿灯，推荐，约 9 分钟，5.2 公里，红绿灯 3 个").assertIsSelected().performClick()
        assertEquals(RouteModes.FASTEST, store.settings.value.routeMode)
        compose.onNodeWithText("模拟行驶").performClick()
        assertTrue(store.settings.value.simulate)
        // 卡片放不下时，选中的滑到看得见的位置。
        val general = route.copy(mode = RouteModes.GENERAL, distanceMeters = 4700.0, estimatedSeconds = 780.0, signalJunctions = null)
        show(map(planned.copy(route = general, routes = routes + (RouteModes.GENERAL to general))))
        val card = compose.onNodeWithContentDescription("一般路线，约 13 分钟，4.7 公里").assertIsSelected().fetchSemanticsNode()
        assertEquals(card.size.width.toFloat(), card.boundsInRoot.width, 1f)
    }

    @Test fun navigationBar() {
        compose.setContent { shown() }
        show(map(online))
        compose.onNodeWithText("地图").assertIsSelected()
        compose.onNodeWithText("收藏").performClick()
        compose.onNodeWithText("设置").performClick()
        assertEquals(listOf(Tab.FAVORITES, Tab.SETTINGS), opened)
        compose.onNodeWithContentDescription("语音控制").assertIsDisplayed()
        show(map(driving))
        compose.onNodeWithText("收藏").assertDoesNotExist()
        compose.onNodeWithContentDescription("语音控制").assertIsDisplayed()
    }

    /** 横屏时面板在左侧，主要按钮都看得到。 */
    @Test @Config(qualifiers = "w891dp-h411dp-land-xhdpi")
    fun landscape() {
        compose.setContent { shown() }
        for ((name, state) in mapOf("idle" to online, "planned" to planned, "driving" to turning, "question" to driving.copy(question = "要把目的地改为武汉站吗？"))) {
            show(map(state, background = if (name == "planned") "land-route" else "land"))
            checkControls(name)
            capture("land-$name")
        }
        val (left, top, bottom) = insets.last()
        assertTrue("$left $top $bottom", left > 600 && top == 0 && bottom < 400)
        show(map(planned))
        compose.onNodeWithText("开始导航").assertIsDisplayed()
        // 高度够放完整的路线卡。
        val card = compose.onNodeWithContentDescription("少红绿灯，约 9 分钟，5.2 公里，红绿灯 3 个").assertIsDisplayed().fetchSemanticsNode()
        assertEquals(card.size.height.toFloat(), card.boundsInRoot.height, 1f)
        show(map(driving))
        compose.onNodeWithText("结束导航").assertIsDisplayed()
        compose.onNodeWithContentDescription("暂停导航").assertIsDisplayed()
    }

    /** 地名图片：只认名称的编号，过长的截短，名称里可以有冒号。 */
    @Test fun placeNames() {
        fun image(kind: String, name: String) = nameImage("${MapStyle.NAME_PREFIX}$kind:$name", LightColors, 2f)
        assertEquals(null, nameImage(MapStyle.START, LightColors, 2f))
        assertEquals(null, nameImage("${MapStyle.NAME_PREFIX}road", LightColors, 2f))
        assertEquals(null, image("road", " "))
        val short = image("road", "中北路")!!
        assertTrue(image("road", "中北路:辅路")!!.width > short.width)
        assertTrue(image("building", "很长的名称".repeat(20))!!.width <= 380)
        val pixels = IntArray(short.width * short.height).also { short.getPixels(it, 0, short.width, 0, 0, short.width, short.height) }
        assertEquals(0, pixels.first())
        assertTrue(pixels.distinct().joinToString { "%08X".format(it) }, pixels.any { it == LightColors.placeName.toArgb() })
    }

    @Test fun markerImages() {
        System.getenv("P1_CAPTURE_DIR")?.let { dir ->
            for (colors in listOf(LightColors, DarkColors)) for (id in listOf("road:中北路", "water:东湖", "building:测试大楼")) nameImage(MapStyle.NAME_PREFIX + id, colors, 2f)!!.let { image ->
                File(dir, "name-${id.substringBefore(':')}-${if (colors.dark) "dark" else "light"}.png").outputStream().use { image.compress(Bitmap.CompressFormat.PNG, 100, it) }
            }
        }
        for (colors in listOf(LightColors, DarkColors)) for ((name, image) in markers(ApplicationProvider.getApplicationContext(), colors)) {
            assertTrue(name, image.width > 0 && android.graphics.Color.alpha(image.getPixel(image.width / 2, image.height / 2)) > 0)
            System.getenv("P1_CAPTURE_DIR")?.let { dir -> File(dir, "mark-$name-${if (colors.dark) "dark" else "light"}.png").outputStream().use { image.compress(Bitmap.CompressFormat.PNG, 100, it) } }
        }
    }

    /** 系统字号放大到 1.5 倍、窄屏时，主要按钮仍看得到。 */
    @Test @Config(qualifiers = "w320dp-h640dp-xhdpi", fontScale = 1.5f)
    fun largeTextOnSmallScreen() {
        compose.setContent { shown() }
        for ((name, state) in mapOf("idle" to online, "place" to online.copy(destination = planned.destination, here = fix), "planned" to warned, "driving" to turning, "question" to driving.copy(question = "要把目的地改为武汉大学医学院实训中心（东湖路校区）吗？"))) {
            show(map(state))
            checkControls(name)
            capture("large-text-$name")
        }
        show(map(planned))
        compose.onNodeWithText("开始导航").assertIsDisplayed()
        show(map(online.copy(destination = planned.destination, here = fix)))
        val leave = compose.onNodeWithText("从我的位置出发").fetchSemanticsNode()
        assertTrue("${leave.boundsInRoot} ${leave.size}", leave.boundsInRoot.height >= 48 * 2) // 没有被面板截断
        show(map(driving))
        compose.onNodeWithText("结束导航").assertIsDisplayed()
        compose.onNodeWithText("暂停", useUnmergedTree = true).assertIsDisplayed()
        // 文字没有被截断，确认条没有盖住转向卡。
        for (text in listOf("结束导航", "重算", "暂停", "倍速", "全览", "模拟定位")) {
            val results = mutableListOf<TextLayoutResult>()
            compose.onNodeWithText(text, useUnmergedTree = true).fetchSemanticsNode().config[SemanticsActions.GetTextLayoutResult].action!!(results)
            assertTrue(text, results.single().run { lineCount == 1 && !isLineEllipsized(0) && getLineEnd(0) == text.length })
        }
        show(map(driving.copy(question = "要把目的地改为武汉大学医学院实训中心（东湖路校区）吗？")))
        compose.onNodeWithText("确认").assertIsDisplayed()
        val turn = compose.onNodeWithContentDescription("前方210米左转进入东湖南路").fetchSemanticsNode().boundsInRoot
        val credit = compose.onNodeWithText("© OpenStreetMap", substring = true).fetchSemanticsNode().boundsInRoot
        assertTrue("$turn $credit", turn.bottom <= credit.top)
    }

    @Test fun searchScreen() {
        val asked = mutableListOf<Pair<String?, String?>>()
        var chosen: Place? = null
        var closed = false
        var dark by mutableStateOf(false)
        val pois = listOf(Poi("1:1", "黄鹤楼", "景点", 30.5446, 114.3023, 1234.0), Poi("1:2", "黄鹤楼停车场", "停车场", 30.545, 114.303, 1300.0))
        compose.setContent {
            P1Theme(if (dark) DarkColors else LightColors) {
                SearchScreen(listOf(Favorite("公司", here)), true, { q, c -> asked += q to c; if (q == "没有") PoiPage(emptyList()) else PoiPage(pois) }, {}, { chosen = it }) { closed = true }
            }
        }
        compose.onNodeWithText("公司").assertIsDisplayed()
        compose.onNode(hasSetTextAction()).performTextInput("黄鹤楼")
        compose.waitUntil(5_000) { compose.onAllNodesWithText("黄鹤楼停车场").fetchSemanticsNodes().isNotEmpty() }
        assertEquals(listOf<Pair<String?, String?>>("黄鹤楼" to null), asked) // 停顿后只搜索一次
        compose.onNodeWithText("景点 · 1.2 公里").assertIsDisplayed()
        checkControls("搜索")
        capture("search-light")
        dark = true
        compose.waitForIdle()
        capture("search-dark")
        compose.onNodeWithText("停车场").performClick()
        compose.waitUntil(5_000) { asked.size == 2 }
        assertEquals(null to "停车场", asked.last())
        compose.onNode(hasSetTextAction()).performTextReplacement("没有")
        compose.waitUntil(5_000) { compose.onAllNodesWithText("没有找到").fetchSemanticsNodes().isNotEmpty() }
        compose.onNode(hasSetTextAction()).performTextReplacement("")
        compose.onNodeWithText("公司").assertIsDisplayed()
        compose.onAllNodesWithText("去这里").onFirst().performClick()
        assertEquals("公司", chosen!!.name)
        assertTrue(closed)
    }

    @Test fun settingsScreen() {
        var saved: Pair<String, String>? = null
        var theme: Pair<String, Boolean>? = null
        val actions = SettingsActions({ a, t -> saved = a to t }, {}, {}, {}, {}, { id, dark -> theme = id to dark }) {}
        compose.setContent { shown() }
        for (dark in listOf(false, true)) {
            show { page(dark, Tab.SETTINGS) { SettingsScreen(online, Settings(token = "secret-token-value", dark = dark), "这台手机没有可用的中文语音合成", "1.0.0", actions) } }
            checkControls("设置")
            capture("settings-${if (dark) "dark" else "light"}")
        }
        // 操作说明只在帮助里。
        compose.onNodeWithText("长按地图", substring = true).assertDoesNotExist()
        compose.onNodeWithContentDescription("帮助").performClick()
        compose.onNodeWithText("长按地图", substring = true).assertIsDisplayed()
        capture("settings-help")
        compose.onNodeWithText("知道了").performScrollTo().performClick()
        compose.onNodeWithText("长按地图", substring = true).assertDoesNotExist()
        compose.onNodeWithContentDescription("墨金，深色主题").performScrollTo().performClick()
        assertEquals("ink" to true, theme)
        // 令牌不以明文出现在界面上。
        val texts = compose.onAllNodes(SemanticsMatcher("全部") { true }).fetchSemanticsNodes().joinToString { it.config.getOrNull(SemanticsProperties.EditableText)?.text.orEmpty() }
        assertFalse(texts, "secret" in texts)
        val address = compose.onAllNodes(hasSetTextAction()).onFirst().performScrollTo()
        capture("settings-server")
        address.performTextReplacement("http://192.168.1.5:8090")
        compose.onNodeWithText("除本机地址外，必须使用 https:// 开头的地址").assertIsDisplayed()
        compose.onNodeWithText("保存并连接").assertIsNotEnabled()
        address.performTextReplacement("maps.example.com")
        compose.onNodeWithText("保存并连接").assertIsEnabled().performScrollTo().performClick()
        assertEquals("maps.example.com" to "secret-token-value", saved)
    }

    /** 每套主题都能选到，切换明暗时回到最近用过的那一套；文字对比度至少 4.5:1。 */
    @Test fun themes() {
        assertEquals(Themes.size, Themes.map { it.id }.toSet().size)
        val settings = Settings()
        assertEquals(listOf("sky", "night"), listOf(themeOf(settings).id, themeOf(settings.copy(dark = true)).id))
        assertEquals("sky", themeOf(settings.copy(lightTheme = "removed")).id)
        navigator.setTheme("sakura", false)
        navigator.setTheme("violet", true)
        navigator.setDark(false)
        assertEquals("sakura", themeOf(store.settings.value).id)
        navigator.setDark(true)
        assertEquals("violet", themeOf(store.settings.value).id)

        fun contrast(a: Color, b: Color) = (maxOf(a.luminance(), b.luminance()) + 0.05f) / (minOf(a.luminance(), b.luminance()) + 0.05f)
        compose.setContent { shown() }
        for (theme in Themes) {
            val c = theme.colors
            val grounds = listOf(c.canvas, c.surface, c.raised, c.panel, c.selected)
            val pairs = listOf(c.text, c.secondary, c.primary).flatMap { ink -> grounds.map { ink to it } } +
                listOf(c.chrome.text, c.chrome.muted, c.chrome.accent).flatMap { ink -> listOf(c.chrome.from, c.chrome.to, c.chrome.active).map { ink to it } } +
                listOf(c.onPrimary to c.primary, c.chrome.onAction to c.chrome.actionFrom, c.chrome.onAction to c.chrome.actionTo)
            for ((ink, ground) in pairs) assertTrue("${theme.id} $ink $ground ${contrast(ink, ground)}", contrast(ink, ground) >= 4.5f)
            val chosen = Settings(dark = c.dark, lightTheme = theme.id, darkTheme = theme.id)
            show(map(driving, chosen, background = "drive"))
            capture("theme-${theme.id}-drive")
            show { page(c.dark, Tab.SETTINGS, c) { SettingsScreen(online, chosen, null, "1.0.0", SettingsActions({ _, _ -> }, {}, {}, {}, {}, { _, _ -> }) {}) } }
            compose.onNodeWithContentDescription("${theme.title}，${if (c.dark) "深色" else "浅色"}主题").performScrollTo().assertIsSelected()
            checkControls("主题 ${theme.title}")
            capture("theme-${theme.id}-settings")
        }
    }

    private val noFavorite = FavoriteActions({}, {}, {}, {}) {}

    @Composable
    private fun page(dark: Boolean, tab: Tab, colors: P1Colors = if (dark) DarkColors else LightColors, content: @Composable ColumnScope.() -> Unit) = P1Theme(colors) {
        Column(Modifier.fillMaxSize()) {
            content()
            NavBar(tab, false, {}) {}
        }
    }

    @Test fun favoritesScreen() {
        val places = listOf(Favorite("公司", GeoPoint(30.55, 114.33)), Favorite("武汉大学医学院实训中心（东湖路校区）", here))
        val removed = mutableListOf<Favorite>()
        var target: Place? = null
        val actions = noFavorite.copy(setDestination = { target = it }, remove = { removed += it })
        compose.setContent { shown() }
        for (dark in listOf(false, true)) {
            show { page(dark, Tab.FAVORITES) { FavoritesScreen(Settings(dark = dark, favorites = places), here, actions) } }
            checkControls("收藏")
            capture("favorites-${if (dark) "dark" else "light"}")
        }
        compose.onNodeWithText("距我的位置 2.7 公里").assertIsDisplayed()
        // 删除要先确认。
        compose.onNodeWithContentDescription("删除收藏 公司").performClick()
        compose.onNodeWithText("删除后不能恢复").assertIsDisplayed()
        compose.onNodeWithText("取消").performClick()
        assertTrue(removed.isEmpty())
        compose.onNodeWithContentDescription("删除收藏 公司").performClick()
        compose.onNodeWithText("删除").performClick()
        assertEquals(listOf(places[0]), removed)
        compose.onAllNodesWithText("去这里").onFirst().performClick()
        assertEquals("公司", target!!.name)
        show { page(false, Tab.FAVORITES) { FavoritesScreen(Settings(), null, noFavorite) } }
        compose.onNodeWithContentDescription("还没有收藏").assertIsDisplayed()
        compose.onNodeWithText("还没有收藏").assertDoesNotExist()
        capture("favorites-empty")
    }
}
