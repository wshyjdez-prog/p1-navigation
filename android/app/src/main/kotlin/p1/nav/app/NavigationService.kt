package p1.nav.app

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import android.os.PowerManager
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch
import p1.nav.core.Drive
import p1.nav.core.distanceText

/** 按真实定位导航时的前台服务：熄屏后仍继续定位、上传和播报，并在通知里显示下一步。 */
class NavigationService : Service() {
    private val scope = CoroutineScope(Dispatchers.Main.immediate + SupervisorJob())
    private var wakeLock: PowerManager.WakeLock? = null
    private val navigator get() = (application as P1Application).navigator

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == STOP) {
            navigator.stopDrive()
            stopSelf()
            return START_NOT_STICKY
        }
        val drive = navigator.state.value.drive
        val notification = notification(drive)
        if (Build.VERSION.SDK_INT >= 29) startForeground(ID, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION) else startForeground(ID, notification)
        if (drive == null) { // 刚开始就失败了
            stopSelf()
            return START_NOT_STICKY
        }
        if (wakeLock == null) {
            wakeLock = getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "p1:navigation").apply { acquire(12 * 3600_000L) }
            scope.launch {
                navigator.state.map { it.drive?.takeIf { drive -> !drive.simulated }?.let(::lines) }.distinctUntilChanged().collect {
                    if (it == null) stopSelf() else getSystemService(NotificationManager::class.java).notify(ID, notification(navigator.state.value.drive))
                }
            }
        }
        // 进程被系统结束后，导航会话已经没有了，不要自动重启一个空的服务。
        return START_NOT_STICKY
    }

    override fun onDestroy() {
        scope.cancel()
        wakeLock?.let { if (it.isHeld) it.release() }
        super.onDestroy()
    }

    private fun lines(drive: Drive): Pair<String, String> {
        val next = drive.next?.let { it.displayText.ifEmpty { it.instruction } } ?: if (drive.preparing) "正在准备导航" else "正在导航"
        // 剩余距离按 100 米变化，避免每秒更新通知。
        val left = drive.remainingMeters?.let { "剩余 " + distanceText(if (it > 1000) it else kotlin.math.ceil(it / 100) * 100) }
        return next to listOfNotNull(drive.problem ?: if (drive.paused) "已暂停" else null, left).joinToString(" · ")
    }

    private fun notification(drive: Drive?): Notification {
        val manager = getSystemService(NotificationManager::class.java)
        manager.createNotificationChannel(NotificationChannel(CHANNEL, "导航", NotificationManager.IMPORTANCE_LOW).apply { setShowBadge(false) })
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val stop = PendingIntent.getService(this, 1, Intent(this, NavigationService::class.java).setAction(STOP), PendingIntent.FLAG_IMMUTABLE)
        val (title, text) = drive?.let(::lines) ?: ("正在导航" to "")
        return Notification.Builder(this, CHANNEL)
            .setSmallIcon(R.drawable.ic_vehicle).setContentTitle(title).setContentText(text).setContentIntent(open)
            .setOngoing(true).setOnlyAlertOnce(true).setCategory(Notification.CATEGORY_NAVIGATION).setVisibility(Notification.VISIBILITY_PUBLIC)
            .addAction(Notification.Action.Builder(null, "停止导航", stop).build())
            .build()
    }

    companion object {
        private const val ID = 1
        private const val CHANNEL = "navigation"
        private const val STOP = "stop"
        fun start(context: Context) { context.startForegroundService(Intent(context, NavigationService::class.java)) }
    }
}
