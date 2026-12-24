package p1.nav.app

import androidx.annotation.DrawableRes
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp

@Composable
fun P1Card(modifier: Modifier = Modifier, content: @Composable ColumnScope.() -> Unit) {
    val c = LocalP1Colors.current
    Surface(modifier.fillMaxWidth(), Radius.card, c.surface, c.text, shadowElevation = 6.dp, border = BorderStroke(1.dp, c.borderSubtle)) {
        Column(Modifier.padding(16.dp), content = content)
    }
}

@Composable
fun PrimaryButton(text: String, modifier: Modifier = Modifier, enabled: Boolean = true, @DrawableRes icon: Int? = null, onClick: () -> Unit) {
    Button(onClick, modifier.heightIn(min = 48.dp), enabled, Radius.control, contentPadding = buttonPadding()) {
        ButtonContent(text, icon)
    }
}

@Composable
fun SecondaryButton(text: String, modifier: Modifier = Modifier, enabled: Boolean = true, danger: Boolean = false, @DrawableRes icon: Int? = null, onClick: () -> Unit) {
    val c = LocalP1Colors.current
    OutlinedButton(
        onClick, modifier.heightIn(min = 48.dp), enabled, Radius.control,
        ButtonDefaults.outlinedButtonColors(containerColor = c.raised, contentColor = if (danger) c.error else c.text),
        border = BorderStroke(1.dp, c.borderControl), contentPadding = buttonPadding(),
    ) { ButtonContent(text, icon) }
}

/** 系统字号放大时，按钮去掉图标、收窄边距，保证文字完整。 */
@Composable
fun largeText() = LocalDensity.current.fontScale > 1.25f

@Composable
private fun buttonPadding() = PaddingValues(horizontal = if (largeText()) 6.dp else 16.dp)

@Composable
private fun ButtonContent(text: String, @DrawableRes icon: Int?) {
    if (icon != null && !largeText()) {
        Icon(painterResource(icon), null, Modifier.size(20.dp))
        Spacer(Modifier.width(8.dp))
    }
    Text(text, style = Type.label, maxLines = 1, overflow = TextOverflow.Ellipsis)
}

/** 地图上的圆形按钮。 */
@Composable
fun RoundButton(@DrawableRes icon: Int, name: String, modifier: Modifier = Modifier, active: Boolean = false, onClick: () -> Unit) {
    val c = LocalP1Colors.current
    Surface(
        onClick, modifier.size(48.dp), shape = CircleShape, color = if (active) c.brand else c.raised, contentColor = if (active) c.onBrand else c.brand,
        shadowElevation = 6.dp, border = BorderStroke(1.dp, c.borderSubtle),
    ) { Icon(painterResource(icon), name, Modifier.padding(12.dp)) }
}

@Composable
fun PlainIconButton(@DrawableRes icon: Int, name: String, modifier: Modifier = Modifier, tint: Color = LocalP1Colors.current.textSecondary, onClick: () -> Unit) {
    IconButton(onClick, modifier.size(48.dp)) { Icon(painterResource(icon), name, Modifier.size(22.dp), tint) }
}

@Composable
fun Tag(text: String, color: Color, background: Color, modifier: Modifier = Modifier) {
    Text(text, modifier.background(background, Radius.small).padding(horizontal = 8.dp, vertical = 3.dp), color, style = Type.caption)
}

/** 整行都能点的开关。 */
@Composable
fun SwitchRow(title: String, detail: String?, on: Boolean, modifier: Modifier = Modifier, enabled: Boolean = true, onChange: (Boolean) -> Unit) {
    val c = LocalP1Colors.current
    Row(modifier.fillMaxWidth().heightIn(min = 48.dp).toggleable(on, enabled = enabled, role = Role.Switch, onValueChange = onChange), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f).padding(end = 12.dp)) {
            Text(title, style = Type.label, color = c.text)
            if (detail != null) Text(detail, style = Type.caption, color = c.textSecondary)
        }
        Switch(on, null, enabled = enabled)
    }
}
