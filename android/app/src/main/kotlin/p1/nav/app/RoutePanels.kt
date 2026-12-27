package p1.nav.app

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import p1.nav.core.Favorite
import p1.nav.core.Navigator
import p1.nav.core.NavigatorState
import p1.nav.core.Place
import p1.nav.core.Route
import p1.nav.core.RouteChoice
import p1.nav.core.RouteModes
import p1.nav.core.Settings
import p1.nav.core.distanceMeters
import p1.nav.core.distanceText
import p1.nav.core.durationText
import p1.nav.core.mainRoads
import p1.nav.core.routeChoices
import p1.nav.core.turnCount

/** 当前阶段的面板；浏览和行驶时没有。[low] 表示屏幕高度小（手机横屏）。 */
@Composable
internal fun ColumnScope.StagePanel(state: NavigatorState, settings: Settings, navigator: Navigator, actions: MapActions, low: Boolean = false) {
    // 有问题要回答时，先让出位置。
    if (state.question != null && largeText()) return
    when (state.stage) {
        Stage.PLACE -> PlacePanel(state, settings, navigator, actions)
        Stage.ROUTE -> RoutePanel(state, settings, navigator, actions, low)
        Stage.ARRIVED -> Panel(Modifier.fillMaxWidth()) {
            Row(Modifier.padding(bottom = 14.dp), verticalAlignment = Alignment.CenterVertically) {
                PlaceIcon(R.drawable.ic_arrive)
                Column(Modifier.padding(start = 12.dp)) {
                    Text("已到达目的地", style = Type.place)
                    Text(state.destination?.name.orEmpty(), color = LocalP1Colors.current.secondary, style = Type.body)
                }
            }
            PrimaryButton("完成", Modifier.fillMaxWidth(), onClick = navigator::clearRoute)
        }
        Stage.BROWSE, Stage.DRIVE -> Unit
    }
}

/** 数字大、单位小。 */
internal fun measured(text: String, unit: TextUnit, color: Color = Color.Unspecified) = buildAnnotatedString {
    for (part in Regex("[0-9.:]+|[^0-9.:]+").findAll(text)) {
        val number = part.value[0].isDigit()
        if (number) append(part.value) else withStyle(SpanStyle(fontSize = unit, color = color)) { append(part.value) }
    }
}

// ---- 选好一个地点 ----

@Composable
private fun ColumnScope.PlacePanel(state: NavigatorState, settings: Settings, navigator: Navigator, actions: MapActions) = Panel(Modifier.fillMaxWidth().weight(1f, fill = false)) {
    val c = LocalP1Colors.current
    val destination = state.destination
    val place = destination ?: state.start ?: return@Panel
    val ink = if (destination != null) PinColor else c.primary
    // 屏幕放不下时上面的内容可以滚动，按钮始终完整。
    Column(Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState())) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.size(30.dp).background(ink.copy(alpha = 0.14f), Shapes.pill), Alignment.Center) { Icon(painterResource(if (destination != null) R.drawable.ic_arrive else R.drawable.ic_route), null, Modifier.size(18.dp), ink) }
            Text(if (destination != null) "目的地" else "起点", Modifier.weight(1f).padding(start = 10.dp), c.secondary, style = Type.body)
            StarButton(place, settings.favorites, navigator)
            PlainIconButton(R.drawable.ic_close, "清除起终点和路线", Modifier.offset(x = 8.dp), onClick = navigator::clearRoute)
        }
        Text(place.name, style = Type.place, maxLines = 2, overflow = TextOverflow.Ellipsis)
        val away = state.here?.let { "距我的位置 ${distanceText(distanceMeters(it.at, place.at))}" }
        val about = listOfNotNull(place.detail.ifEmpty { null }, away.takeIf { !place.isHere })
        if (about.isNotEmpty()) Text(about.joinToString(" · "), Modifier.padding(top = 2.dp), c.secondary, style = Type.body)
        HorizontalDivider(Modifier.padding(vertical = 12.dp), color = c.border)
        Text(if (destination != null) "选择从哪里出发，也可以长按地图选择起点" else "接下来选择终点，也可以长按地图", Modifier.padding(bottom = 10.dp), c.secondary, style = Type.caption)
    }
    if (destination != null) PrimaryButton(if (state.locating) "正在定位…" else "从我的位置出发", Modifier.fillMaxWidth(), enabled = !state.locating, icon = R.drawable.ic_locate, onClick = actions.locate)
    else PrimaryButton("搜索目的地", Modifier.fillMaxWidth(), icon = R.drawable.ic_search, onClick = actions.openSearch)
}

