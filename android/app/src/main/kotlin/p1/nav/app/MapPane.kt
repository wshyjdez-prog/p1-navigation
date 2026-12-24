package p1.nav.app

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Typeface
import android.os.SystemClock
import android.text.TextPaint
import android.text.TextUtils
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameMillis
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.viewinterop.AndroidView
import androidx.compose.foundation.layout.fillMaxSize
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import org.maplibre.android.MapLibre
import org.maplibre.android.camera.CameraPosition
import org.maplibre.android.camera.CameraUpdateFactory
import org.maplibre.android.geometry.LatLng
import org.maplibre.android.geometry.LatLngBounds
import org.maplibre.android.maps.MapLibreMap
import org.maplibre.android.maps.MapLibreMapOptions
import org.maplibre.android.maps.MapView
import org.maplibre.android.maps.Style
import org.maplibre.android.module.http.HttpRequestUtil
import org.maplibre.android.style.expressions.Expression
import org.maplibre.android.style.layers.Property
import org.maplibre.android.style.layers.PropertyFactory.fillExtrusionOpacity
import org.maplibre.android.style.layers.PropertyFactory.visibility
import org.maplibre.android.style.layers.SymbolLayer
import org.maplibre.android.style.sources.GeoJsonSource
import p1.nav.core.ApiClient
import p1.nav.core.GeoPoint
import p1.nav.core.MapCommand
import p1.nav.core.Navigator
import p1.nav.core.NavigatorState
import p1.nav.core.routeChoices

/** 地图视角。界面重建后恢复到原处。 */
class MapMemory {
    var camera: CameraPosition? = null
    var left = 0
    var top = 0
    var bottom = 0

    /** 地图现在是倾斜的（3D 城市图层，而且比例够大）。 */
    internal var tilted = false

    /** 镜头正跟着车辆。手指碰到地图时立即停止，不等界面刷新。 */
    internal var following = false

    /** 比例够大，看得到建筑。 */
    val showsBuildings get() = (camera?.zoom ?: 0.0) >= CITY_ZOOM

    /** 把一个位置放在没有被卡片遮住的区域中央。 */
    fun lookAt(p: GeoPoint, zoom: Double) = CameraUpdateFactory.newCameraPosition(
        CameraPosition.Builder().target(LatLng(p.latitude, p.longitude)).zoom(zoom).padding(left.toDouble(), top.toDouble(), 0.0, bottom.toDouble()).build(),
    )
}

