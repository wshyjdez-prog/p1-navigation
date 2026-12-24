package p1.nav.app

import androidx.annotation.DrawableRes
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.foundation.background
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay
import p1.nav.core.Drive
import p1.nav.core.Link
import p1.nav.core.Navigator
import p1.nav.core.NavigatorState
import p1.nav.core.Notice
import p1.nav.core.Place
import p1.nav.core.Settings
import p1.nav.core.Voice
import p1.nav.core.distanceText
import p1.nav.core.durationText

/** 主界面需要先取得权限的操作由 Activity 提供。 */
data class MapActions(
    val listen: () -> Unit,
    val locate: () -> Unit,
    val startDrive: () -> Unit,
    val openSearch: () -> Unit,
    val openSettings: () -> Unit,
    val followVehicle: () -> Unit,
    /** 上下被卡片遮住的高度（像素），显示全程路线时避开。 */
    val onInsets: (top: Int, bottom: Int) -> Unit,
)

@Composable
fun MapScreen(state: NavigatorState, settings: Settings, navigator: Navigator, actions: MapActions, following: Boolean, map: @Composable () -> Unit) {
    val c = LocalP1Colors.current
    val insets = remember { Insets() }
    Box(Modifier.fillMaxSize().background(c.land)) {
        map()
        Column(
            Modifier.align(Alignment.TopCenter).statusBarsPadding().padding(12.dp).widthIn(max = 560.dp)
                .onSizeChanged { insets.top = it.height; actions.onInsets(insets.top, insets.bottom) },
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            val drive = state.drive
            if (drive != null) TurnCard(drive) else SearchBar(state, actions)
            if (drive == null && state.link is Link.Failed) LinkProblem((state.link as Link.Failed).reason, navigator::connect, actions.openSettings)
        }
        Column(
            Modifier.align(Alignment.BottomCenter).navigationBarsPadding().padding(12.dp).widthIn(max = 560.dp)
                .onSizeChanged { insets.bottom = it.height; actions.onInsets(insets.top, insets.bottom) },
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.Bottom) {
                Attribution(state, Modifier.weight(1f))
                Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    if (state.drive != null && !following) RoundButton(R.drawable.ic_vehicle, "回到车辆", onClick = actions.followVehicle)
                    val listening = state.voice is Voice.Listening
                    RoundButton(R.drawable.ic_mic, if (listening) "结束语音输入" else "语音控制", active = listening, onClick = actions.listen)
                    if (state.drive == null) RoundButton(R.drawable.ic_locate, "定位到我的位置", onClick = actions.locate)
                }
            }
            Hint(state, navigator::dismissNotice)
            state.question?.let { Confirm(it, navigator::answer) }
            val drive = state.drive
            when {
                // 有问题要回答时，先让出位置。
                drive != null -> if (state.question == null || !largeText()) DriveCard(drive, navigator, full = state.question == null)
                state.destination != null || state.start != null -> RouteCard(state, settings, navigator, actions)
            }
        }
    }
}

private class Insets { var top = 0; var bottom = 0 }

@Composable
private fun SearchBar(state: NavigatorState, actions: MapActions) {
    val c = LocalP1Colors.current
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        val ready = state.dataset != null
        Surface(actions.openSearch, Modifier.weight(1f), enabled = ready, shape = Radius.search, color = c.raised, contentColor = c.textSecondary, shadowElevation = 6.dp) {
            Row(Modifier.heightIn(min = 48.dp).padding(horizontal = 16.dp), verticalAlignment = Alignment.CenterVertically) {
                if (state.link == Link.Connecting) CircularProgressIndicator(Modifier.size(20.dp), strokeWidth = 2.dp) else Icon(painterResource(R.drawable.ic_search), null, Modifier.size(20.dp))
                Spacer(Modifier.width(12.dp))
                Text(
                    when {
                        ready -> "搜索地点或输入目的地"
                        state.link == Link.Connecting -> "正在连接服务器…"
                        state.link is Link.Failed -> "没有连接服务器"
                        else -> "请先在设置中选择城市"
                    },
                    style = Type.body, maxLines = 1, overflow = TextOverflow.Ellipsis,
                )
            }
        }
        RoundButton(R.drawable.ic_settings, "设置", onClick = actions.openSettings)
    }
}

