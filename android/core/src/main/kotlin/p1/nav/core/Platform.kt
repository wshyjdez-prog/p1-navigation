package p1.nav.core

import kotlinx.coroutines.flow.StateFlow

// Navigator 需要手机提供的能力。安卓实现在 app 模块；测试用简单的替身。
// 所有调用和回调都在主线程。

/** 真实定位。 */
interface LocationFeed {
    interface Listener {
        fun onFix(fix: Fix)

        /** 定位不可用的原因；恢复后为 null。 */
        fun onProblem(problem: String?)
    }

    fun start(listener: Listener)
    fun stop()
}

/** 播报。urgent 会打断正在说的话。 */
interface Speaker {
    fun speak(text: String, urgent: Boolean)
    fun stop()
}

/** 录音并在本机识别一句话。录音不保存、不上传。 */
interface SpeechInput {
    interface Listener {
        /** 首次使用要准备语音模型；准备好后为 true。 */
        fun onReady()
        fun onPartial(text: String)

        /** 一句话说完：识别出的各个候选，按可信程度排列；没有听到声音时为空。之后不再有回调。 */
        fun onHeard(candidates: List<String>)
        fun onFailed(reason: String)
    }

    fun start(listener: Listener)

    /** 可能说到的短句（{} 换成地名）和附近的地名，从下一句话起生效。 */
    fun setVocabulary(phrases: List<String>, places: List<String>) = Unit

    /** 结束录音，仍会给出已经听到的内容。 */
    fun finish()
    fun cancel()
}

data class Settings(
    val address: String = ServerAddress.DEFAULT,
    val token: String = "",
    val datasetId: String? = null,
    val dark: Boolean = false,
    /** 最近用过的浅色和深色主题；日月按钮与语音在两者之间切换。 */
    val lightTheme: String = "sky",
    val darkTheme: String = "night",
    val guidance: Boolean = true,
    /** 见 [RouteModes]。 */
    val routeMode: String = RouteModes.SHORTEST,
    /** 导航时用模拟行驶代替真实定位。 */
    val simulate: Boolean = false,
    val favorites: List<Favorite> = emptyList(),
) {
    val theme get() = if (dark) darkTheme else lightTheme

    // 令牌不能随日志或崩溃信息输出。
    override fun toString() = "Settings(address=$address, datasetId=$datasetId)"
}

interface SettingsStore {
    val settings: StateFlow<Settings>
    fun update(change: (Settings) -> Settings)
}
