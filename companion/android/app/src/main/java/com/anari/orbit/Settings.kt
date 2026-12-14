package com.anari.orbit

import android.content.Context
import android.graphics.Bitmap
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.Base64
import androidx.core.content.edit
import com.anari.orbit.link.CustomFaceItem
import com.anari.orbit.link.NoteItem
import com.anari.orbit.link.RadioStation
import com.anari.orbit.link.WatchConfig
import com.anari.orbit.link.WeatherCity
import com.anari.orbit.link.WebhookItem
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.update
import org.json.JSONArray
import org.json.JSONObject
import java.security.GeneralSecurityException
import java.security.KeyStore
import java.time.LocalDate
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

data class OtaReady(val ip: String, val pin: String, val expiresAtMs: Long)

data class OtaProgress(
    val progress: Float? = null,
    val status: String = "",
    val isError: Boolean = false,
    val viaBle: Boolean = false,
)

/** What the setup screen shows. Written by the services, read by the screen. */
data class WatchState(
    val address: String? = null,
    val connected: Boolean = false,
    /** The watch answered the app's hello, so the extras (art, assistant) are on. */
    val orbitLink: Boolean = false,
    val firmware: String = "",
    val battery: Int = -1,
    val charging: Boolean = false,
    val track: String = "",
    val artist: String = "",
    val art: Bitmap? = null,
    val assistant: String = "",
    /** The extras this watch's software supports, from its hello. Empty for older software. */
    val caps: Set<String> = emptySet(),
    /** The watch's own settings; null until it reports them. */
    val config: WatchConfig? = null,
    val weather: String = "",
    val nextEvent: String = "",
    /** Steps for the last seven days, oldest first. */
    val steps: List<Pair<LocalDate, Int>> = emptyList(),
    /** The watch's reason for not taking more photos just now, or empty. */
    val photoProblem: String = "",
    val ota: OtaReady? = null,
    val notes: List<NoteItem> = emptyList(),
    val webhooks: List<WebhookItem> = emptyList(),
    val customFaces: List<CustomFaceItem> = emptyList(),
    val radioStations: List<RadioStation> = emptyList(),
)

/** The one place the app's parts find each other. They all live in one process. */
object Hub {
    val state = MutableStateFlow(WatchState())
    val otaProgress = MutableStateFlow(OtaProgress())
    val seenAppsVersion = MutableStateFlow(0)
    val appScope = CoroutineScope(SupervisorJob() + Dispatchers.IO)

    @Volatile var service: LinkService? = null
    @Volatile var notifications: NotificationRelay? = null
}

/** Saved choices. The OpenAI key is stored encrypted with a key that never leaves this phone. */
class Settings(context: Context) {
    private val prefs = context.applicationContext.getSharedPreferences("orbit", Context.MODE_PRIVATE)

    var watchAddress: String?
        get() = prefs.getString("watch_address", null)
        set(value) = prefs.edit { putString("watch_address", value) }

    var openAiKey: String?
        get() = prefs.getString("ai_key", null)?.let(Secrets::open)
        set(value) = prefs.edit { putString("ai_key", value?.takeIf { it.isNotBlank() }?.let(Secrets::seal)) }

    // The same defaults as the watch's own assistant (main/platform/agent.c). OpenAI
    // retires model names from time to time, so they are settings, not constants.
    var sttModel: String
        get() = prefs.getString("ai_stt", null) ?: "gpt-transcribe"
        set(value) = prefs.edit { putString("ai_stt", value.trim().ifEmpty { null }) }

    var chatModel: String
        get() = prefs.getString("ai_chat", null) ?: "gpt-6-luna"
        set(value) = prefs.edit { putString("ai_chat", value.trim().ifEmpty { null }) }

    var ttsModel: String
        get() = prefs.getString("ai_tts", null) ?: "gpt-4o-mini-tts-2025-12-15"
        set(value) = prefs.edit { putString("ai_tts", value.trim().ifEmpty { null }) }

    var voice: String
        get() = prefs.getString("ai_voice", null) ?: "marin"
        set(value) = prefs.edit { putString("ai_voice", value.trim().ifEmpty { null }) }

    // ---- notifications

    /** Apps whose notifications stay on the phone. */
    var blockedApps: Set<String>
        get() = prefs.getStringSet("blocked_apps", emptySet()).orEmpty()
        set(value) = prefs.edit { putStringSet("blocked_apps", value) }

    /** Keep the wrist quiet while the phone is unlocked and in use. */
    var quietWhileUsingPhone: Boolean
        get() = prefs.getBoolean("quiet_in_use", false)
        set(value) = prefs.edit { putBoolean("quiet_in_use", value) }

