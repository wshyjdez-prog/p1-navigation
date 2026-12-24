package p1.nav.app

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Typeface
import android.view.Gravity
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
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
import org.maplibre.android.style.sources.GeoJsonSource
import p1.nav.core.ApiClient
import p1.nav.core.GeoPoint
import p1.nav.core.MapCommand
import p1.nav.core.Navigator
import p1.nav.core.NavigatorState

/** 地图视角。界面重建后恢复到原处。 */
class MapMemory {
    var camera: CameraPosition? = null
    var top = 0
    var bottom = 0

    /** 把一个位置放在没有被卡片遮住的区域中央。 */
    fun lookAt(p: GeoPoint, zoom: Double) = CameraUpdateFactory.newCameraPosition(
        CameraPosition.Builder().target(LatLng(p.latitude, p.longitude)).zoom(zoom).padding(0.0, top.toDouble(), 0.0, bottom.toDouble()).build(),
    )
}

/** 开源地图控件 MapLibre。只在这个文件里使用它的接口。 */
@Composable
fun MapPane(state: NavigatorState, dark: Boolean, navigator: Navigator, memory: MapMemory, following: Boolean, onFollow: (Boolean) -> Unit, onLongPress: (GeoPoint) -> Unit) {
    val context = LocalContext.current
    val colors = LocalP1Colors.current
    val setFollowing by rememberUpdatedState(onFollow)
    val longPress by rememberUpdatedState(onLongPress)
    var map by remember { mutableStateOf<MapLibreMap?>(null) }
    var style by remember { mutableStateOf<Style?>(null) }
    val view = remember {
        val options = MapLibreMapOptions.createFromAttributes(context)
            .logoEnabled(false).attributionEnabled(false).compassEnabled(false) // 数据来源由界面显示
            .rotateGesturesEnabled(false).tiltGesturesEnabled(false) // 底图是带文字的图片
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
            }
            m.addOnCameraMoveStartedListener { reason -> if (reason == MapLibreMap.OnCameraMoveStartedListener.REASON_API_GESTURE) setFollowing(false) }
            m.addOnMapLongClickListener {
                longPress(GeoPoint(it.latitude, it.longitude))
                true
            }
            map = m
        }
    }

    // 换服务器、城市或主题时换样式；视角和标记不变。
    val api = navigator.api
    LaunchedEffect(map, api, state.dataset, dark) {
        val m = map ?: return@LaunchedEffect
        style = null
        m.setStyle(styleFor(api, state, dark, colors)) { loaded ->
            for ((name, image) in markers(context, colors)) loaded.addImage(name, image)
            style = loaded
        }
    }
    LaunchedEffect(style, state.route) { style?.set(MapStyle.ROUTE, MapStyle.route(state.route)) }
    LaunchedEffect(style, state.start, state.destination, state.here, state.drive?.position) {
        style?.set(MapStyle.MARKS, MapStyle.marks(state.start, state.destination, state.here, state.drive?.position))
    }
    val here = state.here.takeIf { state.drive == null }
    LaunchedEffect(style, here) { style?.set(MapStyle.ACCURACY, MapStyle.accuracy(here)) }

    // 跟随车辆：手指移动地图后停止，点“回到车辆”恢复。
    val vehicle = state.drive?.position
    LaunchedEffect(map, vehicle?.sequence, following) {
        val m = map ?: return@LaunchedEffect
        if (!following || vehicle == null) return@LaunchedEffect
        val zoom = m.cameraPosition.zoom.let { if (it < 14.5 || it > 18) 16.0 else it }
        m.animateCamera(memory.lookAt(vehicle.at, zoom), 900)
    }

    LaunchedEffect(map) {
        val m = map ?: return@LaunchedEffect
        navigator.map.collect { command ->
            when (command) {
                is MapCommand.Zoom -> m.animateCamera(if (command.closer) CameraUpdateFactory.zoomIn() else CameraUpdateFactory.zoomOut())
                is MapCommand.Show -> m.animateCamera(memory.lookAt(command.at, maxOf(m.cameraPosition.zoom, 14.0)))
                is MapCommand.ShowRoute -> {
                    setFollowing(false)
                    val box = LatLngBounds.Builder().includes(command.route.polyline.map { LatLng(it.latitude, it.longitude) }).build()
                    m.moveCamera(CameraUpdateFactory.paddingTo(0.0, 0.0, 0.0, 0.0)) // 下面已含边距，不要与 lookAt 的叠加
                    val side = (40 * context.resources.displayMetrics.density).toInt()
                    m.animateCamera(CameraUpdateFactory.newLatLngBounds(box, side, memory.top + side, side, memory.bottom + side))
                }
                MapCommand.FollowVehicle -> setFollowing(true)
            }
        }
    }
    AndroidView({ view }, Modifier.fillMaxSize())
}

