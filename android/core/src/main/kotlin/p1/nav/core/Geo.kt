package p1.nav.core

import kotlin.math.PI
import kotlin.math.asin
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.roundToLong
import kotlin.math.sin
import kotlin.math.sqrt

private const val EARTH_METERS = 6371008.8
private fun rad(degrees: Double) = degrees * PI / 180

fun distanceMeters(a: GeoPoint, b: GeoPoint): Double {
    val dLat = sin(rad(b.latitude - a.latitude) / 2)
    val dLon = sin(rad(b.longitude - a.longitude) / 2)
    val h = dLat * dLat + cos(rad(a.latitude)) * cos(rad(b.latitude)) * dLon * dLon
    return 2 * EARTH_METERS * asin(min(1.0, sqrt(h)))
}

/** 从 a 到 b 的方向，正北为 0，顺时针。 */
fun bearingDegrees(a: GeoPoint, b: GeoPoint): Double {
    val dLon = rad(b.longitude - a.longitude)
    val y = sin(dLon) * cos(rad(b.latitude))
    val x = cos(rad(a.latitude)) * sin(rad(b.latitude)) - sin(rad(a.latitude)) * cos(rad(b.latitude)) * cos(dLon)
    return (atan2(y, x) * 180 / PI + 360) % 360
}

/** 一条折线，可按走过的距离取位置，也可找离某点最近的地方。 */
class Track(val points: List<GeoPoint>) {
    init { require(points.size >= 2) { "路线至少要有两个点" } }

    private val from = DoubleArray(points.size)

    init { for (i in 1 until points.size) from[i] = from[i - 1] + distanceMeters(points[i - 1], points[i]) }

    val length get() = from.last()

    data class Spot(val at: GeoPoint, val bearing: Double)

    fun at(travelled: Double): Spot {
        val d = travelled.coerceIn(0.0, length)
        var i = from.binarySearch(d).let { if (it >= 0) it else -it - 2 }.coerceIn(0, points.size - 2)
        while (i < points.size - 2 && from[i + 1] <= from[i]) i++ // 重复的点没有方向
        val span = from[i + 1] - from[i]
        val t = if (span > 0) (d - from[i]) / span else 0.0
        val a = points[i]
        val b = points[i + 1]
        return Spot(GeoPoint(a.latitude + (b.latitude - a.latitude) * t, a.longitude + (b.longitude - a.longitude) * t), bearingDegrees(a, b))
    }

    /** 离 p 最近的地方走过的距离。局部按平面计算，道路折线的线段足够短。 */
    fun nearest(p: GeoPoint): Double {
        val kx = cos(rad(p.latitude))
        var best = Double.MAX_VALUE
        var travelled = 0.0
        for (i in 0 until points.size - 1) {
            val ax = (points[i].longitude - p.longitude) * kx
            val ay = points[i].latitude - p.latitude
            val dx = (points[i + 1].longitude - points[i].longitude) * kx
            val dy = points[i + 1].latitude - points[i].latitude
            val len = dx * dx + dy * dy
            val t = if (len > 0) (-(ax * dx + ay * dy) / len).coerceIn(0.0, 1.0) else 0.0
            val x = ax + dx * t
            val y = ay + dy * t
            val d = x * x + y * y
            if (d < best) {
                best = d
                travelled = from[i] + (from[i + 1] - from[i]) * t
            }
        }
        return travelled
    }
}

/** 界面上的距离，例如“350 米”“2.4 公里”。 */
fun distanceText(meters: Double): String = when {
    meters < 1000 -> "${(meters / 10).roundToInt() * 10} 米".let { if (it == "1000 米") "1 公里" else it }
    else -> "${tenths(meters / 1000)} 公里"
}

fun durationText(seconds: Double): String {
    val minutes = maxOf(1, (seconds / 60).roundToInt())
    return if (minutes < 60) "$minutes 分钟" else "${minutes / 60} 小时 ${minutes % 60} 分钟"
}

private fun tenths(v: Double): String {
    val r = (v * 10).roundToLong() / 10.0
    return if (r == floor(r)) r.toLong().toString() else r.toString()
}

/** 回答“还有多远”，与 Linux 端用词相同。 */
fun remainingSpeech(meters: Double, seconds: Double?): String {
    val distance = if (meters >= 1000) "距离目的地还有${"%.1f".format(java.util.Locale.ROOT, meters / 1000)}公里" else "距离目的地还有${(meters / 10).roundToInt() * 10}米"
    return if (seconds == null) distance else "$distance，预计${maxOf(1, (seconds / 60).roundToInt())}分钟"
}