@Composable
private fun LinkProblem(reason: String, retry: () -> Unit, openSettings: () -> Unit) = P1Card {
    val c = LocalP1Colors.current
    Text("连接不上地图服务器", style = Type.cardTitle, color = c.error)
    Text(reason, Modifier.padding(top = 4.dp, bottom = 12.dp), style = Type.body)
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        SecondaryButton("检查设置", Modifier.weight(1f), onClick = openSettings)
        PrimaryButton("重试", Modifier.weight(1f), onClick = retry)
    }
}

@Composable
private fun Attribution(state: NavigatorState, modifier: Modifier) {
    val c = LocalP1Colors.current
    val dataset = state.dataset
    Box(modifier) {
        if (dataset != null) Text(
            "${dataset.attribution} · 在线地图：${dataset.name}",
            Modifier.background(c.raised.copy(alpha = 0.85f), Radius.small).padding(horizontal = 6.dp, vertical = 2.dp),
            c.textSecondary, style = Type.caption,
        )
    }
}

/** 正在听、正在处理，或最近的结果。 */
@Composable
private fun Hint(state: NavigatorState, dismiss: (Long) -> Unit) {
    val c = LocalP1Colors.current
    val notice = state.notice
    LaunchedEffect(notice) {
        if (notice != null) {
            delay(if (notice.error) 8_000 else 4_000)
            dismiss(notice.id)
        }
    }
    val live = when (val v = state.voice) {
        Voice.Idle -> null
        Voice.Preparing -> "正在准备语音识别…"
        is Voice.Listening -> v.partial.ifEmpty { "正在聆听，请说话…" }
        is Voice.Thinking -> "正在处理“${v.heard}”…"
    }
    if (live == null && notice == null) return
    val error = live == null && notice!!.error
    Surface(shape = Radius.control, color = if (error) c.errorBg else c.infoBg, contentColor = if (error) c.error else c.info, shadowElevation = 4.dp) {
        Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).padding(start = 16.dp), verticalAlignment = Alignment.CenterVertically) {
            Text(live ?: notice!!.text, Modifier.weight(1f).padding(vertical = 10.dp).semantics { liveRegion = LiveRegionMode.Polite }, style = Type.body)
            if (live == null) PlainIconButton(R.drawable.ic_close, "关闭提示", tint = if (error) c.error else c.info) { dismiss(notice!!.id) } else Spacer(Modifier.width(16.dp))
        }
    }
}

@Composable
private fun Confirm(question: String, answer: (Boolean) -> Unit) = P1Card {
    Text(question, Modifier.semantics { liveRegion = LiveRegionMode.Assertive }, style = Type.cardTitle)
    Text("也可以点麦克风说“确认”或“取消”", Modifier.padding(top = 2.dp, bottom = 12.dp), LocalP1Colors.current.textSecondary, style = Type.caption)
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        SecondaryButton("取消", Modifier.weight(1f)) { answer(false) }
        PrimaryButton("确认", Modifier.weight(1f)) { answer(true) }
    }
}

@Composable
private fun RouteCard(state: NavigatorState, settings: Settings, navigator: Navigator, actions: MapActions) = P1Card {
    val c = LocalP1Colors.current
    if (state.arrived) {
        Text("已到达目的地", style = Type.sectionTitle)
        Text(state.destination?.name.orEmpty(), Modifier.padding(top = 2.dp, bottom = 12.dp), c.textSecondary, style = Type.body)
        PrimaryButton("完成", Modifier.fillMaxWidth(), onClick = navigator::clearRoute)
        return@P1Card
    }
    Row(verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            End("起点", state.start, "长按地图选择，或点定位按钮")
            End("终点", state.destination, "搜索地点，或长按地图选择")
        }
        if (state.start != null && state.destination != null) PlainIconButton(R.drawable.ic_swap, "交换起点和终点", onClick = navigator::swapEnds)
        PlainIconButton(R.drawable.ic_close, "清除起终点和路线", onClick = navigator::clearRoute)
    }
    if (state.start == null || state.destination == null) return@P1Card
    Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        FilterChip(settings.driving, { navigator.setDriving(true) }, { Text("行车") })
        FilterChip(!settings.driving, { navigator.setDriving(false) }, { Text("一般") })
        Spacer(Modifier.width(8.dp))
        FilterChip(settings.simulate, { navigator.setSimulate(!settings.simulate) }, { Text("模拟行驶") })
    }
    val route = state.route
    when {
        state.planning -> Row(Modifier.heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically) {
            CircularProgressIndicator(Modifier.size(20.dp), strokeWidth = 2.dp)
            Text("正在规划路线…", Modifier.padding(start = 12.dp), style = Type.body)
        }
        route == null -> SecondaryButton("重新规划", Modifier.fillMaxWidth()) { navigator.plan() }
        else -> {
            Text("全程 ${distanceText(route.distanceMeters)}", style = Type.sectionTitle)
            for (w in route.warnings) Tag(w.message, c.warning, c.warningBg, Modifier.padding(top = 4.dp))
            PrimaryButton(if (settings.simulate) "开始模拟行驶" else "开始导航", Modifier.fillMaxWidth().padding(top = 12.dp), icon = R.drawable.ic_vehicle, onClick = actions.startDrive)
        }
    }
}

