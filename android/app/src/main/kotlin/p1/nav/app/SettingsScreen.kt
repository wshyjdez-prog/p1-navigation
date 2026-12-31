package p1.nav.app

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.displayCutoutPadding
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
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
    val setTheme: (id: String, dark: Boolean) -> Unit,
    val close: () -> Unit,
)

/** 放在底部导航栏之上。 */
@Composable
fun ColumnScope.SettingsScreen(state: NavigatorState, settings: Settings, speechProblem: String?, version: String, actions: SettingsActions) {
    val c = LocalP1Colors.current
    var helping by rememberSaveable { mutableStateOf(false) }
    BackHandler(onBack = actions.close)
    if (helping) HelpSheet { helping = false }
    Column(Modifier.weight(1f).fillMaxSize().background(c.canvas).pageInsets()) {
        PageHeader("设置", settings.dark, actions.setDark) { helping = true }
        Column(Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 16.dp).padding(bottom = 16.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
            if (state.datasets.isNotEmpty()) Cities(state, actions)
            P1Card {
                CardTitle("导航与播报", R.drawable.ic_vehicle)
                SwitchRow("语音播报", settings.guidance, onChange = actions.setGuidance)
                if (speechProblem != null) Tag(speechProblem, c.warning, c.warningBg, Modifier.padding(bottom = 6.dp))
                HorizontalDivider(color = c.border)
                SwitchRow("模拟行驶", settings.simulate, enabled = state.drive == null, onChange = actions.setSimulate)
            }
            Appearance(settings, actions)
            Server(state, settings, actions)
            P1Card {
                CardTitle("关于", R.drawable.ic_info, "P1 在线导航 $version")
                Text(
                    "地图数据：© OpenStreetMap contributors（ODbL）。\n开源组件：MapLibre（BSD 2-Clause）、ONNX Runtime（MIT）、sherpa-onnx、X-ASR、OkHttp、Kotlin、Jetpack Compose（Apache-2.0）。\n" +
                        "语音识别模型 SenseVoice-Small：© 阿里巴巴集团，FunASR 模型开源协议 1.1。\n" +
                        "录音只在手机上识别，不保存、不上传。规划、导航和查找地点时，会把起终点、当前位置和说出的文字发给上面设置的服务器；服务器不保存。",
                    color = c.secondary, style = Type.caption,
                )
            }
        }
    }
}

private val usage = listOf(
    "选点" to "长按地图，设起点、终点或收藏；也可以搜索。",
    "路线" to "时间按限速估算，不含等红绿灯和实时路况。",
    "模拟行驶" to "不用真实定位，沿路线自动行驶，用于演示。",
    "语音" to "点“语音助手”后说“导航到公司”“把这里收藏为公司”“还有多远”“夜间模式”等。询问时可以说“确认”或“取消”。",
)

/** 页面上不写操作说明，都放在这里。 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun HelpSheet(close: () -> Unit) {
    val c = LocalP1Colors.current
    ModalBottomSheet(close, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true), shape = Shapes.bottomSheet, containerColor = c.surface) {
        Column(Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 20.dp).padding(bottom = 20.dp).navigationBarsPadding(), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Text("帮助", Modifier.semantics { heading() }, c.text, style = Type.place)
            for ((name, text) in usage) Column {
                Text(name, color = c.primary, style = Type.label)
                Text(text, color = c.text, style = Type.body)
            }
            PrimaryButton("知道了", Modifier.fillMaxWidth(), onClick = close)
        }
    }
}

/** 页面内容避开状态栏和刘海；底部由导航栏处理。 */
@Composable
internal fun Modifier.pageInsets() = statusBarsPadding().displayCutoutPadding().imePadding()

/** 每套主题一张小样：第一行浅色，第二行深色。 */
@Composable
private fun Appearance(settings: Settings, actions: SettingsActions) = P1Card {
    val c = LocalP1Colors.current
    val current = themeOf(settings)
    CardTitle("界面主题", R.drawable.ic_sun, current.title)
    for ((dark, group) in Themes.groupBy { it.colors.dark }) {
        Row(Modifier.fillMaxWidth().padding(top = 6.dp), Arrangement.spacedBy(8.dp)) {
            for (theme in group) ThemeSwatch(theme, theme === current, Modifier.weight(1f)) { actions.setTheme(theme.id, dark) }
            repeat(4 - group.size) { Spacer(Modifier.weight(1f)) }
        }
    }
}

/** 小样用这套主题自己的颜色：搜索框、主按钮和底部导航条。 */
@Composable
private fun ThemeSwatch(theme: ThemeInfo, selected: Boolean, modifier: Modifier, choose: () -> Unit) {
    val c = LocalP1Colors.current
    val t = theme.colors
    Column(
        modifier.clip(Shapes.block).background(if (selected) c.selected else c.raised).border(if (selected) 2.dp else 1.dp, if (selected) c.primary else c.border, Shapes.block)
            .selectable(selected, role = Role.RadioButton, onClick = choose).semantics { contentDescription = "${theme.title}，${if (t.dark) "深色" else "浅色"}主题" }.padding(5.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Column(Modifier.fillMaxWidth().height(52.dp).clip(Shapes.insideBlock(5.dp)).background(t.canvas)) {
            Row(Modifier.weight(1f).padding(horizontal = 6.dp), Arrangement.spacedBy(4.dp), Alignment.CenterVertically) {
                Box(Modifier.weight(1f).height(10.dp).background(t.raised, Shapes.pill).border(1.dp, t.border, Shapes.pill))
                Box(Modifier.size(10.dp).background(t.primary, Shapes.pill))
            }
            Box(Modifier.padding(start = 6.dp, bottom = 6.dp).size(26.dp, 9.dp).background(t.chrome.action, ContinuousShape(2.dp)))
            Box(Modifier.fillMaxWidth().height(14.dp).background(t.chrome.bar), Alignment.Center) { Box(Modifier.size(30.dp, 14.dp).navLight(t.chrome.accent)) }
        }
        Text(if (selected) "✓ ${theme.title}" else theme.title, Modifier.padding(vertical = 5.dp).clearAndSetSemantics {}, if (selected) c.primary else c.text, style = Type.nav, maxLines = 1)
    }
}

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
        address, { address = it }, Modifier.fillMaxWidth(), label = { Text("地址") }, isError = problem != null, singleLine = true, shape = Shapes.field,
        supportingText = problem?.let { { Text(it) } }, keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri, autoCorrectEnabled = false),
    )
    OutlinedTextField(
        token, { token = it }, Modifier.fillMaxWidth().padding(top = 4.dp), label = { Text("访问令牌（可选）") }, singleLine = true, shape = Shapes.field,
        visualTransformation = PasswordVisualTransformation(), keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password, autoCorrectEnabled = false),
    )
    Text(status, Modifier.padding(vertical = 10.dp), ink, style = Type.body)
    PrimaryButton("保存并连接", Modifier.fillMaxWidth(), enabled = problem == null && state.link != Link.Connecting) { actions.connect(address.trim(), token.trim()) }
}

@Composable
private fun Cities(state: NavigatorState, actions: SettingsActions) = P1Card {
    val c = LocalP1Colors.current
    CardTitle("城市", R.drawable.ic_map)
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
