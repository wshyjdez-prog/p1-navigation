package p1.nav.app

import android.app.Application
import android.graphics.Bitmap
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.text.TextLayoutResult
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onFirst
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performTextInput
import androidx.compose.ui.test.performTextReplacement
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
import p1.nav.core.GeoPoint
import p1.nav.core.Link
import p1.nav.core.LocationFeed
import p1.nav.core.MatchedPosition
import p1.nav.core.Navigator
import p1.nav.core.NavigatorState
import p1.nav.core.NextManeuver
import p1.nav.core.Notice
import p1.nav.core.Place
import p1.nav.core.Poi
import p1.nav.core.PoiPage
import p1.nav.core.Route
import p1.nav.core.RouteWarning
import p1.nav.core.Settings
import p1.nav.core.SettingsStore
import p1.nav.core.Speaker
import p1.nav.core.SpeechInput
import p1.nav.core.TileInfo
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
    private val hubei = Dataset("hubei", "湖北", "2026.12.24", 20261224, Bounds(29.0, 108.3, 33.3, 116.1), here, tiles = TileInfo(0, 18, listOf(256, 512), listOf("light", "dark"), "abc-1"))
    private val online = NavigatorState(link = Link.Online, datasets = listOf(hubei, hubei.copy(id = "singapore", name = "新加坡")), dataset = hubei)
    private val route = Route("hubei", "driving", 5230.0, listOf(here, GeoPoint(30.55, 114.31)), warnings = listOf(RouteWarning("PASSES_PRIVATE_ACCESS", "路线经过标注为禁止或私有通行的门禁节点")))
    private val planned = online.copy(start = Place("我的位置", here, "当前位置", true), destination = Place("武汉大学医学院实训中心（东湖路校区）", GeoPoint(30.55, 114.31)), route = route)
    private val driving = planned.copy(
        drive = Drive(
            simulated = true, preparing = false, position = MatchedPosition(30.5446, 114.3023, 90.0, 13.9, 8.0, 5),
            next = NextManeuver(0, "turnLeft", "左转，进入东湖南路", "东湖南路", "前方210米左转进入东湖南路", 210.0), remainingMeters = 2040.0, remainingSeconds = 245.0,
        ),
    )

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

    private fun map(state: NavigatorState, settings: Settings = Settings(), following: Boolean = true): @Composable () -> Unit = {
        P1Theme(settings.dark) {
            MapScreen(state, settings, navigator, MapActions({}, {}, {}, {}, {}, {}) { _, _ -> }, following) { Box(Modifier.fillMaxSize().background(LocalP1Colors.current.land)) }
        }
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
            assertTrue("$name：“$label”太小 ${box.width / density}×${box.height / density}", box.width / density >= 47.5 && box.height / density >= 47.5)
        }
    }

    @Test fun mapScreenStates() {
        compose.setContent { shown() }
        val states = mapOf(
            "connecting" to NavigatorState(),
            "failed" to NavigatorState(link = Link.Failed("连接不上服务器，请检查网络和服务器地址")),
            "idle" to online,
            "planning" to planned.copy(route = null, planning = true),
            "planned" to planned,
            "driving" to driving,
            "reconnecting" to driving.copy(drive = driving.drive!!.copy(simulated = false, paused = true, problem = "连接中断，正在重连…")),
            "question" to driving.copy(question = "要把目的地改为武汉站吗？", notice = Notice("“导航到武汉站” · 找到武汉站，距当前位置约9.2公里。要把目的地改为这里吗？", false, 1)),
            "listening" to online.copy(voice = Voice.Listening("导航到最近的")),
            "arrived" to planned.copy(arrived = true),
        )
        for ((name, state) in states) for (dark in listOf(false, true)) {
            show(map(state, Settings(dark = dark), following = name != "driving"))
            checkControls(name)
            capture("$name-${if (dark) "dark" else "light"}")
        }
        show(map(driving, following = false))
        compose.onNodeWithText("前方210米左转进入东湖南路").assertIsDisplayed()
        compose.onNodeWithText("模拟行驶").assertIsDisplayed()
        compose.onNodeWithContentDescription("回到车辆").assertIsDisplayed()
        show(map(planned))
        compose.onNodeWithText("路线经过标注为禁止或私有通行的门禁节点").assertIsDisplayed()
        compose.onNodeWithText("© OpenStreetMap contributors · 在线地图：湖北").assertIsDisplayed()
    }

    /** 系统字号放大到 1.5 倍、窄屏时，主要按钮仍看得到。 */
    @Test @Config(qualifiers = "w320dp-h640dp-xhdpi", fontScale = 1.5f)
    fun largeTextOnSmallScreen() {
        compose.setContent { shown() }
        for ((name, state) in mapOf("planned" to planned, "driving" to driving, "question" to driving.copy(question = "要把目的地改为武汉大学医学院实训中心（东湖路校区）吗？"))) {
            show(map(state))
            checkControls(name)
            capture("large-text-$name")
        }
        show(map(planned))
        compose.onNodeWithText("开始导航").assertIsDisplayed()
        show(map(driving))
        compose.onNodeWithText("停止").assertIsDisplayed()
        compose.onNodeWithText("暂停").assertIsDisplayed()
        // 文字没有被截断，确认条没有盖住转向卡。
        for (text in listOf("停止", "重新规划", "暂停", "4 倍速")) {
            val results = mutableListOf<TextLayoutResult>()
            compose.onNodeWithText(text, useUnmergedTree = true).fetchSemanticsNode().config[SemanticsActions.GetTextLayoutResult].action!!(results)
            assertFalse(text, results.single().isLineEllipsized(0) || results.single().lineCount > 1)
        }
        show(map(driving.copy(question = "要把目的地改为武汉大学医学院实训中心（东湖路校区）吗？")))
        val turn = compose.onNodeWithText("前方210米左转进入东湖南路").fetchSemanticsNode().boundsInRoot
        val credit = compose.onNodeWithText("© OpenStreetMap", substring = true).fetchSemanticsNode().boundsInRoot
        assertTrue("$turn $credit", turn.bottom <= credit.top)
    }

    @Test fun searchScreen() {
        val asked = mutableListOf<Pair<String?, String?>>()
        var chosen: Place? = null
        var closed = false
        val pois = listOf(Poi("1:1", "黄鹤楼", "景点", 30.5446, 114.3023, 1234.0), Poi("1:2", "黄鹤楼停车场", "停车场", 30.545, 114.303, 1300.0))
        compose.setContent {
            P1Theme(false) {
                SearchScreen(listOf(Favorite("公司", here)), true, { q, c -> asked += q to c; if (q == "没有") PoiPage(emptyList()) else PoiPage(pois) }, {}, { chosen = it }) { closed = true }
            }
        }
        compose.onNodeWithText("公司").assertIsDisplayed()
        compose.onNode(hasSetTextAction()).performTextInput("黄鹤楼")
        compose.waitUntil(5_000) { compose.onAllNodesWithText("黄鹤楼停车场").fetchSemanticsNodes().isNotEmpty() }
        assertEquals(listOf<Pair<String?, String?>>("黄鹤楼" to null), asked) // 停顿后只搜索一次
        compose.onNodeWithText("景点 · 1.2 公里").assertIsDisplayed()
        checkControls("搜索")
        capture("search")
        compose.onNodeWithText("停车场").performClick()
        compose.waitUntil(5_000) { asked.size == 2 }
        assertEquals(null to "停车场", asked.last())
        compose.onNode(hasSetTextAction()).performTextReplacement("没有")
        compose.waitUntil(5_000) { compose.onAllNodesWithText("没有找到，可以换个名称或类别").fetchSemanticsNodes().isNotEmpty() }
        compose.onNode(hasSetTextAction()).performTextReplacement("")
        compose.onNodeWithText("公司").assertIsDisplayed()
        compose.onAllNodesWithText("终点").onFirst().performClick()
        assertEquals("公司", chosen!!.name)
        assertTrue(closed)
    }

    @Test fun settingsScreen() {
        var saved: Pair<String, String>? = null
        val favorite = Favorite("公司", here)
        var removed: Favorite? = null
        val actions = SettingsActions({ a, t -> saved = a to t }, {}, {}, {}, {}, { removed = it }) {}
        compose.setContent { shown() }
        for (dark in listOf(false, true)) {
            show { P1Theme(dark) { SettingsScreen(online, Settings(token = "secret-token-value", dark = dark, favorites = listOf(favorite)), "这台手机没有可用的中文语音合成", "1.0.0", actions) } }
            checkControls("设置")
            capture("settings-${if (dark) "dark" else "light"}")
        }
        // 令牌不以明文出现在界面上。
        val texts = compose.onAllNodes(SemanticsMatcher("全部") { true }).fetchSemanticsNodes().joinToString { it.config.getOrNull(SemanticsProperties.EditableText)?.text.orEmpty() }
        assertFalse(texts, "secret" in texts)
        val address = compose.onAllNodes(hasSetTextAction()).onFirst()
        address.performTextReplacement("http://192.168.1.5:8090")
        compose.onNodeWithText("除本机地址外，必须使用 https:// 开头的地址").assertIsDisplayed()
        compose.onNodeWithText("保存并连接").assertIsNotEnabled()
        address.performTextReplacement("maps.example.com")
        compose.onNodeWithText("保存并连接").assertIsEnabled().performClick()
        assertEquals("maps.example.com" to "secret-token-value", saved)
        assertEquals(null, removed)
    }
}
