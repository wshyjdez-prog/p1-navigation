package p1.nav.app

import androidx.annotation.DrawableRes
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import p1.nav.core.Drive
import p1.nav.core.Navigator
import p1.nav.core.NavigatorState
import p1.nav.core.Settings
import p1.nav.core.Voice
import p1.nav.core.approach
import p1.nav.core.distanceText
import p1.nav.core.durationText
import p1.nav.core.laneServes
import p1.nav.core.lanesAhead
import p1.nav.core.limitAt
import java.time.LocalTime
import java.time.format.DateTimeFormatter
import kotlin.math.roundToInt

/** 下一步怎么走：转向图标、距离、动作和道路名、接近进度。 */
@Composable
internal fun TurnCard(state: NavigatorState, drive: Drive) {
    val next = drive.next
    val waiting = if (drive.preparing) "正在准备导航…" else "请沿路线行驶"
    val inset = 10.dp
    ChromePanel(Modifier.fillMaxWidth(), padding = inset) {
        Row(
            Modifier.clearAndSetSemantics {
                contentDescription = next?.let { it.displayText.ifEmpty { it.instruction } } ?: waiting
                liveRegion = LiveRegionMode.Polite
            },
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(Modifier.size(if (largeText()) 72.dp else 92.dp).background(Chrome.action, Shapes.inside(inset)), Alignment.Center) {
                Icon(painterResource(maneuverIcon(next?.type)), null, Modifier.size(if (largeText()) 44.dp else 56.dp), Chrome.onAction)
            }
            Column(Modifier.weight(1f).padding(start = 14.dp, end = 6.dp)) {
                // 35 米内只说动作，与桌面端相同。
                val near = next != null && next.distanceMeters <= 35
                if (next != null && !near) Text(measured(distanceText(next.distanceMeters), 18.sp, Chrome.accent), style = Type.distance, maxLines = 1)
                Text(next?.let { if (near) "现在${it.instruction}" else it.instruction } ?: waiting, style = Type.turn, maxLines = 2, overflow = TextOverflow.Ellipsis)
                next?.let { state.route?.approach(it) }?.let { ApproachDashes(it, Modifier.padding(top = 8.dp).fillMaxWidth().height(4.dp)) }
            }
        }
        val room = state.question == null || !largeText()
        val lanes = if (room && next != null && drive.remainingMeters != null) state.route?.lanesAhead(next, drive.remainingMeters!!).orEmpty() else emptyList()
        if (lanes.isNotEmpty()) Lanes(lanes, next!!.type)
        drive.problem?.let {
            Row(Modifier.padding(top = 8.dp).semantics(mergeDescendants = true) { liveRegion = LiveRegionMode.Polite }, verticalAlignment = Alignment.CenterVertically) {
                Icon(painterResource(R.drawable.ic_info), null, Modifier.size(18.dp), Chrome.warning)
                Text(it, Modifier.padding(start = 8.dp), Chrome.warning, style = Type.body)
            }
        }
    }
}

/** 路口前的车道，从左到右；可以走的用主色底。 */
@Composable
private fun Lanes(lanes: List<String>, maneuver: String) {
    val usable = lanes.map { laneServes(it, maneuver) }
    val spoken = "共 ${lanes.size} 条车道，走左起第 ${usable.indices.filter { usable[it] }.joinToString("、") { "${it + 1}" }} 条"
    Row(Modifier.padding(top = 8.dp).fillMaxWidth().spoken(spoken), Arrangement.Center) {
        lanes.forEachIndexed { i, lane ->
            if (i > 0) Box(Modifier.padding(vertical = 6.dp).size(1.dp, 32.dp).background(Chrome.edge))
            Box(Modifier.weight(1f, fill = false).widthIn(max = 52.dp).fillMaxWidth().height(44.dp).padding(horizontal = 3.dp).then(if (usable[i]) Modifier.background(Chrome.action, Shapes.inside(10.dp)) else Modifier), Alignment.Center) {
                LaneArrows(lane, if (usable[i]) Chrome.onAction else Chrome.muted, Modifier.size(28.dp))
            }
        }
    }
}

