package p1.nav.app

import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

/** design.md 第 3 节与第 9.2 节的令牌。页面只从这里取色。 */
data class P1Colors(
    val canvas: Color, val surface: Color, val raised: Color, val selected: Color,
    val brand: Color, val onBrand: Color,
    val text: Color, val textSecondary: Color, val borderSubtle: Color, val borderControl: Color,
    val warning: Color, val warningBg: Color, val error: Color, val errorBg: Color, val info: Color, val infoBg: Color,
    val land: Color, val route: Color, val routeEdge: Color, val position: Color, val positionEdge: Color,
)

val LightColors = P1Colors(
    canvas = Color(0xFFEDE7F0), surface = Color(0xFFF9F6FC), raised = Color(0xFFFFFFFF), selected = Color(0xFFE2D8F3),
    brand = Color(0xFF4335BC), onBrand = Color(0xFFFFFFFF),
    text = Color(0xFF202335), textSecondary = Color(0xFF625C73), borderSubtle = Color(0xFFDCD4E6), borderControl = Color(0xFF81778F),
    warning = Color(0xFF875016), warningBg = Color(0xFFFFF0DA), error = Color(0xFFB32F49), errorBg = Color(0xFFFBE9EE), info = Color(0xFF345DB3), infoBg = Color(0xFFE9EFFC),
    land = Color(0xFFF2F3F4), route = Color(0xFF2879E8), routeEdge = Color(0xFFFFFFFF), position = Color(0xFF2348DC), positionEdge = Color(0xFFFFFFFF),
)

val DarkColors = P1Colors(
    canvas = Color(0xFF191823), surface = Color(0xFF242232), raised = Color(0xFF302C41), selected = Color(0xFF44385E),
    brand = Color(0xFFC6B5F4), onBrand = Color(0xFF211A35),
    text = Color(0xFFF4F0FA), textSecondary = Color(0xFFC5BED2), borderSubtle = Color(0xFF494056), borderControl = Color(0xFFA69AB9),
    warning = Color(0xFFF0C17B), warningBg = Color(0xFF48351F), error = Color(0xFFFFA2B5), errorBg = Color(0xFF4B2935), info = Color(0xFFAFC5FF), infoBg = Color(0xFF293752),
    land = Color(0xFF242729), route = Color(0xFF67A9FF), routeEdge = Color(0xFF191823), position = Color(0xFFAFC5FF), positionEdge = Color(0xFF191823),
)

/** design.md 第 4 节的文字层级。 */
object Type {
    val pageTitle = TextStyle(fontSize = 24.sp, lineHeight = 34.sp, fontWeight = FontWeight.Bold)
    val sectionTitle = TextStyle(fontSize = 20.sp, lineHeight = 30.sp, fontWeight = FontWeight.SemiBold)
    val cardTitle = TextStyle(fontSize = 16.sp, lineHeight = 24.sp, fontWeight = FontWeight.SemiBold)
    val body = TextStyle(fontSize = 14.sp, lineHeight = 22.sp)
    val label = TextStyle(fontSize = 14.sp, lineHeight = 20.sp, fontWeight = FontWeight.Medium)
    val caption = TextStyle(fontSize = 12.sp, lineHeight = 18.sp)
    val turn = TextStyle(fontSize = 24.sp, lineHeight = 34.sp, fontWeight = FontWeight.Bold)
}

object Radius {
    val small = RoundedCornerShape(8.dp)
    val control = RoundedCornerShape(12.dp)
    val search = RoundedCornerShape(16.dp)
    val card = RoundedCornerShape(20.dp)
}

val LocalP1Colors = staticCompositionLocalOf { LightColors }

@Composable
fun P1Theme(dark: Boolean, content: @Composable () -> Unit) {
    val c = if (dark) DarkColors else LightColors
    val scheme = if (dark) darkColorScheme() else lightColorScheme()
    CompositionLocalProvider(LocalP1Colors provides c) {
        MaterialTheme(
            scheme.copy(
                primary = c.brand, onPrimary = c.onBrand, background = c.canvas, onBackground = c.text, surface = c.surface, onSurface = c.text,
                surfaceVariant = c.raised, onSurfaceVariant = c.textSecondary, surfaceContainerLow = c.surface, surfaceContainerHighest = c.selected,
                secondaryContainer = c.selected, onSecondaryContainer = c.text, outline = c.borderControl, outlineVariant = c.borderSubtle, error = c.error,
            ),
            content = content,
        )
    }
}