@Composable
private fun StarButton(place: Place, favorites: List<Favorite>, navigator: Navigator) {
    val c = LocalP1Colors.current
    val saved = favorites.firstOrNull { it.at == place.at }
    PlainIconButton(if (saved != null) R.drawable.ic_star_filled else R.drawable.ic_star, if (saved != null) "取消收藏" else "收藏", tint = if (saved != null) c.primary else c.text) {
        if (saved != null) navigator.removeFavorite(saved) else {
            navigator.addFavorite(place.name.take(40), place.at)
            navigator.notify("已收藏为${place.name.take(40)}")
        }
    }
}

// ---- 路线方案 ----

@Composable
private fun ColumnScope.RoutePanel(state: NavigatorState, settings: Settings, navigator: Navigator, actions: MapActions, low: Boolean) = Panel(Modifier.fillMaxWidth().weight(1f, fill = false)) {
    val c = LocalP1Colors.current
    val source: @Composable (Modifier) -> Unit = { modifier -> Switcher(listOf("真实定位", "模拟行驶"), if (settings.simulate) 1 else 0, modifier) { navigator.setSimulate(it == 1) } }
    val clear: @Composable () -> Unit = { PlainIconButton(R.drawable.ic_close, "清除起终点和路线", Modifier.offset(x = 8.dp), onClick = navigator::clearRoute) }
    // 屏幕放不下时上面的内容可以滚动，“开始导航”始终看得到。
    Column(Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState())) {
        if (!low) Row(verticalAlignment = Alignment.CenterVertically) {
            Text("路线方案", Modifier.weight(1f), style = Type.cardTitle)
            if (!largeText()) source(Modifier)
            clear()
        }
        if (largeText() && !low) source(Modifier)
        Row(Modifier.padding(vertical = 4.dp).height(IntrinsicSize.Min), verticalAlignment = Alignment.CenterVertically) {
            EndMarks(Modifier.width(14.dp).fillMaxHeight())
            Column(Modifier.weight(1f).padding(start = 12.dp)) {
                for (place in listOf(state.start, state.destination)) Text(place?.name.orEmpty(), Modifier.padding(vertical = 5.dp), style = Type.label, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            PlainIconButton(R.drawable.ic_swap, "交换起点和终点", Modifier.offset(x = 8.dp), onClick = navigator::swapEnds)
            if (low) clear()
        }
        HorizontalDivider(Modifier.padding(top = 6.dp), color = c.border)
        val route = state.route
        when {
            state.planning -> Row(Modifier.heightIn(min = 72.dp), verticalAlignment = Alignment.CenterVertically) {
                CircularProgressIndicator(Modifier.size(22.dp), strokeWidth = 2.dp)
                Text("正在规划路线…", Modifier.padding(start = 12.dp), style = Type.body)
            }
            route == null -> Retry(state, settings, navigator)
            else -> Routes(state, route, settings, navigator)
        }
    }
    if (state.route != null) Row(Modifier.padding(top = 12.dp), Arrangement.spacedBy(10.dp), Alignment.CenterVertically) {
        if (low) source(Modifier)
        PrimaryButton(if (settings.simulate) "开始模拟行驶" else "开始导航", Modifier.weight(1f), icon = R.drawable.ic_vehicle.takeIf { !low }, onClick = actions.startDrive)
    }
    else if (!state.planning) SecondaryButton("重新规划", Modifier.fillMaxWidth().padding(top = 12.dp)) { navigator.plan() }
}

/** 没有规划出来：可以换一种路线再试。 */
@Composable
private fun Retry(state: NavigatorState, settings: Settings, navigator: Navigator) {
    Text("没有规划出路线，可以换一种路线或换个地点再试", Modifier.padding(top = 12.dp, bottom = 4.dp), LocalP1Colors.current.secondary, style = Type.body)
    val wanted = RouteModes.usable(settings.routeMode, state.dataset)
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        for ((mode, title) in RouteModes.titles) if (mode in state.dataset?.routeModes.orEmpty()) Choice(title, mode == wanted) { navigator.setRouteMode(mode) }
    }
}

