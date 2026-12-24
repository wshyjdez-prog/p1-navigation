package p1.nav.core

import kotlin.math.abs

/** 一条可选的路线。几种模式走的路相同时合成一条，[modes] 按界面顺序排列。 */
data class RouteChoice(val modes: List<String>, val route: Route) {
    /** 合并后只写行车路线的名称，与桌面端相同。 */
    val title get() = modes.filter { it != RouteModes.GENERAL || modes.size == 1 }.joinToString(" · ") { RouteModes.titles[it] ?: it }
}

/** 把各模式的规划结果整理成可选的路线。 */
fun routeChoices(routes: Map<String, Route>): List<RouteChoice> {
    val choices = mutableListOf<RouteChoice>()
    for (mode in RouteModes.titles.keys) {
        val route = routes[mode] ?: continue
        val same = choices.indexOfFirst { abs(it.route.distanceMeters - route.distanceMeters) < 1 && it.route.polyline.size == route.polyline.size }
        if (same < 0) choices += RouteChoice(listOf(mode), route) else choices[same] = choices[same].let { it.copy(modes = it.modes + mode) }
    }
    return choices
}

/** 需要转弯的次数，不含直行和到达。 */
val Route.turnCount get() = maneuvers.count { it.type != "arrive" && it.type != "other" }

/** 走得最远的几条路，按经过的顺序排列。 */
fun Route.mainRoads(count: Int = 3): List<String> {
    val lengths = linkedMapOf<String, Double>()
    maneuvers.forEachIndexed { i, m ->
        val end = maneuvers.getOrNull(i + 1)?.distanceFromStartMeters ?: distanceMeters
        val name = m.roadName
        if (!name.isNullOrEmpty() && m.type != "arrive") lengths[name] = (lengths[name] ?: 0.0) + end - m.distanceFromStartMeters
    }
    val longest = lengths.entries.sortedByDescending { it.value }.take(count).map { it.key }.toSet()
    return lengths.keys.filter { it in longest }
}

/** 还剩 [remainingMeters] 时所在路段的限速；没有标注时为 null。 */
fun Route.limitAt(remainingMeters: Double): Int? {
    val along = distanceMeters - remainingMeters
    return speedLimits.firstOrNull { along >= it.fromMeters && along < it.toMeters }?.limitKmh?.takeIf { it > 0 }
}

/** 从上一个转弯到 [next] 已经走了多少，0 到 1；无法判断时为 null。 */
fun Route.approach(next: NextManeuver): Float? {
    val i = maneuvers.indexOfFirst { it.index == next.index }
    if (i < 0) return null
    val length = maneuvers[i].distanceFromStartMeters - (maneuvers.getOrNull(i - 1)?.distanceFromStartMeters ?: 0.0)
    return if (length < 1) null else (1 - next.distanceMeters / length).coerceIn(0.0, 1.0).toFloat()
}

/** 已走 [along] 米时所在的路。 */
fun Route.roadAt(along: Double): RoadSpan? = roads.firstOrNull { along < it.toMeters } ?: roads.lastOrNull()

/** 还剩 [remainingMeters] 时所在道路的名称；没有名称时为 null。 */
fun Route.roadName(remainingMeters: Double): String? = roadAt((distanceMeters - remainingMeters).coerceAtLeast(0.0))?.name?.takeIf { it.isNotEmpty() }

/** 车道 [lane]（如 “through;right”）能否完成 [maneuver]，规则与桌面端的 laneServes() 相同。 */
fun laneServes(lane: String, maneuver: String): Boolean {
    val usable = when (maneuver) {
        "turnLeft", "sharpLeft" -> listOf("left", "sharp_left", "slight_left")
        "turnRight", "sharpRight" -> listOf("right", "sharp_right", "slight_right")
        "slightLeft" -> listOf("slight_left", "left", "merge_to_left")
        "slightRight" -> listOf("slight_right", "right", "merge_to_right")
        "uTurn" -> listOf("reverse")
        else -> emptyList()
    }
    return lane.split(';').any { it in usable }
}

/**
 * 接近 [next] 时要显示的车道；还远、没有标注或没有一条车道可走时为空。
 * 与桌面端相同：距路口 400 米以内，并且已进入该路段或离它不到 80 米。
 */
fun Route.lanesAhead(next: NextManeuver, remainingMeters: Double): List<String> {
    val at = maneuvers.firstOrNull { it.index == next.index }?.distanceFromStartMeters ?: return emptyList()
    val road = roadAt((at - 1).coerceAtLeast(0.0)) ?: return emptyList()
    val along = distanceMeters - remainingMeters
    val shown = next.distanceMeters <= 400 && along >= road.fromMeters - 80 && road.turnLanes.size <= 9 && road.turnLanes.any { laneServes(it, next.type) }
    return if (shown) road.turnLanes else emptyList()
}
