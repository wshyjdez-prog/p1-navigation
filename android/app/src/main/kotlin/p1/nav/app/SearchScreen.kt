package p1.nav.app

import androidx.activity.compose.BackHandler
import androidx.annotation.DrawableRes
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay
import p1.nav.core.ApiException
import p1.nav.core.Favorite
import p1.nav.core.Place
import p1.nav.core.PoiPage
import p1.nav.core.distanceText

private val categories = listOf("停车场", "加油站", "充电站", "餐厅", "超市", "医院", "厕所", "银行")

/** 搜索地点。没有输入时显示收藏。 */
@Composable
fun SearchScreen(
    favorites: List<Favorite>, canSetStart: Boolean, search: suspend (query: String?, category: String?) -> PoiPage,
    setStart: (Place) -> Unit, setDestination: (Place) -> Unit, close: () -> Unit,
) {
    val c = LocalP1Colors.current
    var text by rememberSaveable { mutableStateOf("") }
    var category by rememberSaveable { mutableStateOf<String?>(null) }
    var busy by remember { mutableStateOf(false) }
    var page by remember { mutableStateOf<PoiPage?>(null) }
    var problem by remember { mutableStateOf<String?>(null) }
    val focus = remember { FocusRequester() }
    val keyboard = LocalSoftwareKeyboardController.current
    BackHandler(onBack = close)
    LaunchedEffect(Unit) { focus.requestFocus() }
    // 输入停顿后再搜索；新的输入会取消上一次请求。
    LaunchedEffect(text, category) {
        val query = text.trim().take(100)
        page = null
        problem = null
        busy = query.isNotEmpty() || category != null
        if (!busy) return@LaunchedEffect
        if (category == null) delay(400)
        try {
            page = search(query.ifEmpty { null }.takeIf { category == null }, category)
        } catch (e: ApiException) {
            problem = e.message
        }
        busy = false
    }
    val use: (Place, Boolean) -> Unit = { place, start ->
        keyboard?.hide()
        if (start) setStart(place) else setDestination(place)
        close()
    }
    Column(Modifier.fillMaxSize().background(c.canvas).safeDrawingPadding()) {
        Row(
            Modifier.padding(start = 12.dp, end = 12.dp, top = 8.dp).fillMaxWidth().heightIn(min = 54.dp).shadow(4.dp, Shapes.pill).background(c.panel, Shapes.pill).border(1.dp, c.panelEdge, Shapes.pill).padding(horizontal = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            PlainIconButton(R.drawable.ic_back, "返回地图", tint = c.text, onClick = close)
            BasicTextField(
                text, { text = it; category = null }, Modifier.weight(1f).heightIn(min = 48.dp).focusRequester(focus).semantics { contentDescription = "搜索地点" },
                singleLine = true, textStyle = Type.label.copy(color = c.text, fontWeight = FontWeight.Normal), cursorBrush = SolidColor(c.primary),
                keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search), keyboardActions = KeyboardActions { keyboard?.hide() },
                decorationBox = { field ->
                    Box(Modifier.padding(horizontal = 4.dp), Alignment.CenterStart) {
                        if (text.isEmpty()) Text("搜索地点或输入目的地", color = c.secondary, style = Type.label.copy(fontWeight = FontWeight.Normal), maxLines = 1)
                        field()
                    }
                },
            )
            if (text.isNotEmpty()) PlainIconButton(R.drawable.ic_close, "清空") { text = "" }
        }
        Row(Modifier.horizontalScroll(rememberScrollState()).padding(horizontal = 12.dp, vertical = 6.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            for (name in categories) Choice(name, category == name, icon = placeIcon(name)) { category = if (category == name) null else name; text = ""; keyboard?.hide() }
        }
        val found = page
        when {
            busy -> Row(Modifier.padding(24.dp), verticalAlignment = Alignment.CenterVertically) {
                CircularProgressIndicator(Modifier.size(20.dp), strokeWidth = 2.dp)
                Text("正在搜索…", Modifier.padding(start = 12.dp), c.text, style = Type.body)
            }
            problem != null -> EmptyState(R.drawable.ic_info, "搜索失败", problem.orEmpty())
            found != null && found.pois.isEmpty() -> EmptyState(R.drawable.ic_search, "没有找到", "可以换个名称或类别")
            found != null -> LazyColumn(contentPadding = PaddingValues(horizontal = 12.dp, vertical = 4.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                items(found.pois, key = { it.id }) { poi ->
                    val detail = listOfNotNull(poi.kindLabel.ifEmpty { null }, poi.distanceMeters?.let(::distanceText)).joinToString(" · ")
                    PlaceRow(Place(poi.name, poi.at, poi.kindLabel), placeIcon(poi.kindLabel), detail, canSetStart, use)
                }
                if (found.truncated) item { Text("只显示最近的 ${found.pois.size} 个，可以输入更完整的名称", Modifier.padding(12.dp), c.secondary, style = Type.caption) }
            }
            favorites.isNotEmpty() -> LazyColumn(contentPadding = PaddingValues(horizontal = 12.dp, vertical = 4.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                items(favorites, key = { it.name }) { PlaceRow(Place(it.name, it.at, "收藏"), R.drawable.ic_star, "收藏", canSetStart, use) }
            }
            else -> EmptyState(R.drawable.ic_search, "想去哪里？", "输入名称，或选择上面的类别。收藏的地点也会显示在这里。")
        }
    }
}

/** 点整行就去这里。 */
@Composable
private fun PlaceRow(place: Place, @DrawableRes icon: Int, detail: String, canSetStart: Boolean, use: (Place, Boolean) -> Unit) {
    val c = LocalP1Colors.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 68.dp).clip(Shapes.sheet).background(c.surface).border(1.dp, c.border, Shapes.sheet).clickable(role = Role.Button) { use(place, false) }.padding(start = 12.dp, end = 10.dp, top = 8.dp, bottom = 8.dp),
        Arrangement.spacedBy(8.dp), Alignment.CenterVertically,
    ) {
        if (!largeText()) PlaceIcon(icon)
        Column(Modifier.weight(1f).padding(start = 4.dp)) {
            Text(place.name, color = c.text, style = Type.label, maxLines = 2, overflow = TextOverflow.Ellipsis)
            Text(detail, color = c.secondary, style = Type.caption)
        }
        if (canSetStart) SecondaryButton("起点") { use(place, true) }
        PrimaryButton("去这里", height = 48.dp) { use(place, false) }
    }
}
