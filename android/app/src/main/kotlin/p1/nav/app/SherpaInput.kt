package p1.nav.app

import android.annotation.SuppressLint
import android.content.Context
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.MediaRecorder
import android.os.Handler
import android.os.Looper
import p1.nav.core.SpeechInput
import java.io.IOException
import java.util.concurrent.Executors

/** 用 sherpa-onnx 在手机上识别一句话，模型与 Linux 端相同。声音只在内存中，不写文件、不上传。 */
class SherpaInput(private val context: Context) : SpeechInput {
    private class Task(val listener: SpeechInput.Listener) {
        @Volatile var finish = false
        @Volatile var cancelled = false
    }

    private val main = Handler(Looper.getMainLooper())
    private val worker = Executors.newSingleThreadExecutor { Thread(it, "voice") }
    private var current: Task? = null
    private var ears: SherpaEars? = null // 只在 worker 中使用
    private var vocabulary: Pair<List<String>, List<String>>? = null
    private var vocabularyChanged = false

    override fun setVocabulary(phrases: List<String>, places: List<String>) = worker.execute {
        vocabulary = phrases to places
        vocabularyChanged = true
        useVocabulary()
    }

    private fun useVocabulary() {
        val ears = ears ?: return // 第一次开始听时才载入模型
        val (phrases, places) = vocabulary?.takeIf { vocabularyChanged } ?: return
        vocabularyChanged = false
        runCatching { ears.setVocabulary(phrases, places) } // 失败时照常识别，只是少一个候选
    }

    override fun start(listener: SpeechInput.Listener) {
        cancel()
        val task = Task(listener)
        current = task
        worker.execute { run(task) }
    }

    override fun finish() { current?.finish = true }

    override fun cancel() {
        current?.cancelled = true
        current = null
    }

    private fun tell(task: Task, last: Boolean = false, what: SpeechInput.Listener.() -> Unit) = main.post {
        if (task.cancelled || current !== task) return@post
        if (last) current = null
        task.listener.what()
    }

    private fun run(task: Task) {
        if (task.cancelled) return
        val recorder = openMicrophone()
        if (recorder == null) {
            tell(task, last = true) { onFailed("无法使用麦克风，请检查权限，或是否有其他应用正在录音") }
            return
        }
        try {
            recorder.startRecording()
            tell(task) { onReady() }
            // 第一次使用要载入几秒模型，这期间说的话留在录音缓冲区里，不会丢。
            val ears = ears ?: SherpaEars(context.assets).also { ears = it; removeOldModels() }
            useVocabulary()
            ears.begin()
            val heard = hear(task, ears) { buffer -> recorder.read(buffer, 0, buffer.size) }
            if (heard == null) tell(task, last = true) { onFailed("录音中断，请再试一次") } else tell(task, last = true) { onHeard(heard) }
        } catch (e: IOException) {
            tell(task, last = true) { onFailed("无法载入语音识别模型，请重新安装应用") }
        } catch (e: IllegalArgumentException) {
            tell(task, last = true) { onFailed("无法载入语音识别模型，请重新安装应用") }
        } catch (e: UnsatisfiedLinkError) {
            tell(task, last = true) { onFailed("这台手机不支持本机语音识别") }
        } finally {
            recorder.release()
        }
    }

    /** 1.4.0 及以前的版本把另一种模型复制到了私有目录，已不再使用。 */
    private fun removeOldModels() {
        context.noBackupFilesDir.listFiles { f -> f.name.startsWith("vosk-model-cn") }?.forEach { it.deleteRecursively() }
    }

    @SuppressLint("MissingPermission") // 界面先取得麦克风权限；没有权限时 AudioRecord 初始化失败
    private fun openMicrophone(): AudioRecord? {
        val size = maxOf(AudioRecord.getMinBufferSize(RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT), RATE * 2 * BUFFER_SECONDS)
        val recorder = try {
            AudioRecord(MediaRecorder.AudioSource.VOICE_RECOGNITION, RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT, size)
        } catch (e: IllegalArgumentException) {
            return null
        }
        if (recorder.state == AudioRecord.STATE_INITIALIZED) return recorder
        recorder.release()
        return null
    }

    /** 返回听到的一句话的各个候选；没有听到时为空，录音出错时为 null。 */
    private fun hear(task: Task, ears: SherpaEars, read: (ShortArray) -> Int): List<String>? {
        val buffer = ShortArray(RATE / 10)
        var heard = 0
        var partial = ""
        while (!task.cancelled) {
            val n = read(buffer)
            if (n <= 0) return null
            heard += n
            if (ears.hear(buffer, n)) break
            val now = ears.partial
            if (now.isNotEmpty() && now != partial) {
                partial = now
                tell(task) { onPartial(now) }
            }
            val limit = if (partial.isEmpty()) SILENCE_SECONDS else MAX_SECONDS
            if (task.finish || heard > limit * RATE) break
        }
        return ears.finish()
    }

    companion object {
        private const val RATE = SherpaEars.RATE
        private const val SILENCE_SECONDS = 7
        private const val MAX_SECONDS = 15
        private const val BUFFER_SECONDS = 10
    }
}
