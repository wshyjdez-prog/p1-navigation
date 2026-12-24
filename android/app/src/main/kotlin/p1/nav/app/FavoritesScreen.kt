package p1.nav.app

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import p1.nav.core.Favorite
import p1.nav.core.GeoPoint
import p1.nav.core.Place
import p1.nav.core.Settings
import p1.nav.core.distanceMeters
import p1.nav.core.distanceText

data class FavoriteActions(
    val setStart: (Place) -> Unit,
    val setDestination: (Place) -> Unit,
    val remove: (Favorite) -> Unit,
    val setDark: (Boolean) -> Unit,
    val close: () -> Unit,
)

/** 收藏的地点。放在底部导航栏之上。 */
@Composable
fun ColumnScope.FavoritesScreen(settings: Settings, here: GeoPoint?, actions: FavoriteActions) {
    val c = LocalP1Colors.current
    var asking by remember { mutableStateOf<Favorite?>(null) }
    BackHandler(onBack = actions.close)
    Column(Modifier.weight(1f).fillMaxSize().background(c.canvas).pageInsets()) {
        PageHeader("收藏", "只保存在这台手机上", settings.dark, actions.setDark)
        if (settings.favorites.isEmpty()) return@Column EmptyState(R.drawable.ic_star, "还没有收藏", "在地图上长按一个位置，或选好目的地后点星标；也可以说“把这里收藏为公司”")
        LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(start = 16.dp, end = 16.dp, bottom = 16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            items(settings.favorites, key = { it.name }) { f ->
                P1Card {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        PlaceIcon(R.drawable.ic_star)
                        Column(Modifier.weight(1f).padding(start = 12.dp)) {
                            Text(if (asking == f) "删除“${f.name}”？" else f.name, style = Type.cardTitle, maxLines = 2, overflow = TextOverflow.Ellipsis)
                            val detail = if (asking == f) "删除后不能恢复" else here?.let { "距我的位置 ${distanceText(distanceMeters(it, f.at))}" }
                            if (detail != null) Text(detail, color = if (asking == f) c.error else c.secondary, style = Type.caption)
                        }
                        if (asking != f) PlainIconButton(R.drawable.ic_delete, "删除收藏 ${f.name}") { asking = f }
                    }
                    Row(Modifier.fillMaxWidth().padding(top = 12.dp), Arrangement.spacedBy(10.dp)) {
                        if (asking == f) {
                            SecondaryButton("取消", Modifier.weight(1f)) { asking = null }
                            SecondaryButton("删除", Modifier.weight(1f), danger = true) { asking = null; actions.remove(f) }
                        } else {
                            val place = Place(f.name, f.at, "收藏")
                            SecondaryButton("设为起点", Modifier.weight(1f)) { actions.setStart(place) }
                            PrimaryButton("去这里", Modifier.weight(1f), icon = R.drawable.ic_vehicle, height = 48.dp) { actions.setDestination(place) }
                        }
                    }
                }
            }
        }
    }
}
