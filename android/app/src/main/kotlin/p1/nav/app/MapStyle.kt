package p1.nav.app

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toArgb
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonObjectBuilder
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.add
import kotlinx.serialization.json.addJsonObject
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import kotlinx.serialization.json.putJsonArray
import kotlinx.serialization.json.putJsonObject
import p1.nav.core.Dataset
import p1.nav.core.Fix
import p1.nav.core.GeoPoint
import p1.nav.core.MatchedPosition
import p1.nav.core.Place
import p1.nav.core.Route
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

/** 地图的样式与内容：底图是服务器给的瓦片，路线、起终点和车辆由手机绘制。 */
object MapStyle {
    const val ROUTE = "route"
    const val MARKS = "marks"
    const val ACCURACY = "accuracy"
    const val START = "start"
    const val END = "end"
    const val VEHICLE = "vehicle"
    const val HERE = "here"

    fun style(dataset: Dataset?, tileUrl: String?, colors: P1Colors): String = buildJsonObject {
        put("version", 8)
        putJsonObject("sources") {
            if (dataset != null && tileUrl != null) putJsonObject("tiles") {
                put("type", "raster")
                putJsonArray("tiles") { add(tileUrl) }
                put("tileSize", 256)
                put("minzoom", dataset.tiles.minZoom)
                put("maxzoom", dataset.tiles.maxZoom)
                // 数据范围之外不请求。
                dataset.bounds?.let { b -> putJsonArray("bounds") { add(b.minLongitude); add(b.minLatitude); add(b.maxLongitude); add(b.maxLatitude) } }
            }
            for (id in listOf(ROUTE, MARKS, ACCURACY)) putJsonObject(id) {
                put("type", "geojson")
                put("data", collection())
            }
        }
        putJsonArray("layers") {
            addJsonObject {
                put("id", "land"); put("type", "background")
                putJsonObject("paint") { put("background-color", hex(colors.land)) }
            }
            if (dataset != null && tileUrl != null) addJsonObject {
                put("id", "tiles"); put("type", "raster"); put("source", "tiles")
                putJsonObject("paint") { put("raster-fade-duration", 150) }
            }
            addJsonObject {
                put("id", "accuracy"); put("type", "fill"); put("source", ACCURACY)
                putJsonObject("paint") { put("fill-color", hex(colors.position)); put("fill-opacity", 0.12) }
            }
            line("route-edge", colors.routeEdge, 10)
            line("route", colors.route, 6)
            addJsonObject {
                put("id", "marks"); put("type", "symbol"); put("source", MARKS)
                putJsonObject("layout") {
                    put("icon-image", property("icon"))
                    put("icon-anchor", property("anchor"))
                    put("icon-rotate", property("bearing"))
                    put("icon-rotation-alignment", "map")
                    put("icon-allow-overlap", true)
                    put("icon-ignore-placement", true)
                }
            }
        }
    }.toString()

    private fun kotlinx.serialization.json.JsonArrayBuilder.line(id: String, color: Color, width: Int) = addJsonObject {
        put("id", id); put("type", "line"); put("source", ROUTE)
        putJsonObject("layout") { put("line-cap", "round"); put("line-join", "round") }
        putJsonObject("paint") { put("line-color", hex(color)); put("line-width", width) }
    }

    private fun property(name: String) = JsonArray(listOf(JsonPrimitive("get"), JsonPrimitive(name)))
    private fun hex(c: Color) = "#%06X".format(c.toArgb() and 0xFFFFFF)

    fun route(route: Route?): String = collection(listOfNotNull(route?.let { feature("LineString", buildJsonArray { it.polyline.forEach { p -> add(at(p)) } }) {} })).toString()

    fun marks(start: Place?, destination: Place?, here: Fix?, vehicle: MatchedPosition?): String = collection(
        listOfNotNull(
            // 导航时车辆就是当前位置；起点是“我的位置”时也不必再画一个圆点。
            here?.takeIf { vehicle == null }?.let { mark(it.at, HERE) },
            start?.takeIf { !it.isHere || here == null }?.let { mark(it.at, START) },
            destination?.let { mark(it.at, END, anchor = "bottom") },
            vehicle?.let { mark(it.at, VEHICLE, bearing = it.bearingDegrees ?: 0.0) },
        ),
    ).toString()

    /** 定位精度圈；没有精度时不画。 */
    fun accuracy(here: Fix?): String = collection(
        listOfNotNull(
            here?.accuracyMeters?.takeIf { it in 5.0..2000.0 }?.let { radius ->
                val north = radius / (6371008.8 * PI / 180)
                val east = north / cos(here.at.latitude * PI / 180)
                feature("Polygon", buildJsonArray {
                    add(buildJsonArray { for (i in 0..48) (2 * PI * (i % 48) / 48).let { a -> add(at(GeoPoint(here.at.latitude + north * sin(a), here.at.longitude + east * cos(a)))) } })
                }) {}
            },
        ),
    ).toString()

    private fun mark(p: GeoPoint, icon: String, anchor: String = "center", bearing: Double = 0.0) = feature("Point", at(p)) {
        put("icon", icon); put("anchor", anchor); put("bearing", bearing)
    }

    private fun at(p: GeoPoint) = buildJsonArray { add(p.longitude); add(p.latitude) }
    private fun feature(type: String, coordinates: JsonArray, properties: JsonObjectBuilder.() -> Unit) = buildJsonObject {
        put("type", "Feature")
        putJsonObject("properties", properties)
        putJsonObject("geometry") { put("type", type); put("coordinates", coordinates) }
    }

    private fun collection(features: List<JsonObject> = emptyList()) = buildJsonObject {
        put("type", "FeatureCollection")
        put("features", JsonArray(features))
    }
}
