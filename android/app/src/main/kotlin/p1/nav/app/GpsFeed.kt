package p1.nav.app

import android.annotation.SuppressLint
import android.content.Context
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.os.Bundle
import android.os.Looper
import p1.nav.core.Fix
import p1.nav.core.GeoPoint
import p1.nav.core.LocationFeed

/**
 * 系统的 GPS 定位，坐标为 WGS84。不依赖 Google 服务，也不用网络定位：
 * 国内部分手机的网络定位给出的是偏移后的坐标，与地图对不上。
 */
class GpsFeed(context: Context) : LocationFeed {
    private val manager = context.getSystemService(LocationManager::class.java)
    private var listener: LocationFeed.Listener? = null

    private val updates = object : LocationListener {
        override fun onLocationChanged(location: Location) {
            listener?.onFix(
                Fix(
                    GeoPoint(location.latitude, location.longitude), location.time,
                    if (location.hasAccuracy()) location.accuracy.toDouble() else null,
                    if (location.hasSpeed()) location.speed.toDouble() else null,
                    if (location.hasBearing()) location.bearing.toDouble() else null,
                ),
            )
        }

        override fun onProviderDisabled(provider: String) { listener?.onProblem(OFF) }
        override fun onProviderEnabled(provider: String) { listener?.onProblem(null) }

        @Deprecated("安卓 10 及更早的系统仍会调用")
        override fun onStatusChanged(provider: String?, status: Int, extras: Bundle?) = Unit
    }

    @SuppressLint("MissingPermission") // Navigator 在得到权限后才调用；期间被收回时由下面的 catch 处理
    override fun start(listener: LocationFeed.Listener) {
        this.listener = listener
        if (LocationManager.GPS_PROVIDER !in manager.allProviders) return listener.onProblem("这台手机没有 GPS")
        try {
            manager.requestLocationUpdates(LocationManager.GPS_PROVIDER, 1_000L, 0f, updates, Looper.getMainLooper())
            if (!manager.isProviderEnabled(LocationManager.GPS_PROVIDER)) listener.onProblem(OFF)
        } catch (_: SecurityException) {
            listener.onProblem("没有精确定位权限，请在系统设置中允许“使用确切位置”")
        }
    }

    override fun stop() {
        listener = null
        manager.removeUpdates(updates)
    }

    private companion object {
        const val OFF = "手机的定位开关没有打开"
    }
}
