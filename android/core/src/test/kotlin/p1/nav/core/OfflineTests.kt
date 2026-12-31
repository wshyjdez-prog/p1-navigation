package p1.nav.core

import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

internal val voiceDir = File(System.getProperty("p1.voice"))
internal val rules by lazy { VoiceRules.parse(voiceDir.resolve("command-rules.json").readText()) }

class VoiceRulesTest {
    /** Linux 端的全部例句在这里得到相同的指令和参数。 */
    @Test fun sameAsLinux() {
        val examples = json.parseToJsonElement(voiceDir.resolve("command-examples.json").readText()).jsonObject["examples"]!!.jsonArray
        assertTrue(examples.size >= 800)
        for (e in examples) {
            fun field(name: String) = e.jsonObject[name]!!.jsonPrimitive.contentOrNull.orEmpty()
            val c = rules.parse(field("text"))
            assertEquals(field("text"), field("intent") to field("argument"), c.intent.orEmpty() to c.argument)
            assertEquals(field("text"), e.jsonObject["destination"]?.jsonPrimitive?.contentOrNull.orEmpty(), c.destination)
        }
    }

    @Test fun choosesCandidates() {
        val c = rules.choose(listOf("展厅导航", "暂停导航"))
        assertEquals("pauseNavigation" to "暂停导航", c.intent to c.heard)
        assertEquals(2, c.candidates.size)
        assertEquals("zoomIn", rules.choose(listOf("放大地图", "停止导航")).intent)
        assertNull(rules.choose(listOf("不要停止导航", "停止导航")).intent)
        assertEquals("今天天气不错", rules.choose(listOf("今天天气不错", "今天天气不")).heard)
        assertNull(rules.choose(emptyList()).intent)
        assertTrue(rules.phrases.size > 30 && rules.phrases.any { "{}" in it })
    }

    @Test fun answers() {
        for (yes in listOf("确认", "确定。", "好 的", "是的")) assertEquals(yes, true, rules.answer(yes))
        for (no in listOf("取消", "不用了", "算了")) assertEquals(no, false, rules.answer(no))
        for (other in listOf("", "确认一下附近有没有停车场", "开始导航")) assertNull(other, rules.answer(other))
    }

    @Test fun fixedCommandsRunHere() {
        val here = listOf("暂停导航", "继续导航", "停止导航", "放大", "缩小", "打开播报", "关闭播报", "深色主题", "浅色主题", "路线总览", "还有多远", "收藏这里", "定位我的位置")
        assertEquals(13, here.map { rules.parse(it).intent }.toSet().size)
        for (text in here) assertTrue(text, rules.runsOnClient(rules.parse(text).intent))
        for (text in listOf("导航到武汉大学", "最近的加油站", "清除路线", "行车模式", "我在哪", "今天天气")) assertFalse(text, rules.runsOnClient(rules.parse(text).intent))
    }
}

class FavoritesTest {
    private val home = Favorite("家", GeoPoint(30.6, 114.3))
    private val office = Favorite("公司", GeoPoint(30.61, 114.31))
    private val cafe = Favorite("公司楼下咖啡店", GeoPoint(30.62, 114.32))

    @Test fun nameMatching() {
        val all = listOf(cafe, office, home)
        assertEquals(office, all.named("公司"))
        assertEquals(cafe, all.named("咖啡店"))
        assertEquals(home, all.named(" 家 "))
        assertNull(all.named("武汉大学"))
        assertNull(all.named(""))
    }

    @Test fun nearestAndHereAreNotFavorites() {
        assertTrue(mayNameFavorite(rules.parse("导航到公司")))
        assertFalse(mayNameFavorite(rules.parse("最近的加油站")))
        assertFalse(mayNameFavorite(rules.parse("终点设为这里")))
    }

    @Test fun replies() {
        val go = rules.parse("导航到公司")
        val first = favoriteReply(go, office, false, null, null, home.at)
        assertEquals(listOf("setDestination", "setStart", "startNavigation"), first.actions.map { it.type })
        assertFalse(first.needsConfirmation)
        val change = favoriteReply(go, office, true, home.at, home.at, home.at)
        assertTrue(change.needsConfirmation)
        assertEquals("要把目的地改为公司吗？", change.confirmationPrompt)
        assertEquals(listOf("setDestination", "navigationAction"), change.actions.map { it.type })
        assertTrue(favoriteReply(rules.parse("起点设为公司"), office, true, null, null, null).actions.isEmpty())
        assertEquals(listOf("setDestination"), favoriteReply(go, office, false, null, null, null).actions.map { it.type })
        val from = VoiceCandidate("家", "收藏", home.at.latitude, home.at.longitude)
        val to = VoiceCandidate("公司", "收藏", office.at.latitude, office.at.longitude)
        val between = betweenReply(from, to, false, null)
        assertEquals(listOf("setStart", "setDestination", "planRoute"), between.actions.map { it.type })
        assertFalse(between.needsConfirmation)
        assertEquals("要规划从家到公司的路线吗？", betweenReply(from, to, false, home.at).confirmationPrompt)
        assertTrue(betweenReply(from, to, true, null).actions.isEmpty())
        val renamed = VoiceReply(true, "routeBetween", listOf(from.copy(name = "我的位置")), confirmationPrompt = "要规划从我的位置到公司的路线吗？", speech = Speech("从我的位置")).renameHere("家")
        assertEquals("家" to "要规划从家到公司的路线吗？", renamed.candidates[0].name to renamed.confirmationPrompt)
    }
}

