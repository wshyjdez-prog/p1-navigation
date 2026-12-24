package p1.nav.core

import java.util.Random
import kotlin.math.PI
import kotlin.math.cos

/**
 * 模拟行驶：车辆沿路线前进，每秒给出一个带误差的定位点，用来在室内演示和测试在线导航。
 * 上传时标为 simulated，界面也注明“模拟行驶”，不会当成真实定位。
 */
class SimulatedVehicle(route: Route, private var clockMs: Long, seed: Long = 20261224) {
    /** 速度倍数。定位点的时间间隔随之变大，最多 4 秒，这样服务端不会认为定位中断。 */
    var multiplier = 1
        set(value) { field = value.coerceIn(1, 4) }

    private val random = Random(seed)
    private var track = Track(route.polyline)
    private var travelled = 0.0
    private var driftNorth = 0.0
    private var driftEast = 0.0
    private var settled = 0

    /** 被移到路线以外时的位置；重新规划后或回到路线上时继续行驶。 */
    var parked: GeoPoint? = null
        private set

    /** 前进一秒（乘以倍数）并返回这时的定位点。暂停时不要调用。 */
    fun advance(): Fix {
        clockMs += STEP_MS * multiplier
        val off = parked
        if (off == null) travelled = minOf(track.length, travelled + SPEED_MPS * multiplier)
        val spot = track.at(travelled)
        // 平滑变化的误差，约 3 米；比每个点独立随机更接近真实 GPS。
        driftNorth = 0.8 * driftNorth + 0.6 * random.nextGaussian() * DRIFT_METERS
        driftEast = 0.8 * driftEast + 0.6 * random.nextGaussian() * DRIFT_METERS
        val at = off ?: spot.at
        val metersPerDegree = 6371008.8 * PI / 180
        val noisy = GeoPoint(at.latitude + driftNorth / metersPerDegree, at.longitude + driftEast / (metersPerDegree * cos(at.latitude * PI / 180)))
        return if (off == null) Fix(noisy, clockMs, 8.0, if (travelled < track.length) SPEED_MPS else 0.0, spot.bearing) else Fix(noisy, clockMs, 8.0)
    }

    /** 把车辆移到别处，用来演示偏航。 */
    fun moveTo(at: GeoPoint) {
        parked = at
        settled = 0
    }

    /** 路线换了：从新路线上最近的地方继续。 */
    fun follow(route: Route) {
        val at = parked ?: track.at(travelled).at
        track = Track(route.polyline)
        travelled = track.nearest(at)
        parked = null
    }

    /** 停在别处但服务端认为仍在路线上，就不会重算：几次之后自己回到路线。 */
    fun onMatched(onRoute: Boolean) {
        val off = parked ?: return
        settled = if (onRoute) settled + 1 else 0
        if (settled >= SETTLED_FIXES) {
            travelled = track.nearest(off)
            parked = null
        }
    }

    companion object {
        const val STEP_MS = 1_000L
        const val SPEED_MPS = 13.9 // 50 公里/小时
        private const val DRIFT_METERS = 3.0
        private const val SETTLED_FIXES = 5
    }
}