/** 开源地图控件 MapLibre。只在这个文件里使用它的接口。 */
@Composable
fun MapPane(state: NavigatorState, dark: Boolean, city: Boolean, navigator: Navigator, memory: MapMemory, following: Boolean, onFollow: (Boolean) -> Unit, onLongPress: (GeoPoint) -> Unit) {
    val context = LocalContext.current
    val colors = LocalP1Colors.current
    val tellFollowing by rememberUpdatedState(onFollow)
    val setFollowing = { on: Boolean ->
        if (!on) memory.following = false
        tellFollowing(on)
    }
    val showCity by rememberUpdatedState(city)
    val paint by rememberUpdatedState(colors)
    val longPress by rememberUpdatedState(onLongPress)
    var map by remember { mutableStateOf<MapLibreMap?>(null) }
    var style by remember { mutableStateOf<Style?>(null) }
    val view = remember {
        val options = MapLibreMapOptions.createFromAttributes(context)
            .logoEnabled(false).attributionEnabled(false).compassEnabled(false) // 数据来源由界面显示
            .rotateGesturesEnabled(false).tiltGesturesEnabled(false) // 平面底图是带文字的图片；倾斜后才能转动
            .minZoomPreference(3.0).maxZoomPreference(19.0)
        memory.camera?.let { options.camera(it) }
        MapView(context, options).apply { onCreate(null) }
    }

    val owner = LocalLifecycleOwner.current
    DisposableEffect(owner, view) {
        val observer = LifecycleEventObserver { _, event ->
            when (event) {
                Lifecycle.Event.ON_START -> view.onStart()
                Lifecycle.Event.ON_RESUME -> view.onResume()
                Lifecycle.Event.ON_PAUSE -> view.onPause()
                Lifecycle.Event.ON_STOP -> view.onStop()
                else -> Unit
            }
        }
        owner.lifecycle.addObserver(observer)
        onDispose {
            owner.lifecycle.removeObserver(observer)
            if (owner.lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)) view.onPause()
            if (owner.lifecycle.currentState.isAtLeast(Lifecycle.State.STARTED)) view.onStop()
            view.onDestroy()
        }
    }

    LaunchedEffect(view) {
        view.getMapAsync { m ->
            m.addOnCameraIdleListener {
                memory.camera = m.cameraPosition
                navigator.viewCenter = m.cameraPosition.target?.let { GeoPoint(it.latitude, it.longitude) }
                m.settleTilt(memory, showCity)
            }
            m.addOnCameraMoveStartedListener { reason -> if (reason == MapLibreMap.OnCameraMoveStartedListener.REASON_API_GESTURE) setFollowing(false) }
            m.addOnMapLongClickListener {
                longPress(GeoPoint(it.latitude, it.longitude))
                true
            }
            // 地名用到时才画；不再显示的由地图控件清除。
            view.addOnStyleImageMissingListener { id -> nameImage(id, paint, context.resources.displayMetrics.density)?.let { m.style?.addImage(id, it) } }
            map = m
        }
    }

    // 换服务器、城市或主题时换样式；视角和标记不变。平面与 3D 图层在同一个样式里，切换时不用重新载入。
    val api = navigator.api
    LaunchedEffect(map, api, state.dataset, dark) {
        val m = map ?: return@LaunchedEffect
        style = null
        m.setStyle(styleFor(api, state, dark, colors, showCity)) { loaded ->
            for ((name, image) in markers(context, colors)) loaded.addImage(name, image)
            style = loaded
        }
    }
    LaunchedEffect(style, state.route, state.routes, state.drive == null) { style?.set(MapStyle.ROUTE, MapStyle.routes(state.route, routeChoices(state.routes), state.drive == null, colors)) }
    LaunchedEffect(style, state.start, state.destination, state.here, state.drive != null) {
        style?.set(MapStyle.MARKS, MapStyle.marks(state.start, state.destination, state.here, state.drive != null))
    }
    LaunchedEffect(style, city) {
        for ((id, on) in MapStyle.visibility(city)) style?.getLayer(id)?.setProperties(visibility(if (on) Property.VISIBLE else Property.NONE))
    }
    LaunchedEffect(style, state.drive == null) {
        val driving = state.drive != null
        style?.getLayer(MapStyle.BUILDINGS)?.setProperties(fillExtrusionOpacity((if (driving) MapStyle.BUILDING_OPACITY_DRIVING else MapStyle.BUILDING_OPACITY).toFloat()))
        style?.getLayerAs<SymbolLayer>(MapStyle.NAMES)?.setFilter(Expression.raw(MapStyle.names(driving).toString()))
    }
    val here = state.here.takeIf { state.drive == null }
    LaunchedEffect(style, here) { style?.set(MapStyle.ACCURACY, MapStyle.accuracy(here)) }

    // 车辆平滑移动；镜头跟着它。手指移动地图后停止跟随，点“回到车辆”恢复。
    val vehicle = state.drive?.position
    val motion = remember { VehicleMotion() }
    val follow = remember { FollowCamera() }
    val speed by rememberUpdatedState(vehicle?.speedMps ?: 0.0)
    LaunchedEffect(vehicle?.sequence) { if (vehicle == null) motion.clear() else motion.move(vehicle, SystemClock.uptimeMillis()) }
    LaunchedEffect(map, style, vehicle != null, following, city) {
        val m = map ?: return@LaunchedEffect
        memory.following = following && vehicle != null
        if (vehicle == null) {
            style?.set(MapStyle.VEHICLES, MapStyle.vehicle(null))
            m.settleTilt(memory, city)
            return@LaunchedEffect
        }
        if (memory.following) follow.start(m.cameraPosition.look(), SystemClock.uptimeMillis()) else m.settleTilt(memory, city)
        var shown: VehicleMotion.Pose? = null
        var looked: Look? = null
        var drawn = 0L
        while (true) withFrameMillis { now ->
            if (now - drawn < FRAME_MS) return@withFrameMillis
            drawn = now
            val pose = motion.pose(now) ?: return@withFrameMillis
            if (pose != shown) style?.set(MapStyle.VEHICLES, MapStyle.vehicle(pose.at, pose.bearing))
            shown = pose
            if (!memory.following) return@withFrameMillis
            val look = follow.next(pose, speed, city, memory.left, memory.top, memory.bottom, view.height, now)
            if (looked?.isNear(look) == true) return@withFrameMillis // 停着时不重画地图
            looked = look
            m.allowTilt(memory, look.tilt > 1)
            m.moveCamera(CameraUpdateFactory.newCameraPosition(look.position()))
        }
    }

    LaunchedEffect(map) {
        val m = map ?: return@LaunchedEffect
        navigator.map.collect { command ->
            when (command) {
                is MapCommand.Zoom ->
                    if (memory.following) follow.zoomBy(if (command.closer) 1.0 else -1.0)
                    else m.animateCamera(if (command.closer) CameraUpdateFactory.zoomIn() else CameraUpdateFactory.zoomOut())
                is MapCommand.Show -> m.animateCamera(memory.lookAt(command.at, maxOf(m.cameraPosition.zoom, 14.0)))
                is MapCommand.ShowRoute -> {
                    setFollowing(false)
                    val box = LatLngBounds.Builder().includes(command.route.polyline.map { LatLng(it.latitude, it.longitude) }).build()
                    m.moveCamera(CameraUpdateFactory.paddingTo(0.0, 0.0, 0.0, 0.0)) // 下面已含边距，不要与 lookAt 的叠加
                    val side = (40 * context.resources.displayMetrics.density).toInt()
                    // 全程路线总是平着看；比例够大时停下后再倾斜。
                    m.allowTilt(memory, false)
                    m.animateCamera(CameraUpdateFactory.newLatLngBounds(box, 0.0, 0.0, memory.left + side, memory.top + side, side, memory.bottom + side))
                }
                MapCommand.FollowVehicle -> setFollowing(true)
            }
        }
    }
    AndroidView({ view }, Modifier.fillMaxSize())
}