@Composable
private fun End(label: String, place: Place?, hint: String) {
    val c = LocalP1Colors.current
    Row(Modifier.padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(label, Modifier.width(44.dp), c.textSecondary, style = Type.caption)
        Text(place?.name ?: hint, color = if (place == null) c.textSecondary else c.text, style = if (place == null) Type.body else Type.label, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

@DrawableRes
fun maneuverIcon(type: String?) = when (type) {
    "turnLeft", "sharpLeft" -> R.drawable.ic_turn_left
    "turnRight", "sharpRight" -> R.drawable.ic_turn_right
    "slightLeft" -> R.drawable.ic_slight_left
    "slightRight" -> R.drawable.ic_slight_right
    "uTurn" -> R.drawable.ic_u_turn
    "arrive" -> R.drawable.ic_arrive
    else -> R.drawable.ic_straight
}

@Composable
private fun TurnCard(drive: Drive) = P1Card {
    val c = LocalP1Colors.current
    Row(verticalAlignment = Alignment.CenterVertically) {
        Icon(painterResource(maneuverIcon(drive.next?.type)), null, Modifier.size(40.dp), c.brand)
        Text(
            drive.next?.let { it.displayText.ifEmpty { it.instruction } } ?: if (drive.preparing) "正在准备导航…" else "请沿路线行驶",
            Modifier.padding(start = 12.dp).semantics { liveRegion = LiveRegionMode.Polite }, style = Type.turn, maxLines = 2, overflow = TextOverflow.Ellipsis,
        )
    }
    AnimatedVisibility(drive.problem != null) {
        Tag(drive.problem.orEmpty(), c.warning, c.warningBg, Modifier.padding(top = 8.dp))
    }
}

@Composable
private fun DriveCard(drive: Drive, navigator: Navigator, full: Boolean) = P1Card {
    val c = LocalP1Colors.current
    Row(verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(drive.remainingMeters?.let { "剩余 ${distanceText(it)}" } ?: "剩余 —", style = Type.sectionTitle)
            val speed = drive.position?.speedMps?.let { "${(it * 3.6).toInt()} 公里/小时" }
            Text(listOfNotNull(drive.remainingSeconds?.let { "约 ${durationText(it)}" }, speed).joinToString(" · "), color = c.textSecondary, style = Type.body)
        }
        if (drive.simulated) Tag("模拟行驶", c.info, c.infoBg)
        else if (drive.paused) Tag("已暂停", c.warning, c.warningBg)
    }
    if (drive.simulated && full) Row(Modifier.padding(top = 4.dp).horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
        for (n in listOf(1, 2, 4)) FilterChip(drive.multiplier == n, { navigator.setMultiplier(n) }, { Text("$n 倍速", maxLines = 1) })
    }
    Row(Modifier.padding(top = 12.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        SecondaryButton("停止", Modifier.weight(1f), danger = true, icon = R.drawable.ic_stop, onClick = navigator::stopDrive)
        SecondaryButton("重新规划", Modifier.weight(if (largeText()) 1.8f else 1.3f), enabled = !drive.preparing && !drive.paused, onClick = navigator::reroute)
        PrimaryButton(if (drive.paused) "继续" else "暂停", Modifier.weight(1f), icon = if (drive.paused) R.drawable.ic_play else R.drawable.ic_pause) { navigator.setPaused(!drive.paused) }
    }
}
