package p1.nav.app

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Outline
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import p1.nav.core.RouteModes

/** design.md 第 3 节与第 8.1 节的令牌，与桌面端相同。页面只从这里取色。 */
data class P1Colors(
    val canvas: Color, val surface: Color, val raised: Color, val selected: Color,
    val primary: Color, val onPrimary: Color,
    val text: Color, val secondary: Color, val disabled: Color, val border: Color, val control: Color,
    val warning: Color, val warningBg: Color, val error: Color, val errorBg: Color, val success: Color, val successBg: Color,
    val panel: Color, val panelEdge: Color,
    val land: Color, val building: Color, val placeName: Color, val waterName: Color, val nameHalo: Color, val routeFastest: Color, val routeFewerSignals: Color, val routeShortest: Color, val routeAny: Color, val position: Color,
    val dark: Boolean,
) {
    fun route(mode: String) = when (mode) {
        RouteModes.FASTEST -> routeFastest
        RouteModes.FEWER_SIGNALS -> routeFewerSignals
        RouteModes.SHORTEST -> routeShortest
        else -> routeAny
    }

    /** 路线描边：同色加深。 */
    fun routeEdge(mode: String) = route(mode).deeper(if (dark) 2.3f else 1.32f)
}

fun Color.deeper(by: Float) = Color(red / by, green / by, blue / by, alpha)

val LightColors = P1Colors(
    canvas = Color(0xFFEAF0F6), surface = Color(0xFFF9FCFE), raised = Color(0xFFFFFFFF), selected = Color(0xFFD9E8FB),
    primary = Color(0xFF1160CF), onPrimary = Color(0xFFFFFFFF),
    text = Color(0xFF10253D), secondary = Color(0xFF56687B), disabled = Color(0xFF92A1B0), border = Color(0xFFD5DFE9), control = Color(0xFF7A8B9D),
    warning = Color(0xFF875016), warningBg = Color(0xFFFFF0DA), error = Color(0xFFB5301F), errorBg = Color(0xFFFCE8E5), success = Color(0xFF0B6E55), successBg = Color(0xFFDDF3EC),
    panel = Color(0xFFF9FCFE), panelEdge = Color(0xFFFFFFFF),
    land = Color(0xFFE8EBF1), building = Color(0xFFD3DCE4), placeName = Color(0xFF40566D), waterName = Color(0xFF1F5F86), nameHalo = Color(0xE2F6F9FC),
    routeFastest = Color(0xFF1264DD), routeFewerSignals = Color(0xFF0A8174), routeShortest = Color(0xFF7A4FD0), routeAny = Color(0xFFA85A0A), position = Color(0xFF1264DD),
    dark = false,
)

val DarkColors = P1Colors(
    canvas = Color(0xFF0B1A2A), surface = Color(0xFF11263B), raised = Color(0xFF183249), selected = Color(0xFF1E4669),
    primary = Color(0xFF7CBBFF), onPrimary = Color(0xFF08203A),
    text = Color(0xFFEEF5FB), secondary = Color(0xFFB4C4D3), disabled = Color(0xFF6F8397), border = Color(0xFF2A435B), control = Color(0xFF7E95AB),
    warning = Color(0xFFF0C17B), warningBg = Color(0xFF43331F), error = Color(0xFFFFAA9E), errorBg = Color(0xFF4A2526), success = Color(0xFF7FD9BC), successBg = Color(0xFF143B35),
    panel = Color(0xFF12283E), panelEdge = Color(0xFF2A435B),
    land = Color(0xFF15283A), building = Color(0xFF2A4056), placeName = Color(0xFFCBD8E4), waterName = Color(0xFF9CCBEA), nameHalo = Color(0xDE112130),
    routeFastest = Color(0xFF4D9BFF), routeFewerSignals = Color(0xFF35BBA9), routeShortest = Color(0xFFAE95FF), routeAny = Color(0xFFE5A04A), position = Color(0xFF4D9BFF),
    dark = true,
)