/** 跟随车辆时每秒最多约 30 帧，省电。 */
private const val FRAME_MS = 30L

private fun CameraPosition.look() = Look(
    target.let { GeoPoint(it?.latitude ?: 0.0, it?.longitude ?: 0.0) }, zoom, tilt, bearing,
    padding?.getOrNull(0) ?: 0.0, padding?.getOrNull(1) ?: 0.0, padding?.getOrNull(3) ?: 0.0,
)

private fun Look.position() = CameraPosition.Builder().target(LatLng(at.latitude, at.longitude)).zoom(zoom).tilt(tilt).bearing((bearing % 360 + 360) % 360).padding(left, top, 0.0, bottom).build()

/** 倾斜时才能用手指转动和改变倾角。 */
private fun MapLibreMap.allowTilt(memory: MapMemory, on: Boolean) {
    if (memory.tilted == on) return
    memory.tilted = on
    uiSettings.isRotateGesturesEnabled = on
    uiSettings.isTiltGesturesEnabled = on
}

/** 3D 城市图层在比例够大时倾斜，缩小或关闭后回到正北朝上的平面。跟随车辆时由镜头决定。 */
private fun MapLibreMap.settleTilt(memory: MapMemory, city: Boolean) {
    if (memory.following) return
    val now = cameraPosition
    val on = tilts(city, now.zoom, memory.tilted)
    if (on == memory.tilted) return
    allowTilt(memory, on)
    animateCamera(CameraUpdateFactory.newCameraPosition(CameraPosition.Builder(now).tilt(if (on) CITY_TILT else 0.0).bearing(if (on) now.bearing else 0.0).build()), 600)
}

private fun styleFor(api: ApiClient?, state: NavigatorState, dark: Boolean, colors: P1Colors, city: Boolean): Style.Builder {
    val dataset = state.dataset
    if (api != null) {
        HttpRequestUtil.setOkHttpClient(api.tiles)
        // 地图控件在手机没有联网时不发请求；调试通道不需要手机联网。
        MapLibre.setConnected(if (api.address.isLocal) true else null)
    }
    val urls = if (api != null && dataset != null) MapUrls(api.tileTemplate(dataset, dark), api.tileTemplate(dataset, dark, names = false), api.vectorTemplate(dataset)) else null
    return Style.Builder().fromJson(MapStyle.style(dataset, urls, colors, city))
}

private fun Style.set(source: String, geoJson: String) { getSourceAs<GeoJsonSource>(source)?.setGeoJson(geoJson) }

