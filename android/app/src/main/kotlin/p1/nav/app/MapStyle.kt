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
import p1.nav.core.Place
import p1.nav.core.Route
import p1.nav.core.RouteChoice
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

/** 瓦片网址。[plain] 是不带文字的底图，[vector] 是 3D 建筑和地名；服务端不支持 3D 时后两项为 null。 */
class MapUrls(val tiles: String, val plain: String? = null, val vector: String? = null)

/** 地图的样式与内容：底图和建筑来自服务器，路线、起终点和车辆由手机绘制。 */
object MapStyle {
    const val ROUTE = "route"
    const val MARKS = "marks"
    const val ACCURACY = "accuracy"
    const val VEHICLES = "vehicles"
    const val BUILDINGS = "buildings"
    const val NAMES = "names"
    const val START = "start"
    const val END = "end"
    const val VEHICLE = "vehicle"
    const val HERE = "here"
    const val ARROW = "arrow"

    /** 平面图层和 3D 城市图层各自显示的层；看不见的层不请求瓦片。 */
    fun visibility(city: Boolean) = mapOf("tiles" to !city, "plain" to city, BUILDINGS to city, NAMES to city)

    /** [city]：一开始就显示 3D 城市图层。 */
    fun style(dataset: Dataset?, urls: MapUrls?, colors: P1Colors, city: Boolean = false): String = buildJsonObject {
        val vector = dataset?.vectorTiles.takeIf { urls?.plain != null && urls.vector != null }
        fun JsonObjectBuilder.shown(id: String) = put("visibility", if (visibility(city && vector != null)[id] != false) "visible" else "none")
        put("version", 8)
        putJsonObject("sources") {
            fun source(id: String, type: String, url: String, min: Int, max: Int) = putJsonObject(id) {
                put("type", type)
                putJsonArray("tiles") { add(url) }
                if (type == "raster") put("tileSize", 256)
                put("minzoom", min)
                put("maxzoom", max)
                // 数据范围之外不请求。
                dataset?.bounds?.let { b -> putJsonArray("bounds") { add(b.minLongitude); add(b.minLatitude); add(b.maxLongitude); add(b.maxLatitude) } }
            }
            if (dataset != null && urls != null) {
                source("tiles", "raster", urls.tiles, dataset.tiles.minZoom, dataset.tiles.maxZoom)
                if (vector != null) {
                    source("plain", "raster", urls.plain!!, dataset.tiles.minZoom, dataset.tiles.maxZoom)
                    source("city", "vector", urls.vector!!, vector.minZoom, vector.maxZoom)
                }
            }
            for (id in listOf(ROUTE, MARKS, ACCURACY, VEHICLES)) putJsonObject(id) {
                put("type", "geojson")
                put("data", collection())
            }
        }
        putJsonArray("layers") {
            addJsonObject {
                put("id", "land"); put("type", "background")
                putJsonObject("paint") { put("background-color", hex(colors.land)) }
            }
            if (dataset != null && urls != null) for (id in listOfNotNull("tiles", "plain".takeIf { vector != null })) addJsonObject {
                put("id", id); put("type", "raster"); put("source", id)
                putJsonObject("layout") { shown(id) }
                putJsonObject("paint") { put("raster-fade-duration", 150) }
            }
            addJsonObject {
                put("id", "accuracy"); put("type", "fill"); put("source", ACCURACY)
                putJsonObject("paint") { put("fill-color", hex(colors.position)); put("fill-opacity", 0.14) }
            }
            // 没选中的路线细一些，画在下面；选中的有描边和行驶方向。
            line("route-others", false, "color", 5)
            line("route-edge", true, "edge", 11)
            line("route", true, "color", 8)
            addJsonObject {
                put("id", "route-arrows"); put("type", "symbol"); put("source", ROUTE); put("filter", chosen(true))
                putJsonObject("layout") {
                    put("symbol-placement", "line")
                    put("symbol-spacing", 90)
                    put("icon-image", ARROW)
                    put("icon-rotation-alignment", "map")
                    put("icon-allow-overlap", true)
                    put("icon-ignore-placement", true)
                }
            }
            if (vector != null) {
                // 楼房略透明，看得出后面的路线。每栋楼在它伸进的每张瓦片里都有一份，重叠的部分只画一次。
                addJsonObject {
                    put("id", BUILDINGS); put("type", "fill-extrusion"); put("source", "city"); put("source-layer", "buildings")
                    putJsonObject("layout") { shown(BUILDINGS) }
                    putJsonObject("paint") {
                        put("fill-extrusion-color", hex(colors.building))
                        put("fill-extrusion-height", property("height"))
                        put("fill-extrusion-base", property("min_height"))
                        put("fill-extrusion-opacity", BUILDING_OPACITY)
                    }
                }
                // 地名由手机画成图片，始终朝向屏幕；道路优先，其次是大的地方。
                addJsonObject {
                    put("id", NAMES); put("type", "symbol"); put("source", "city"); put("source-layer", "labels"); put("filter", names(false))
                    putJsonObject("layout") {
                        shown(NAMES)
                        put("icon-image", list("concat", NAME_PREFIX, property("class"), ":", property("name")))
                        put("icon-rotation-alignment", "viewport")
                        put("icon-pitch-alignment", "viewport")
                        put("icon-padding", 28) // 同一条路在瓦片里有多处名称，留出距离免得挤在一起
                        put("symbol-sort-key", list("-", list("case", list("==", property("class"), "road"), 0, 1000000), property("weight")))
                    }
                }
            }
            marks("here", MARKS, true, list("==", property("icon"), HERE))
            marks("vehicle", VEHICLES, true, null)
            marks("marks", MARKS, false, list("!=", property("icon"), HERE))
        }
    }.toString()

