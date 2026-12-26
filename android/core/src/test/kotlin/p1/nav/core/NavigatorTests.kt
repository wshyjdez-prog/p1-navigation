package p1.nav.core

import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.toList
import kotlinx.coroutines.launch
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import p1.nav.core.TestCity.cross

private class Store(initial: Settings) : SettingsStore {
    override val settings = MutableStateFlow(initial)
    override fun update(change: (Settings) -> Settings) { settings.value = change(settings.value) }
}

private class Gps : LocationFeed {
    var listener: LocationFeed.Listener? = null
    override fun start(listener: LocationFeed.Listener) { this.listener = listener }
    override fun stop() { listener = null }
    private var clock = 0L
    fun at(p: GeoPoint) { listener?.onFix(Fix(p, 1_700_000_000_000 + (++clock) * 1000, 8.0)) }
}

private class Mouth : Speaker {
    val said = mutableListOf<String>()
    var stops = 0
    override fun speak(text: String, urgent: Boolean) { said += text }
    override fun stop() { stops++ }
}

private class Ear : SpeechInput {
    var listener: SpeechInput.Listener? = null
    override fun start(listener: SpeechInput.Listener) {
        this.listener = listener
        listener.onReady()
    }
    override fun finish() { listener?.let { listener = null; it.onHeard(emptyList()) } }
    override fun cancel() { listener = null }
    fun hear(candidates: List<String>) { listener!!.also { listener = null }.onHeard(candidates) }
    var vocabulary = emptyList<String>() to emptyList<String>()
    override fun setVocabulary(phrases: List<String>, places: List<String>) { vocabulary = phrases to places }
}

private class Phone(scope: CoroutineScope, port: Int, change: (Settings) -> Settings = { it }) {
    val store = Store(change(Settings(address = "127.0.0.1:$port", token = TOKEN, simulate = true)))
    val gps = Gps()
    val mouth = Mouth()
    val ear = Ear()
    val nav = Navigator(scope, store, rules, gps, mouth, ear, simulationStepMs = 60)
    val state get() = nav.state.value
    val commands = mutableListOf<MapCommand>()

    init { scope.launch { nav.map.toList(commands) } }

    suspend fun open(): Phone {
        nav.setVisible(true)
        nav.connect()
        waitFor("连接服务器") { state.link != Link.Connecting }
        assertEquals(Link.Online, state.link)
        assertEquals("测试城", state.dataset?.name)
        return this
    }

    /** 点麦克风，说一句话，等处理完。 */
    suspend fun say(vararg candidates: String): String {
        nav.toggleListening()
        ear.hear(candidates.toList())
        waitFor("处理“${candidates.first()}”") { state.voice == Voice.Idle && !state.planning }
        return state.notice?.text.orEmpty()
    }

    suspend fun plan(from: GeoPoint, to: GeoPoint) {
        nav.setStart(Place("起点", from))
        nav.setDestination(Place("终点", to))
        waitFor("规划完成") { !state.planning }
        assertTrue("${state.notice}", state.route != null)
    }
}

class NavigatorTest {
    private fun phone(change: (Settings) -> Settings = { it }, block: suspend CoroutineScope.(Phone, TestServer) -> Unit) = TestServer().use { server ->
        onMain { block(Phone(this, server.port, change).open(), server) }
    }

    @Test fun planDriveArrive() = phone { p, _ ->
        p.plan(cross(1, 1), cross(8, 12))
        waitFor("显示全程路线") { p.commands.any { it is MapCommand.ShowRoute } }
        assertTrue(p.nav.startDrive())
        assertFalse("不能重复开始", p.nav.startDrive())
        waitFor("车辆出现", 20_000) { p.state.drive?.position != null }
        assertEquals("导航中", true, p.state.drive!!.simulated)
        waitFor("到达", 40_000) { p.state.arrived }
        assertNull(p.state.drive)
        assertEquals("您已到达目的地，本次导航结束", p.mouth.said.last())
    }

