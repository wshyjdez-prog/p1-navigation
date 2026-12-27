package p1.nav.core

import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import okhttp3.OkHttpClient
import java.time.LocalDateTime
import java.time.format.DateTimeFormatter

/** 起点或终点。[isHere]：起点是“我的位置”，规划时使用最新的定位。 */
data class Place(val name: String, val at: GeoPoint, val detail: String = "", val isHere: Boolean = false)

sealed interface Link {
    data object Connecting : Link
    data object Online : Link
    data class Failed(val reason: String) : Link
}

/** 正在进行的导航。 */
data class Drive(
    val simulated: Boolean,
    val paused: Boolean = false,
    val preparing: Boolean = true,
    val position: MatchedPosition? = null,
    val next: NextManeuver? = null,
    val remainingMeters: Double? = null,
    val remainingSeconds: Double? = null,
    val multiplier: Int = 1,
    /** 需要用户知道的情况，例如“连接中断，正在重连…”；正常时为 null。 */
    val problem: String? = null,
)

data class Notice(val text: String, val error: Boolean, val id: Long)

sealed interface Voice {
    data object Idle : Voice
    data object Preparing : Voice
    data class Listening(val partial: String = "") : Voice
    data class Thinking(val heard: String) : Voice
}

data class NavigatorState(
    val link: Link = Link.Connecting,
    val datasets: List<Dataset> = emptyList(),
    val dataset: Dataset? = null,
    val start: Place? = null,
    val destination: Place? = null,
    /** 选中的路线。 */
    val route: Route? = null,
    /** 各模式的规划结果，含选中的一条；只在规划后、导航前使用。 */
    val routes: Map<String, Route> = emptyMap(),
    val planning: Boolean = false,
    /** 选中的路线已经有了，正在规划其他模式供比较。 */
    val comparing: Boolean = false,
    val here: Fix? = null,
    val locating: Boolean = false,
    val drive: Drive? = null,
    val arrived: Boolean = false,
    val notice: Notice? = null,
    val question: String? = null,
    val voice: Voice = Voice.Idle,
)

/** 地图要做的动作。 */
sealed interface MapCommand {
    data class Zoom(val closer: Boolean) : MapCommand
    data class Show(val at: GeoPoint) : MapCommand
    data class ShowRoute(val route: Route) : MapCommand
    data object FollowVehicle : MapCommand
}

/**
 * 应用的全部状态和操作，与安卓界面无关。界面显示 [state]、调用这里的方法；
 * 网络、定位、语音都不阻塞调用者。只在主线程（[scope] 的调度器）使用。
 */