    private fun kotlinx.serialization.json.JsonArrayBuilder.line(id: String, main: Boolean, color: String, width: Int) = addJsonObject {
        put("id", id); put("type", "line"); put("source", ROUTE); put("filter", chosen(main))
        putJsonObject("layout") { put("line-cap", "round"); put("line-join", "round") }
        putJsonObject("paint") { put("line-color", property(color)); put("line-width", width) }
    }

    /** [flat]：贴在地面上，随地图转动和倾斜；否则始终朝向屏幕。 */
    private fun kotlinx.serialization.json.JsonArrayBuilder.marks(id: String, source: String, flat: Boolean, filter: JsonArray?) = addJsonObject {
        put("id", id); put("type", "symbol"); put("source", source)
        filter?.let { put("filter", it) }
        putJsonObject("layout") {
            put("icon-image", property("icon"))
            put("icon-anchor", property("anchor"))
            put("icon-rotate", property("bearing"))
            put("icon-rotation-alignment", if (flat) "map" else "viewport")
            put("icon-pitch-alignment", if (flat) "map" else "viewport")
            put("icon-allow-overlap", true)
            put("icon-ignore-placement", true)
        }
    }

    /** 当前比例要显示的地名。导航时不写楼名，它们会挡住道路，与桌面端相同。 */
    fun names(driving: Boolean): JsonArray {
        val scale = list("<=", property("min_zoom"), list("+", list("zoom"), 1)) // 服务端按 256 像素的瓦片分级，比地图控件多一级
        return if (driving) list("all", scale, list("!=", property("class"), "building")) else scale
    }

    /** 名称图片的编号，格式为 name:类别:名称。 */
    const val NAME_PREFIX = "name:"
    const val BUILDING_OPACITY = 0.85

    /** 导航时更透明，不挡住路线。 */
    const val BUILDING_OPACITY_DRIVING = 0.6

    private fun chosen(main: Boolean) = list("==", property("main"), main)
    private fun property(name: String) = list("get", name)
    private fun list(vararg items: Any) = JsonArray(items.map {
        when (it) {
            is JsonArray -> it
            is String -> JsonPrimitive(it)
            is Number -> JsonPrimitive(it)
            is Boolean -> JsonPrimitive(it)
            else -> error("$it")
        }
    })
    private fun hex(c: Color) = "#%06X".format(c.toArgb() and 0xFFFFFF)

    /** 选中的路线，以及可以换的其他路线（行驶中不画）；颜色与路线卡相同。 */
    fun routes(route: Route?, choices: List<RouteChoice>, showOthers: Boolean, colors: P1Colors): String {
        if (route == null) return collection().toString()
        // 与选中路线走法相同的模式不重复画；颜色取合并后的第一种。
        val mine = choices.firstOrNull { route.mode in it.modes }
        fun line(r: Route, mode: String, main: Boolean) = feature("LineString", buildJsonArray { r.polyline.forEach { add(at(it)) } }) {
            put("main", main); put("color", hex(colors.route(mode))); put("edge", hex(colors.routeEdge(mode)))
        }
        return collection(choices.filter { showOthers && it !== mine }.map { line(it.route, it.modes.first(), false) } + line(route, mine?.modes?.first() ?: route.mode, true)).toString()
    }

    fun marks(start: Place?, destination: Place?, here: Fix?, driving: Boolean): String = collection(
        listOfNotNull(
            // 导航时车辆就是当前位置；起点是“我的位置”时也不必再画一个圆点。
            here?.takeIf { !driving }?.let { mark(it.at, HERE) },
            start?.takeIf { !it.isHere || here == null }?.let { mark(it.at, START) },
            destination?.let { mark(it.at, END, anchor = "bottom") },
        ),
    ).toString()

    fun vehicle(at: GeoPoint?, bearing: Double = 0.0): String = collection(listOfNotNull(at?.let { mark(it, VEHICLE, bearing = bearing) })).toString()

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