    @Test fun routeModes() = phone { p, _ ->
        p.plan(cross(1, 1), cross(8, 12))
        assertEquals(RouteModes.SHORTEST, p.state.route!!.mode)
        // 选中的先显示，其他模式随后补齐；换过去时不再请求服务器。
        waitFor("比较完四种路线") { p.state.routes.size == 4 && !p.state.comparing }
        assertEquals(RouteModes.titles.keys, p.state.routes.keys)
        assertTrue(p.state.routes.all { (mode, route) -> route.mode == mode })
        assertTrue(p.state.routes[RouteModes.FASTEST]!!.estimatedSeconds!! <= p.state.routes[RouteModes.SHORTEST]!!.estimatedSeconds!! + 0.1)
        p.nav.setRouteMode(RouteModes.FEWER_SIGNALS)
        assertEquals(RouteModes.FEWER_SIGNALS, p.state.route?.mode)
        assertFalse(p.state.planning)
        assertTrue(p.nav.startDrive())
        waitFor("按换过的路线导航", 20_000) { p.state.drive?.position != null }
        assertEquals(RouteModes.FEWER_SIGNALS, p.state.route?.mode)
        p.nav.stopDrive()
        // 换起终点后，旧的比较结果不再使用。
        p.nav.swapEnds()
        assertNull(p.state.route)
        waitFor("重新规划") { p.state.route != null }
        assertTrue(p.state.routes.values.all { it.polyline.first() == p.state.route!!.polyline.first() })
        // 比较到一半就开始导航。
        assertTrue(p.nav.startDrive())
        assertFalse(p.state.comparing)
        p.nav.stopDrive()
        // 停止后按起终点重新比较，仍然可以换路线。
        waitFor("停止后重新比较", 20_000) { p.state.routes.size == 4 && !p.state.comparing }
        // “行车模式”保留已经选好的行车路线。
        p.say("行车模式")
        assertEquals(RouteModes.FEWER_SIGNALS, p.store.settings.value.routeMode)
        p.say("一般模式")
        assertEquals(RouteModes.GENERAL, p.state.route!!.mode)
        p.say("行车模式")
        assertEquals(RouteModes.SHORTEST, p.state.route!!.mode)

        // 旧服务端和没有红绿灯数据的地图。
        val city = p.state.dataset!!
        val old = Dataset("old", "旧", tiles = city.tiles)
        assertEquals(RouteModes.SHORTEST, RouteModes.usable(RouteModes.FEWER_SIGNALS, old))
        assertEquals(RouteModes.FASTEST, RouteModes.usable(RouteModes.FEWER_SIGNALS, old.copy(routeModes = city.routeModes - RouteModes.FEWER_SIGNALS)))
        assertEquals(RouteModes.GENERAL, RouteModes.usable(RouteModes.GENERAL, old))
    }

    /** 从说话到换目的地：第一次不用确认，之后要确认；规划和导航按服务端给出的动作执行。 */
    @Test fun voiceJourney() = phone { p, _ ->
        p.nav.setLocationAllowed(true)
        p.gps.at(cross(21, 1))
        val first = p.say("导航到最近的加油站")
        assertTrue(first, first.startsWith("“导航到最近的加油站”"))
        assertEquals("我的位置", p.state.start!!.name)
        assertTrue(p.state.start!!.isHere)
        val station = p.state.destination!!.name
        waitFor("开始导航") { p.state.drive != null }
        assertTrue(p.say("导航到不存在的地方", "停止导航").let { p.state.drive != null }) // 后面的候选不能停掉导航
        assertTrue(p.say("不要停止导航", "停止导航").let { p.state.drive != null })
        waitFor("出现位置", 20_000) { p.state.drive?.position != null }

        p.say("导航到最近的停车场")
        assertTrue(p.state.question!!, p.state.question!!.startsWith("要把目的地改为测试停车场"))
        assertEquals(station, p.state.destination!!.name)
        assertTrue("请说" in p.say("今天天气"))
        p.say("取消")
        assertNull(p.state.question)
        assertEquals(station, p.state.destination!!.name)

        p.say("导航到最近的停车场")
        p.say("确认")
        waitFor("目的地已更换") { p.state.destination!!.name.startsWith("测试停车场") }
        assertTrue(distanceMeters(p.state.route!!.polyline.last(), p.state.destination!!.at) < 60)

        waitFor("新路线的剩余距离") { p.state.drive?.remainingMeters != null }
        assertTrue("距离目的地还有" in p.say("还有多远"))
        assertTrue("导航已暂停" in p.say("暂停导航"))
        assertTrue(p.state.drive!!.paused)
        assertTrue("继续导航" in p.say("继续"))
        assertTrue("导航中不能清除" in p.say("清除路线"))
        assertTrue("导航已结束" in p.say("停止导航"))
        assertNull(p.state.drive)
        p.say("清除路线")
        assertEquals("要清除起终点和路线吗？", p.state.question)
        p.nav.answer(true)
        assertNull(p.state.destination)
        assertNull(p.state.route)
    }

