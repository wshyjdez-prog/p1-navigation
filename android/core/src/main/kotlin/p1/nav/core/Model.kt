package p1.nav.core

import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable

// 接口的数据类型，字段与 docs/server-api.md 相同。坐标为 WGS84 度，距离为米，时间为 Unix 毫秒。

@Serializable
data class GeoPoint(val latitude: Double, val longitude: Double)

@Serializable
data class Health(val service: String, val apiVersion: String, val status: String = "ok", val serverTimeMs: Long = 0, val version: String? = null)

@Serializable
data class Bounds(val minLatitude: Double, val minLongitude: Double, val maxLatitude: Double, val maxLongitude: Double) {
    fun contains(p: GeoPoint) = p.latitude in minLatitude..maxLatitude && p.longitude in minLongitude..maxLongitude
    val center get() = GeoPoint((minLatitude + maxLatitude) / 2, (minLongitude + maxLongitude) / 2)
}

@Serializable
data class TileInfo(val minZoom: Int, val maxZoom: Int, val sizes: List<Int> = listOf(256), val themes: List<String> = listOf("light"), val revision: String)

/** 3D 建筑和地名的矢量瓦片。 */
@Serializable
data class VectorTiles(val minZoom: Int, val maxZoom: Int, val revision: String, val attribution: String = "")

@Serializable
data class Dataset(
    val id: String,
    val name: String,
    val version: String = "",
    val versionCode: Long = 0,
    val bounds: Bounds? = null,
    val center: GeoPoint? = null,
    val attribution: String = "© OpenStreetMap contributors",
    val tiles: TileInfo,
    /** 没有时服务端还不支持 3D（1.0.0）。 */
    val vectorTiles: VectorTiles? = null,
    /** 可以规划的路线模式。1.0.0 的服务端没有这一项，只支持这两种。 */
    val routeModes: List<String> = listOf(RouteModes.GENERAL, RouteModes.SHORTEST),
)

/** 路线模式在接口中的写法。除 [GENERAL] 外只走机动车道路。 */
object RouteModes {
    const val GENERAL = "general"
    const val SHORTEST = "driving"
    const val FASTEST = "fastest"
    const val FEWER_SIGNALS = "fewerSignals"

    /** 界面上的顺序与名称，与桌面端相同。 */
    val titles = linkedMapOf(FASTEST to "时间最短", FEWER_SIGNALS to "少红绿灯", SHORTEST to "路程最短", GENERAL to "一般路线")

    /** 地图不支持 [wanted] 时改用最接近的一种。 */
    fun usable(wanted: String, dataset: Dataset?): String {
        val known = dataset?.routeModes ?: return wanted
        return if (wanted in known) wanted else if (wanted == GENERAL) GENERAL else if (FASTEST in known) FASTEST else SHORTEST
    }
}

@Serializable
internal data class DatasetList(val datasets: List<Dataset>)

@Serializable
data class Poi(
    val id: String,
    val name: String,
    val kindLabel: String = "",
    val latitude: Double,
    val longitude: Double,
    val distanceMeters: Double? = null,
) {
    val at get() = GeoPoint(latitude, longitude)
}

@Serializable
data class PoiPage(val pois: List<Poi>, val truncated: Boolean = false)

@Serializable
internal data class PoiQuery(val query: String?, val category: String?, val origin: GeoPoint, val limit: Int)

@Serializable
data class RouteQuery(val datasetId: String, val origin: GeoPoint, val destination: GeoPoint, val mode: String)

@Serializable
data class Maneuver(
    val index: Int,
    val type: String,
    val instruction: String,
    val roadName: String? = null,
    val distanceFromStartMeters: Double,
)

/** 沿路线从 [fromMeters] 到 [toMeters] 的限速。 */
@Serializable
data class SpeedLimit(val fromMeters: Double, val toMeters: Double, val limitKmh: Int)

/** 沿路线从 [fromMeters] 到 [toMeters] 走的路。[turnLanes] 从左到右，每条车道是用分号隔开的方向；没有标注时为空。 */
@Serializable
data class RoadSpan(val fromMeters: Double, val toMeters: Double, val name: String = "", val lanes: Int? = null, val turnLanes: List<String> = emptyList())

@Serializable
data class RouteWarning(val code: String, val message: String)

@Serializable
data class Route(
    val datasetId: String,
    val mode: String,
    val distanceMeters: Double,
    val polyline: List<GeoPoint>,
    /** 按限速估算，不含停车等待；一般路线没有。 */
    val estimatedSeconds: Double? = null,
    /** 经过的信号路口数；不知道时为 null。 */
    val signalJunctions: Int? = null,
    val maneuvers: List<Maneuver> = emptyList(),
    val speedLimits: List<SpeedLimit> = emptyList(),
    /** 1.0.0 的服务端没有这一项。 */
    val roads: List<RoadSpan> = emptyList(),
    val warnings: List<RouteWarning> = emptyList(),
    val routeId: String? = null,
    val expiresAtMs: Long? = null,
)

