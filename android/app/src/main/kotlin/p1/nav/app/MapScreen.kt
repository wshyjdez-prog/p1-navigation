package p1.nav.app

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.displayCutoutPadding
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.foundation.clickable
import kotlinx.coroutines.delay
import p1.nav.core.Link
import p1.nav.core.Navigator
import p1.nav.core.NavigatorState
import p1.nav.core.Settings
import p1.nav.core.Voice
import p1.nav.core.roadName

/** 主界面需要先取得权限的操作由 Activity 提供。 */
data class MapActions(
    val listen: () -> Unit,
    val locate: () -> Unit,
    val startDrive: () -> Unit,
    val openSearch: () -> Unit,
    val open: (Tab) -> Unit,
    val followVehicle: () -> Unit,
    /** 切换平面图层和 3D 城市图层；不能用时说明原因。 */
    val toggleCity: () -> Unit,
    /** 被面板遮住的宽度和高度（像素），显示全程路线和跟随车辆时避开。 */
    val onInsets: (left: Int, top: Int, bottom: Int) -> Unit,
)

/** 地图页的阶段，与桌面端相同：一次只显示当前阶段的面板。 */
internal enum class Stage { BROWSE, PLACE, ROUTE, DRIVE, ARRIVED }

internal val NavigatorState.stage get() = when {
    drive != null -> Stage.DRIVE
    arrived -> Stage.ARRIVED
    start != null && destination != null -> Stage.ROUTE
    start != null || destination != null -> Stage.PLACE
    else -> Stage.BROWSE
}

@Composable
fun MapScreen(state: NavigatorState, settings: Settings, navigator: Navigator, actions: MapActions, following: Boolean, city: Boolean, map: @Composable () -> Unit) {
    val c = LocalP1Colors.current
    val insets = remember { Insets() }
    val tell = { actions.onInsets(insets.left, insets.top, insets.panel + insets.bar) }
    BoxWithConstraints(Modifier.fillMaxSize().background(c.land)) {
        map()
        // 横屏和平板：面板放在左侧，与桌面端相同。
        val wide = maxWidth >= 600.dp
        val low = maxHeight < 480.dp
        Column(Modifier.fillMaxSize()) {
            Box(Modifier.weight(1f).fillMaxWidth()) {
                if (wide) {
                    Column(
                        Modifier.fillMaxHeight().width(392.dp).statusBarsPadding().displayCutoutPadding().padding(12.dp)
                            .onSizeChanged { insets.left = it.width; insets.top = 0; insets.panel = 0; tell() },
                        Arrangement.spacedBy(10.dp),
                    ) {
                        TopPanels(state, actions, navigator, chip = false)
                        Column(Modifier.weight(1f), Arrangement.spacedBy(10.dp, Alignment.Bottom)) {
                            Messages(state, navigator)
                            StagePanel(state, settings, navigator, actions, low)
                        }
                    }
                    Box(Modifier.align(Alignment.TopEnd).statusBarsPadding().displayCutoutPadding().padding(12.dp)) { StatusChip(state) }
                    Row(Modifier.align(Alignment.BottomEnd).displayCutoutPadding().padding(12.dp), Arrangement.spacedBy(10.dp), Alignment.Bottom) {
                        Column(horizontalAlignment = Alignment.End, verticalArrangement = Arrangement.spacedBy(8.dp)) {
                            CurrentRoad(state, following)
                            Attribution(state, city)
                        }
                        Tools(state, following, city, actions)
                    }
                } else Column(Modifier.fillMaxSize()) {
                    Column(Modifier.onSizeChanged { insets.left = 0; insets.top = it.height; tell() }.statusBarsPadding().padding(start = 12.dp, end = 12.dp, top = 8.dp), Arrangement.spacedBy(10.dp)) {
                        TopPanels(state, actions, navigator)
                    }
                    Column(Modifier.weight(1f).padding(start = 12.dp, end = 12.dp, top = 10.dp, bottom = 12.dp), Arrangement.spacedBy(10.dp, Alignment.Bottom)) {
                        Row(horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.Bottom) {
                            Column(Modifier.weight(1f), Arrangement.spacedBy(8.dp)) {
                                CurrentRoad(state, following)
                                Attribution(state, city)
                            }
                            Tools(state, following, city, actions)
                        }
                        Column(Modifier.onSizeChanged { insets.panel = it.height; tell() }, Arrangement.spacedBy(10.dp)) {
                            Messages(state, navigator)
                            StagePanel(state, settings, navigator, actions)
                        }
                    }
                }
            }
            Box(Modifier.onSizeChanged { insets.bar = it.height; tell() }) {
                val drive = state.drive
                val listening = state.voice is Voice.Listening
                if (drive != null) TripBar(state, drive, settings, navigator, actions, wide, compact = state.question != null && (largeText() || wide))
                else NavBar(Tab.MAP, listening, actions.open, actions.listen)
            }
        }
    }
}