    /** 固定指令断网也能用；其他指令说明原因。 */
    @Test fun offlineCommands() = TestServer().use { server ->
        Relay { server.port }.use { relay ->
            onMain {
                val p = Phone(this, relay.port).open()
                p.plan(cross(1, 1), cross(20, 20))
                p.nav.startDrive()
                waitFor("出现位置", 20_000) { p.state.drive?.position != null }
                relay.cut()
                waitFor("显示断网") { p.state.drive?.problem?.contains("正在重连") == true }
                assertTrue("导航已暂停" in p.say("暂停导航"))
                assertTrue("继续导航" in p.say("继续导航"))
                assertTrue("深色" in p.say("夜间模式"))
                assertTrue(p.store.settings.value.dark)
                assertTrue("浅色" in p.say("白天模式"))
                p.say("放大")
                waitFor("地图放大") { p.commands.lastOrNull() == MapCommand.Zoom(true) }
                p.say("缩小")
                assertTrue("全程路线" in p.say("路线总览"))
                assertTrue("还有" in p.say("还有多远"))
                assertTrue("已收藏为公司" in p.say("把这里收藏为公司"))
                assertTrue("车辆位置" in p.say("定位我的位置"))
                val count = p.mouth.said.size
                assertTrue("已关闭" in p.say("关闭语音播报"))
                assertEquals("语音播报已关闭", p.mouth.said.last())
                p.say("暂停导航")
                assertEquals(count + 1, p.mouth.said.size)
                assertTrue("已打开" in p.say("打开语音播报"))
                assertTrue("无法处理" in p.say("我在哪"))
                assertTrue("导航已结束" in p.say("停止导航"))
                relay.restore()
                waitFor("恢复后服务端也结束", 15_000) { "\"action\":\"stop\"" in relay.sent }
            }
        }
    }

    /** 收藏的名称不发给服务器；发出的内容全部是文字。 */
    @Test fun nothingPrivateIsSent() = TestServer().use { server ->
        Relay { server.port }.use { relay ->
            onMain {
                val secret = GeoPoint(30.5987654, 114.3087654)
                val p = Phone(this, relay.port) { it.copy(favorites = listOf(Favorite("秘密基地", secret))) }.open()
                p.nav.setLocationAllowed(true)
                p.gps.at(cross(1, 1))
                p.say("终点设为秘密基地")
                assertEquals("秘密基地", p.state.destination!!.name)
                p.say("我在哪")
                // 两地之间、其中一端是收藏：确认后起点仍显示收藏名。
                val asked = p.say("从秘密基地到测试停车场5")
                assertTrue(asked, "从秘密基地到测试停车场5" in asked)
                p.say("确认")
                assertEquals("秘密基地" to "测试停车场5", p.state.start!!.name to p.state.destination!!.name)
                p.say("嗯嗯", "导航到秘密基地") // 后面的候选里有收藏名，也不发送
                p.say("导航到测试停车场5", "导航到秘密基地", "导航到测试停车场7")
                assertTrue("导航到测试停车场7" in relay.sent)
                assertEquals(rules.phrases, p.ear.vocabulary.first) // 词表已经交给识别器
                assertEquals(listOf("江汉博物馆"), p.ear.vocabulary.second)
                assertFalse("秘密基地" in relay.sent)
                assertTrue("我在哪" in relay.sent)
                val types = Regex("(?i)content-type: ([^\r\n]+)").findAll(relay.sent).map { it.groupValues[1] }.toSet()
                assertEquals(setOf("application/json"), types)
            }
        }
    }

    @Test fun listeningAndSpeaking() = phone { p, _ ->
        p.nav.toggleListening()
        assertEquals(Voice.Listening(), p.state.voice)
        assertEquals(1, p.mouth.stops) // 开始听之前先停止播报
        p.ear.listener!!.onPartial("开始")
        assertEquals(Voice.Listening("开始"), p.state.voice)
        p.nav.toggleListening() // 再点一次：结束
        assertTrue("没有听到" in p.state.notice!!.text)
        p.nav.toggleListening()
        p.nav.setVisible(false) // 离开应用后不再录音
        assertEquals(Voice.Idle, p.state.voice)
        assertNull(p.ear.listener)
        assertNull(p.gps.listener)
    }

