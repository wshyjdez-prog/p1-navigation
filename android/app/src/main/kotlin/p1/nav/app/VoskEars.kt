package p1.nav.app

import com.sun.jna.Native
import com.sun.jna.Pointer
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.vosk.Model
import org.vosk.Recognizer

/**
 * 从声音得到一句话的多个候选，做法与 Linux 端的 VoskAsr.cpp 相同：两个识别器同时听，一个什么都能识别，
 * 给出多个候选；另一个只认识 [setVocabulary] 给出的话，结果排在第二位。只在一个线程上使用。
 */
class VoskEars(private val model: Model) : AutoCloseable {
    private val free = Recognizer(model, RATE.toFloat()).apply { setMaxAlternatives(CANDIDATES) }
    private var limited: Recognizer? = null
    private val found = mutableListOf<String>()
    private var expected = ""
    private var ended = false

    /** [phrases] 中的 {} 换成 [places] 里的地名；含有模型不认识的字的地名会跳过。 */
    fun setVocabulary(phrases: List<String>, places: List<String>) {
        limited?.close()
        limited = null
        val lines = phrases.filter { SLOT !in it }.map(::words).filter { it.isNotEmpty() }.toMutableList()
        val around = phrases.filter { SLOT in it }.map { words(it.substringBefore(SLOT)) to words(it.substringAfter(SLOT)) }
        var turn = 0
        for (place in places) {
            val name = words(place)
            if (name.isEmpty()) continue
            // 每个地名只配几种说法：词与词之间的搭配由 Vosk 合并，不必全部列出。
            repeat(minOf(PHRASES_PER_PLACE, around.size)) {
                val (before, after) = around[turn++ % around.size]
                lines += "$before $name $after".trim()
            }
        }
        if (lines.isNotEmpty()) limited = Recognizer(model, RATE.toFloat(), JsonArray((lines + "[unk]").map(::JsonPrimitive)).toString())
    }

    fun begin() {
        free.reset()
        limited?.reset()
        found.clear()
        expected = ""
        ended = false
    }

    /** 送入一段声音；一句话说完时为 true。 */
    fun hear(sound: ShortArray, count: Int): Boolean {
        limited?.let { if (it.acceptWaveForm(sound, count)) expect(it.result) }
        if (free.acceptWaveForm(sound, count)) take(free.result)
        ended = found.isNotEmpty()
        return ended
    }

    val partial get() = textOf(free.partialResult, "partial")

    /** 全部候选，按可信程度排列；没有听到时为空。 */
    fun finish(): List<String> {
        if (!ended) take(free.finalResult)
        limited?.let { if (expected.isEmpty()) expect(it.finalResult) }
        // 没有听到别的时不采用词表的结果：它总想从噪声里凑出一句。
        if (expected.isNotEmpty() && found.isNotEmpty() && expected !in found) found.add(1, expected)
        return found.toList()
    }

    override fun close() {
        limited?.close()
        free.close()
    }

    private fun take(result: String) {
        val root = Json.parseToJsonElement(result).jsonObject
        for (one in root["alternatives"]?.jsonArray.orEmpty()) textOf(one.toString(), "text").let { if (it.isNotEmpty() && it !in found) found += it }
    }

    private fun expect(result: String) {
        if (expected.isEmpty()) textOf(result, "text").let { if ("[unk]" !in it) expected = it }
    }

    /** 按模型的词典做最长匹配，返回以空格分开的词；有不认识的字时为空。 */
    private fun words(text: String): String {
        val out = mutableListOf<String>()
        var at = 0
        while (at < text.length) {
            val length = (minOf(LONGEST_WORD, text.length - at) downTo 1).firstOrNull { Words.vosk_model_find_word(model.pointer, text.substring(at, at + it)) >= 0 } ?: return ""
            out += text.substring(at, at + length)
            at += length
        }
        return out.joinToString(" ")
    }

    /** vosk-android 没有提供这个函数，库里有。 */
    private object Words {
        init { Native.register(Words::class.java, "vosk") }
        @JvmStatic external fun vosk_model_find_word(model: Pointer, word: String): Int
    }

    companion object {
        const val RATE = 16_000
        private const val SLOT = "{}"
        private const val CANDIDATES = 5
        private const val LONGEST_WORD = 6
        private const val PHRASES_PER_PLACE = 2

        /** 识别结果中的词以空格分隔，中文不需要。 */
        fun textOf(result: String, field: String): String =
            Json.parseToJsonElement(result).jsonObject[field]?.jsonPrimitive?.content.orEmpty().replace(" ", "")
    }
}