@Serializable
data class SessionRequest(
    val clientRequestId: String,
    val routeId: String? = null,
    val datasetId: String? = null,
    val origin: GeoPoint? = null,
    val destination: GeoPoint? = null,
    val mode: String? = null,
)

/** 一个定位点。时间必须递增，由 [NavigationSession] 检查。 */
data class Fix(
    val at: GeoPoint,
    val timestampMs: Long,
    val accuracyMeters: Double? = null,
    val speedMps: Double? = null,
    val bearingDegrees: Double? = null,
)

@Serializable
internal data class LocationSample(
    val sequence: Long,
    val timestampMs: Long,
    val latitude: Double,
    val longitude: Double,
    val horizontalAccuracyMeters: Double?,
    val speedMps: Double?,
    val bearingDegrees: Double?,
)

@Serializable
internal data class LocationUpload(val source: String, val samples: List<LocationSample>)

@Serializable
data class MatchedPosition(
    val latitude: Double,
    val longitude: Double,
    val bearingDegrees: Double? = null,
    val speedMps: Double? = null,
    val horizontalAccuracyMeters: Double? = null,
    val sequence: Long,
) {
    val at get() = GeoPoint(latitude, longitude)
}

@Serializable
data class NextManeuver(
    val index: Int,
    val type: String,
    val instruction: String,
    val roadName: String? = null,
    val displayText: String = "",
    val distanceMeters: Double,
)

@Serializable
data class Snapshot(
    val sessionId: String,
    val serverTimeMs: Long,
    val status: String,
    val message: String? = null,
    val paused: Boolean = false,
    val preparing: Boolean = false,
    val locationLost: Boolean = false,
    val rerouting: Boolean = false,
    val wrongWay: Boolean = false,
    val deviating: Boolean = false,
    val routeRevision: Int,
    val processedSequence: Long = 0,
    val position: MatchedPosition? = null,
    val distanceToRouteMeters: Double? = null,
    val remainingDistanceMeters: Double? = null,
    val estimatedRemainingSeconds: Double? = null,
    val nextManeuver: NextManeuver? = null,
    val lastEventSequence: Long = 0,
    val route: Route? = null,
)

@Serializable
internal data class SessionCreated(val sessionId: String, val snapshot: Snapshot)

@Serializable
internal data class SessionAction(val clientActionId: String, val action: String, val destination: GeoPoint? = null)

@Serializable
data class Announcement(val text: String, val urgent: Boolean = false, val validForMs: Long = 0)

@Serializable
internal data class SessionEvent(
    val sequence: Long,
    val timestampMs: Long,
    val type: String,
    val announcement: Announcement? = null,
    val message: String? = null,
    val reason: String? = null,
)

@Serializable
internal data class EventPage(val serverTimeMs: Long, val events: List<SessionEvent>, val lastSequence: Long, val missed: Boolean = false)

@Serializable
data class VoiceQuery(
    val text: String,
    val datasetId: String,
    val sessionId: String?,
    val mode: String,
    val position: GeoPoint?,
    val start: GeoPoint?,
    val destination: GeoPoint?,
    val viewCenter: GeoPoint?,
    /** 识别给出的其他候选。 */
    val alternatives: List<String> = emptyList(),
)

@Serializable
internal data class PlaceNamesQuery(val origin: GeoPoint, val limit: Int)

@Serializable
internal data class PlaceNames(val names: List<String>)

@Serializable
data class VoiceCandidate(val name: String, val kindLabel: String = "", val latitude: Double, val longitude: Double, val distanceMeters: Double? = null) {
    val at get() = GeoPoint(latitude, longitude)
}

@Serializable
data class Speech(val text: String, val urgent: Boolean = false)

@Serializable
data class VoiceAction(
    val type: String,
    val candidateIndex: Int = -1,
    val action: String? = null,
    val mode: String? = null,
    val name: String? = null,
    val dark: Boolean = false,
    val enabled: Boolean = false,
    @SerialName("in") val zoomIn: Boolean = false,
    val asStart: Boolean = false,
)

@Serializable
data class VoiceReply(
    val understood: Boolean,
    val intent: String? = null,
    val candidates: List<VoiceCandidate> = emptyList(),
    val needsConfirmation: Boolean = false,
    val confirmationPrompt: String? = null,
    val speech: Speech? = null,
    val speechOnConfirm: Speech? = null,
    val actions: List<VoiceAction> = emptyList(),
)

@Serializable
internal data class ErrorBody(val error: ErrorDetail)

@Serializable
internal data class ErrorDetail(val code: String, val message: String, val requestId: String? = null, val retryable: Boolean = false)