    /** 没有定位权限：说明原因，仍可手动选点；真实定位不可用时不会当成模拟。 */
    @Test fun withoutLocation() = phone({ it.copy(simulate = false) }) { p, _ ->
        p.nav.locate(asStart = true)
        assertTrue("没有定位权限" in p.state.notice!!.text)
        p.plan(cross(1, 1), cross(4, 4))
        assertFalse(p.nav.startDrive())
        assertNull(p.state.drive)
        p.nav.setLocationAllowed(true)
        p.gps.listener!!.onProblem("手机的定位开关没有打开")
        p.nav.locate(asStart = false)
        assertTrue("开关" in p.state.notice!!.text)
        p.gps.at(GeoPoint(39.9, 116.4))
        p.nav.locate(asStart = true)
        assertTrue("不在测试城" in p.state.notice!!.text)
    }

    @Test fun realPositionsDriveTheSession() = phone({ it.copy(simulate = false) }) { p, _ ->
        p.nav.setLocationAllowed(true)
        p.gps.at(cross(1, 1))
        p.nav.setDestination(Place("终点", cross(1, 6)))
        waitFor("规划完成") { p.state.route != null }
        assertTrue(p.nav.startDrive())
        p.nav.setVisible(false)
        assertTrue("熄屏后继续定位", p.gps.listener != null)
        val track = Track(p.state.route!!.polyline)
        var d = 0.0
        waitFor("到达", 30_000) {
            p.gps.at(track.at(d).at)
            d += 0.8 // 每 10 毫秒检查一次，约 80 米/秒的真实时间，时间戳按每点 1 秒计
            p.state.arrived
        }
        assertNull(p.gps.listener) // 到达后且不在屏幕上：停止定位
    }

    /** 离开应用期间服务器换了地图，或者重新启动：回来后自动处理。 */
    @Test fun returningToTheApp() {
        val data = kotlin.io.path.createTempDirectory("p1-android-update").toFile()
        try {
            TestCity.data.copyRecursively(data, overwrite = true)
            TestServer(data).use { server ->
                onMain {
                    val p = Phone(this, server.port).open()
                    val revision = p.state.dataset!!.tiles.revision
                    p.nav.setVisible(false)
                    p.nav.setVisible(true)
                    delay(300)
                    assertEquals(Link.Online, p.state.link)
                    assertNull(p.state.notice)

                    p.nav.setVisible(false)
                    TestCity.publishAgain(data)
                    var notices = ""
                    repeat(40) { // 服务端隔一会儿才检查一次目录
                        if (p.state.dataset?.tiles?.revision == revision || p.state.link != Link.Online) {
                            p.nav.setVisible(true)
                            delay(200)
                            notices += p.state.notice?.text.orEmpty()
                            p.nav.setVisible(false)
                        }
                    }
                    p.nav.setVisible(true)
                    waitFor("载入新地图") { p.state.dataset?.let { it.tiles.revision != revision } == true }
                    assertTrue(notices, "已更新" in notices)

                    server.kill()
                    p.nav.connect()
                    waitFor("连接失败") { p.state.link is Link.Failed }
                    p.nav.setVisible(false)
                    server.start()
                    p.nav.setVisible(true)
                    waitFor("自动重连") { p.state.link == Link.Online && p.state.dataset != null }
                }
            }
        } finally {
            data.deleteRecursively()
        }
    }

    @Test fun connectionProblems() = phone { p, server ->
        p.store.update { it.copy(token = "wrong") }
        p.nav.connect()
        waitFor("失败") { p.state.link is Link.Failed }
        assertTrue("令牌" in (p.state.link as Link.Failed).reason)
        assertTrue("还没有连接" in p.say("我在哪"))
        p.store.update { it.copy(token = TOKEN, address = "http://192.168.1.2:80") }
        p.nav.connect()
        waitFor("失败") { p.state.link is Link.Failed }
        assertTrue("https" in (p.state.link as Link.Failed).reason)
        p.store.update { it.copy(address = "127.0.0.1:${server.port}") }
        p.open()
        p.nav.setStart(Place("起点", cross(1, 1)))
        p.nav.setDestination(Place("终点", GeoPoint(30.6400, 114.3005)))
        waitFor("规划结束") { !p.state.planning }
        assertTrue(p.state.notice!!.error)
        assertNull(p.state.route)
        assertEquals("保留起终点", "终点", p.state.destination!!.name)
        delay(50)
    }
}
