package p1.nav.app

import android.Manifest
import android.app.Application
import android.content.pm.PackageManager
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch
import org.maplibre.android.MapLibre
import p1.nav.core.Navigator
import p1.nav.core.VoiceRules

/** 持有应用的状态。界面重建或熄屏时，导航不受影响。 */
class P1Application : Application() {
    val scope = CoroutineScope(Dispatchers.Main.immediate + SupervisorJob())
    val store by lazy { SettingsRepository(this, KeystoreVault()) }
    val speaker by lazy { SystemSpeaker(this) }
    val navigator by lazy {
        val rules = VoiceRules.parse(assets.open("command-rules.json").use { it.readBytes().decodeToString() })
        Navigator(scope, store, rules, GpsFeed(this), speaker, SherpaInput(this))
    }

    override fun onCreate() {
        super.onCreate()
        MapLibre.getInstance(this)
        // 只有按真实定位导航时才需要前台服务；此时应用在屏幕上，允许启动。
        scope.launch {
            // 结束时由服务自己停止：从外面停止一个刚启动、还没显示通知的服务，会被系统当作错误。
            navigator.state.map { it.drive?.simulated == false }.distinctUntilChanged().collect { real -> if (real) NavigationService.start(this@P1Application) }
        }
        refreshPermissions()
        navigator.connect()
    }

    fun refreshPermissions() = navigator.setLocationAllowed(granted(Manifest.permission.ACCESS_FINE_LOCATION))
    fun granted(permission: String) = checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED
}