    var quickReplies: List<String>
        get() = prefs.getString("quick_replies", null)?.split('\n')?.filter { it.isNotBlank() } ?: DEFAULT_REPLIES
        set(value) = prefs.edit { putString("quick_replies", value.joinToString("\n")) }

    /** Apps that have sent a notification, with their names, so the filter list has something to show. */
    fun seenApps(): Map<String, String> = try {
        val json = JSONObject(prefs.getString("seen_apps", null) ?: "{}")
        json.keys().asSequence().associateWith { json.getString(it) }
    } catch (e: Exception) {
        emptyMap()
    }

    fun noteApp(packageName: String, label: String) {
        synchronized(seenLock) {
            val seen = seenApps()
            if (seen[packageName] == label || seen.size >= 200) return
            prefs.edit { putString("seen_apps", JSONObject(seen + (packageName to label)).toString()) }
        }
        Hub.seenAppsVersion.update { it + 1 }
    }

    // ---- things the phone looks up for the watch

    /** Off until the user turns it on: it sends the phone's rough position to a weather service. */
    var weatherOn: Boolean
        get() = prefs.getBoolean("weather", false)
        set(value) = prefs.edit { putBoolean("weather", value) }

    var calendarOn: Boolean
        get() = prefs.getBoolean("calendar", false)
        set(value) = prefs.edit { putBoolean("calendar", value) }

    /** The accent colour last chosen on the watch, so the app opens in it before the watch connects. */
    var accent: Int
        get() = prefs.getInt("accent", 0)
        set(value) = prefs.edit { putInt("accent", value) }

    /** Phone app theme preference: 0 = follow system, 1 = dark, 2 = light. */
    var themeMode: Int
        get() = prefs.getInt("theme_mode", 0)
        set(value) = prefs.edit { putInt("theme_mode", value) }

    /** Steps per day as the watch has reported them (see StepLog). */
    var stepLog: String?
        get() = prefs.getString("step_log", null)
        set(value) = prefs.edit { putString("step_log", value) }

    fun loadNotes(): List<NoteItem> = runCatching {
        val arr = JSONArray(prefs.getString("notes_json", "[]") ?: "[]")
        (0 until arr.length()).mapNotNull { i ->
            val o = arr.optJSONObject(i) ?: return@mapNotNull null
            val t = o.optString("t").trim()
            if (t.isEmpty()) null else NoteItem(t, o.optBoolean("d"))
        }
    }.getOrDefault(emptyList())

    fun saveNotes(list: List<NoteItem>) {
        val arr = JSONArray(list.take(16).map { JSONObject().put("t", it.text).put("d", it.done) })
        prefs.edit { putString("notes_json", arr.toString()) }
    }

    fun loadHooks(): List<WebhookItem> = runCatching {
        val arr = JSONArray(prefs.getString("hooks_json", "[]") ?: "[]")
        (0 until arr.length()).mapNotNull { i ->
            val o = arr.optJSONObject(i) ?: return@mapNotNull null
            val u = o.optString("u").trim()
            if (u.isEmpty()) null else WebhookItem(o.optString("l", "Action"), u, o.optInt("m", 0))
        }
    }.getOrDefault(emptyList())

    fun saveHooks(list: List<WebhookItem>) {
        val arr = JSONArray(list.take(6).map { JSONObject().put("l", it.label).put("u", it.url).put("m", it.method) })
        prefs.edit { putString("hooks_json", arr.toString()) }
    }

    fun loadCustomFaces(): List<CustomFaceItem> = runCatching {
        val arr = JSONArray(prefs.getString("cfaces_json", "[]") ?: "[]")
        (0 until arr.length()).mapNotNull { i ->
            arr.optJSONObject(i)?.let(CustomFaceItem::fromWireJson)
        }
    }.getOrDefault(emptyList())

    fun saveCustomFaces(list: List<CustomFaceItem>) {
        val arr = JSONArray(list.take(6).map { it.toWireJson() })
        prefs.edit { putString("cfaces_json", arr.toString()) }
    }

    var customFacesDirty: Boolean
        get() = prefs.getBoolean("cfaces_dirty", false)
        set(value) = prefs.edit { putBoolean("cfaces_dirty", value) }