private class Insets { var left = 0; var top = 0; var panel = 0; var bar = 0 }

/** 顶部：浏览和选好地点时是搜索框，行驶中是转向卡；下面始终写明地图和定位来源。 */
@Composable
private fun TopPanels(state: NavigatorState, actions: MapActions, navigator: Navigator, chip: Boolean = true) {
    val drive = state.drive
    if (drive != null) {
        TurnCard(state, drive)
        // 回答问题时让出位置。
        Row(Modifier.fillMaxWidth(), Arrangement.spacedBy(10.dp)) {
            if (state.question == null || !largeText()) SpeedCard(state, drive)
            Spacer(Modifier.weight(1f))
            // 大字号时放不下，只留定位来源。
            if (chip) StatusChip(state, short = largeText())
        }
        return
    }
    if (state.stage != Stage.ROUTE) SearchBar(state, actions)
    if (chip) StatusChip(state)
    if (state.link is Link.Failed) LinkProblem((state.link as Link.Failed).reason, navigator::connect) { actions.open(Tab.SETTINGS) }
}

@Composable
private fun SearchBar(state: NavigatorState, actions: MapActions) {
    val c = LocalP1Colors.current
    val ready = state.dataset != null
    Panel(Modifier.fillMaxWidth(), padding = 0.dp, shape = Shapes.pill) {
        Row(Modifier.fillMaxWidth().heightIn(min = 54.dp).clip(Shapes.pill).clickable(ready, role = Role.Button, onClick = actions.openSearch).padding(start = 8.dp, end = 10.dp, top = 8.dp, bottom = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.size(38.dp).background(c.selected, Shapes.pill), Alignment.Center) {
                if (state.link == Link.Connecting) CircularProgressIndicator(Modifier.size(20.dp), strokeWidth = 2.dp)
                else Icon(painterResource(R.drawable.ic_search), null, Modifier.size(20.dp), if (ready) c.primary else c.disabled)
            }
            Text(
                when {
                    ready -> "搜索地点或输入目的地"
                    state.link == Link.Connecting -> "正在连接服务器…"
                    state.link is Link.Failed -> "没有连接服务器"
                    else -> "请先在设置中选择城市"
                },
                Modifier.padding(start = 10.dp), c.secondary, style = Type.body.copy(fontSize = Type.label.fontSize), maxLines = 1, overflow = TextOverflow.Ellipsis,
            )
        }
    }
}

/** 地图名称、定位来源和信号格。模拟与真实必须分清。 */
@Composable
private fun StatusChip(state: NavigatorState, short: Boolean = false) {
    val drive = state.drive
    val accuracy = drive?.position?.horizontalAccuracyMeters ?: state.here?.accuracyMeters
    val source = when {
        drive?.simulated == true -> "模拟定位"
        state.here != null -> "真实定位"
        state.locating -> "正在定位"
        else -> "未定位"
    }
    val bars = when {
        source == "模拟定位" -> 4
        source != "真实定位" -> 0
        accuracy == null -> 1
        accuracy <= 15 -> 4
        accuracy <= 40 -> 3
        accuracy <= 150 -> 2
        else -> 1
    }
    val name = state.dataset?.name
    ChromePanel(Modifier.semantics(mergeDescendants = true) {}, 0.dp, Shapes.pill) {
        Row(Modifier.heightIn(min = 34.dp).padding(horizontal = 12.dp, vertical = 5.dp), verticalAlignment = Alignment.CenterVertically) {
            if (!short) {
                ArrowMark(16.dp)
                Text(name ?: "P1 导航", Modifier.padding(start = 8.dp).widthIn(max = 120.dp), Chrome.text, style = Type.nav, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Box(Modifier.padding(horizontal = 10.dp).size(1.dp, 16.dp).background(Chrome.edge))
            }
            SignalBars(bars)
            Text(source, Modifier.padding(start = 7.dp), if (bars > 0) Chrome.text else Chrome.muted, style = Type.nav, maxLines = 1)
        }
    }
}

@Composable
private fun LinkProblem(reason: String, retry: () -> Unit, openSettings: () -> Unit) = Panel(Modifier.fillMaxWidth()) {
    val c = LocalP1Colors.current
    Row(verticalAlignment = Alignment.CenterVertically) {
        Icon(painterResource(R.drawable.ic_info), null, Modifier.size(22.dp), c.error)
        Text("连接不上地图服务器", Modifier.padding(start = 10.dp), c.error, style = Type.cardTitle)
    }
    Text(reason, Modifier.padding(top = 6.dp, bottom = 14.dp), style = Type.body)
    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
        SecondaryButton("检查设置", Modifier.weight(1f), onClick = openSettings)
        PrimaryButton("重试", Modifier.weight(1f), height = 48.dp, onClick = retry)
    }
}