@Composable
private fun Routes(state: NavigatorState, route: Route, settings: Settings, navigator: Navigator) {
    val c = LocalP1Colors.current
    val choices = routeChoices(state.routes + (route.mode to route))
    val chosen = choices.first { route.mode in it.modes }
    BoxWithConstraints(Modifier.padding(top = 4.dp)) {
        // 走得下就平分宽度（合并的卡片宽一些），否则左右滑动。
        val least = 104.dp * LocalDensity.current.fontScale
        val shares = choices.map { if (it.modes.size > 1) 1.4f else 1f }
        val unit = (maxWidth - 8.dp * (choices.size - 1)) / shares.sum()
        val fits = unit >= least
        val scroll = rememberScrollState()
        // 选中的卡片要看得到。
        val index = choices.indexOf(chosen)
        val from = with(LocalDensity.current) { (least * shares.take(index).sum() + 8.dp * index).roundToPx() }
        val to = with(LocalDensity.current) { (least * shares.take(index + 1).sum() + 8.dp * index).roundToPx() }
        LaunchedEffect(index, shares, scroll.viewportSize, scroll.maxValue) {
            if (!fits && scroll.viewportSize > 0) if (from < scroll.value) scroll.scrollTo(from) else if (to > scroll.value + scroll.viewportSize) scroll.scrollTo(to - scroll.viewportSize)
        }
        Row(Modifier.then(if (fits) Modifier else Modifier.horizontalScroll(scroll)).height(IntrinsicSize.Max).padding(top = 9.dp), Arrangement.spacedBy(8.dp)) {
            choices.forEachIndexed { i, choice ->
                RouteCard(choice, choice === chosen, recommended = i == 0 && choices.size > 1, Modifier.width((if (fits) unit else least) * shares[i]).fillMaxHeight()) {
                    // 合并的卡片保留已经选中的模式。
                    if (choice !== chosen) navigator.setRouteMode(choice.modes.first())
                }
            }
        }
    }
    val about = listOfNotNull(route.mainRoads().ifEmpty { null }?.joinToString(" · "), route.turnCount.takeIf { route.maneuvers.isNotEmpty() }?.let { "转向 $it 次" })
    if (about.isNotEmpty()) Text(about.joinToString("，"), Modifier.padding(top = 10.dp), c.text, style = Type.body, maxLines = 2, overflow = TextOverflow.Ellipsis)
    Row(Modifier.padding(top = if (about.isEmpty()) 10.dp else 2.dp), verticalAlignment = Alignment.CenterVertically) {
        if (state.comparing) CircularProgressIndicator(Modifier.padding(end = 8.dp).size(14.dp), strokeWidth = 1.5.dp)
        val note = if (route.estimatedSeconds == null) "没有时间估算" else "时间按限速估算，不含等红绿灯和实时路况"
        Text(if (state.comparing) "正在比较其他路线…" else note, color = c.secondary, style = Type.caption)
    }
    // 新版服务端、但这张地图没有红绿灯数据。
    state.dataset?.routeModes?.let { if (RouteModes.FASTEST in it && RouteModes.FEWER_SIGNALS !in it) Text("这张地图没有红绿灯数据，不能规划“少红绿灯”", color = c.secondary, style = Type.caption) }
    for (w in route.warnings) Tag(w.message, c.warning, c.warningBg, Modifier.padding(top = 6.dp))
}

/** 一条路线：名称、时间、距离、红绿灯数。颜色与地图上的线相同。 */
@Composable
private fun RouteCard(choice: RouteChoice, selected: Boolean, recommended: Boolean, modifier: Modifier, choose: () -> Unit) {
    val c = LocalP1Colors.current
    val route = choice.route
    val colour = c.route(choice.modes.first())
    val seconds = route.estimatedSeconds
    val lights = route.signalJunctions?.let { "红绿灯 $it 个" }
    val spoken = listOfNotNull(choice.title, "推荐".takeIf { recommended }, seconds?.let { "约 ${durationText(it)}" }, distanceText(route.distanceMeters), lights).joinToString("，")
    Box(modifier) {
        Column(
            Modifier.fillMaxWidth().fillMaxHeight().clip(Shapes.tile).background(if (selected) colour.copy(alpha = if (c.dark) 0.2f else 0.11f) else c.raised)
                .border(if (selected) 2.dp else 1.dp, if (selected) colour else c.border, Shapes.tile)
                .selectable(selected, role = Role.RadioButton, onClick = choose).semantics { contentDescription = spoken }.padding(start = 11.dp, end = 6.dp, top = 11.dp, bottom = 9.dp),
        ) {
            Text(choice.title, color = colour, style = Type.label.copy(fontSize = 13.sp, lineHeight = 18.sp))
            val long = seconds != null && seconds >= 3570
            if (seconds != null) Text(measured(durationText(seconds).replace(" 小时 ", "小时").replace(" 分钟", if (long) "分" else " 分钟"), 12.sp), Modifier.padding(top = 2.dp), c.text, style = if (long) Type.turn.copy(fontSize = 17.sp, lineHeight = 28.sp) else Type.number, maxLines = 1)
            Text(distanceText(route.distanceMeters), color = c.text, style = Type.body, maxLines = 1)
            if (lights != null) Text(lights, color = c.secondary, style = Type.caption, maxLines = 1)
        }
        if (recommended) Text("推荐", Modifier.offset(x = 10.dp, y = (-8).dp).background(colour, Shapes.pill).padding(horizontal = 6.dp).decorative(), if (c.dark) c.onPrimary else Color.White, style = Type.nav.copy(fontSize = 10.sp))
    }
}
