package p1.nav.core

import kotlinx.serialization.Serializable

/** 收藏的地点，只存在本机，不发给服务器。 */
@Serializable
data class Favorite(val name: String, val at: GeoPoint)

private fun squeeze(s: String) = s.filterNot { it.isWhitespace() }

/** 按说出的名称找收藏：先找同名，再找互相包含的（取名称最短的）。规则与 Linux 端相同。 */
fun List<Favorite>.named(spoken: String): Favorite? {
    val wanted = squeeze(spoken)
    if (wanted.isEmpty()) return null
    return firstOrNull { squeeze(it.name).equals(wanted, ignoreCase = true) }
        ?: filter { squeeze(it.name).let { n -> n.isNotEmpty() && (n.contains(wanted, true) || wanted.contains(n, true)) } }.minByOrNull { squeeze(it.name).length }
}

private val hereWords = setOf("这里", "这儿", "当前位置", "我的位置", "我这里", "现在的位置", "我现在的位置")

/** 这条指令的参数可以是收藏名称吗？“最近的……”不查收藏。 */
internal fun mayNameFavorite(c: VoiceCommand) = c.intent in setOf("navigateTo", "setDestination", "setStart") && c.argument !in hereWords

/** 说到收藏的地点时，在本机给出与服务端 `/voice/commands` 相同形式的回答。 */
internal fun favoriteReply(c: VoiceCommand, favorite: Favorite, navigating: Boolean, start: GeoPoint?, destination: GeoPoint?, position: GeoPoint?): VoiceReply {
    val name = favorite.name
    val detail = "（收藏）"
    val place = VoiceCandidate(name, "收藏", favorite.at.latitude, favorite.at.longitude)
    fun reply(candidates: List<VoiceCandidate>, actions: List<VoiceAction>, speech: String, urgent: Boolean = false) =
        VoiceReply(true, c.intent, candidates, actions = actions, speech = Speech(speech, urgent))

    if (c.intent == "setStart") {
        if (navigating) return reply(emptyList(), emptyList(), "导航中不能修改起点，请先说“停止导航”", true)
        val actions = listOfNotNull(VoiceAction("setStart", 0), if (destination != null) VoiceAction("planRoute") else null)
        return reply(listOf(place), actions, "已将${name}设为起点$detail" + if (destination != null) "，正在规划路线" else "")
    }
    val replacing = destination != null && distanceMeters(destination, favorite.at) >= 5
    val candidates = mutableListOf(place)
    val actions = mutableListOf(VoiceAction("setDestination", 0))
    var haveStart = start != null
    if (!haveStart && !navigating && position != null) {
        candidates += VoiceCandidate("我的位置", "当前位置", position.latitude, position.longitude)
        actions += VoiceAction("setStart", 1)
        haveStart = true
    }
    val done = when {
        navigating -> {
            actions += VoiceAction("navigationAction", action = "reroute")
            if (replacing) "目的地改为$name$detail，正在重新规划路线" else "正在重新规划去${name}的路线"
        }
        !haveStart -> "已将${name}设为终点$detail。请设置起点，或说“定位我的位置”"
        c.intent == "navigateTo" -> {
            actions += VoiceAction("startNavigation")
            "正在规划去${name}的路线并开始导航$detail"
        }
        else -> {
            actions += VoiceAction("planRoute")
            "已将${name}设为目的地$detail，正在规划路线，说“开始导航”即可出发"
        }
    }
    if (!replacing) return reply(candidates, actions, done)
    return VoiceReply(
        true, c.intent, candidates, needsConfirmation = true, confirmationPrompt = "要把目的地改为${name}吗？",
        speech = Speech("找到$name$detail。要把目的地改为这里吗？"), speechOnConfirm = Speech(done), actions = actions,
    )
}