/** 移开地图后不显示，与桌面端相同：看的已经不是车辆所在的地方。 */
@Composable
private fun CurrentRoad(state: NavigatorState, following: Boolean) {
    val left = state.drive?.remainingMeters ?: return
    if (following && state.question == null) state.route?.roadName(left)?.let { RoadChip(it) }
}

@Composable
private fun Attribution(state: NavigatorState, city: Boolean) {
    val c = LocalP1Colors.current
    val dataset = state.dataset ?: return
    val buildings = dataset.vectorTiles?.attribution?.takeIf { city && it.isNotEmpty() }
    Text(
        listOfNotNull(dataset.attribution, "在线地图", buildings).joinToString(" · "),
        Modifier.background(c.panel.copy(alpha = 0.82f), Shapes.tile).padding(horizontal = 7.dp, vertical = 2.dp),
        c.secondary, style = Type.caption,
    )
}

@Composable
private fun Tools(state: NavigatorState, following: Boolean, city: Boolean, actions: MapActions) = Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
    // 大字号的小屏幕上，回答问题时让出位置。
    if (state.question == null || !largeText()) state.dataset?.let { ToolButton(R.drawable.ic_city, "3D 城市图层", on = city, available = it.vectorTiles != null, onClick = actions.toggleCity) }
    if (state.drive == null) ToolButton(R.drawable.ic_locate, "定位到我的位置", onClick = actions.locate)
    else if (!following) ToolButton(R.drawable.ic_vehicle, "回到车辆", onClick = actions.followVehicle)
}

/** 正在听、正在处理，或最近的播报与提示；以及要回答的问题。 */
@Composable
private fun Messages(state: NavigatorState, navigator: Navigator) {
    val c = LocalP1Colors.current
    val notice = state.notice
    LaunchedEffect(notice) {
        if (notice != null) {
            delay(if (notice.error) 8_000 else 4_000)
            navigator.dismissNotice(notice.id)
        }
    }
    val live = when (val v = state.voice) {
        Voice.Idle -> null
        Voice.Preparing -> "正在准备语音识别…"
        is Voice.Listening -> v.partial.ifEmpty { "正在聆听，请说话…" }
        is Voice.Thinking -> "正在处理“${v.heard}”…"
    }
    if (live != null || notice != null) {
        val text = live ?: notice!!.text
        val error = live == null && notice!!.error
        val body: @Composable (Color, Color) -> Unit = { ink, accent ->
            Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).padding(start = 14.dp), verticalAlignment = Alignment.CenterVertically) {
                Icon(painterResource(if (live != null) R.drawable.ic_mic else if (error) R.drawable.ic_info else R.drawable.ic_sound), null, Modifier.size(20.dp), accent)
                Text(text, Modifier.weight(1f).padding(horizontal = 12.dp, vertical = 10.dp).semantics { liveRegion = LiveRegionMode.Polite }, ink, style = Type.body)
                if (live == null) PlainIconButton(R.drawable.ic_close, "关闭提示", tint = ink) { navigator.dismissNotice(notice!!.id) }
            }
        }
        if (error) Column(Modifier.shadow(8.dp, Shapes.sheet).background(c.errorBg, Shapes.sheet).border(1.dp, c.error.copy(alpha = 0.35f), Shapes.sheet)) { body(c.error, c.error) } else ChromePanel(padding = 0.dp) { body(Chrome.text, Chrome.accent) }
    }
    state.question?.let { question ->
        Panel(Modifier.fillMaxWidth()) {
            Text(question, Modifier.semantics { liveRegion = LiveRegionMode.Assertive }, style = Type.cardTitle)
            Text("也可以点麦克风说“确认”或“取消”", Modifier.padding(top = 2.dp, bottom = 12.dp), c.secondary, style = Type.caption)
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                SecondaryButton("取消", Modifier.weight(1f)) { navigator.answer(false) }
                PrimaryButton("确认", Modifier.weight(1f), height = 48.dp) { navigator.answer(true) }
            }
        }
    }
}

/** 给装饰性的图形用：读屏时跳过。 */
internal fun Modifier.decorative() = clearAndSetSemantics {}

internal fun Modifier.spoken(text: String) = clearAndSetSemantics { contentDescription = text }
