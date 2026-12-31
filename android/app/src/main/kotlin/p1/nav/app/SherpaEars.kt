package p1.nav.app

import android.content.res.AssetManager
import com.k2fsa.sherpa.onnx.EndpointConfig
import com.k2fsa.sherpa.onnx.EndpointRule
import com.k2fsa.sherpa.onnx.OfflineModelConfig
import com.k2fsa.sherpa.onnx.OfflineRecognizer
import com.k2fsa.sherpa.onnx.OfflineRecognizerConfig
import com.k2fsa.sherpa.onnx.OfflineSenseVoiceModelConfig
import com.k2fsa.sherpa.onnx.OnlineModelConfig
import com.k2fsa.sherpa.onnx.OnlineRecognizer
import com.k2fsa.sherpa.onnx.OnlineRecognizerConfig
import com.k2fsa.sherpa.onnx.OnlineStream
import com.k2fsa.sherpa.onnx.OnlineTransducerModelConfig

/**
 * 从声音得到一句话的候选，模型和做法与 Linux 端的 SherpaAsr.cpp 相同：说话时 X-ASR 流式模型听两路，自由的一路给出实时字幕
 * 并判断是否说完，带热词的一路偏向 [setVocabulary] 给出的话；说完后由 SenseVoice-Small 识别整句，结果排在最前。
 * 只在一个线程上使用。模型直接从安装包读取。
 */
class SherpaEars(assets: AssetManager) : AutoCloseable {
    private val recognizer = OnlineRecognizer(
        assets,
        OnlineRecognizerConfig(
            modelConfig = OnlineModelConfig(
                transducer = OnlineTransducerModelConfig("$MODEL/encoder.int8.onnx", "$MODEL/decoder.onnx", "$MODEL/joiner.int8.onnx"),
                tokens = "$MODEL/tokens.txt",
                numThreads = 2,
                modelingUnit = "cjkchar",
            ),
            endpointConfig = EndpointConfig(
                rule1 = EndpointRule(false, NEVER, 0f), // 开头的静音不算说完
                rule2 = EndpointRule(true, END_SILENCE, 0f),
                rule3 = EndpointRule(false, 0f, NEVER),
            ),
            enableEndpoint = true,
            decodingMethod = "modified_beam_search", // 热词需要
            maxActivePaths = PATHS,
            hotwordsScore = HOTWORD_SCORE,
        ),
    )
    private val whole = OfflineRecognizer(
        assets,
        OfflineRecognizerConfig(
            modelConfig = OfflineModelConfig(
                senseVoice = OfflineSenseVoiceModelConfig("$WHOLE_MODEL/model.int8.onnx", "zh", false),
                tokens = "$WHOLE_MODEL/tokens.txt",
                numThreads = 4,
            ),
        ),
    )
    private val known = assets.open("$MODEL/tokens.txt").bufferedReader().useLines { lines -> lines.mapTo(HashSet()) { it.substringBefore(' ') } }
    private var hotwords = ""
    private var free: OnlineStream? = null
    private var biased: OnlineStream? = null
    private var sound = FloatArray(MAX_SECONDS * RATE) // 本句的全部声音，说完后识别整句用
    private var length = 0
    private var ended = false

    /** [phrases] 中的 {} 表示地名；含有模型不认识的字的话会跳过。 */
    fun setVocabulary(phrases: List<String>, places: List<String>) {
        hotwords = hotwordsOf(phrases, places, known)
    }

    fun begin() {
        release()
        free = recognizer.createStream("")
        if (hotwords.isNotEmpty()) biased = recognizer.createStream(hotwords)
        length = 0
        ended = false
    }

    /** 送入一段声音；一句话说完时为 true。 */
    fun hear(pcm: ShortArray, count: Int): Boolean {
        val now = FloatArray(count) { pcm[it] / 32768f }
        if (length + count > sound.size) sound = sound.copyOf(maxOf(sound.size * 2, length + count))
        now.copyInto(sound, length)
        length += count
        hear(now)
        ended = partial.isNotEmpty() && free?.let(recognizer::isEndpoint) == true
        return ended
    }

    val partial get() = textOf(free)

    /** 全部候选，按可信程度排列；没有听到时为空。 */
    fun finish(): List<String> {
        if (!ended) hear(FloatArray((TAIL * RATE).toInt()))
        val plain = partial
        // 自由的一路没有听到话时，不采用其他结果：它们可能从噪声里凑出一句。
        val heard = if (plain.isEmpty()) emptyList() else listOf(wholeSentence(), textOf(biased), plain).filter { it.isNotEmpty() }.distinct()
        release()
        return heard
    }

    override fun close() {
        release()
        recognizer.release()
        whole.release()
    }

    private fun hear(sound: FloatArray) {
        for (stream in listOfNotNull(free, biased)) {
            stream.acceptWaveform(sound, RATE)
            while (recognizer.isReady(stream)) recognizer.decode(stream)
        }
    }

    private fun wholeSentence(): String {
        val stream = whole.createStream()
        try {
            stream.acceptWaveform(sound.copyOf(length), RATE)
            whole.decode(stream)
            return tidy(whole.getResult(stream).text)
        } finally {
            stream.release()
        }
    }

    private fun textOf(stream: OnlineStream?) = if (stream == null) "" else tidy(recognizer.getResult(stream).text)

    private fun release() {
        free?.release()
        biased?.release()
        free = null
        biased = null
    }

    companion object {
        const val RATE = 16_000
        private const val MODEL = "x-asr-zh-en-480ms"
        private const val WHOLE_MODEL = "sense-voice-small"
        private const val MAX_SECONDS = 20
        private const val PATHS = 8
        private const val HOTWORD_SCORE = 1.5f
        private const val END_SILENCE = 0.8f
        private const val NEVER = 1e6f
        private const val TAIL = 1.5 // 没有等到句末时补的静音，模型看到后面一段才给出最后几个字
        private const val SLOT = "{}"
        private val PUNCTUATION = Regex("[，。！？、；：,.!?;:]")
        private val SPACES = Regex("(?<=[^\\x00-\\x7f])\\s+|\\s+(?=[^\\x00-\\x7f])")
        private const val FILLERS = "呃嗯啊哎唉诶欸哦噢喔"

        /** 词表里每个汉字都带词首标记“▁”，热词按同样的写法给出，以“/”分隔。 */
        fun hotwordsOf(phrases: List<String>, places: List<String>, known: Set<String>): String {
            val around = phrases.filter { SLOT in it }.flatMap { listOf(it.substringBefore(SLOT), it.substringAfter(SLOT)) }.filter { it.length > 1 }
            return (phrases.filter { SLOT !in it } + around.distinct() + places)
                .map { text -> text.codePoints().toArray().map { "▁" + String(Character.toChars(it)) } }
                .filter { it.isNotEmpty() && known.containsAll(it) }
                .joinToString("/") { it.joinToString(" ") }
        }

        /** 去掉标点、中文之间的空格，以及首尾的语气词（“呃，导航到黄鹤楼啊”），留着会听不懂指令。 */
        fun tidy(text: String) = text.replace(PUNCTUATION, "").replace(SPACES, "").trim().trimStart(*FILLERS.toCharArray()).trimEnd(*(FILLERS + "呀").toCharArray())
    }
}