class Navigator(
    private val scope: CoroutineScope,
    private val store: SettingsStore,
    private val rules: VoiceRules,
    private val gps: LocationFeed,
    private val speaker: Speaker,
    private val speech: SpeechInput,
    private val http: OkHttpClient = OkHttpClient(),
    private val clock: () -> Long = System::currentTimeMillis,
    private val simulationStepMs: Long = SimulatedVehicle.STEP_MS,
) {
    private val _state = MutableStateFlow(NavigatorState())
    val state: StateFlow<NavigatorState> = _state.asStateFlow()
    private val _map = MutableSharedFlow<MapCommand>(extraBufferCapacity = 16)
    val map: SharedFlow<MapCommand> = _map.asSharedFlow()

    /** 地图中心，由界面更新；语音查找地点时没有定位就用它。 */
    var viewCenter: GeoPoint? = null

    var api: ApiClient? = null
        private set

    private var connecting: Job? = null
    private var planning: Job? = null
    private var understanding: Job? = null
    private var phrasesGiven = false
    private var vocabulary: Pair<String, GeoPoint>? = null // 词表里的地名来自哪张地图、哪个位置附近
    private var questionTimer: Job? = null
    private var simulation: Job? = null
    private var locateTimer: Job? = null
    private var session: NavigationSession? = null
    private var vehicle: SimulatedVehicle? = null
    private var pendingDestination: Place? = null
    private var question: Question? = null
    private var locationAllowed = false
    private var visible = false
    private var gpsOn = false
    private var gpsProblem: String? = null
    private var locateAsStart = false
    private var noticeId = 0L
    private var hereReceivedMs = 0L
    private var matchedSequence = 0L
    private var parkedRetry = false
    private var heard = ""
    private val held = ArrayDeque<Pair<Announcement, Long>>()

    private class Question(val basis: Basis, val yes: () -> Unit)
    private data class Basis(val dataset: String?, val driving: Boolean, val start: Place?, val destination: Place?)

    private val now get() = _state.value
    private val settings get() = store.settings.value
    private fun basis() = Basis(now.dataset?.id, now.drive != null, now.start, now.destination)

    // ---- 连接与地图 ----

    /** 按设置中的地址连接服务器并取得城市列表。 */
    fun connect() {
        connecting?.cancel()
        stopDrive()
        cancelPlanning()
        understanding?.cancel()
        closeQuestion()
        api = null
        _state.update { it.copy(link = Link.Connecting, datasets = emptyList(), dataset = null, route = null) }
        connecting = scope.launch {
            try {
                val client = ApiClient(ServerAddress.parse(settings.address), settings.token, http)
                client.health()
                val list = client.datasets()
                api = client
                _state.update { it.copy(link = Link.Online, datasets = list) }
                (list.firstOrNull { it.id == settings.datasetId } ?: list.singleOrNull())?.let { openDataset(it.id) }
                if (list.isEmpty()) notify("服务器上还没有地图", true)
            } catch (e: ApiException) {
                _state.update { it.copy(link = Link.Failed(e.message)) }
            } catch (e: IllegalArgumentException) {
                _state.update { it.copy(link = Link.Failed(e.message ?: "服务器地址无效")) }
            }
        }
    }

    fun openDataset(id: String) {
        val dataset = now.datasets.firstOrNull { it.id == id } ?: return
        if (now.dataset?.id == id) return
        stopDrive()
        cancelPlanning()
        closeQuestion()
        store.update { it.copy(datasetId = id) }
        _state.update { it.copy(dataset = dataset, start = null, destination = null, route = null, arrived = false) }
        (dataset.center ?: dataset.bounds?.center)?.let { _map.tryEmit(MapCommand.Show(it)) }
    }

    /** 服务端更新了地图：重新取列表，之后的瓦片和路线都用新数据。 */
    private fun datasetChanged() {
        notify("服务器上的地图已更新，正在重新载入", true)
        connect()
    }

    /** 回到应用时：之前没连上就重试；已连上则看地图有没有更新，否则底图会因版本不符变成空白。 */
    private fun refresh() {
        if (now.link is Link.Failed) return connect()
        val client = api ?: return
        if (now.drive != null) return
        connecting = scope.launch {
            val list = try {
                client.datasets()
            } catch (_: ApiException) {
                return@launch // 保留现有地图；下一次操作会说明原因
            }
            if (now.drive != null) return@launch
            val current = now.dataset
            if (current != null && list.none { it.id == current.id && it.tiles.revision == current.tiles.revision }) datasetChanged()
            else _state.update { it.copy(datasets = list) }
        }
    }

    // ---- 起终点与规划 ----

    fun setStart(place: Place) {
        if (now.drive != null) return notify("导航中不能修改起点，请先停止导航", true)
        cancelPlanning()
        _state.update { it.copy(start = place, route = null, arrived = false) }
        checkQuestion()
        if (now.destination != null) plan()
    }

    /** 导航中更换目的地要先确认。 */
    fun setDestination(place: Place) {
        if (now.drive != null) {
            ask("要把目的地改为${place.name}吗？") { rerouteTo(place) }
            return
        }
        applyDestination(place)
        if (now.start != null) plan() else notify("已设为终点，请再设置起点")
    }

    private fun applyDestination(place: Place) {
        cancelPlanning()
        val here = now.here
        _state.update { it.copy(destination = place, route = null, arrived = false, start = it.start ?: here?.let { h -> myPlace(h.at) }) }
        checkQuestion()
    }

    fun swapEnds() {
        if (now.drive != null) return
        cancelPlanning()
        _state.update { it.copy(start = it.destination?.copy(isHere = false), destination = it.start?.copy(isHere = false), route = null, arrived = false) }
        checkQuestion()
        if (now.start != null && now.destination != null) plan()
    }

    fun clearRoute() {
        if (now.drive != null) return notify("导航中不能清除路线，请先停止导航", true)
        cancelPlanning()
        closeQuestion()
        _state.update { it.copy(start = null, destination = null, route = null, arrived = false) }
    }

    /** 换一种路线。已经比较过的直接换，不再请求服务器。 */
    fun setRouteMode(mode: String) {
        if (settings.routeMode == mode) return
        store.update { it.copy(routeMode = mode) }
        if (now.drive != null || now.start == null || now.destination == null) return
        val known = now.routes[mode].takeIf { now.route != null }
        if (known != null) _state.update { it.copy(route = known) } else plan()
    }

    /** 规划路线；[then] 在成功后执行。返回 false 表示缺少条件。 */
    fun plan(then: (() -> Unit)? = null): Boolean {
        val client = api ?: return false
        val dataset = now.dataset ?: return false
        val destination = now.destination ?: return false
        var start = now.start ?: return false
        if (now.drive != null) return false
        val here = now.here
        if (start.isHere && here != null && distanceMeters(here.at, start.at) > 20) {
            start = myPlace(here.at)
            _state.update { it.copy(start = start) }
        }
        cancelPlanning()
        _state.update { it.copy(planning = true, route = null, routes = emptyMap(), arrived = false) }
        planning = scope.launch {
            try {
                val mode = mode()
                val route = client.route(RouteQuery(dataset.id, start.at, destination.at, mode))
                val others = RouteModes.titles.keys.filter { it != mode && it in dataset.routeModes }
                _state.update { it.copy(planning = false, route = route, routes = mapOf(mode to route), comparing = others.isNotEmpty()) }
                _map.tryEmit(MapCommand.ShowRoute(route))
                then?.invoke()
                if (now.drive == null) compare(client, others) { RouteQuery(dataset.id, start.at, destination.at, it) }
            } catch (e: ApiException) {
                _state.update { it.copy(planning = false) }
                if (e.code == "DATASET_NOT_FOUND" || e.code == "DATASET_CHANGED") datasetChanged() else notify(e.message, true)
            }
        }
        return true
    }

    /** 规划其他模式供比较。服务端重用同一份道路，很快；某一种失败时不显示它。 */
    private suspend fun compare(client: ApiClient, modes: List<String>, query: (String) -> RouteQuery) {
        for (mode in modes) {
            val route = try {
                client.route(query(mode))
            } catch (_: ApiException) {
                continue
            }
            _state.update { it.copy(routes = it.routes + (mode to route)) }
        }
        if (modes.isNotEmpty()) _state.update { it.copy(comparing = false) }
    }

    private fun cancelPlanning() {
        planning?.cancel()
        planning = null
        if (now.planning || now.comparing) _state.update { it.copy(planning = false, comparing = false) }
    }

    private fun mode() = RouteModes.usable(settings.routeMode, now.dataset)
    private fun myPlace(at: GeoPoint) = Place("我的位置", at, "当前位置", isHere = true)

    suspend fun search(query: String?, category: String?): PoiPage {
        val client = api ?: throw ApiException("还没有连接服务器")
        val dataset = now.dataset ?: throw ApiException("请先选择城市")
        val origin = position() ?: now.start?.at ?: viewCenter ?: dataset.center ?: dataset.bounds?.center ?: throw ApiException("请先设置起点")
        return client.searchPois(dataset.id, query, category, origin)
    }

    // ---- 定位 ----

    /** 有没有定位权限，以及应用是否在屏幕上。导航时应用不在屏幕上也继续定位。 */
    fun setLocationAllowed(allowed: Boolean) {
        locationAllowed = allowed
        updateGps()
    }

    fun setVisible(value: Boolean) {
        visible = value
        updateGps()
        if (value) refresh() else cancelListening() // 离开应用后不再录音
    }

    private fun updateGps() {
        val wanted = locationAllowed && (visible || now.drive?.simulated == false)
        if (wanted == gpsOn) return
        gpsOn = wanted
        if (wanted) gps.start(gpsListener) else gps.stop()
    }

    private val gpsListener = object : LocationFeed.Listener {
        override fun onFix(fix: Fix) {
            gpsProblem = null
            hereReceivedMs = clock()
            _state.update { it.copy(here = fix) }
            if (now.drive?.simulated == false) session?.offer(fix)
            if (now.locating) finishLocating(fix)
        }

        override fun onProblem(problem: String?) {
            gpsProblem = problem
            if (problem != null && now.locating) {
                stopLocating()
                refuse(problem)
            }
            showDrive()
        }
    }

    /** 当前位置：导航中是车辆位置，否则是最近 30 秒内的定位。 */
    private fun position(): GeoPoint? =
        if (now.drive != null) now.drive?.position?.at else now.here?.takeIf { clock() - hereReceivedMs < HERE_VALID_MS }?.at

    /** 显示我的位置；[asStart] 同时设为起点。界面应先取得定位权限。 */
    fun locate(asStart: Boolean) {
        heard = ""
        locateMe(asStart)
    }

    private fun locateMe(asStart: Boolean) {
        if (now.drive != null) {
            _map.tryEmit(MapCommand.FollowVehicle)
            if (asStart) reply("导航中，车辆位置就是当前出发点")
            return
        }
        if (!locationAllowed) return refuse("没有定位权限，请在系统设置中允许，或长按地图选择起点")
        gpsProblem?.let { return refuse(it) }
        locateAsStart = asStart
        val fresh = now.here?.takeIf { clock() - hereReceivedMs < HERE_VALID_MS }
        if (fresh != null) return finishLocating(fresh)
        _state.update { it.copy(locating = true) }
        notify("正在定位你的位置…")
        locateTimer?.cancel()
        locateTimer = scope.launch {
            delay(LOCATE_MS)
            stopLocating()
            refuse("收不到 GPS 信号，请到窗边或室外再试，也可以长按地图选择起点")
        }
    }

    private fun stopLocating() {
        locateTimer?.cancel()
        _state.update { it.copy(locating = false) }
    }

    private fun finishLocating(fix: Fix) {
        stopLocating()
        val dataset = now.dataset
        _map.tryEmit(MapCommand.Show(fix.at))
        if (dataset?.bounds?.contains(fix.at) == false) return refuse("你的位置不在${dataset.name}地图范围内")
        if (!locateAsStart) return
        setStart(myPlace(fix.at))
        reply("已将当前位置设为起点")
    }

    // ---- 导航 ----

    /** 按已规划的路线开始导航。按真实定位还是模拟行驶由设置决定，按钮和语音一致。 */
    fun startDrive(): Boolean {
        val client = api ?: return false
        val route = now.route ?: return false
        val start = now.start ?: return false
        val destination = now.destination ?: return false
        if (now.drive != null) return false
        val simulated = settings.simulate
        if (!simulated && !locationAllowed) {
            notify("没有定位权限，不能按真实位置导航；可以打开“模拟行驶”", true)
            return false
        }
        cancelPlanning()
        closeQuestion()
        pendingDestination = null
        matchedSequence = 0
        vehicle = if (simulated) SimulatedVehicle(route, clock()) else null
        _state.update { it.copy(drive = Drive(simulated), arrived = false) }
        updateGps()
        session = NavigationSession(client, scope, route.routeId, RouteQuery(route.datasetId, start.at, destination.at, route.mode), simulated, sessionListener)
        if (simulated) simulation = scope.launch {
            while (true) {
                if (now.drive?.paused == false) vehicle?.let { session?.offer(it.advance()) }
                delay(simulationStepMs)
            }
        }
        _map.tryEmit(MapCommand.FollowVehicle)
        return true
    }

    /** 在地图上显示全程；没有路线时返回 false。 */
    fun overview(): Boolean {
        _map.tryEmit(MapCommand.ShowRoute(now.route ?: return false))
        return true
    }

    /** 规划后立即开始导航，用于语音“开始导航”。没有规划条件时返回 false。 */
    private fun planAndStart(): Boolean {
        if (now.drive != null) return true
        return if (now.route != null) startDrive() else plan { startDrive() }
    }

    fun stopDrive() {
        if (now.drive == null) return
        val told = session?.stop() ?: true
        held.clear()
        endDrive()
        speaker.stop()
        // 途中重新规划过，或还没比较完就出发：按现在的起终点重新比较。
        val modes = now.dataset?.routeModes.orEmpty().filter { it in RouteModes.titles }
        if (told && !now.routes.keys.containsAll(modes)) plan()
        if (!told) notify("导航已停止。暂时联系不上服务器，恢复后会通知它；最迟 5 分钟后它也会自行结束")
    }

    private fun endDrive() {
        session = null
        simulation?.cancel()
        simulation = null
        vehicle = null
        pendingDestination = null
        _state.update { it.copy(drive = null) }
        checkQuestion()
        updateGps()
    }

    fun setPaused(paused: Boolean): Boolean {
        val current = session ?: return false
        if (current.paused == paused) return false
        current.setPaused(paused)
        return true
    }

    fun setMultiplier(value: Int) {
        val car = vehicle ?: return
        car.multiplier = value
        showDrive()
    }

    /** 模拟行驶时把车辆移到别处，用来演示偏航和重新规划。 */
    fun moveVehicle(at: GeoPoint) {
        vehicle?.moveTo(at)
        parkedRetry = false
    }

    /** 从当前位置重新规划，目的地不变。 */
    fun reroute() {
        session?.reroute()
    }

    private fun rerouteTo(place: Place) {
        pendingDestination = place
        session?.reroute(place.at)
    }

    private val sessionListener = object : NavigationSession.Listener {
        override fun onChanged() {
            val s = session ?: return
            s.snapshot?.let {
                val sequence = it.position?.sequence ?: 0
                if (sequence > matchedSequence) {
                    matchedSequence = sequence
                    vehicle?.onMatched(!it.deviating && !it.rerouting && it.status == "navigating")
                }
            }
            showDrive()
        }

        override fun onRouteReplaced(route: Route) {
            vehicle?.follow(route)
            // 自动重算与更换目的地可能前后脚到达：看新路线通向哪里。
            val next = pendingDestination
            val end = route.polyline.last()
            val old = now.destination
            val moved = next != null && (old == null || distanceMeters(end, next.at) < distanceMeters(end, old.at))
            if (moved) pendingDestination = null
            _state.update { it.copy(route = route, routes = emptyMap(), destination = if (moved) next else it.destination) }
        }

        override fun onAnnouncement(announcement: Announcement) {
            if (now.voice is Voice.Listening || now.voice is Voice.Preparing) held += announcement to clock() // 用户正在说话，等说完再播
            else say(announcement.text, announcement.urgent)
        }

        override fun onRerouteFailed(message: String) {
            // 移过去的模拟车辆停着，没有行驶方向，自动重算可能因此被拒绝；这时主动规划一次。
            if (vehicle?.parked != null && pendingDestination == null && !parkedRetry) {
                parkedRetry = true
                reroute()
                return
            }
            pendingDestination = null
            notify(message, true)
        }

        override fun onArrived() {
            val s = session
            endDrive()
            _state.update { it.copy(arrived = true) }
            s?.position?.let { _map.tryEmit(MapCommand.Show(it.at)) }
        }

        override fun onFailed(reason: String) {
            endDrive()
            say(reason, true)
            notify(reason, true)
        }
    }

    private fun showDrive() {
        val s = session ?: return
        val state = s.snapshot
        _state.update {
            val drive = it.drive ?: return@update it
            it.copy(
                drive = drive.copy(
                    paused = s.paused,
                    preparing = state == null || state.preparing,
                    position = s.position,
                    next = state?.nextManeuver,
                    remainingMeters = state?.remainingDistanceMeters,
                    remainingSeconds = state?.estimatedRemainingSeconds,
                    multiplier = vehicle?.multiplier ?: 1,
                    problem = when {
                        s.linkProblem != null -> s.linkProblem
                        s.paused -> null
                        !drive.simulated && gpsProblem != null -> gpsProblem
                        state == null -> null
                        state.rerouting -> "正在重新规划路线…"
                        state.locationLost -> "定位信号丢失"
                        state.wrongWay -> "行驶方向与路线相反"
                        state.message != null -> state.message
                        state.deviating || state.status == "offRoute" -> "可能已偏离路线"
                        else -> null
                    },
                ),
            )
        }
    }

    // ---- 设置 ----

    fun setSimulate(on: Boolean) = store.update { it.copy(simulate = on) }

    fun setDark(dark: Boolean) = store.update { it.copy(dark = dark) }

    fun setTheme(id: String, dark: Boolean) = store.update { if (dark) it.copy(dark = true, darkTheme = id) else it.copy(dark = false, lightTheme = id) }

    fun setGuidance(on: Boolean) {
        store.update { it.copy(guidance = on) }
        if (!on) speaker.stop()
    }

    fun addFavorite(name: String, at: GeoPoint) = store.update { s -> s.copy(favorites = s.favorites.filterNot { it.name == name } + Favorite(name, at)) }
    fun removeFavorite(favorite: Favorite) = store.update { it.copy(favorites = it.favorites - favorite) }

    // ---- 提示与确认 ----

    fun notify(text: String, error: Boolean = false) {
        _state.update { it.copy(notice = Notice(text, error, ++noticeId)) }
    }

    fun dismissNotice(id: Long) = _state.update { if (it.notice?.id == id) it.copy(notice = null) else it }

    private fun say(text: String, urgent: Boolean) {
        if (settings.guidance) speaker.speak(text, urgent)
    }

    /** 回答一条语音指令：显示并播报。 */
    private fun reply(text: String, urgent: Boolean = false, error: Boolean = false) {
        say(text, urgent)
        notify(if (heard.isEmpty()) text else "“$heard” · $text", error)
    }

    /** 做不到时说明原因。 */
    private fun refuse(text: String) = reply(text, urgent = true, error = true)

    private fun ask(prompt: String, yes: () -> Unit) {
        closeQuestion()
        question = Question(basis(), yes)
        _state.update { it.copy(question = prompt) }
        questionTimer = scope.launch {
            delay(QUESTION_MS)
            closeQuestion()
            notify("没有收到回答，已取消")
        }
    }

    private fun closeQuestion() {
        questionTimer?.cancel()
        question = null
        if (now.question != null) _state.update { it.copy(question = null) }
    }

    /** 起终点、地图或导航状态变了，之前的问题就不再有效。 */
    private fun checkQuestion() {
        if (question?.let { it.basis != basis() } == true) closeQuestion()
    }

    fun answer(yes: Boolean) {
        val asked = question ?: return
        closeQuestion()
        when {
            !yes -> reply("已取消", true)
            asked.basis != basis() -> refuse("地图或导航状态刚刚改变了，请再说一遍")
            else -> asked.yes()
        }
    }

    // ---- 语音 ----

    /** 开始听一句话；正在听时结束并处理已听到的内容。界面应先取得麦克风权限。 */
    fun toggleListening() {
        when (now.voice) {
            is Voice.Listening -> speech.finish()
            is Voice.Preparing -> cancelListening()
            else -> {
                understanding?.cancel()
                speaker.stop() // 不要把自己的播报听进去
                _state.update { it.copy(voice = Voice.Preparing) }
                refreshVocabulary()
                speech.start(speechListener)
            }
        }
    }

    /** 识别的词表：固定短句和附近的地名。地图或位置变了才重新取；取不到也能识别，下次再取。 */
    private fun refreshVocabulary() {
        if (!phrasesGiven) { // 旧版服务端没有地名接口，也要能用固定短句
            phrasesGiven = true
            speech.setVocabulary(rules.phrases, emptyList())
        }
        val client = api ?: return
        val dataset = now.dataset ?: return
        val origin = position() ?: now.start?.at ?: viewCenter ?: return
        val map = "${dataset.id}/${dataset.tiles.revision}"
        if (vocabulary?.let { (known, at) -> known == map && distanceMeters(at, origin) < NAMES_MOVED_M } == true) return
        vocabulary = map to origin
        scope.launch {
            try {
                speech.setVocabulary(rules.phrases, client.placeNames(dataset.id, origin))
            } catch (e: ApiException) {
                vocabulary = null
            }
        }
    }

    fun cancelListening() {
        if (now.voice !is Voice.Listening && now.voice !is Voice.Preparing) return
        speech.cancel()
        doneListening()
    }

    private fun doneListening() {
        _state.update { it.copy(voice = Voice.Idle) }
        while (held.isNotEmpty()) {
            val (announcement, at) = held.removeFirst()
            if (clock() - at <= announcement.validForMs) say(announcement.text, announcement.urgent)
        }
    }

    private val speechListener = object : SpeechInput.Listener {
        override fun onReady() = _state.update { it.copy(voice = Voice.Listening()) }
        override fun onPartial(text: String) = _state.update { if (it.voice is Voice.Listening) it.copy(voice = Voice.Listening(text)) else it }
        override fun onHeard(candidates: List<String>) {
            doneListening()
            if (candidates.all { it.isBlank() }) notify("没有听到声音，请再试一次") else heard(candidates)
        }

        override fun onFailed(reason: String) {
            doneListening()
            notify(reason, true)
        }
    }

    /** 处理识别出的一句话的各个候选。固定指令在本机执行，断网也可用；其余把文字发给服务器理解。 */
    fun heard(candidates: List<String>) {
        if (question != null) { // 同意只看最可信的候选，拒绝看全部
            if (rules.answer(candidates.first()) == true) return answer(true)
            if (candidates.any { rules.answer(it) == false }) return answer(false)
        }
        val command = rules.choose(candidates.map { it.trim() })
        val said = command.heard
        if (command.intent == null && question != null) return notify("没有听懂“$said”，请说“确认”或“取消”", true)
        closeQuestion() // 说了别的指令：之前的问题作废
        heard = said
        understanding?.cancel()
        // 最可信的候选没有听懂时，先请服务器按读音判断；联系不上再照后面的候选做。
        val clear = command.heard == command.candidates.first() || api == null || now.dataset == null
        if (clear && rules.runsOnClient(command.intent)) runOnClient(command.intent!!, command.argument) else understand(command)
    }

    private fun runOnClient(intent: String, argument: String) {
        when (intent) {
            "pauseNavigation" -> if (setPaused(true)) reply("导航已暂停", true) else refuse("当前无法暂停导航")
            "resumeNavigation" -> if (setPaused(false)) reply("继续导航") else refuse("当前没有暂停的导航")
            "stopNavigation" -> if (now.drive == null) refuse("当前没有进行中的导航") else {
                stopDrive()
                reply("导航已结束", true)
            }
            "askRemaining" -> speakRemaining()
            "zoomIn" -> zoom(true)
            "zoomOut" -> zoom(false)
            "voiceGuidanceOn" -> {
                setGuidance(true)
                reply("语音播报已打开")
            }
            "voiceGuidanceOff" -> {
                setGuidance(false)
                speaker.speak("语音播报已关闭", true)
                notify("“$heard” · 语音播报已关闭")
            }
            "darkTheme", "lightTheme" -> {
                setDark(intent == "darkTheme")
                reply(if (intent == "darkTheme") "已切换到深色主题" else "已切换到浅色主题")
            }
            "routeOverview" -> showRoute()
            "saveFavorite" -> saveFavorite(argument)
            "setStartToMyLocation" -> locateMe(asStart = true)
        }
    }

    private fun zoom(closer: Boolean) {
        _map.tryEmit(MapCommand.Zoom(closer))
        notify("“$heard” · ${if (closer) "已放大" else "已缩小"}")
    }

    private fun speakRemaining() {
        val drive = now.drive ?: return refuse("当前没有进行中的导航")
        val meters = drive.remainingMeters ?: return refuse("正在计算路线，请稍后再问")
        val text = remainingSpeech(meters, drive.remainingSeconds)
        speaker.speak(text, true) // 询问的回答不受“关闭语音播报”限制
        notify("“$heard” · $text")
    }

    private fun showRoute() = if (overview()) reply("已显示全程路线") else reply("当前没有路线")

    private fun saveFavorite(name: String) {
        val here = position() ?: now.start?.at ?: return refuse("还没有可以收藏的位置，请先定位或设置起点")
        val title = name.trim().ifEmpty { "我的位置 " + LocalDateTime.now().format(DateTimeFormatter.ofPattern("MM-dd HH:mm")) }
        addFavorite(title, here)
        reply("已收藏为$title")
    }

    private fun understand(command: VoiceCommand) {
        val basis = basis()
        val driving = now.drive != null
        fun saved(name: String) = if (meansHere(name)) null else settings.favorites.named(name)
        if (mayNameFavorite(command)) saved(command.argument)?.let {
            return receive(favoriteReply(command, it, driving, now.start?.at, now.destination?.at, position()), basis)
        }
        var here = position()
        var hereMeans: String? = null
        var said = command.candidates.filterNot { text -> text != command.heard && rules.parse(text).let { mayNameFavorite(it) && saved(it.argument) != null } }
        if (command.intent == "routeBetween") {
            // 两端都知道时直接回答；只知道一端时把它当作“这里”，只请服务器查另一端。收藏名不发送。
            val from = saved(command.argument)
            val to = saved(command.destination)
            fun Favorite.candidate() = VoiceCandidate(name, "收藏", at.latitude, at.longitude)
            val start = from?.candidate() ?: here?.takeIf { meansHere(command.argument) }?.let { VoiceCandidate("我的位置", "当前位置", it.latitude, it.longitude) }
            if (start != null && to != null) return receive(betweenReply(start, to.candidate(), driving, now.destination?.at), basis)
            if (to != null && meansHere(command.argument)) return refuse("还没有你的位置，可以说“定位我的位置”")
            said = listOf(if (from != null) "从这里到${command.destination}" else if (to != null) "从${command.argument}到这里" else command.heard)
            (from ?: to)?.let {
                here = it.at
                hereMeans = it.name
            }
        }
        val client = api
        val dataset = now.dataset
        if (client == null || dataset == null) return refuse("还没有连接地图服务器，无法处理这条指令")
        _state.update { it.copy(voice = Voice.Thinking(command.heard)) }
        understanding = scope.launch {
            val query = VoiceQuery(
                // 文字指令只区分行车与一般。
                said.first().take(MAX_TEXT), dataset.id, session?.id, if (mode() == RouteModes.GENERAL) RouteModes.GENERAL else RouteModes.SHORTEST, here,
                now.start?.at, now.destination?.at, viewCenter, said.drop(1).filter { it.isNotBlank() && it.length <= MAX_TEXT }.take(MAX_ALTERNATIVES),
            )
            try {
                val answer = client.understand(query)
                _state.update { it.copy(voice = Voice.Idle) }
                receive(hereMeans?.let { answer.renameHere(it) } ?: answer, basis)
            } catch (e: ApiException) {
                _state.update { it.copy(voice = Voice.Idle) }
                if (rules.runsOnClient(command.intent)) runOnClient(command.intent!!, command.argument) else refuse("无法处理这条指令：${e.message}")
            } catch (e: CancellationException) {
                _state.update { if (it.voice is Voice.Thinking) it.copy(voice = Voice.Idle) else it }
                throw e
            }
        }
    }

    private fun receive(answer: VoiceReply, basis: Basis) {
        val said = answer.speech
        when {
            !answer.understood -> notify(said?.text ?: "没有听懂") // 只显示，不出声：可能只是周围有人说话
            answer.actions.isEmpty() -> said?.let { reply(it.text, it.urgent, error = it.urgent) }
            // 有不认识的动作：不能只执行一半。
            answer.actions.any { !known(it, answer) } -> refuse("服务器要求的操作本应用还不支持，请更新应用")
            basis != basis() -> refuse("地图或导航状态刚刚改变了，请再说一遍")
            answer.needsConfirmation -> {
                val prompt = answer.confirmationPrompt ?: said?.text ?: "要执行这个操作吗？"
                ask(prompt) { perform(answer, answer.speechOnConfirm) }
                reply(said?.text ?: prompt, true)
            }
            else -> perform(answer, said)
        }
    }

    private fun known(a: VoiceAction, answer: VoiceReply) = when (a.type) {
        "setStart", "setDestination" -> a.candidateIndex in answer.candidates.indices
        "navigationAction" -> a.action in setOf("pause", "resume", "stop", "reroute")
        "planRoute", "startNavigation", "clearRoute", "showRouteOverview", "setRouteMode", "setTheme",
        "setVoiceGuidance", "zoom", "locateMe", "saveFavorite", "speakRemaining" -> true
        else -> false
    }

    private fun perform(answer: VoiceReply, done: Speech?) {
        val driving = now.drive != null
        var target: Place? = null
        var failed: String? = null
        for (a in answer.actions) {
            val at = answer.candidates.getOrNull(a.candidateIndex)
            when (a.type) {
                "setStart" -> if (!driving) {
                    cancelPlanning()
                    _state.update { it.copy(start = Place(at!!.name, at.at, at.kindLabel, isHere = at.kindLabel == "当前位置"), route = null, arrived = false) }
                }
                "setDestination" -> {
                    target = Place(at!!.name, at.at, at.kindLabel)
                    if (!driving) {
                        cancelPlanning()
                        _state.update { it.copy(destination = target, route = null, arrived = false) }
                    }
                }
                "planRoute" -> if (!plan()) failed = "规划路线"
                "startNavigation" -> if (!planAndStart()) failed = "开始导航"
                "navigationAction" -> when (a.action) {
                    "reroute" -> when {
                        driving -> if (target != null) rerouteTo(target) else reroute()
                        !plan { startDrive() } -> failed = "重新规划"
                    }
                    "pause" -> return runOnClient("pauseNavigation", "")
                    "resume" -> return runOnClient("resumeNavigation", "")
                    "stop" -> return runOnClient("stopNavigation", "")
                }
                "clearRoute" -> clearRoute()
                "setRouteMode" -> {
                    // 已经是某种行车路线时，“行车模式”不改变它。
                    val general = a.mode != RouteModes.SHORTEST
                    if (general || settings.routeMode == RouteModes.GENERAL) store.update { it.copy(routeMode = if (general) RouteModes.GENERAL else RouteModes.SHORTEST) }
                    if (!driving && now.start != null && now.destination != null) plan()
                }
                // 以下由各自的函数回答，不再播报 speech。
                "locateMe" -> return locateMe(a.asStart)
                "saveFavorite" -> return saveFavorite(a.name.orEmpty())
                "showRouteOverview" -> return showRoute()
                "speakRemaining" -> return speakRemaining()
                "setTheme" -> return runOnClient(if (a.dark) "darkTheme" else "lightTheme", "")
                "setVoiceGuidance" -> return runOnClient(if (a.enabled) "voiceGuidanceOn" else "voiceGuidanceOff", "")
                "zoom" -> return zoom(a.zoomIn)
            }
        }
        val name = target?.name
        when {
            failed != null -> refuse(if (name == null) "当前无法$failed" else "已将${name}设为终点，但当前无法$failed")
            done != null -> reply(done.text, done.urgent)
        }
    }

    private companion object {
        const val HERE_VALID_MS = 30_000L
        const val LOCATE_MS = 30_000L
        const val QUESTION_MS = 30_000L
        const val MAX_TEXT = 200
        const val MAX_ALTERNATIVES = 10
        const val NAMES_MOVED_M = 3000.0 // 离开这么远才换一批地名
    }
}
