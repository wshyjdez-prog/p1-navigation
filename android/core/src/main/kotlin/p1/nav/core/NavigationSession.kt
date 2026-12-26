package p1.nav.core

import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.delay
import kotlinx.coroutines.job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull
import java.util.UUID

internal fun requestId(prefix: String) = prefix + UUID.randomUUID()

/**
 * 服务端上的一次导航。匹配、偏航、重算和播报文字都由服务端给出，这里负责：
 *  - 位置协程：创建会话 → 上传定位 → 取回匹配后的快照（换了路线时一并取回）；
 *  - 事件协程：长轮询事件；播报按序号去重，过期的不再播报；
 *  - 断线时按 1、2、4、5 秒重试。会话在服务端保留 5 分钟。
 *
 * 只在 [scope] 的单线程调度器上使用（安卓上是主线程），所有回调也在那里。
 * 做法与 Linux 端的 RemoteNavigationRun 相同。
 */
class NavigationSession(
    private val api: ApiClient,
    scope: CoroutineScope,
    private val routeId: String?,
    private val query: RouteQuery,
    private val simulated: Boolean,
    private val listener: Listener,
) {
    interface Listener {
        /** 快照、连接状态或暂停状态有变化。 */
        fun onChanged()
        fun onRouteReplaced(route: Route)
        fun onAnnouncement(announcement: Announcement)
        fun onRerouteFailed(message: String)
        fun onArrived()

        /** 导航已经结束，[reason] 要告诉用户。 */
        fun onFailed(reason: String)
    }

    var snapshot: Snapshot? = null
        private set

    /** 最近一次匹配成功的位置；定位暂时匹配不上时保留。 */
    var position: MatchedPosition? = null
        private set
    var linkProblem: String? = null
        private set
    var paused = false
        private set
    var arrived = false
        private set
    val id get() = snapshot?.sessionId

    private val job = Job(scope.coroutineContext.job)
    private val scope = CoroutineScope(scope.coroutineContext + job)
    private val outer = scope
    private val pending = ArrayDeque<LocationSample>()
    private val actions = ArrayDeque<SessionAction>()
    private val wake = Channel<Unit>(Channel.CONFLATED)
    private var sequence = 0L
    private var lastTimestampMs = 0L
    private var routeRevision = 0
    private var spoken = 0L
    private var after = 0L // 已经取到的事件
    private var over = false

    init { this.scope.launch { positionLoop() } }

    fun offer(fix: Fix) {
        if (over || fix.timestampMs <= lastTimestampMs) return
        lastTimestampMs = fix.timestampMs
        pending += LocationSample(++sequence, fix.timestampMs, fix.at.latitude, fix.at.longitude, fix.accuracyMeters, fix.speedMps, fix.bearingDegrees?.let { (it % 360 + 360) % 360 })
        // 断线期间更早的定位点不必补传。
        while (pending.size > MAX_SAMPLES || pending.first().timestampMs < fix.timestampMs - FRESH_MS) pending.removeFirst()
        wake.trySend(Unit)
    }

    fun setPaused(value: Boolean) {
        if (over || paused == value) return
        paused = value
        // 断网时可能还有没送出的暂停或继续，只有最后一次有意义。
        actions.removeAll { it.action == "pause" || it.action == "resume" }
        actions += SessionAction(requestId("a_"), if (value) "pause" else "resume")
        wake.trySend(Unit)
        listener.onChanged()
    }

    /** 从当前位置重新规划；带 [destination] 时同时更换目的地。结果见 onRouteReplaced 或 onRerouteFailed。 */
    fun reroute(destination: GeoPoint? = null) {
        if (over) return
        actions.removeAll { it.action == "reroute" }
        actions += SessionAction(requestId("a_"), "reroute", destination)
        wake.trySend(Unit)
    }

    /** 立即停止。不等待网络；之后不再有任何回调。返回 false 表示现在联系不上服务器，会在后台继续通知。 */
    fun stop(): Boolean {
        if (over) return true
        val reachable = linkProblem == null
        close()
        return reachable
    }

    private fun close() {
        over = true
        job.cancel()
        val session = id ?: return
        // 不随本次导航或界面一起取消，但仍在同一个线程上。
        CoroutineScope(outer.coroutineContext.minusKey(Job)).launch {
            // 断网时稍后再试；仍送不到时，服务端闲置 5 分钟后自行结束。
            val stop = SessionAction(requestId("a_"), "stop")
            for (waitMs in longArrayOf(0, 2_000, 5_000, 10_000, 20_000)) {
                delay(waitMs)
                try {
                    return@launch api.act(session, stop, 3_000)
                } catch (e: ApiException) {
                    if (e.code != null && !e.retryable) return@launch // 会话已经结束
                }
            }
        }
    }

    private fun fail(reason: String) {
        if (over) return
        close()
        listener.onFailed(reason)
    }

    private fun setLink(problem: String?) {
        if (linkProblem == problem) return
        linkProblem = problem
        listener.onChanged()
    }

    /** 处理一次失败：会话已不存在则结束并返回 false，否则稍等后返回 true。 */
    private suspend fun recover(e: ApiException, failures: Int): Boolean {
        if (e.code != null && !e.retryable) {
            fail("服务器上的导航已结束：${e.message}")
            return false
        }
        setLink(if (e.code == null) "连接中断，正在重连…" else "${e.message}，正在重试…")
        delay(maxOf(minOf(5_000L, 1_000L shl minOf(failures, 3)), e.retryAfterMs))
        return true
    }

    private suspend fun open(): Snapshot? {
        val byPoints = SessionRequest("", null, query.datasetId, query.origin, query.destination, query.mode)
        val requestId = requestId("c_")
        var request = if (routeId != null) SessionRequest(requestId, routeId) else byPoints.copy(clientRequestId = requestId)
        var failures = 0
        while (true) {
            try {
                return api.createSession(request)
            } catch (e: ApiException) {
                if (e.code == "ROUTE_EXPIRED" && request.routeId != null) {
                    request = byPoints.copy(clientRequestId = requestId("c_")) // 规划后过了太久，按同样的起终点重新计算
                    continue
                }
                // 有错误码说明服务端明确拒绝（人数已满等），重试没有意义；网络问题再试几次。
                if ((e.code != null && e.code != "TIMEOUT") || failures + 1 >= CREATE_ATTEMPTS) {
                    fail("无法开始在线导航：${e.message}")
                    return null
                }
                if (!recover(e, failures++)) return null
            }
        }
    }

    private suspend fun positionLoop() {
        val created = open() ?: return
        routeRevision = created.routeRevision
        apply(created)
        val session = created.sessionId
        var events = scope.launch { eventLoop(session) }
        var failures = 0
        while (true) {
            if (pending.isEmpty() && actions.isEmpty()) withTimeoutOrNull(IDLE_REFRESH_MS) { wake.receive() }
            else wake.tryReceive()
            try {
                while (actions.isNotEmpty()) {
                    val action = actions.first()
                    try {
                        api.act(session, action)
                    } catch (e: ApiException) {
                        if (e.code != "ACTION_NOT_ALLOWED") throw e
                        if (action.action == "reroute") listener.onRerouteFailed(e.message)
                    }
                    actions.remove(action)
                }
                val batch = pending.toList()
                if (batch.isNotEmpty()) {
                    api.upload(session, LocationUpload(if (simulated) "simulated" else "gps", batch))
                    pending.removeAll { it.sequence <= batch.last().sequence }
                }
                val state = if (batch.isEmpty()) api.snapshot(session, routeRevision) else api.snapshot(session, routeRevision, batch.last().sequence, MATCH_WAIT_MS)
                failures = 0
                setLink(null)
                apply(state)
            } catch (e: ApiException) {
                if (!recover(e, failures++)) return
                // 网络不通时，正在等待事件的连接多半也不通，不必等它超时，否则会漏掉这段时间的播报。
                if (e.code == null) {
                    events.cancel()
                    events = scope.launch { eventLoop(session) }
                }
            }
        }
    }

    private suspend fun eventLoop(session: String) {
        var failures = 0
        while (true) {
            try {
                val page = api.events(session, after, EVENT_WAIT_MS)
                failures = 0
                // 到达后的最终状态先取回来：先播报，再显示到达。
                val last = if (page.events.any { it.type == "arrived" }) api.snapshot(session, routeRevision) else null
                var refresh = page.missed
                for (event in page.events) {
                    if (event.sequence <= spoken) continue
                    spoken = event.sequence
                    when (event.type) {
                        "announcement" -> event.announcement?.let {
                            // 断线重连后，早已过时的提示不再补播。
                            if (page.serverTimeMs - event.timestampMs <= it.validForMs) listener.onAnnouncement(it)
                        }
                        "arrived" -> {
                            arrived = true
                            if (last != null) {
                                last.position?.let { position = it.copy(speedMps = 0.0) }
                                snapshot = last
                            }
                            close()
                            listener.onArrived()
                            return
                        }
                        "stopped" -> return fail("服务器结束了这次导航")
                        "rerouteFailed" -> {
                            refresh = true
                            listener.onRerouteFailed(event.message ?: "没有找到新的路线，继续使用原路线")
                        }
                        else -> refresh = true
                    }
                    if (over) return
                }
                // 最后才前移：上面取最终状态时断网，重连后还能再收到这些事件；已播报的由 spoken 挡住。
                after = maxOf(after, page.lastSequence)
                if (refresh) wake.trySend(Unit)
            } catch (e: ApiException) {
                if (!recover(e, failures++)) return
            }
        }
    }

    private fun apply(state: Snapshot) {
        // 到达由事件协程按顺序处理：先播报，再结束。
        if (state.route != null && state.routeRevision > routeRevision) {
            routeRevision = state.routeRevision
            listener.onRouteReplaced(state.route)
            if (over) return
        }
        snapshot = state.copy(route = null)
        state.position?.let { position = it }
        listener.onChanged()
    }

    private companion object {
        const val EVENT_WAIT_MS = 20_000
        const val MATCH_WAIT_MS = 1_500
        const val IDLE_REFRESH_MS = 5_000L
        const val FRESH_MS = 5_000L
        const val MAX_SAMPLES = 20
        const val CREATE_ATTEMPTS = 4
    }
}
