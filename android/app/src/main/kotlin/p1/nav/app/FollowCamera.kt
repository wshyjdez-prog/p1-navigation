package p1.nav.app

import p1.nav.core.GeoPoint
import p1.nav.core.MatchedPosition
import p1.nav.core.distanceMeters
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.log2

// 倾斜的 3D 地图与跟随车辆的镜头，规则与桌面端的 FollowCamera 相同。时间单位为毫秒，不依赖地图控件。

/** 建筑从这一级开始显示；更小的比例看不清建筑，仍是平面地图。 */
internal const val CITY_ZOOM = 16.0
internal const val CITY_TILT = 54.0

/** 选了 3D 时是否倾斜。已经倾斜的多留一点余量，免得在边界上来回切换。 */
internal fun tilts(city: Boolean, zoom: Double, now: Boolean) = city && zoom >= CITY_ZOOM - (if (now) 0.2 else 0.0)

/** 从 [a] 到 [b] 转过的最小角度，-180 到 180。 */
private fun turn(a: Double, b: Double) = ((b - a) % 360 + 540) % 360 - 180

private fun mix(a: Double, b: Double, t: Double) = a + (b - a) * t

/** 车辆图标的平滑移动。匹配位置约每秒一个，图标从上一个移到最新的一个，不向前推测。 */
internal class VehicleMotion {
    data class Pose(val at: GeoPoint, val bearing: Double)

    private var from: Pose? = null
    private var to: Pose? = null
    private var began = 0L
    private var lasts = 1000L

    fun clear() {
        from = null
        to = null
    }

    fun move(position: MatchedPosition, now: Long) {
        val here = pose(now)
        val next = Pose(position.at, position.bearingDegrees ?: to?.bearing ?: 0.0)
        // 第一个位置、重新开始或把车移到别处时直接到位。
        val jumps = here == null || distanceMeters(here.at, next.at) > 150
        lasts = if (to == null) 1000 else (now - began).coerceIn(300, 1500)
        from = if (jumps) next else here
        to = next
        began = now
    }

    fun pose(now: Long): Pose? {
        val a = from ?: return null
        val b = to ?: return null
        val t = ((now - began).toDouble() / lasts).coerceIn(0.0, 1.0)
        // 转向比移动快一倍，转弯后很快对准新方向。
        val bearing = a.bearing + turn(a.bearing, b.bearing) * (t * 2).coerceAtMost(1.0)
        return Pose(GeoPoint(mix(a.at.latitude, b.at.latitude, t), mix(a.at.longitude, b.at.longitude, t)), (bearing + 360) % 360)
    }
}

/** 地图视角。[left]、[top]、[bottom] 是要避开的像素，[at] 显示在余下区域的中央。 */
internal data class Look(val at: GeoPoint, val zoom: Double, val tilt: Double, val bearing: Double, val left: Double, val top: Double, val bottom: Double) {
    fun towards(b: Look, t: Double) = Look(
        GeoPoint(mix(at.latitude, b.at.latitude, t), mix(at.longitude, b.at.longitude, t)), mix(zoom, b.zoom, t), mix(tilt, b.tilt, t),
        bearing + turn(bearing, b.bearing) * t, mix(left, b.left, t), mix(top, b.top, t), mix(bottom, b.bottom, t),
    )

    /** 与 [b] 差得看不出来。 */
    fun isNear(b: Look) = distanceMeters(at, b.at) < 0.02 && abs(zoom - b.zoom) < 1e-3 && abs(tilt - b.tilt) < 0.02 && abs(turn(bearing, b.bearing)) < 0.05 &&
        abs(left - b.left) + abs(top - b.top) + abs(bottom - b.bottom) < 0.5
}

/** 跟随车辆：平面时正北朝上；3D 时车头朝上，车辆在画面偏下，车速越快看得越远。 */
internal class FollowCamera {
    private var from: Look? = null // 过渡的起点；过渡完为 null
    private var began = 0L
    private var last: Look? = null
    private var lastAt = 0L
    private var flatZoom = 16.0
    private var levels = 0.0

    /** 从 [look] 平滑过渡到跟随车辆。平面时保留原来的比例，太远或太近时除外。 */
    fun start(look: Look, now: Long) {
        from = look
        began = now
        last = null
        flatZoom = look.zoom.takeIf { it in 14.5..18.0 } ?: 16.0
        levels = 0.0
    }

    /** 语音“放大”“缩小”，一次一级。 */
    fun zoomBy(by: Double) { levels = (levels + by).coerceIn(-4.0, 3.0) }

    /** [left]、[top]、[bottom] 是面板遮住的像素，[height] 是地图高度。 */
    fun next(vehicle: VehicleMotion.Pose, speedMps: Double, city: Boolean, left: Int, top: Int, bottom: Int, height: Int, now: Long): Look {
        val zoom = ((if (city) zoomAt(speedMps, vehicle.at.latitude) else flatZoom) + levels).coerceIn(3.0, 19.0)
        val tilted = tilts(city, zoom, false)
        val lower = if (tilted) (height - top - bottom).coerceAtLeast(0) * (2 * VEHICLE_Y - 1) else 0.0
        val goal = Look(vehicle.at, zoom, if (tilted) CITY_TILT else 0.0, if (city) vehicle.bearing else 0.0, left.toDouble(), top + lower, bottom.toDouble())
        // 车速和面板高度变化时，比例和位置慢慢跟上；车辆的位置和方向不能滞后。
        val steady = last?.towards(goal, 1 - exp(-(now - lastAt) / 350.0))?.copy(at = goal.at, bearing = goal.bearing) ?: goal
        last = steady
        lastAt = now
        val start = from ?: return steady
        val t = (now - began) / TRANSITION
        if (t >= 1) from = null
        return if (t >= 1) steady else start.towards(steady, t * t * (3 - 2 * t))
    }

    companion object {
        /** 车辆在没有被面板遮住的区域里的高度。 */
        const val VEHICLE_Y = 0.75
        private const val TRANSITION = 800.0

        /** 每 dp 的地面距离与桌面端每像素的相同：0.24 + 0.02 × 车速，限制在 0.34 到 0.9 米。 */
        fun zoomAt(speedMps: Double, latitude: Double) = log2(40075016.68557849 / 512 * cos(latitude * PI / 180) / (0.24 + 0.02 * speedMps).coerceIn(0.34, 0.9))
    }
}
