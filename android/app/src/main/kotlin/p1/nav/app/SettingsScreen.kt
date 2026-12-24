package p1.nav.app

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.displayCutoutPadding
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.HorizontalDivider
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
    val close: () -> Unit,
)

/** 放在底部导航栏之上。 */
@Composable
fun ColumnScope.SettingsScreen(state: NavigatorState, settings: Settings, speechProblem: String?, version: String, actions: SettingsActions) {
    val c = LocalP1Colors.current
    BackHandler(onBack = actions.close)
    Column(Modifier.weight(1f).fillMaxSize().background(c.canvas).pageInsets()) {
        PageHeader("设置", "服务器、城市、导航与播报", settings.dark, actions.setDark)
        Column(Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 16.dp).padding(bottom = 16.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
            Cities(state, actions)
            P1Card {
                CardTitle("导航与播报", R.drawable.ic_vehicle)
                SwitchRow("语音播报", "关闭后仍显示文字提示", settings.guidance, onChange = actions.setGuidance)
                if (speechProblem != null) Tag(speechProblem, c.warning, c.warningBg, Modifier.padding(bottom = 6.dp))
                HorizontalDivider(color = c.border)
                SwitchRow("模拟行驶", "不使用真实定位，沿路线自动行驶，用于演示", settings.simulate, enabled = state.drive == null, onChange = actions.setSimulate)
                HorizontalDivider(color = c.border)
                SwitchRow("深色主题", "同时切换界面和地图", settings.dark, onChange = actions.setDark)
            }
            Server(state, settings, actions)
            P1Card {
                CardTitle("关于", R.drawable.ic_info, "P1 在线导航 $version")
                Text(
                    "地图数据：© OpenStreetMap contributors（ODbL）。\n开源组件：MapLibre（BSD 2-Clause）、Vosk、OkHttp、Kotlin、Jetpack Compose、JNA（Apache-2.0）。\n" +
                        "录音只在手机上识别，不保存、不上传。规划、导航和查找地点时，会把起终点、当前位置和说出的文字发给上面设置的服务器；服务器不保存。收藏只存在这台手机上。",
                    color = c.secondary, style = Type.caption,
                )
            }
        }
    }
}

/** 页面内容避开状态栏和刘海；底部由导航栏处理。 */
@Composable
internal fun Modifier.pageInsets() = statusBarsPadding().displayCutoutPadding().imePadding()

@Composable
private fun Server(state: NavigatorState, settings: Settings, actions: SettingsActions) = P1Card {
    val c = LocalP1Colors.current
    var address by rememberSaveable { mutableStateOf(settings.address) }
    var token by remember { mutableStateOf(settings.token) } // 令牌不写入界面的保存状态
    val problem = remember(address) { runCatching { ServerAddress.parse(address) }.exceptionOrNull()?.message }
    val (status, ink) = when (val link = state.link) {
        Link.Connecting -> "正在连接…" to c.primary
        Link.Online -> "已连接" to c.success
        is Link.Failed -> link.reason to c.error
    }
    CardTitle("服务器", R.drawable.ic_server)
    OutlinedTextField(
        address, { address = it }, Modifier.fillMaxWidth(), label = { Text("地址") }, isError = problem != null, singleLine = true, shape = Cut.field,
        supportingText = { Text(problem ?: "通过调试通道连接时用默认地址；其他情况填写 https:// 开头的地址") }, keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri, autoCorrectEnabled = false),
    )
    OutlinedTextField(
        token, { token = it }, Modifier.fillMaxWidth().padding(top = 4.dp), label = { Text("访问令牌（服务器没有设置时留空）") }, singleLine = true, shape = Cut.field,
        visualTransformation = PasswordVisualTransformation(), keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password, autoCorrectEnabled = false),
    )
    Text(status, Modifier.padding(vertical = 10.dp), ink, style = Type.body)
    PrimaryButton("保存并连接", Modifier.fillMaxWidth(), enabled = problem == null && state.link != Link.Connecting) { actions.connect(address.trim(), token.trim()) }
}

@Composable
private fun Cities(state: NavigatorState, actions: SettingsActions) = P1Card {
    val c = LocalP1Colors.current
    CardTitle("城市", R.drawable.ic_map)
    if (state.datasets.isEmpty()) Text("连接服务器后显示可用的城市", color = c.secondary, style = Type.body)
    for (d in state.datasets) {
        val selected = d.id == state.dataset?.id
        Row(Modifier.fillMaxWidth().heightIn(min = 56.dp).selectable(selected, role = Role.RadioButton) { actions.openDataset(d.id) }, verticalAlignment = Alignment.CenterVertically) {
            RadioButton(selected, null)
            Column(Modifier.weight(1f).padding(start = 12.dp)) {
                Text(d.name, style = Type.label)
                Text("版本 ${d.version}", color = c.secondary, style = Type.caption)
            }
            if (selected) Tag("正在使用", c.success, c.successBg)
        }
    }
}