    fun loadWeatherCities(): List<WeatherCity> = runCatching {
        val arr = JSONArray(prefs.getString("wx_cities_json", "[]") ?: "[]")
        (0 until arr.length()).mapNotNull { i ->
            val o = arr.optJSONObject(i) ?: return@mapNotNull null
            val name = o.opt("n")?.takeUnless { it === JSONObject.NULL }?.toString()?.trim().orEmpty()
            val lat = o.optDouble("lat", Double.NaN)
            val lon = o.optDouble("lon", Double.NaN)
            if (name.isEmpty() || !lat.isFinite() || !lon.isFinite()) null
            else WeatherCity(com.anari.orbit.link.Link.clipUtf8(name, 23), lat.coerceIn(-90.0, 90.0), lon.coerceIn(-180.0, 180.0))
        }.take(2)
    }.getOrDefault(emptyList())

    fun saveWeatherCities(list: List<WeatherCity>) {
        val clean = list.filter { it.name.isNotBlank() && it.lat.isFinite() && it.lon.isFinite() }.take(2)
        val arr = JSONArray(
            clean.map {
                JSONObject()
                    .put("n", com.anari.orbit.link.Link.clipUtf8(it.name.trim(), 23))
                    .put("lat", it.lat.coerceIn(-90.0, 90.0))
                    .put("lon", it.lon.coerceIn(-180.0, 180.0))
            },
        )
        prefs.edit { putString("wx_cities_json", arr.toString()) }
    }

    fun loadRadioStations(): List<RadioStation> = runCatching {
        val raw = prefs.getString("radio_json", null) ?: return RadioStation.DEFAULTS
        val arr = JSONArray(raw)
        (0 until arr.length()).mapNotNull { i ->
            arr.optJSONObject(i)?.let(RadioStation::fromWireJson)
        }.take(RadioStation.MAX)
    }.onFailure { err ->
        android.util.Log.w("OrbitSettings", "Failed to load saved radio stations: $err")
    }.getOrDefault(RadioStation.DEFAULTS)

    fun saveRadioStations(list: List<RadioStation>) {
        val clean = list.filter { RadioStation.isValidUrl(it.url) }.take(RadioStation.MAX)
        val arr = JSONArray(clean.map { it.toWireJson() })
        prefs.edit { putString("radio_json", arr.toString()) }
    }

    var radioStationsDirty: Boolean
        get() = prefs.getBoolean("radio_dirty", false)
        set(value) = prefs.edit { putBoolean("radio_dirty", value) }

    companion object {
        private val seenLock = Any()
        val DEFAULT_REPLIES = listOf("OK", "On my way", "Can't talk now", "Call you later", "Thanks")
    }
}

/** AES-GCM with a key held by the Android Keystore. */
private object Secrets {
    private const val ALIAS = "orbit.secrets"
    private const val TRANSFORM = "AES/GCM/NoPadding"

    @Volatile private var cached: SecretKey? = null

    private fun key(): SecretKey = cached ?: synchronized(this) {
        cached ?: load().also { cached = it }
    }

    private fun load(): SecretKey {
        val store = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
        (store.getKey(ALIAS, null) as? SecretKey)?.let { return it }
        val spec = KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
            .setKeySize(256)
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
            .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
            .build()
        return KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore").apply { init(spec) }.generateKey()
    }

    private fun resetKey() = synchronized(this) {
        cached = null
        runCatching {
            val store = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
            if (store.containsAlias(ALIAS)) store.deleteEntry(ALIAS)
        }
    }

    fun seal(plain: String): String {
        val bytes = plain.toByteArray(Charsets.UTF_8)
        return try {
            val cipher = Cipher.getInstance(TRANSFORM).apply { init(Cipher.ENCRYPT_MODE, key()) }
            Base64.encodeToString(cipher.iv + cipher.doFinal(bytes), Base64.NO_WRAP)
        } catch (e: GeneralSecurityException) {
            // Keystore invalidated (e.g. lock screen changed): regenerate alias once and retry.
            resetKey()
            val cipher = Cipher.getInstance(TRANSFORM).apply { init(Cipher.ENCRYPT_MODE, key()) }
            Base64.encodeToString(cipher.iv + cipher.doFinal(bytes), Base64.NO_WRAP)
        }
    }

    /** Null when the stored value cannot be read back (the phone's keystore was reset, say). */
    fun open(stored: String): String? = try {
        val bytes = Base64.decode(stored, Base64.NO_WRAP)
        val cipher = Cipher.getInstance(TRANSFORM).apply { init(Cipher.DECRYPT_MODE, key(), GCMParameterSpec(128, bytes, 0, 12)) }
        String(cipher.doFinal(bytes, 12, bytes.size - 12), Charsets.UTF_8)
    } catch (e: Exception) {
        null
    }
}
