package p1.nav.app

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.os.Handler
import android.os.Looper
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import p1.nav.core.Speaker
import java.util.Locale

/** 用系统的语音合成播报。播报时请其他声音暂时降低音量。 */
class SystemSpeaker(context: Context) : Speaker {
    private val main = Handler(Looper.getMainLooper())
    private val audio = context.getSystemService(AudioManager::class.java)
    private val attributes = AudioAttributes.Builder()
        .setUsage(AudioAttributes.USAGE_ASSISTANCE_NAVIGATION_GUIDANCE).setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build()
    private val focus = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK).setAudioAttributes(attributes).build()
    private val waiting = ArrayDeque<Pair<String, Boolean>>()
    private var ready = false
    private var last = 0L

    private val _problem = MutableStateFlow<String?>(null)

    /** 不能播报的原因；正常时为 null。文字提示始终显示，不受影响。 */
    val problem: StateFlow<String?> = _problem

    private val tts: TextToSpeech = TextToSpeech(context) { status -> main.post { onInit(status) } }

    private fun onInit(status: Int) {
        val language = if (status == TextToSpeech.SUCCESS) tts.setLanguage(Locale.SIMPLIFIED_CHINESE) else TextToSpeech.LANG_NOT_SUPPORTED
        if (language < TextToSpeech.LANG_AVAILABLE) {
            _problem.value = "这台手机没有可用的中文语音合成，请在系统设置的“文字转语音”中安装中文语音；提示仍会以文字显示"
            waiting.clear()
            return
        }
        tts.setAudioAttributes(attributes)
        tts.setOnUtteranceProgressListener(object : UtteranceProgressListener() {
            override fun onStart(id: String) = Unit
            override fun onDone(id: String) = finished(id)

            @Deprecated("旧接口，仍须实现")
            override fun onError(id: String) = finished(id)
            override fun onStop(id: String, interrupted: Boolean) = finished(id)
        })
        ready = true
        while (waiting.isNotEmpty()) waiting.removeFirst().let { speak(it.first, it.second) }
    }

    private fun finished(id: String) {
        main.post { if (id == "p$last") audio.abandonAudioFocusRequest(focus) }
    }

    override fun speak(text: String, urgent: Boolean) {
        if (!ready) {
            if (_problem.value == null) {
                if (urgent) waiting.clear()
                waiting += text to urgent
                while (waiting.size > 3) waiting.removeFirst()
            }
            return
        }
        audio.requestAudioFocus(focus)
        tts.speak(text, if (urgent) TextToSpeech.QUEUE_FLUSH else TextToSpeech.QUEUE_ADD, null, "p${++last}")
    }

    override fun stop() {
        waiting.clear()
        if (ready) tts.stop()
        audio.abandonAudioFocusRequest(focus)
    }
}
