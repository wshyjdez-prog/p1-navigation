package p1.nav.app

import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.ReadOnlyComposable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.geometry.Offset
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
import p1.nav.core.Settings

/** 导航栏、转向卡等深色条，以及主按钮的颜色。浅色主题里也是深色条。 */
data class ChromeColors(
    val from: Color, val to: Color, val muted: Color, val accent: Color, val active: Color,
    val actionFrom: Color, val actionTo: Color, val onAction: Color,
) {
    val text = Color.White
    val warning = Color(0xFFF0C17B)
    val edge = Color(0x26FFFFFF)
    val fill = Brush.linearGradient(listOf(from, to))
    val bar = Brush.horizontalGradient(listOf(from, to))
    val action = Brush.horizontalGradient(listOf(actionFrom, actionTo))
}

/** design.md 第 3 节与第 8.1 节的令牌，与桌面端相同。页面只从这里取色。 */
data class P1Colors(
    val canvas: Color, val surface: Color, val raised: Color, val selected: Color,
    val primary: Color, val onPrimary: Color,
    val text: Color, val secondary: Color, val disabled: Color, val border: Color, val control: Color,
    val warning: Color, val warningBg: Color, val error: Color, val errorBg: Color, val success: Color, val successBg: Color,
    val panel: Color, val panelEdge: Color,
    val land: Color, val building: Color, val placeName: Color, val waterName: Color, val nameHalo: Color, val routeFastest: Color, val routeFewerSignals: Color, val routeShortest: Color, val routeAny: Color, val position: Color,
    val chrome: ChromeColors,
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
fun Color.lighter(by: Float) = copy(red = red + (1 - red) * by, green = green + (1 - green) * by, blue = blue + (1 - blue) * by)

val LightColors = P1Colors(
    canvas = Color(0xFFEAF0F6), surface = Color(0xFFF9FCFE), raised = Color(0xFFFFFFFF), selected = Color(0xFFD9E8FB),
    primary = Color(0xFF1160CF), onPrimary = Color(0xFFFFFFFF),
    text = Color(0xFF10253D), secondary = Color(0xFF56687B), disabled = Color(0xFF92A1B0), border = Color(0xFFD5DFE9), control = Color(0xFF7A8B9D),
    warning = Color(0xFF875016), warningBg = Color(0xFFFFF0DA), error = Color(0xFFB5301F), errorBg = Color(0xFFFCE8E5), success = Color(0xFF0B6E55), successBg = Color(0xFFDDF3EC),
    panel = Color(0xFFF9FCFE), panelEdge = Color(0xFFFFFFFF),
    land = Color(0xFFE8EBF1), building = Color(0xFFD3DCE4), placeName = Color(0xFF40566D), waterName = Color(0xFF1F5F86), nameHalo = Color(0xE2F6F9FC),
    routeFastest = Color(0xFF1264DD), routeFewerSignals = Color(0xFF0A8174), routeShortest = Color(0xFF7A4FD0), routeAny = Color(0xFFA85A0A), position = Color(0xFF1264DD),
    chrome = ChromeColors(
        from = Color(0xFF1E3C58), to = Color(0xFF0F2740), muted = Color(0xFFB9C7D6), accent = Color(0xFF7FE3F0), active = Color(0xFF1E4669),
        actionFrom = Color(0xFF1972DD), actionTo = Color(0xFF0E52B4), onAction = Color(0xFFFFFFFF),
    ),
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
    chrome = ChromeColors(
        from = Color(0xFF1E3C58), to = Color(0xFF0F2740), muted = Color(0xFFB9C7D6), accent = Color(0xFF7FE3F0), active = Color(0xFF1E4669),
        actionFrom = Color(0xFF1972DD), actionTo = Color(0xFF0E52B4), onAction = Color(0xFFFFFFFF),
    ),
    dark = true,
)

/** 一套界面主题，[id] 写入设置。地图底图只分浅色和深色。 */
class ThemeInfo(val id: String, val title: String, val note: String, val colors: P1Colors)

/** 与桌面端 ThemePalettes.cpp 同名同色，改动时两处同时改。状态色和地图颜色只分浅色和深色两组。 */
val Themes = listOf(
    ThemeInfo("sky", "晴空", "清爽的蓝，默认主题", LightColors),
    ThemeInfo("forest", "青山", "松绿与薄雾", LightColors.copy(
        canvas = Color(0xFFEAF1EC), surface = Color(0xFFF9FCF9), raised = Color(0xFFFFFFFF), selected = Color(0xFFD3E9DA),
        primary = Color(0xFF17704A), onPrimary = Color(0xFFFFFFFF),
        text = Color(0xFF14291F), secondary = Color(0xFF50655A), disabled = Color(0xFF93A399),
        border = Color(0xFFD3E0D7), control = Color(0xFF768B7E),
        panel = Color(0xFFF9FCF9), panelEdge = Color(0xFFFFFFFF),
        chrome = ChromeColors(
            from = Color(0xFF1F4A3B), to = Color(0xFF0E2C22), muted = Color(0xFFB5CABF), accent = Color(0xFF93EBB9), active = Color(0xFF1E5843),
            actionFrom = Color(0xFF1A8054), actionTo = Color(0xFF0D5F3E), onAction = Color(0xFFFFFFFF),
        ),
    )),
    ThemeInfo("sunset", "晚霞", "暖橙配暮色靛蓝", LightColors.copy(
        canvas = Color(0xFFF7EFE8), surface = Color(0xFFFFFBF7), raised = Color(0xFFFFFFFF), selected = Color(0xFFFADFCC),
        primary = Color(0xFFAC430F), onPrimary = Color(0xFFFFFFFF),
        text = Color(0xFF33201A), secondary = Color(0xFF705A4F), disabled = Color(0xFFB09D92),
        border = Color(0xFFEBDACD), control = Color(0xFF97806F),
        panel = Color(0xFFFFFBF7), panelEdge = Color(0xFFFFFFFF),
        chrome = ChromeColors(
            from = Color(0xFF37325F), to = Color(0xFF1B1939), muted = Color(0xFFC3BFDC), accent = Color(0xFFFFB98A), active = Color(0xFF4C4583),
            actionFrom = Color(0xFFC64F1C), actionTo = Color(0xFFA2322E), onAction = Color(0xFFFFFFFF),
        ),
    )),
    ThemeInfo("sakura", "樱花", "浅粉与梅紫", LightColors.copy(
        canvas = Color(0xFFF9EFF3), surface = Color(0xFFFFFAFC), raised = Color(0xFFFFFFFF), selected = Color(0xFFF9DAE5),
        primary = Color(0xFFB02A5B), onPrimary = Color(0xFFFFFFFF),
        text = Color(0xFF2F1B25), secondary = Color(0xFF6F5663), disabled = Color(0xFFB39DA7),
        border = Color(0xFFEFDAE2), control = Color(0xFF98808B),
        panel = Color(0xFFFFFAFC), panelEdge = Color(0xFFFFFFFF),
        chrome = ChromeColors(
            from = Color(0xFF56293F), to = Color(0xFF311624), muted = Color(0xFFDCC0CC), accent = Color(0xFFFFB7CF), active = Color(0xFF773A57),
            actionFrom = Color(0xFFC93A6E), actionTo = Color(0xFFA02359), onAction = Color(0xFFFFFFFF),
        ),
    )),
    ThemeInfo("night", "夜航", "深蓝，适合夜间行车", DarkColors),
    ThemeInfo("ink", "墨金", "近黑底色，琥珀强调", DarkColors.copy(
        canvas = Color(0xFF0C0C0D), surface = Color(0xFF161618), raised = Color(0xFF202023), selected = Color(0xFF3D3420),
        primary = Color(0xFFF2BC57), onPrimary = Color(0xFF231700),
        text = Color(0xFFF3F1EC), secondary = Color(0xFFBDB8AD), disabled = Color(0xFF7B776F),
        border = Color(0xFF36353A), control = Color(0xFF8C887E),
        panel = Color(0xFF18181A), panelEdge = Color(0xFF36353A),
        chrome = ChromeColors(
            from = Color(0xFF29292D), to = Color(0xFF131315), muted = Color(0xFFBFBBB2), accent = Color(0xFFF6C667), active = Color(0xFF40361F),
            actionFrom = Color(0xFFF2B544), actionTo = Color(0xFFDD962F), onAction = Color(0xFF1E1300),
        ),
    )),
    ThemeInfo("violet", "星紫", "深紫夜空", DarkColors.copy(
        canvas = Color(0xFF110F24), surface = Color(0xFF1A1734), raised = Color(0xFF252146), selected = Color(0xFF3B3470),
        primary = Color(0xFFBBA8FF), onPrimary = Color(0xFF1B1145),
        text = Color(0xFFF1EFFC), secondary = Color(0xFFBEB8DA), disabled = Color(0xFF7A749C),
        border = Color(0xFF38326A), control = Color(0xFF8D86B6),
        panel = Color(0xFF1C1938), panelEdge = Color(0xFF3B3568),
        chrome = ChromeColors(
            from = Color(0xFF30285F), to = Color(0xFF181336), muted = Color(0xFFC2BBE2), accent = Color(0xFFF2BDFF), active = Color(0xFF463A86),
            actionFrom = Color(0xFF7854E0), actionTo = Color(0xFF5535B8), onAction = Color(0xFFFFFFFF),
        ),
    )),
)

/** 当前主题；名称无法识别时用该类的第一套。 */
fun themeOf(settings: Settings) = Themes.filter { it.colors.dark == settings.dark }.let { same -> same.firstOrNull { it.id == settings.theme } ?: same.first() }

/** 目的地标记，所有主题相同。 */
val PinColor = Color(0xFFE7523B)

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

/** 右上与左下斜切、顶点磨圆，与桌面端的 shapePath() 相同。只用于驾驶指示。 */
private class SignShape(private val cut: Dp, private val radius: Dp) : Shape {
    override fun createOutline(size: Size, layoutDirection: LayoutDirection, density: Density): Outline = with(density) {
        val most = size.minDimension / 2
        val c = cut.toPx().coerceAtMost(most)
        val r = radius.toPx().coerceAtMost(most)
        val soft = minOf(r, c * 0.4f)
        val w = size.width
        val h = size.height
        val corners = listOf(Offset(0f, 0f) to r, Offset(w - c, 0f) to soft, Offset(w, c) to soft, Offset(w, h) to r, Offset(c, h) to soft, Offset(0f, h - c) to soft)
        fun towards(from: Offset, to: Offset, length: Float) = from + (to - from) * (length / (to - from).getDistance())
        Outline.Generic(Path().apply {
            corners.forEachIndexed { i, (at, reach) ->
                val start = towards(at, corners[(i + 5) % 6].first, reach)
                val end = towards(at, corners[(i + 1) % 6].first, reach)
                if (i == 0) moveTo(start.x, start.y) else lineTo(start.x, start.y)
                quadraticTo(at.x, at.y, end.x, end.y)
            }
            close()
        })
    }
}

/** 轮廓按用途取用，见 design.md 第 5 节。 */
object Shapes {
    /** 按钮、搜索框、状态和标签；正方形时是圆。 */
    val pill = CircleShape
    /** 面板与卡片。 */
    val sheet = RoundedCornerShape(22.dp)
    /** 面板里的选项、输入框。 */
    val tile = RoundedCornerShape(14.dp)
    /** 转向卡，以及里面的图标底。 */
    val sign: Shape = SignShape(22.dp, 9.dp)
    val signTile: Shape = SignShape(15.dp, 7.dp)
    /** 从屏幕底部升起的面板。 */
    val bottomSheet = RoundedCornerShape(topStart = 26.dp, topEnd = 26.dp)
}

val LocalP1Colors = staticCompositionLocalOf { LightColors }

/** 当前主题的深色条与主按钮颜色。 */
val Chrome: ChromeColors @Composable @ReadOnlyComposable get() = LocalP1Colors.current.chrome

@Composable
fun P1Theme(c: P1Colors, content: @Composable () -> Unit) {
    val scheme = if (c.dark) darkColorScheme() else lightColorScheme()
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
