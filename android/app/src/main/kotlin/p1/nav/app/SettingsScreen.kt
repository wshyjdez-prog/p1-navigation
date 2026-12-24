package p1.nav.app

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import p1.nav.core.Favorite
import p1.nav.core.Link
import p1.nav.core.NavigatorState
import p1.nav.core.ServerAddress
import p1.nav.core.Settings

data class SettingsActions(
    val connect: (address: String, token: String) -> Unit,
    val openDataset: (String) -> Unit,
    val setGuidance: (Boolean) -> Unit,
    val setSimulate: (Boolean) -> Unit,
    val setDark: (Boolean) -> Unit,
    val removeFavorite: (Favorite) -> Unit,
    val close: () -> Unit,
)

@Composable
fun SettingsScreen(state: NavigatorState, settings: Settings, speechProblem: String?, version: String, actions: SettingsActions) {
    val c = LocalP1Colors.current
    BackHandler(onBack = actions.close)
    Column(Modifier.fillMaxSize().background(c.canvas).safeDrawingPadding()) {
        Row(Modifier.padding(4.dp), verticalAlignment = Alignment.CenterVertically) {
            PlainIconButton(R.drawable.ic_back, "返回地图", onClick = actions.close)
            Text("设置", color = c.text, style = Type.pageTitle)
        }
        Column(Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 16.dp).padding(bottom = 24.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
            Server(state, settings, actions)
            Cities(state, actions)
            P1Card {
                Text("导航与播报", style = Type.sectionTitle)
                SwitchRow("语音播报", "关闭后仍显示文字提示", settings.guidance, onChange = actions.setGuidance)
                if (speechProblem != null) Text(speechProblem, color = c.warning, style = Type.caption)
                SwitchRow("模拟行驶", "不使用真实定位，沿路线自动行驶，用于演示", settings.simulate, enabled = state.drive == null, onChange = actions.setSimulate)
                SwitchRow("深色主题", "同时切换界面和地图", settings.dark, onChange = actions.setDark)
            }
            Favorites(settings.favorites, actions.removeFavorite)
            P1Card {
                Text("关于", style = Type.sectionTitle)
                Text("P1 在线导航 $version", Modifier.padding(top = 8.dp), style = Type.body)
                Text(
                    "地图数据：© OpenStreetMap contributors（ODbL）。\n开源组件：MapLibre（BSD 2-Clause）、Vosk、OkHttp、Kotlin、Jetpack Compose、JNA（Apache-2.0）。\n" +
                        "录音只在手机上识别，不保存、不上传。规划、导航和查找地点时，会把起终点、当前位置和说出的文字发给上面设置的服务器；服务器不保存。收藏只存在这台手机上。",
                    Modifier.padding(top = 8.dp), c.textSecondary, style = Type.caption,
                )
            }
        }
    }
}

@Composable
private fun Server(state: NavigatorState, settings: Settings, actions: SettingsActions) = P1Card {
    val c = LocalP1Colors.current
    var address by rememberSaveable { mutableStateOf(settings.address) }
    var token by remember { mutableStateOf(settings.token) } // 令牌不写入界面的保存状态
    val problem = remember(address) { runCatching { ServerAddress.parse(address) }.exceptionOrNull()?.message }
    Text("服务器", style = Type.sectionTitle)
    OutlinedTextField(
        address, { address = it }, Modifier.fillMaxWidth().padding(top = 8.dp), label = { Text("地址") }, isError = problem != null, singleLine = true, shape = Radius.control,
        supportingText = { Text(problem ?: "通过调试通道连接时用默认地址；其他情况填写 https:// 开头的地址") }, keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri, autoCorrectEnabled = false),
    )
    OutlinedTextField(
        token, { token = it }, Modifier.fillMaxWidth().padding(top = 4.dp), label = { Text("访问令牌（服务器没有设置时留空）") }, singleLine = true, shape = Radius.control,
        visualTransformation = PasswordVisualTransformation(), keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password, autoCorrectEnabled = false),
    )
    when (val link = state.link) {
        Link.Connecting -> Text("正在连接…", Modifier.padding(vertical = 8.dp), c.info, style = Type.body)
        Link.Online -> Text("已连接", Modifier.padding(vertical = 8.dp), c.textSecondary, style = Type.body)
        is Link.Failed -> Text(link.reason, Modifier.padding(vertical = 8.dp), c.error, style = Type.body)
    }
    PrimaryButton("保存并连接", Modifier.fillMaxWidth(), enabled = problem == null && state.link != Link.Connecting) { actions.connect(address.trim(), token.trim()) }
}

@Composable
private fun Cities(state: NavigatorState, actions: SettingsActions) = P1Card {
    val c = LocalP1Colors.current
    Text("城市", style = Type.sectionTitle)
    if (state.datasets.isEmpty()) Text("连接服务器后显示可用的城市", Modifier.padding(top = 8.dp), c.textSecondary, style = Type.body)
    for (d in state.datasets) {
        val selected = d.id == state.dataset?.id
        Row(Modifier.fillMaxWidth().heightIn(min = 56.dp).selectable(selected, role = Role.RadioButton) { actions.openDataset(d.id) }, verticalAlignment = Alignment.CenterVertically) {
            RadioButton(selected, null)
            Column(Modifier.padding(start = 12.dp)) {
                Text(d.name, style = Type.label)
                Text("版本 ${d.version}", color = c.textSecondary, style = Type.caption)
            }
        }
    }
}

@Composable
private fun Favorites(favorites: List<Favorite>, remove: (Favorite) -> Unit) = P1Card {
    val c = LocalP1Colors.current
    var asking by remember { mutableStateOf<Favorite?>(null) }
    Text("收藏", style = Type.sectionTitle)
    if (favorites.isEmpty()) Text("长按地图，或说“把这里收藏为公司”", Modifier.padding(top = 8.dp), c.textSecondary, style = Type.body)
    for (f in favorites) Row(verticalAlignment = Alignment.CenterVertically) {
        Text(if (asking == f) "删除“${f.name}”？" else f.name, Modifier.weight(1f), style = Type.label)
        if (asking == f) {
            SecondaryButton("取消", Modifier.padding(end = 8.dp)) { asking = null }
            SecondaryButton("删除", danger = true) { asking = null; remove(f) }
        } else PlainIconButton(R.drawable.ic_delete, "删除收藏 ${f.name}") { asking = f }
    }
}