private fun styleFor(api: ApiClient?, state: NavigatorState, dark: Boolean, colors: P1Colors): Style.Builder {
    val dataset = state.dataset
    if (api != null) {
        HttpRequestUtil.setOkHttpClient(api.tiles)
        // 地图控件在手机没有联网时不发请求；调试通道不需要手机联网。
        MapLibre.setConnected(if (api.address.isLocal) true else null)
    }
    val url = if (api != null && dataset != null) api.tileTemplate(dataset, dark) else null
    return Style.Builder().fromJson(MapStyle.style(dataset, url, colors))
}

private fun Style.set(source: String, geoJson: String) { getSourceAs<GeoJsonSource>(source)?.setGeoJson(geoJson) }

/** 起点、终点、车辆和我的位置的图标，颜色见 design.md 第 9.2 节。 */
private fun markers(context: Context, colors: P1Colors): Map<String, Bitmap> {
    val d = context.resources.displayMetrics.density
    fun draw(width: Int, height: Int, paint: Canvas.() -> Unit): Bitmap =
        Bitmap.createBitmap((width * d).toInt(), (height * d).toInt(), Bitmap.Config.ARGB_8888).also { Canvas(it).apply { scale(d, d) }.paint() }
    val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    val edge = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeWidth = 3f; strokeJoin = Paint.Join.ROUND; color = colors.positionEdge.toArgb() }
    val letter = Paint(Paint.ANTI_ALIAS_FLAG).apply { textAlign = Paint.Align.CENTER; textSize = 15f; typeface = Typeface.DEFAULT_BOLD; color = colors.positionEdge.toArgb() }
    return mapOf(
        MapStyle.START to draw(32, 32) {
            fill.color = colors.route.toArgb()
            drawCircle(16f, 16f, 13f, fill)
            drawCircle(16f, 16f, 13f, edge)
            drawText("A", 16f, 21.3f, letter)
        },
        MapStyle.END to draw(36, 46) {
            fill.color = colors.error.toArgb()
            val pin = Path().apply {
                moveTo(18f, 43f)
                cubicTo(8f, 30f, 4f, 24f, 4f, 17f)
                arcTo(4f, 3f, 32f, 31f, 180f, 180f, false)
                cubicTo(32f, 24f, 28f, 30f, 18f, 43f)
                close()
            }
            drawPath(pin, fill)
            drawPath(pin, edge)
            drawText("B", 18f, 22.3f, letter)
        },
        MapStyle.VEHICLE to draw(40, 40) {
            fill.color = colors.position.toArgb()
            val arrow = Path().apply { moveTo(20f, 4f); lineTo(33f, 34f); lineTo(20f, 27f); lineTo(7f, 34f); close() }
            drawPath(arrow, edge)
            drawPath(arrow, fill)
        },
        MapStyle.HERE to draw(24, 24) {
            fill.color = colors.position.toArgb()
            drawCircle(12f, 12f, 8f, fill)
            drawCircle(12f, 12f, 8f, edge)
        },
    )
}
