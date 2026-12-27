package p1.nav.app

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.Base64
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.serialization.builtins.ListSerializer
import kotlinx.serialization.json.Json
import p1.nav.core.Favorite
import p1.nav.core.RouteModes
import p1.nav.core.Settings
import p1.nav.core.SettingsStore
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

/** 保护令牌：密钥放在系统密钥库中，应用自己也读不到。 */
interface TokenVault {
    fun seal(text: String): String

    /** 无法解密（例如换了手机）时返回空，用户需要重新填写。 */
    fun open(sealed: String): String
}

class KeystoreVault : TokenVault {
    private fun key(): SecretKey {
        val store = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
        (store.getKey(ALIAS, null) as? SecretKey)?.let { return it }
        val spec = KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM).setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).build()
        return KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore").apply { init(spec) }.generateKey()
    }

    override fun seal(text: String): String {
        val cipher = Cipher.getInstance(MODE).apply { init(Cipher.ENCRYPT_MODE, key()) }
        return Base64.encodeToString(cipher.iv + cipher.doFinal(text.toByteArray()), Base64.NO_WRAP)
    }

    override fun open(sealed: String): String = runCatching {
        val bytes = Base64.decode(sealed, Base64.NO_WRAP)
        val cipher = Cipher.getInstance(MODE).apply { init(Cipher.DECRYPT_MODE, key(), GCMParameterSpec(128, bytes, 0, IV)) }
        String(cipher.doFinal(bytes, IV, bytes.size - IV))
    }.getOrDefault("")

    private companion object {
        const val ALIAS = "p1-server-token"
        const val MODE = "AES/GCM/NoPadding"
        const val IV = 12
    }
}

/** 设置只存在应用的私有目录，不参加备份；令牌加密后保存。 */
class SettingsRepository(context: Context, private val vault: TokenVault) : SettingsStore {
    private val saved = context.getSharedPreferences("settings", Context.MODE_PRIVATE)
    override val settings = MutableStateFlow(load())

    private fun load(): Settings {
        val default = Settings()
        return Settings(
            address = saved.getString("address", null) ?: default.address,
            token = saved.getString("token", null)?.let(vault::open).orEmpty(),
            datasetId = saved.getString("dataset", null),
            dark = saved.getBoolean("dark", default.dark),
            lightTheme = saved.getString("lightTheme", null) ?: default.lightTheme,
            darkTheme = saved.getString("darkTheme", null) ?: default.darkTheme,
            guidance = saved.getBoolean("guidance", default.guidance),
            // 1.0.0 只保存了是否行车。
            routeMode = saved.getString("routeMode", null)?.takeIf { it in RouteModes.titles }
                ?: if (saved.getBoolean("driving", true)) default.routeMode else RouteModes.GENERAL,
            simulate = saved.getBoolean("simulate", default.simulate),
            favorites = saved.getString("favorites", null)?.let { runCatching { Json.decodeFromString(favorites, it) }.getOrNull() }.orEmpty(),
        )
    }

    override fun update(change: (Settings) -> Settings) {
        val old = settings.value
        val new = change(old)
        if (new == old) return
        settings.value = new
        saved.edit().apply {
            putString("address", new.address)
            if (new.token != old.token) if (new.token.isEmpty()) remove("token") else putString("token", vault.seal(new.token))
            putString("dataset", new.datasetId)
            putBoolean("dark", new.dark)
            putString("lightTheme", new.lightTheme)
            putString("darkTheme", new.darkTheme)
            putBoolean("guidance", new.guidance)
            putString("routeMode", new.routeMode)
            putBoolean("simulate", new.simulate)
            putString("favorites", Json.encodeToString(favorites, new.favorites))
        }.apply()
    }

    private companion object {
        val favorites = ListSerializer(Favorite.serializer())
    }
}
