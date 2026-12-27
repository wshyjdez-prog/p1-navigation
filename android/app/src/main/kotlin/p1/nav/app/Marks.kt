package p1.nav.app

import androidx.annotation.DrawableRes
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.sin

// 界面里手绘的小图形，画法与桌面端 MapOverlays.cpp 相同。

/** 应用标志：双色箭头。 */
@Composable
fun ArrowMark(size: Dp) {
    val left = Chrome.accent
    val right = Chrome.actionFrom.lighter(0.2f)
    Canvas(Modifier.size(size)) {
    val s = this.size.width
    val tip = Offset(s * 0.5f, 0f)
    val notch = Offset(s * 0.5f, s * 0.77f)
    drawPath(Path().apply { moveTo(tip.x, tip.y); lineTo(notch.x, notch.y); lineTo(s * 0.06f, s); close() }, left)
    drawPath(Path().apply { moveTo(tip.x, tip.y); lineTo(s * 0.94f, s); lineTo(notch.x, notch.y); close() }, right)
}
}

/** 定位信号，0 到 4 格。 */
@Composable
fun SignalBars(bars: Int) {
    val chrome = Chrome
    Canvas(Modifier.size(18.dp, 13.dp)) {
        val step = size.width / 4
        for (i in 0 until 4) {
            val h = size.height * (0.34f + 0.22f * i)
            drawRoundRect(if (i < bars) chrome.accent else chrome.muted.copy(alpha = 0.4f), Offset(i * step, size.height - h), Size(step * 0.62f, h), CornerRadius(step * 0.3f))
        }
    }
}

/** 起点圆环、连线、终点方块。 */
@Composable
fun EndMarks(modifier: Modifier = Modifier) {
    val c = LocalP1Colors.current
    Canvas(modifier) {
        val x = size.width / 2
        val top = size.height * 0.25f
        val bottom = size.height * 0.75f
        val r = 5.dp.toPx()
        drawLine(c.control, Offset(x, top + r + 2.dp.toPx()), Offset(x, bottom - r - 2.dp.toPx()), 1.5.dp.toPx())
        drawCircle(c.routeFastest, r, Offset(x, top), style = Stroke(2.5.dp.toPx()))
        drawRoundRect(PinColor, Offset(x - r, bottom - r), Size(2 * r, 2 * r), CornerRadius(r * 0.5f))
    }
}

/** 接近转弯的进度：一排短线。 */
@Composable
fun ApproachDashes(progress: Float, modifier: Modifier = Modifier) {
    val chrome = Chrome
    Canvas(modifier) {
        val count = 20
        val step = size.width / count
        for (i in 0 until count) {
            val y = size.height / 2
            drawLine(if (i < progress * count) chrome.accent else chrome.muted.copy(alpha = 0.35f), Offset(i * step + step * 0.14f, y), Offset(i * step + step * 0.78f, y), size.height, StrokeCap.Round)
        }
    }
}

/** 车速表盘：一圈刻度，弧长为车速与限速之比；没有限速时只有底圈。 */
@Composable
fun SpeedRing(ratio: Float?, modifier: Modifier = Modifier) {
    val c = LocalP1Colors.current
    Canvas(modifier) {
        val stroke = Stroke(4.dp.toPx(), cap = StrokeCap.Round)
        val inset = stroke.width / 2
        val box = Size(size.width - stroke.width, size.height - stroke.width)
        drawArc(c.selected, 135f, 270f, false, Offset(inset, inset), box, style = stroke)
        if (ratio != null && ratio > 0) drawArc(if (ratio > 1) c.error else c.primary, 135f, 270f * ratio.coerceAtMost(1f), false, Offset(inset, inset), box, style = stroke)
    }
}

/** 一条车道的方向，如“through;right”，画法与桌面端的 paintLane() 相同。 */
@Composable
fun LaneArrows(lane: String, ink: Color, modifier: Modifier = Modifier) = Canvas(modifier) {
    val turns = lane.split(';').mapNotNull { LANE_TURNS[it.trim()] }.distinct().ifEmpty { listOf(0) }
    val unit = size.minDimension / 24
    val stroke = Stroke(2.7f * unit, cap = StrokeCap.Round, join = StrokeJoin.Round)
    for (turn in turns) {
        val arrow = laneArrow(abs(turn))
        // 多个方向共用中间的一段直线。
        val shared = turns.size > 1
        val narrow = if (shared && turn != 0) 0.72f else 1f
        fun place(x: Float, y: Float): Offset {
            val moved = if (shared) x + 12 - arrow[0] else x
            val turned = if (turn < 0) 24 - moved else moved
            return Offset((12 + (turned - 12) * narrow) * unit, (y + if (shared && turn != 0) 3 else 0) * unit)
        }
        val n = arrow.size
        val tip = Offset(arrow[n - 2], arrow[n - 1])
        val points = (0 until n step 2).map { place(arrow[it], arrow[it + 1]) }
        drawPath(Path().apply { moveTo(points[0].x, points[0].y); points.drop(1).forEach { lineTo(it.x, it.y) } }, ink, style = stroke)
        val head = if (shared) 4.6f else 5.4f
        val wings = listOf(-140, 140).map { side -> ((abs(turn) + side) * PI / 180).toFloat().let { place(tip.x + sin(it) * head, tip.y - cos(it) * head) } }
        drawPath(Path().apply { moveTo(wings[0].x, wings[0].y); lineTo(points.last().x, points.last().y); lineTo(wings[1].x, wings[1].y) }, ink, style = stroke)
    }
}

private val LANE_TURNS = mapOf(
    "left" to -90, "right" to 90, "slight_left" to -45, "slight_right" to 45, "merge_to_left" to -45, "merge_to_right" to 45,
    "sharp_left" to -135, "sharp_right" to 135, "reverse" to -180, "through" to 0, "none" to 0, "" to 0,
)

/** 24 × 24 网格里向右转 [degrees] 度的箭头杆，依次是各点的 x、y；弯角用几个点近似。 */
private fun laneArrow(degrees: Int): FloatArray = when (degrees) {
    45 -> floatArrayOf(8f, 21f, 8f, 14.5f, 8.4f, 12f, 9.8f, 10.2f, 16.6f, 3.8f)
    90 -> floatArrayOf(6.5f, 21f, 6.5f, 12.5f, 7.5f, 9.6f, 10.4f, 8.6f, 19.8f, 8.6f)
    135 -> floatArrayOf(6.5f, 21f, 6.5f, 6.4f, 7.2f, 4.7f, 9f, 5.4f, 17.6f, 14.4f)
    180 -> floatArrayOf(7f, 21f, 7f, 9f, 8.5f, 5.5f, 12f, 4f, 15.5f, 5.5f, 17f, 9f, 17f, 17.4f)
    else -> floatArrayOf(12f, 21f, 12f, 3.6f)
}

@DrawableRes
fun maneuverIcon(type: String?) = when (type) {
    "turnLeft" -> R.drawable.ic_turn_left
    "turnRight" -> R.drawable.ic_turn_right
    "sharpLeft" -> R.drawable.ic_sharp_left
    "sharpRight" -> R.drawable.ic_sharp_right
    "slightLeft" -> R.drawable.ic_slight_left
    "slightRight" -> R.drawable.ic_slight_right
    "uTurn" -> R.drawable.ic_u_turn
    "arrive" -> R.drawable.ic_arrive
    else -> R.drawable.ic_straight
}
