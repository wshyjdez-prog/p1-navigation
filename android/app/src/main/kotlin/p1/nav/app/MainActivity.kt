package p1.nav.app

import android.Manifest
import android.os.Build
import android.os.Bundle
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import p1.nav.core.GeoPoint
import p1.nav.core.Place

class MainActivity : ComponentActivity() {
    private val app get() = application as P1Application
    private val navigator get() = app.navigator
    private val memory = MapMemory()
    private var afterLocation: (() -> Unit)? = null

    private val askLocation = registerForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        app.refreshPermissions()
        afterLocation?.invoke() // 没有得到权限时，由 Navigator 说明原因
        afterLocation = null
    }
    private val askMicrophone = registerForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        if (granted) navigator.toggleListening() else navigator.notify("没有麦克风权限，不能使用语音控制。可以在系统设置中允许", true)
    }
    private val askNotifications = registerForActivityResult(ActivityResultContracts.RequestPermission()) { navigator.startDrive() }

    private fun withLocation(then: () -> Unit) {
        if (app.granted(Manifest.permission.ACCESS_FINE_LOCATION)) return then()
        afterLocation = then
        askLocation.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION))
    }

    private fun listen() {
        if (app.granted(Manifest.permission.RECORD_AUDIO)) navigator.toggleListening() else askMicrophone.launch(Manifest.permission.RECORD_AUDIO)
    }

    private fun startDrive() {
        if (app.store.settings.value.simulate) {
            navigator.startDrive()
            return
        }
        withLocation {
            // 通知用于熄屏后显示下一步；不允许也能导航。
            if (Build.VERSION.SDK_INT >= 33 && !app.granted(Manifest.permission.POST_NOTIFICATIONS)) askNotifications.launch(Manifest.permission.POST_NOTIFICATIONS)
            else navigator.startDrive()
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent { Content() }
    }

    override fun onStart() {
        super.onStart()
        app.refreshPermissions() // 用户可能刚从系统设置回来
        navigator.setVisible(true)
    }

    override fun onStop() {
        if (!isChangingConfigurations) navigator.setVisible(false)
        super.onStop()
    }

    @Composable
    private fun Content() {
        val state by navigator.state.collectAsStateWithLifecycle()
        val settings by app.store.settings.collectAsStateWithLifecycle()
        val speechProblem by app.speaker.problem.collectAsStateWithLifecycle()
        var page by rememberSaveable { mutableStateOf(MAP) }
        var following by rememberSaveable { mutableStateOf(true) }
        var pressed by remember { mutableStateOf<GeoPoint?>(null) }
        LaunchedEffect(settings.dark) {
            val bars = if (settings.dark) SystemBarStyle.dark(android.graphics.Color.TRANSPARENT) else SystemBarStyle.light(android.graphics.Color.TRANSPARENT, android.graphics.Color.TRANSPARENT)
            enableEdgeToEdge(bars, bars)
        }
        LaunchedEffect(state.drive != null) {
            if (state.drive != null) window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) else window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        }
        P1Theme(settings.dark) {
            // 地图一直保留在下面，从其他页面返回时不用重新载入。
            MapScreen(
                state, settings, navigator,
                MapActions(::listen, { withLocation { navigator.locate(asStart = state.start == null) } }, ::startDrive, { page = SEARCH }, { page = SETTINGS }, { following = true }) { top, bottom ->
                    memory.top = top
                    memory.bottom = bottom
                },
                following,
            ) { MapPane(state, settings.dark, navigator, memory, following, { following = it }, { pressed = it }) }
            when (page) {
                SEARCH -> SearchScreen(settings.favorites, state.drive == null, navigator::search, navigator::setStart, navigator::setDestination) { page = MAP }
                SETTINGS -> SettingsScreen(
                    state, settings, speechProblem, packageManager.getPackageInfo(packageName, 0).versionName.orEmpty(),
                    SettingsActions(
                        { address, token ->
                            app.store.update { it.copy(address = address, token = token) }
                            navigator.connect()
                        },
                        { navigator.openDataset(it); page = MAP }, navigator::setGuidance, navigator::setSimulate, navigator::setDark, navigator::removeFavorite,
                    ) { page = MAP },
                )
            }
            pressed?.let { at -> PointSheet(at) { pressed = null } }
        }
    }

    /** 长按地图后的操作。 */
    @OptIn(ExperimentalMaterial3Api::class)
    @Composable
    private fun PointSheet(at: GeoPoint, close: () -> Unit) {
        val c = LocalP1Colors.current
        val drive = navigator.state.collectAsStateWithLifecycle().value.drive
        var naming by remember { mutableStateOf(false) }
        var name by remember { mutableStateOf("") }
        val place = Place("地图上的位置", at)
        fun act(action: () -> Unit): () -> Unit = { action(); close() }
        ModalBottomSheet(close, containerColor = c.surface) {
            Column(Modifier.padding(horizontal = 16.dp).padding(bottom = 16.dp).navigationBarsPadding(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("地图上的位置", color = c.text, style = Type.sectionTitle)
                val wide = Modifier.fillMaxWidth()
                if (naming) {
                    OutlinedTextField(name, { name = it.take(40) }, wide, label = { Text("名称，例如“公司”") }, singleLine = true, shape = Radius.control)
                    PrimaryButton("保存", wide, enabled = name.isNotBlank(), onClick = act { navigator.addFavorite(name.trim(), at); navigator.notify("已收藏为${name.trim()}") })
                } else {
                    if (drive?.simulated == true) SecondaryButton("把模拟车辆移到这里", wide, onClick = act { navigator.moveVehicle(at) })
                    if (drive == null) SecondaryButton("设为起点", wide, onClick = act { navigator.setStart(place) })
                    PrimaryButton(if (drive == null) "设为终点" else "改为目的地", wide, onClick = act { navigator.setDestination(place) })
                    SecondaryButton("收藏", wide) { naming = true }
                }
            }
        }
    }

    private companion object {
        const val MAP = 0
        const val SEARCH = 1
        const val SETTINGS = 2
    }
}
