package p1.nav.app

import androidx.annotation.DrawableRes
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.toggleable
import androidx.compose.material3.Icon
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.minimumInteractiveComponentSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp

/** 系统字号放大时，按钮去掉图标、收窄边距，保证文字完整。 */
@Composable
fun largeText() = LocalDensity.current.fontScale > 1.25f

// ---- 面板 ----

/** 地图上的浅色浮层，用于选择和阅读。 */
@Composable
fun Panel(modifier: Modifier = Modifier, padding: Dp = 16.dp, shape: Shape = Shapes.sheet, content: @Composable ColumnScope.() -> Unit) {
    val c = LocalP1Colors.current
    Column(modifier.lifted(8.dp, shape).background(c.panel, shape).border(1.dp, c.panelEdge, shape).padding(padding)) {
        CompositionLocalProvider(LocalContentColor provides c.text) { content() }
    }
}

/** 地图上的深色浮层，用于转向和播报。 */
@Composable
fun ChromePanel(modifier: Modifier = Modifier, padding: Dp = 12.dp, shape: Shape = Shapes.sheet, content: @Composable ColumnScope.() -> Unit) {
    Column(modifier.lifted(8.dp, shape).background(Chrome.fill, shape).border(1.dp, Chrome.edge, shape).padding(padding)) {
        CompositionLocalProvider(LocalContentColor provides Chrome.text) { content() }
    }
}

/** 页面里的卡片。 */
@Composable
fun P1Card(modifier: Modifier = Modifier, content: @Composable ColumnScope.() -> Unit) {
    val c = LocalP1Colors.current
    Column(modifier.fillMaxWidth().background(c.surface, Shapes.sheet).border(1.dp, c.border, Shapes.sheet).padding(16.dp)) {
        CompositionLocalProvider(LocalContentColor provides c.text) { content() }
    }
}