/** 深蓝色条与主按钮：明暗主题下相同。 */
object Chrome {
    val text = Color(0xFFFFFFFF)
    val muted = Color(0xFFB9C7D6)
    val accent = Color(0xFF7FE3F0)
    val active = Color(0xFF1E4669)
    val warning = Color(0xFFF0C17B)
    val edge = Color(0x26FFFFFF)
    val pin = Color(0xFFE7523B)
    val fill = Brush.linearGradient(listOf(Color(0xFF1E3C58), Color(0xFF0F2740)))
    val bar = Brush.horizontalGradient(listOf(Color(0xFF1E3C58), Color(0xFF0F2740)))
    val action = Brush.horizontalGradient(listOf(Color(0xFF1972DD), Color(0xFF0E52B4)))
}

/** design.md 第 4 节的文字层级，按手机屏幕收小。 */
object Type {
    val distance = TextStyle(fontSize = 36.sp, lineHeight = 42.sp, fontWeight = FontWeight.Bold)
    val speed = TextStyle(fontSize = 28.sp, lineHeight = 32.sp, fontWeight = FontWeight.Bold)
    val pageTitle = TextStyle(fontSize = 24.sp, lineHeight = 32.sp, fontWeight = FontWeight.Bold)
    val number = TextStyle(fontSize = 22.sp, lineHeight = 28.sp, fontWeight = FontWeight.Bold)
    val place = TextStyle(fontSize = 21.sp, lineHeight = 28.sp, fontWeight = FontWeight.Bold)
    val turn = TextStyle(fontSize = 19.sp, lineHeight = 26.sp, fontWeight = FontWeight.Bold)
    val cardTitle = TextStyle(fontSize = 18.sp, lineHeight = 26.sp, fontWeight = FontWeight.Bold)
    val label = TextStyle(fontSize = 15.sp, lineHeight = 21.sp, fontWeight = FontWeight.Bold)
    val body = TextStyle(fontSize = 14.sp, lineHeight = 21.sp)
    val caption = TextStyle(fontSize = 12.sp, lineHeight = 18.sp)
    val nav = TextStyle(fontSize = 12.sp, lineHeight = 16.sp, fontWeight = FontWeight.Bold)
}

/** 右上与左下斜切、其余两角小圆角，与桌面端的 cutPath() 相同。 */
class CutShape(private val topRight: Dp, private val bottomLeft: Dp = topRight, private val radius: Dp = 4.dp) : Shape {
    override fun createOutline(size: Size, layoutDirection: LayoutDirection, density: Density): Outline = with(density) {
        val most = size.minDimension / 2
        val tr = topRight.toPx().coerceAtMost(most)
        val bl = bottomLeft.toPx().coerceAtMost(most)
        val r = radius.toPx().coerceAtMost(most)
        val w = size.width
        val h = size.height
        Outline.Generic(Path().apply {
            moveTo(r, 0f)
            if (tr > 0) { lineTo(w - tr, 0f); lineTo(w, tr) } else { lineTo(w - r, 0f); quadraticTo(w, 0f, w, r) }
            lineTo(w, h - r)
            quadraticTo(w, h, w - r, h)
            if (bl > 0) { lineTo(bl, h); lineTo(0f, h - bl) } else { lineTo(r, h); quadraticTo(0f, h, 0f, h - r) }
            lineTo(0f, r)
            quadraticTo(0f, 0f, r, 0f)
            close()
        })
    }
}

object Cut {
    val panel = CutShape(16.dp)
    val card = CutShape(14.dp)
    val button = CutShape(10.dp)
    val tool = CutShape(10.dp)
    val field = CutShape(8.dp)
    val choice = CutShape(9.dp)
    val tag = CutShape(5.dp, radius = 2.dp)
    val sheet = CutShape(20.dp, 0.dp, 0.dp)
}

val LocalP1Colors = staticCompositionLocalOf { LightColors }

@Composable
fun P1Theme(dark: Boolean, content: @Composable () -> Unit) {
    val c = if (dark) DarkColors else LightColors
    val scheme = if (dark) darkColorScheme() else lightColorScheme()
    CompositionLocalProvider(LocalP1Colors provides c) {
        MaterialTheme(
            scheme.copy(
                primary = c.primary, onPrimary = c.onPrimary, background = c.canvas, onBackground = c.text, surface = c.surface, onSurface = c.text,
                surfaceVariant = c.raised, onSurfaceVariant = c.secondary, surfaceContainerLow = c.surface, surfaceContainerHighest = c.selected,
                secondaryContainer = c.selected, onSecondaryContainer = c.text, outline = c.control, outlineVariant = c.border, error = c.error,
            ),
            content = content,
        )
    }
}