class ServerAddressTest {
    @Test fun accepted() {
        for ((text, expected) in listOf(
            "127.0.0.1:8090" to "http://127.0.0.1:8090/api/v1/", "http://127.0.0.1:8090/" to "http://127.0.0.1:8090/api/v1/", "localhost:8090" to "http://localhost:8090/api/v1/",
            "maps.example.com" to "https://maps.example.com/api/v1/", " https://maps.example.com/p1/ " to "https://maps.example.com/p1/api/v1/",
            "https://maps.example.com/api/v1" to "https://maps.example.com/api/v1/", "192.168.1.5:8443" to "https://192.168.1.5:8443/api/v1/", "http://[::1]:8090" to "http://[::1]:8090/api/v1/",
        )) assertEquals(text, expected, ServerAddress.parse(text).api.toString())
    }

    /** 不加密的地址只能是本机。 */
    @Test fun refused() {
        for (text in listOf("", "http://192.168.1.5:8090", "http://maps.example.com", "http://127.0.0.1.evil.com", "ftp://a", "https://u:p@a.com", "https://a.com/?x=1", "不是地址 啊"))
            assertNotNull(text, assertThrows(text, IllegalArgumentException::class.java) { ServerAddress.parse(text) }.message)
    }
}

class GeoTest {
    private val line = listOf(GeoPoint(30.0, 114.0), GeoPoint(30.0, 114.01), GeoPoint(30.0, 114.01), GeoPoint(30.01, 114.01))
    private fun route(points: List<GeoPoint> = line) = Route("city", "driving", Track(points).length, points)

    @Test fun track() {
        val t = Track(line)
        assertEquals(963.0 + 1112.0, t.length, 2.0)
        assertEquals(90.0, t.at(10.0).bearing, 0.1)
        assertEquals(0.0, t.at(1000.0).bearing, 0.1)
        assertEquals(line.last(), t.at(1e9).at)
        for (d in listOf(0.0, 300.0, 963.0, 1500.0, t.length)) assertEquals(d, t.nearest(t.at(d).at), 0.5)
    }

    @Test fun texts() {
        assertEquals("350 米", distanceText(348.0))
        assertEquals("1 公里", distanceText(998.0))
        assertEquals("2.4 公里", distanceText(2449.0))
        assertEquals("1 小时 5 分钟", durationText(3900.0))
        assertEquals("距离目的地还有2.4公里，预计5分钟", remainingSpeech(2400.0, 288.0))
        assertEquals("距离目的地还有350米", remainingSpeech(350.0, null))
    }

    @Test fun vehicleFollowsTheRoute() {
        val car = SimulatedVehicle(route(), 1_000_000)
        val track = Track(line)
        var last = 1_000_000L
        lateinit var fix: Fix
        repeat(200) {
            fix = car.advance()
            assertTrue(fix.timestampMs > last)
            last = fix.timestampMs
            assertTrue(distanceMeters(fix.at, track.at(track.nearest(fix.at)).at) < 25)
        }
        assertEquals(0.0, fix.speedMps!!, 0.0)
        assertTrue(distanceMeters(fix.at, line.last()) < 25)
    }

    @Test fun vehicleCanLeaveAndReturn() {
        val car = SimulatedVehicle(route(), 0)
        repeat(10) { car.advance() }
        val away = GeoPoint(30.005, 114.0)
        car.moveTo(away)
        assertTrue(distanceMeters(car.advance().at, away) < 25)
        repeat(4) { car.onMatched(onRoute = true) }
        assertNotNull(car.parked)
        car.onMatched(onRoute = true)
        assertNull(car.parked)
        car.moveTo(away)
        val other = listOf(away, GeoPoint(30.02, 114.0))
        car.follow(route(other))
        assertTrue(distanceMeters(car.advance().at, away) < 40)
    }
}

class RouteDetailsTest {
    private val line = listOf(GeoPoint(30.0, 114.0), GeoPoint(30.1, 114.1), GeoPoint(30.2, 114.2))
    private fun route(mode: String, metres: Double, points: Int = 3) = Route("city", mode, metres, line.take(points))

