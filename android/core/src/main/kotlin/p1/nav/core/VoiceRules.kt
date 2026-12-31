package p1.nav.core

import kotlinx.serialization.Serializable

/** 识别出的一句话。[intent] 为 null 表示不认识。[destination] 只用于 routeBetween，此时 [argument] 是起点。 */
data class VoiceCommand(
    val intent: String?, val argument: String, val heard: String, val destination: String = "",
    /** 识别给出的全部候选，按可信程度排列。 */
    val candidates: List<String> = listOf(heard),
)

/**
 * 语音规则，读取仓库的 `resources/voice/command-rules.json`（由 Linux 端的规则表导出），
 * 所以两端听到同一句话会得到同一个指令。用法见 docs/server-api.md 第 8.2 节。
 */
class VoiceRules private constructor(private val file: File) {
    private class Compiled(val rule: Rule, val pattern: Regex?)

    private val rules = file.rules.map { Compiled(it, it.pattern?.let(::Regex)) }
    private val removed = Regex(file.normalize.remove)
    private val fillers = listOf(Regex(file.normalize.removeStart), Regex(file.normalize.removeEnd))
    private val aroundPlace = listOf(Regex(file.place.removeStart), Regex(file.place.removeEnd))
    private val notPlace = Regex(file.place.refuse)
    private val simplified = file.normalize.traditionalToSimplified.chunked(2).associate { it[0] to it[1] }
    private val onClient = file.intents.filter { it.runsOnClient }.map { it.id }.toSet()

    /** 可能说到的短句，{} 换成地名；用作识别的词表。 */
    val phrases get() = file.phrases

    private val negated = Regex(file.negated)

    fun runsOnClient(intent: String?) = intent in onClient

    /** 从识别的各个候选中选出第一个听得懂的。否定的话（“不要停止导航”）不看其他候选。 */
    fun choose(candidates: List<String>): VoiceCommand {
        val first = candidates.firstOrNull() ?: return VoiceCommand(null, "", "")
        val chosen = if (negated.containsMatchIn(withoutFillers(first))) null else candidates.asSequence().map(::parse).firstOrNull { it.intent != null }
        return (chosen ?: VoiceCommand(null, "", first)).copy(candidates = candidates)
    }

    fun parse(text: String): VoiceCommand {
        val s = withoutFillers(text)
        if (s.isEmpty() || negated.containsMatchIn(s)) return VoiceCommand(null, "", text)
        for (r in rules) {
            val rule = r.rule
            val match = r.pattern?.find(s)
            if (match == null && rule.anyOf.none { it in s }) continue
            val groups = match?.groupValues.orEmpty().drop(1)
            val spoken = rule.argument ?: groups.firstOrNull { it.isNotEmpty() }.orEmpty()
            val argument = if (rule.isPlace) placeName(spoken) else spoken
            val destination = if (rule.hasDestination) placeName(groups[1]) else ""
            val here = rule.intentWhenHere != null && argument.length <= file.here.maxLength && file.here.anyOf.any { it in argument }
            if (here) return VoiceCommand(rule.intentWhenHere, "", text, destination)
            if (rule.checkPlace && (notPlace.containsMatchIn(argument) || notPlace.containsMatchIn(destination))) continue
            return VoiceCommand(rule.intent, argument, text, destination)
        }
        return VoiceCommand(null, "", text)
    }

    /** 对“要……吗？”的回答；整句就是“确认”“取消”这类词时才算，否则为 null。 */
    fun answer(text: String): Boolean? {
        for (said in listOf(withoutFillers(text), normalize(text))) {
            if (said in file.yes) return true
            if (said in file.no) return false
        }
        return null
    }

    private fun normalize(text: String) = removed.replace(text.map { simplified[it] ?: it }.joinToString(""), "")
    private fun withoutFillers(text: String) = fillers.fold(normalize(text)) { s, r -> r.replace(s, "") }
    private fun placeName(text: String) = aroundPlace.fold(text) { s, r -> r.replace(s, "") }

    @Serializable
    private data class File(val version: Int, val normalize: Normalize, val place: Place, val here: Here, val negated: String, val phrases: List<String>, val intents: List<Intent>, val rules: List<Rule>, val yes: List<String>, val no: List<String>)

    @Serializable
    private data class Normalize(val traditionalToSimplified: String, val remove: String, val removeStart: String, val removeEnd: String)

    @Serializable
    private data class Place(val removeStart: String, val removeEnd: String, val refuse: String)

    @Serializable
    private data class Here(val anyOf: List<String>, val maxLength: Int)

    @Serializable
    private data class Intent(val id: String, val name: String, val runsOnClient: Boolean)

    @Serializable
    private data class Rule(
        val intent: String,
        val anyOf: List<String> = emptyList(),
        val pattern: String? = null,
        val argument: String? = null,
        val isPlace: Boolean = false,
        val checkPlace: Boolean = false,
        val hasDestination: Boolean = false,
        val intentWhenHere: String? = null,
    )

    companion object {
        fun parse(json: String): VoiceRules {
            val file = p1.nav.core.json.decodeFromString(File.serializer(), json)
            require(file.version == 3) { "不支持的语音规则版本 ${file.version}" }
            return VoiceRules(file)
        }
    }
}
