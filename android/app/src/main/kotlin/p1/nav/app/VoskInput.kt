package p1.nav.app

import android.annotation.SuppressLint
import android.content.Context
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.MediaRecorder
import android.os.Handler
import android.os.Looper
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.vosk.LibVosk
import org.vosk.LogLevel
import org.vosk.Model
import org.vosk.Recognizer
import p1.nav.core.SpeechInput
import java.io.File
import java.io.IOException
import java.util.concurrent.Executors

/** 用 Vosk 在手机上识别一句话，模型与 Linux 端相同。声音只在内存中，不写文件、不上传。 */
class VoskInput(private val context: Context) : SpeechInput {
    private class Task(val listener: SpeechInput.Listener) {
        @Volatile var finish = false
        @Volatile var cancelled = false
    }

    private val main = Handler(Looper.getMainLooper())
    private val worker = Executors.newSingleThreadExecutor { Thread(it, "voice") }
    private var current: Task? = null
    private var model: Model? = null // 只在 worker 中使用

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
        val loaded = try {
            model ?: loadModel(context).also { model = it }
        } catch (e: IOException) {
            tell(task, last = true) { onFailed("无法载入语音识别模型，请检查手机的剩余空间") }
            return
        } catch (e: UnsatisfiedLinkError) {
            tell(task, last = true) { onFailed("这台手机不支持本机语音识别") }
            return
        }
        listen(task, loaded)
    }

    @SuppressLint("MissingPermission") // 界面先取得麦克风权限；没有权限时 AudioRecord 初始化失败
    private fun listen(task: Task, model: Model) {
        val size = maxOf(AudioRecord.getMinBufferSize(RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT), RATE / 2)
        val recorder = try {
            AudioRecord(MediaRecorder.AudioSource.VOICE_RECOGNITION, RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT, size)
        } catch (e: IllegalArgumentException) {
            null
        }
        if (recorder?.state != AudioRecord.STATE_INITIALIZED) {
            recorder?.release()
            tell(task, last = true) { onFailed("无法使用麦克风，请检查权限，或是否有其他应用正在录音") }
            return
        }
        try {
            Recognizer(model, RATE.toFloat()).use { recognizer ->
                recorder.startRecording()
                tell(task) { onReady() }
                val text = hear(task, recognizer) { buffer -> recorder.read(buffer, 0, buffer.size) }
                if (text == null) tell(task, last = true) { onFailed("录音中断，请再试一次") } else tell(task, last = true) { onHeard(text) }
            }
        } finally {
            recorder.release()
        }
    }

    /** 返回听到的一句话；没有听到时为空，录音出错时为 null。 */
    private fun hear(task: Task, recognizer: Recognizer, read: (ShortArray) -> Int): String? {
        val buffer = ShortArray(RATE / 10)
        var heard = 0
        var partial = ""
        while (!task.cancelled) {
            val n = read(buffer)
            if (n <= 0) return null
            heard += n
            if (recognizer.acceptWaveForm(buffer, n)) textOf(recognizer.result, "text").let { if (it.isNotEmpty()) return it }
            val now = textOf(recognizer.partialResult, "partial")
            if (now.isNotEmpty() && now != partial) {
                partial = now
                tell(task) { onPartial(now) }
            }
            val limit = if (partial.isEmpty()) SILENCE_SECONDS else MAX_SECONDS
            if (task.finish || heard > limit * RATE) break
        }
        return textOf(recognizer.finalResult, "text")
    }

    companion object {
        const val RATE = 16_000
        private const val SILENCE_SECONDS = 7
        private const val MAX_SECONDS = 15
        private const val ASSET = "vosk-model-cn"

        /** 识别结果中的词以空格分隔，中文不需要。 */
        fun textOf(result: String, field: String): String =
            Json.parseToJsonElement(result).jsonObject[field]?.jsonPrimitive?.content.orEmpty().replace(" ", "")

        /** 模型随安装包提供，第一次使用时复制到应用的私有目录。 */
        fun loadModel(context: Context): Model {
            LibVosk.setLogLevel(LogLevel.WARNINGS)
            val version = context.packageManager.getPackageInfo(context.packageName, 0).lastUpdateTime
            val target = File(context.noBackupFilesDir, "$ASSET-$version")
            if (!target.exists()) {
                context.noBackupFilesDir.listFiles { f -> f.name.startsWith(ASSET) }?.forEach { it.deleteRecursively() }
                val partial = File(context.noBackupFilesDir, "$ASSET.part")
                copy(context, ASSET, partial)
                if (!partial.renameTo(target)) throw IOException("rename")
            }
            return Model(target.path)
        }

        private fun copy(context: Context, asset: String, to: File) {
            val children = context.assets.list(asset).orEmpty()
            if (children.isEmpty()) {
                context.assets.open(asset).use { input -> to.outputStream().use { input.copyTo(it) } }
                return
            }
            if (!to.mkdirs()) throw IOException("mkdir")
            for (child in children) copy(context, "$asset/$child", File(to, child))
        }
    }
}