/** 起点、终点、车辆和我的位置的图标，与桌面端相同，见 design.md 第 8.2 节。 */
internal fun markers(context: Context, colors: P1Colors): Map<String, Bitmap> {
    val d = context.resources.displayMetrics.density
    fun draw(width: Int, height: Int, paint: Canvas.() -> Unit): Bitmap =
        Bitmap.createBitmap((width * d).toInt(), (height * d).toInt(), Bitmap.Config.ARGB_8888).also { Canvas(it).apply { scale(d, d) }.paint() }
    fun fill(color: Int) = Paint(Paint.ANTI_ALIAS_FLAG).apply { this.color = color }
    fun stroke(color: Int, width: Float) = fill(color).apply { style = Paint.Style.STROKE; strokeWidth = width; strokeJoin = Paint.Join.ROUND; strokeCap = Paint.Cap.ROUND }
    fun path(vararg p: Float, close: Boolean = true) = Path().apply { moveTo(p[0], p[1]); for (i in 2 until p.size step 2) lineTo(p[i], p[i + 1]); if (close) close() }
    val white = 0xFFFFFFFF.toInt()
    val blue = colors.position.toArgb()
    return mapOf(
        MapStyle.START to draw(28, 28) {
            drawCircle(14f, 14f, 12f, fill(white))
            drawCircle(14f, 14f, 8f, stroke(blue, 4.5f))
        },
        // 红色旗标：切角方块加尖脚。
        MapStyle.END to draw(40, 50) {
            val pin = path(6f, 3f, 30f, 3f, 37f, 10f, 37f, 34f, 27f, 34f, 20f, 47f, 13f, 34f, 3f, 34f, 3f, 6f)
            drawPath(pin, stroke(white, 4f))
            drawPath(pin, fill(Chrome.pin.toArgb()))
            val flag = stroke(white, 2.4f)
            drawPath(path(13f, 28f, 13f, 10f, 28f, 10f, 24.5f, 15f, 28f, 20f, 13f, 20f, close = false), flag)
        },
        // 车辆：蓝白描边的双色箭头和淡色光圈。
        MapStyle.VEHICLE to draw(60, 60) {
            drawCircle(30f, 30f, 28f, fill(blue).apply { alpha = 46 })
            val whole = path(30f, 11f, 44.5f, 45f, 30f, 37.5f, 15.5f, 45f)
            drawPath(whole, stroke(white, 6f))
            drawPath(path(30f, 11f, 30f, 37.5f, 15.5f, 45f), fill(colors.position.lighter(0.42f).toArgb()))
            drawPath(path(30f, 11f, 44.5f, 45f, 30f, 37.5f), fill(blue))
        },
        MapStyle.HERE to draw(26, 26) {
            drawCircle(13f, 13f, 11f, fill(white))
            drawCircle(13f, 13f, 7.5f, fill(blue))
        },
        // 沿路线重复的行驶方向，图形朝右。
        MapStyle.ARROW to draw(10, 10) { drawPath(path(3f, 2f, 7f, 5f, 3f, 8f, close = false), stroke(white, 1.7f)) },
    )
}

/** 地图上的一个名称，[id] 见 [MapStyle.NAME_PREFIX]；不是名称时返回 null。颜色和字号的区分与桌面端相同。 */
internal fun nameImage(id: String, colors: P1Colors, density: Float): Bitmap? {
    if (!id.startsWith(MapStyle.NAME_PREFIX)) return null
    val (kind, name) = id.removePrefix(MapStyle.NAME_PREFIX).split(':', limit = 2).takeIf { it.size == 2 } ?: return null
    if (name.isBlank()) return null
    val text = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
        textSize = (if (kind == "building") 11.5f else 13f) * density
        if (kind == "water") textSkewX = -0.2f
        if (kind == "road") typeface = Typeface.DEFAULT_BOLD
    }
    val shown = TextUtils.ellipsize(name, text, 180 * density, TextUtils.TruncateAt.END).toString()
    val halo = 3 * density
    val image = Bitmap.createBitmap((text.measureText(shown) + 2 * halo).toInt() + 1, (text.descent() - text.ascent() + halo).toInt() + 1, Bitmap.Config.ARGB_8888)
    val canvas = Canvas(image)
    val y = halo / 2 - text.ascent()
    canvas.drawText(shown, halo, y, TextPaint(text).apply { style = Paint.Style.STROKE; strokeWidth = halo; strokeJoin = Paint.Join.ROUND; color = colors.nameHalo.toArgb() })
    canvas.drawText(shown, halo, y, text.apply { color = (if (kind == "water") colors.waterName else colors.placeName).toArgb() })
    return image
}

private fun androidx.compose.ui.graphics.Color.lighter(by: Float) = copy(red = red + (1 - red) * by, green = green + (1 - green) * by, blue = blue + (1 - blue) * by)
