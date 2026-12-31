package p1.nav.app

import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import org.junit.runner.RunWith
import p1.nav.core.VoiceRules

/** 只有在手机上才能确认的部分。运行：gradle :app:connectedDebugAndroidTest */
@RunWith(AndroidJUnit4::class)
class OnPhoneTest {
    private val context = InstrumentationRegistry.getInstrumentation().targetContext
    private fun asset(name: String) = context.assets.open(name).use { it.readBytes() }
    private val rules by lazy { VoiceRules.parse(asset("command-rules.json").decodeToString()) }

    /** 安卓的正则表达式实现与电脑不同，例句在手机上也要全部一致。 */
    @Test fun voiceRulesMatchLinux() {
        val examples = Json.parseToJsonElement(asset("command-examples.json").decodeToString()).jsonObject["examples"]!!.jsonArray
        assertTrue(examples.size >= 800)
        for (e in examples) {
            fun field(name: String) = e.jsonObject[name]!!.jsonPrimitive.contentOrNull.orEmpty()
            val c = rules.parse(field("text"))
            assertEquals(field("text"), field("intent") to field("argument"), c.intent.orEmpty() to c.argument)
        }
    }

    @Test fun tokenIsSealedByTheSystem() {
        val vault = KeystoreVault()
        val sealed = vault.seal("test-token-value-0123456789")
        assertNotEquals("test-token-value-0123456789", sealed)
        assertNotEquals(sealed, vault.seal("test-token-value-0123456789")) // 每次的随机数不同
        assertEquals("test-token-value-0123456789", vault.open(sealed))
        assertEquals("", vault.open("damaged"))
    }

    /** 与 Linux 端用同一批合成语音（构建时设置 P1_VOICE_WAVS），比较识别出的指令。 */
    @Test fun recognizesTheSameAudio() {
        val own = InstrumentationRegistry.getInstrumentation().context.assets
        val files = runCatching { own.open("wavs/list.txt").use { it.readBytes().decodeToString() }.lines() }.getOrDefault(emptyList())
        assumeTrue("没有提供录音文件", files.isNotEmpty())
        val ears = SherpaEars(context.assets).apply { setVocabulary(rules.phrases, listOf("黄鹤楼", "武汉大学")) }
        val wrong = mutableListOf<String>()
        var spent = 0L
        for (file in files) {
            val (number, wanted) = file.split(' ', limit = 2)
            val pcm = own.open("wavs/$number.wav").use { it.readBytes() }.drop(44).toByteArray()
            val sound = ShortArray(pcm.size / 2) { ((pcm[it * 2 + 1].toInt() shl 8) or (pcm[it * 2].toInt() and 0xff)).toShort() }
            val from = System.nanoTime()
            ears.begin()
            ears.hear(sound, sound.size)
            val heard = rules.choose(ears.finish()).heard
            spent += System.nanoTime() - from
            val same = rules.answer(wanted)?.let { it == rules.answer(heard) } ?: (rules.parse(heard).run { intent to argument } == rules.parse(wanted).run { intent to argument })
            if (!same) wrong += "$wanted → $heard"
        }
        ears.close()
        // 结果写入测试输出，便于记录。
        InstrumentationRegistry.getInstrumentation().sendStatus(0, android.os.Bundle().apply { putString("p1", "识别 ${files.size} 句，平均每句 ${spent / 1_000_000 / files.size} 毫秒，指令不同 ${wrong.size} 句：$wrong") })
        assertTrue("$wrong", wrong.size <= files.size / 10)
    }
}