/** 正在行驶的道路。 */
@Composable
internal fun RoadChip(name: String, modifier: Modifier = Modifier) {
    val c = LocalP1Colors.current
    Panel(modifier.spoken("当前道路：$name"), padding = 0.dp, shape = Shapes.pill) {
        Row(Modifier.heightIn(min = 36.dp).padding(horizontal = 14.dp, vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(painterResource(R.drawable.ic_vehicle), null, Modifier.size(18.dp), c.primary)
            Text(name, Modifier.padding(start = 8.dp), style = Type.label, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
}

/** 当前车速的圆表盘；道路标注了限速时旁边有圆限速牌。 */
@Composable
internal fun SpeedCard(state: NavigatorState, drive: Drive) {
    val c = LocalP1Colors.current
    val speed = drive.position?.speedMps?.let { (it * 3.6).roundToInt() }
    val limit = drive.remainingMeters?.let { state.route?.limitAt(it) }
    val spoken = listOfNotNull("车速 ${speed ?: "未知"} 公里每小时", limit?.let { "限速 $it" }).joinToString("，")
    val size = if (largeText()) 80.dp else 66.dp
    Panel(Modifier.spoken(spoken), padding = 5.dp, shape = Shapes.pill) {
        Row(horizontalArrangement = Arrangement.spacedBy(5.dp), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.size(size), Alignment.Center) {
                SpeedRing(if (speed != null && limit != null) speed.toFloat() / limit else null, Modifier.fillMaxSize())
                Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    Text(speed?.toString() ?: "—", color = if (speed != null && limit != null && speed > limit) c.error else c.text, style = Type.speed.copy(fontSize = 24.sp, lineHeight = 26.sp))
                    Text("km/h", color = c.secondary, style = Type.nav.copy(fontSize = 10.sp, lineHeight = 12.sp))
                }
            }
            if (limit != null) Box(Modifier.padding(end = 4.dp).size(if (largeText()) 60.dp else 50.dp).background(Color.White, CircleShape).border(5.dp, Color(0xFFD8402F), CircleShape), Alignment.Center) {
                Text("$limit", color = Color(0xFF10253D), style = Type.label.copy(fontSize = if (limit >= 100) 14.sp else 17.sp))
            }
        }
    }
}

/** 行驶中代替导航栏：目的地、剩余路程和时间，以及全部操作。 */
@Composable
internal fun TripBar(state: NavigatorState, drive: Drive, settings: Settings, navigator: Navigator, actions: MapActions, wide: Boolean, compact: Boolean) {
    val total = state.route?.distanceMeters
    val left = drive.remainingMeters
    Column(Modifier.fillMaxWidth().background(Chrome.bar)) {
        Box(Modifier.fillMaxWidth().height(3.dp).background(Chrome.muted.copy(alpha = 0.24f))) {
            if (total != null && left != null && total > 0) Box(Modifier.fillMaxWidth((1 - left / total).coerceIn(0.0, 1.0).toFloat()).fillMaxHeight().background(Chrome.accent))
        }
        Column(Modifier.navigationBarsPadding().padding(start = 16.dp, end = 12.dp, top = 8.dp, bottom = 6.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Box(Modifier.size(36.dp).background(Chrome.active, Shapes.pill), Alignment.Center) { Icon(painterResource(R.drawable.ic_arrive), null, Modifier.size(20.dp), Chrome.accent) }
                Column(Modifier.weight(1f).padding(horizontal = 10.dp)) {
                    Text(state.destination?.name.orEmpty(), color = Chrome.text, style = Type.label, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    val mode = listOfNotNull("模拟行驶".takeIf { drive.simulated }, "已暂停".takeIf { drive.paused })
                    if (mode.isNotEmpty()) Text(mode.joinToString(" · "), color = if (drive.paused) Chrome.warning else Chrome.accent, style = Type.caption)
                }
                // 横屏高度小，三项数字与目的地同一行。
                if (wide && !compact) Metrics(drive, Modifier.weight(1.3f))
                ChromeButton("结束导航", onClick = navigator::stopDrive)
            }
            if (compact) return@Column
            if (!wide) Metrics(drive, Modifier.padding(top = 6.dp))
            Row(Modifier.padding(top = 4.dp), Arrangement.spacedBy(2.dp)) {
                val item = Modifier.weight(1f)
                if (drive.paused) DriveAction("继续", "继续导航", item, R.drawable.ic_play) { navigator.setPaused(false) }
                else DriveAction("暂停", "暂停导航", item, R.drawable.ic_pause) { navigator.setPaused(true) }
                if (drive.simulated) DriveAction("倍速", "模拟速度 ${drive.multiplier} 倍，点一下切换", item, value = "${drive.multiplier}×") { navigator.setMultiplier(if (drive.multiplier >= 4) 1 else drive.multiplier * 2) }
                DriveAction("播报", if (settings.guidance) "关闭语音播报" else "打开语音播报", item, if (settings.guidance) R.drawable.ic_sound else R.drawable.ic_mute) { navigator.setGuidance(!settings.guidance) }
                val listening = state.voice is Voice.Listening
                DriveAction(if (listening) "说完" else "语音", if (listening) "结束语音输入" else "语音控制", item, R.drawable.ic_mic, active = listening, onClick = actions.listen)
                DriveAction("全览", "显示全程路线", item, R.drawable.ic_overview, enabled = state.route != null) { navigator.overview() }
                DriveAction("重算", "从当前位置重新规划", item, R.drawable.ic_reroute, enabled = !drive.preparing && !drive.paused, onClick = navigator::reroute)
            }
        }
    }
}

@Composable
private fun Metrics(drive: Drive, modifier: Modifier) = Row(modifier) {
    Metric("剩余距离", drive.remainingMeters?.let(::distanceText), Modifier.weight(1f))
    Metric("剩余时间", drive.remainingSeconds?.let(::durationText), Modifier.weight(1.15f))
    Metric("预计到达", drive.remainingSeconds?.let { LocalTime.now().plusSeconds(it.toLong()).format(DateTimeFormatter.ofPattern("HH:mm")) }, Modifier.weight(0.85f))
}

@Composable
private fun Metric(title: String, value: String?, modifier: Modifier) = Column(modifier.semantics(mergeDescendants = true) {}) {
    Text(title, color = Chrome.muted, style = Type.caption, maxLines = 1)
    val long = value != null && value.length > 7
    Text(measured(value?.replace(" 分钟", if (long) "分" else " 分钟")?.replace(" 小时 ", "小时") ?: "—", 13.sp, Chrome.muted), color = Chrome.text, style = if (long) Type.turn.copy(lineHeight = 28.sp) else Type.number, maxLines = 1)
}

/** 行程栏上的操作：图标加两个字。 */
@Composable
private fun DriveAction(title: String, name: String, modifier: Modifier, @DrawableRes icon: Int? = null, value: String = "", active: Boolean = false, enabled: Boolean = true, onClick: () -> Unit) {
    val ink = if (active) Chrome.onAction else if (enabled) Chrome.text else Chrome.muted.copy(alpha = 0.5f)
    Column(
        modifier.heightIn(min = 52.dp).clip(Shapes.field).then(if (active) Modifier.background(Chrome.action) else Modifier).clickable(enabled, role = Role.Button, onClick = onClick).semantics { contentDescription = name },
        Arrangement.Center, Alignment.CenterHorizontally,
    ) {
        if (icon != null) Icon(painterResource(icon), null, Modifier.size(22.dp), ink)
        else Box(Modifier.heightIn(min = 22.dp), Alignment.Center) { Text(value, color = Chrome.accent, style = Type.label) }
        Text(title, color = if (enabled && !active) Chrome.muted else ink, style = Type.caption.copy(fontSize = 11.sp, lineHeight = 16.sp), maxLines = 1)
    }
}