@Composable
fun CardTitle(text: String, @DrawableRes icon: Int, detail: String? = null) {
    val c = LocalP1Colors.current
    Row(Modifier.padding(bottom = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Icon(painterResource(icon), null, Modifier.size(22.dp), c.primary)
        Text(text, Modifier.padding(start = 10.dp).semantics { heading() }, c.text, style = Type.cardTitle)
        if (detail != null) Text(detail, Modifier.weight(1f).padding(start = 8.dp), c.secondary, style = Type.caption, textAlign = TextAlign.End)
    }
}

// ---- 按钮 ----

private val rim = Brush.verticalGradient(0f to Color.White.copy(alpha = 0.5f), 0.5f to Color.Transparent)

/** 每个区域最多一个。 */
@Composable
fun PrimaryButton(text: String, modifier: Modifier = Modifier, enabled: Boolean = true, @DrawableRes icon: Int? = null, height: Dp = 50.dp, onClick: () -> Unit) {
    val c = LocalP1Colors.current
    // 投影和上缘的亮边让它突出。
    val fill = if (enabled) Modifier.lifted(5.dp, Shapes.button).background(Chrome.action).border(1.dp, rim, Shapes.button) else Modifier.clip(Shapes.button).background(c.control.copy(alpha = 0.22f))
    ButtonBody(text, icon, if (enabled) Chrome.onAction else c.disabled, modifier.heightIn(min = height).then(fill).clickable(enabled, role = Role.Button, onClick = onClick))
}

@Composable
fun SecondaryButton(text: String, modifier: Modifier = Modifier, enabled: Boolean = true, danger: Boolean = false, @DrawableRes icon: Int? = null, onClick: () -> Unit) {
    val c = LocalP1Colors.current
    val tint = if (danger) c.error else c.primary
    // 由底色渐变到一点主色，危险操作渐变到淡红。
    val fill = Brush.verticalGradient(listOf(c.raised, if (danger) c.errorBg else lerp(c.raised, tint, 0.1f)))
    ButtonBody(
        text, icon, if (!enabled) c.disabled else if (danger) c.error else c.text,
        modifier.heightIn(min = 48.dp).clip(Shapes.button).background(if (enabled) fill else SolidColor(c.surface)).border(1.dp, if (!enabled) c.border else if (danger) tint.copy(alpha = 0.6f) else c.control, Shapes.button)
            .clickable(enabled, role = Role.Button, onClick = onClick),
        if (enabled) tint else c.disabled,
    )
}

/** 深色条上的按钮。 */
@Composable
fun ChromeButton(text: String, modifier: Modifier = Modifier, onClick: () -> Unit) = ButtonBody(
    text, null, Chrome.text,
    modifier.heightIn(min = 48.dp).clip(Shapes.button).background(Chrome.glass).border(1.dp, Chrome.accent.copy(alpha = 0.55f), Shapes.button).clickable(role = Role.Button, onClick = onClick),
)

@Composable
private fun ButtonBody(text: String, @DrawableRes icon: Int?, ink: Color, modifier: Modifier, tint: Color = ink) = Row(
    modifier.padding(horizontal = if (largeText()) 8.dp else 16.dp, vertical = 6.dp), Arrangement.Center, Alignment.CenterVertically,
) {
    if (icon != null && !largeText()) {
        Icon(painterResource(icon), null, Modifier.size(20.dp), tint)
        Spacer(Modifier.width(10.dp))
    }
    Text(text, color = ink, style = Type.label, maxLines = 1, overflow = TextOverflow.Ellipsis)
}

/** 地图右侧的圆形工具按钮。[on] 不为 null 时是开关；[available] 为 false 时仍可点，用来说明原因。 */
@Composable
fun ToolButton(@DrawableRes icon: Int, name: String, modifier: Modifier = Modifier, on: Boolean? = null, available: Boolean = true, onClick: () -> Unit) {
    val c = LocalP1Colors.current
    val shape = modifier.size(50.dp).lifted(6.dp, Shapes.pill).then(if (on == true) Modifier.background(Chrome.action, Shapes.pill) else Modifier.background(c.panel, Shapes.pill)).border(1.dp, c.panelEdge, Shapes.pill).clip(Shapes.pill)
    Box(if (on == null) shape.clickable(role = Role.Button, onClick = onClick) else shape.toggleable(on, role = Role.Switch) { onClick() }, Alignment.Center) {
        Icon(painterResource(icon), name, Modifier.size(24.dp), if (on == true) Chrome.onAction else if (available) c.primary else c.disabled)
    }
}

@Composable
fun PlainIconButton(@DrawableRes icon: Int, name: String, modifier: Modifier = Modifier, tint: Color = LocalP1Colors.current.secondary, onClick: () -> Unit) {
    Box(modifier.size(48.dp).clip(Shapes.pill).clickable(role = Role.Button, onClick = onClick), Alignment.Center) { Icon(painterResource(icon), name, Modifier.size(22.dp), tint) }
}

/** 可以选中的小标签，例如搜索类别。 */
@Composable
fun Choice(text: String, selected: Boolean, modifier: Modifier = Modifier, @DrawableRes icon: Int? = null, onClick: () -> Unit) {
    val c = LocalP1Colors.current
    val ink = if (selected) c.primary else c.text
    Row(
        modifier.minimumInteractiveComponentSize().heightIn(min = 38.dp).clip(Shapes.pill).background(if (selected) c.selected else c.raised)
            .border(if (selected) 1.5.dp else 1.dp, if (selected) c.primary else c.control, Shapes.pill).selectable(selected, role = Role.RadioButton, onClick = onClick).padding(horizontal = 14.dp, vertical = 6.dp),
        Arrangement.Center, Alignment.CenterVertically,
    ) {
        if (icon != null) Icon(painterResource(icon), null, Modifier.padding(end = 6.dp).size(18.dp), if (selected) c.primary else c.secondary)
        Text(text, color = ink, style = Type.body, maxLines = 1)
    }
}

/** 两个选项里选一个，整行一个外框。 */
@Composable
fun Switcher(options: List<String>, selected: Int, modifier: Modifier = Modifier, onSelect: (Int) -> Unit) {
    val c = LocalP1Colors.current
    Row(modifier.minimumInteractiveComponentSize().height(if (largeText()) 48.dp else 38.dp).clip(Shapes.pill).background(c.raised).border(1.dp, c.control, Shapes.pill).padding(3.dp)) {
        options.forEachIndexed { i, text ->
            Box(
                Modifier.fillMaxHeight().clip(Shapes.pill).background(if (i == selected) c.selected else Color.Transparent).selectable(i == selected, role = Role.RadioButton) { onSelect(i) }.padding(horizontal = 10.dp),
                Alignment.Center,
            ) { Text(text, color = if (i == selected) c.primary else c.secondary, style = Type.body, maxLines = 1) }
        }
    }
}

@Composable
fun Tag(text: String, color: Color, background: Color, modifier: Modifier = Modifier) {
    Text(text, modifier.background(background, Shapes.pill).padding(horizontal = 10.dp, vertical = 3.dp), color, style = Type.caption)
}

/** 整行都能点的开关。 */
@Composable
fun SwitchRow(title: String, on: Boolean, modifier: Modifier = Modifier, enabled: Boolean = true, onChange: (Boolean) -> Unit) {
    val c = LocalP1Colors.current
    Row(modifier.fillMaxWidth().heightIn(min = 56.dp).toggleable(on, enabled = enabled, role = Role.Switch, onValueChange = onChange), verticalAlignment = Alignment.CenterVertically) {
        Text(title, Modifier.weight(1f).padding(end = 12.dp), if (enabled) c.text else c.disabled, style = Type.label)
        Switch(on, null, enabled = enabled, colors = SwitchDefaults.colors(uncheckedTrackColor = c.raised, uncheckedBorderColor = c.control, uncheckedThumbColor = c.control))
    }
}

// ---- 页面框架 ----

enum class Tab(val title: String, @DrawableRes val icon: Int) {
    MAP("地图", R.drawable.ic_map), FAVORITES("收藏", R.drawable.ic_star), SETTINGS("设置", R.drawable.ic_settings)
}

/** 底部导航栏：三个页面和语音助手。选中的页面由底边的灯向上照亮。 */
@Composable
fun NavBar(tab: Tab, listening: Boolean, open: (Tab) -> Unit, listen: () -> Unit) {
    Row(Modifier.fillMaxWidth().background(Chrome.bar).navigationBarsPadding().height(if (largeText()) 72.dp else 62.dp)) {
        for (item in Tab.entries) {
            val on = item == tab
            BarItem(item.title, item.icon, if (on) Chrome.accent else Chrome.muted, if (on) Chrome.text else Chrome.muted, Modifier.weight(1f).selectable(on, role = Role.Tab) { open(item) }.then(if (on) Modifier.navLight(Chrome.accent) else Modifier))
        }
        Box(Modifier.align(Alignment.CenterVertically).size(1.dp, 28.dp).background(Chrome.edge))
        BarItem(
            if (listening) "说完了" else "语音助手", R.drawable.ic_mic, if (listening) Chrome.onAction else Chrome.accent, Chrome.text,
            Modifier.weight(1.1f).clickable(role = Role.Button, onClick = listen).semantics { contentDescription = if (listening) "结束语音输入" else "语音控制" },
            if (listening) Chrome.action else Brush.verticalGradient(listOf(Chrome.active, Chrome.accent.copy(alpha = 0.45f))),
        )
    }
}

/** [mark] 是图标下面的胶囊底，只用于语音助手。 */
@Composable
private fun BarItem(title: String, @DrawableRes icon: Int, tint: Color, ink: Color, modifier: Modifier, mark: Brush? = null) = Box(modifier.fillMaxHeight()) {
    Column(Modifier.align(Alignment.Center), horizontalAlignment = Alignment.CenterHorizontally) {
        Box(Modifier.size(56.dp, 30.dp).then(if (mark != null) Modifier.background(mark, Shapes.pill) else Modifier), Alignment.Center) { Icon(painterResource(icon), null, Modifier.size(22.dp), tint) }
        Text(title, Modifier.padding(top = 2.dp), ink, style = Type.nav, maxLines = 1)
    }
}

/** 地图以外页面的页头：标题、一句说明和明暗切换。 */
@Composable
fun PageHeader(title: String, dark: Boolean, setDark: (Boolean) -> Unit, help: (() -> Unit)? = null) {
    val c = LocalP1Colors.current
    Row(Modifier.fillMaxWidth().padding(start = 16.dp, end = 8.dp, top = 12.dp, bottom = 12.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(title, Modifier.weight(1f).semantics { heading() }, c.text, style = Type.pageTitle)
        if (help != null) PlainIconButton(R.drawable.ic_help, "帮助", tint = c.primary, onClick = help)
        PlainIconButton(if (dark) R.drawable.ic_sun else R.drawable.ic_moon, if (dark) "切换到浅色主题" else "切换到深色主题", tint = c.primary) { setDark(!dark) }
    }
}

/** 没有内容时居中显示的图标和结果。[title] 为空时只显示图标，[name] 供读屏软件使用。 */
@Composable
fun EmptyState(@DrawableRes icon: Int, title: String?, detail: String? = null, name: String? = null) {
    val c = LocalP1Colors.current
    Column(Modifier.fillMaxWidth().padding(horizontal = 32.dp, vertical = 48.dp), horizontalAlignment = Alignment.CenterHorizontally) {
        Box(Modifier.size(68.dp).background(c.selected, Shapes.pill), Alignment.Center) { Icon(painterResource(icon), name, Modifier.size(30.dp), c.primary) }
        if (title != null) Text(title, Modifier.padding(top = 16.dp), c.text, style = Type.cardTitle, textAlign = TextAlign.Center)
        if (detail != null) Text(detail, Modifier.padding(top = 6.dp), c.secondary, style = Type.body, textAlign = TextAlign.Center)
    }
}

/** 地点类别的图标，与桌面端的 placeIcon() 相同。 */
@DrawableRes
fun placeIcon(kind: String): Int = when {
    "停车" in kind -> R.drawable.ic_parking
    "充电" in kind -> R.drawable.ic_charge
    "加油" in kind -> R.drawable.ic_fuel
    "站" in kind || "地铁" in kind || "机场" in kind -> R.drawable.ic_station
    listOf("餐", "饭", "咖啡", "快餐", "酒吧", "美食").any { it in kind } -> R.drawable.ic_food
    listOf("超市", "商店", "便利店", "商场", "市场", "购物").any { it in kind } -> R.drawable.ic_shop
    listOf("医院", "诊所", "药").any { it in kind } -> R.drawable.ic_health
    listOf("学校", "大学", "学院", "幼儿园", "小学", "中学").any { it in kind } -> R.drawable.ic_school
    listOf("厕所", "卫生间").any { it in kind } -> R.drawable.ic_toilet
    listOf("博物馆", "银行", "图书馆", "政府", "剧院", "美术馆", "古迹").any { it in kind } -> R.drawable.ic_museum
    kind == "收藏" -> R.drawable.ic_star
    else -> R.drawable.ic_pin
}

@Composable
fun PlaceIcon(@DrawableRes icon: Int, modifier: Modifier = Modifier) {
    val c = LocalP1Colors.current
    Box(modifier.size(40.dp).background(c.selected, Shapes.pill), Alignment.Center) { Icon(painterResource(icon), null, Modifier.size(22.dp), c.primary) }
}
