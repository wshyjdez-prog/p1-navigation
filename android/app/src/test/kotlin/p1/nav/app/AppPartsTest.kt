package p1.nav.app

import android.app.Application
import android.content.Context
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import p1.nav.core.Bounds
import p1.nav.core.Dataset
import p1.nav.core.Favorite
import p1.nav.core.Fix
import p1.nav.core.GeoPoint
import p1.nav.core.MatchedPosition
import p1.nav.core.Place
import p1.nav.core.TileInfo

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35], application = Application::class)
class AppPartsTest {
    private val context: Context get() = RuntimeEnvironment.getApplication()
    private object Reverse : TokenVault {
        override fun seal(text: String) = text.reversed()
        override fun open(sealed: String) = sealed.reversed()
    }

    @Test fun settingsArePersistedAndTokenIsSealed() {
        val first = SettingsRepository(context, Reverse)
        first.update { it.copy(address = "https://a.example", token = "my-secret-token", dark = true, simulate = true, driving = false, guidance = false, datasetId = "hubei", favorites = listOf(Favorite("家", GeoPoint(30.0, 114.0)))) }
        assertEquals(first.settings.value, SettingsRepository(context, Reverse).settings.value)
        val stored = context.getSharedPreferences("settings", Context.MODE_PRIVATE)
        assertFalse(stored.all.values.any { "my-secret-token" in it.toString() })
        assertFalse("my-secret-token" in first.settings.value.toString())
        first.update { it.copy(token = "") }
        assertFalse(stored.contains("token"))
    }

    @Test fun mapStyleAndContent() {
        val city = Dataset("city", "测试城", bounds = Bounds(30.0, 114.0, 31.0, 115.0), tiles = TileInfo(0, 18, revision = "r-1"))
        val style = Json.parseToJsonElement(MapStyle.style(city, "http://127.0.0.1:8090/api/v1/tiles/city/{z}/{x}/{y}.png?size=512", LightColors)).jsonObject
        val tiles = style["sources"]!!.jsonObject["tiles"]!!.jsonObject
        assertEquals("[114.0,30.0,115.0,31.0]", tiles["bounds"].toString())
        assertEquals(listOf("land", "tiles", "accuracy", "route-edge", "route", "marks"), style["layers"]!!.jsonArray.map { it.jsonObject["id"]!!.jsonPrimitive.content })
        assertFalse("tiles" in Json.parseToJsonElement(MapStyle.style(null, null, DarkColors)).jsonObject["sources"]!!.jsonObject)

        val p = GeoPoint(30.5, 114.5)
        fun icons(json: String) = Json.parseToJsonElement(json).jsonObject["features"]!!.jsonArray.map { it.jsonObject["properties"]!!.jsonObject["icon"]!!.jsonPrimitive.content }
        val fix = Fix(p, 1, 20.0)
        assertEquals(listOf("here", "end"), icons(MapStyle.marks(Place("我的位置", p, isHere = true), Place("终点", p), fix, null)))
        assertEquals(listOf("start", "vehicle"), icons(MapStyle.marks(Place("起点", p), null, fix, MatchedPosition(30.5, 114.5, sequence = 1))))
        assertTrue("[114.5,30.5]" in MapStyle.marks(null, Place("终点", p), null, null)) // 经度在前
        assertEquals(1, Json.parseToJsonElement(MapStyle.accuracy(fix)).jsonObject["features"]!!.jsonArray.size)
        assertEquals(0, Json.parseToJsonElement(MapStyle.accuracy(fix.copy(accuracyMeters = null))).jsonObject["features"]!!.jsonArray.size)
    }

    @Test fun voskResult() {
        assertEquals("导航到最近的加油站", VoskInput.textOf("{\n  \"text\" : \"导航 到 最近 的 加油站\"\n}", "text"))
        assertEquals("", VoskInput.textOf("{\"partial\" : \"\"}", "partial"))
    }
}