    @Test fun sameRoutesAreMerged() {
        val fast = route(RouteModes.FASTEST, 1000.0)
        val choices = routeChoices(mapOf(RouteModes.GENERAL to route(RouteModes.GENERAL, 1000.4), RouteModes.SHORTEST to route(RouteModes.SHORTEST, 900.0), RouteModes.FASTEST to fast, RouteModes.FEWER_SIGNALS to route(RouteModes.FEWER_SIGNALS, 1000.2)))
        assertEquals(listOf("时间最短 · 少红绿灯", "路程最短"), choices.map { it.title }) // 一般路线不写进合并后的名称
        assertEquals(listOf(RouteModes.FASTEST, RouteModes.FEWER_SIGNALS, RouteModes.GENERAL), choices[0].modes)
        assertEquals(fast, choices[0].route)
        // 距离相近但走法不同，不合并。
        assertEquals(2, routeChoices(mapOf(RouteModes.FASTEST to fast, RouteModes.GENERAL to route(RouteModes.GENERAL, 1000.0, 2))).size)
        assertEquals("一般路线", routeChoices(mapOf(RouteModes.GENERAL to route(RouteModes.GENERAL, 1.0))).single().title)
        assertEquals(emptyList<RouteChoice>(), routeChoices(emptyMap()))
    }

    @Test fun roadsTurnsLimitsAndApproach() {
        val r = route(RouteModes.FASTEST, 1000.0).copy(
            maneuvers = listOf(
                Maneuver(0, "turnLeft", "左转", "甲路", 100.0), Maneuver(1, "turnRight", "右转", "乙路", 150.0), Maneuver(2, "other", "直行", "丙路", 400.0),
                Maneuver(3, "slightLeft", "靠左", null, 700.0), Maneuver(4, "turnLeft", "左转", "丁路", 720.0), Maneuver(5, "arrive", "到达", "丁路", 1000.0),
            ),
            speedLimits = listOf(SpeedLimit(0.0, 300.0, 40), SpeedLimit(500.0, 1000.0, 60)),
        )
        assertEquals(4, r.turnCount)
        assertEquals(listOf("乙路", "丙路", "丁路"), r.mainRoads())
        assertEquals(40, r.limitAt(900.0))
        assertNull(r.limitAt(600.0)) // 这一段没有标注
        assertEquals(60, r.limitAt(100.0))
        fun next(index: Int, metres: Double) = NextManeuver(index, "turnRight", "", distanceMeters = metres)
        assertEquals(0.8f, r.approach(next(1, 10.0))!!, 0.001f)
        assertEquals(0f, r.approach(next(0, 250.0))!!, 0f) // 重算后距离可能更长
        assertNull(r.approach(next(9, 10.0)))
    }

    /** 与桌面端 RouteGuidance.cpp 和 MapView.cpp 的规则相同。 */
    @Test fun currentRoadAndLanes() {
        val lanes = listOf("left", "through", "through;right")
        val r = route(RouteModes.FASTEST, 1000.0).copy(
            maneuvers = listOf(Maneuver(0, "turnRight", "右转", "乙路", 600.0), Maneuver(1, "uTurn", "掉头", "乙路", 900.0), Maneuver(2, "arrive", "到达", null, 1000.0)),
            roads = listOf(RoadSpan(0.0, 300.0), RoadSpan(300.0, 600.0, "甲路", 3, lanes), RoadSpan(600.0, 1000.0, "乙路", null, lanes)),
        )
        assertNull(r.roadName(900.0)) // 没有名称
        assertEquals("甲路", r.roadName(600.0))
        assertEquals("乙路", r.roadName(0.0))
        assertEquals("乙路", r.roadName(-5.0))
        assertNull(r.copy(roads = emptyList()).roadName(500.0))
        fun ahead(index: Int, type: String, along: Double, at: Double) = r.lanesAhead(NextManeuver(index, type, "", distanceMeters = at - along), 1000 - along)
        assertEquals(lanes, ahead(0, "turnRight", 450.0, 600.0))
        assertEquals(lanes, ahead(0, "turnRight", 225.0, 600.0)) // 离该路段不到 80 米
        assertTrue(ahead(0, "turnRight", 215.0, 600.0).isEmpty())
        assertTrue(ahead(1, "uTurn", 700.0, 900.0).isEmpty()) // 没有能掉头的车道
        assertTrue(ahead(2, "arrive", 950.0, 1000.0).isEmpty())
        assertTrue(ahead(7, "turnRight", 450.0, 600.0).isEmpty())
        val wide = r.copy(roads = listOf(RoadSpan(0.0, 1000.0, "甲路", 10, List(10) { "right" })))
        assertTrue(wide.lanesAhead(NextManeuver(0, "turnRight", "", distanceMeters = 100.0), 500.0).isEmpty())
        val long = r.copy(maneuvers = listOf(Maneuver(0, "turnRight", "右转", null, 600.0)), roads = listOf(RoadSpan(0.0, 1000.0, "甲路", 3, lanes)))
        assertTrue(long.lanesAhead(NextManeuver(0, "turnRight", "", distanceMeters = 401.0), 801.0).isEmpty())
        assertTrue(laneServes("slight_left", "turnLeft") && laneServes("through;right", "slightRight") && laneServes("merge_to_left", "slightLeft") && laneServes("reverse", "uTurn"))
        assertFalse(laneServes("through", "turnLeft") || laneServes("", "other") || laneServes("merge_to_left", "turnLeft"))
    }
}
