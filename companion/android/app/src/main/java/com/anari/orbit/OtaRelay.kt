package com.anari.orbit

import android.os.Handler
import android.util.Log
import com.anari.orbit.link.Link
import com.anari.orbit.link.WatchLink
import org.json.JSONObject

/**
 * Streams a firmware image to the watch over the encrypted Bluetooth bulk channel
 * (`KIND_OTA = 17`), one 16 KB chunk at a time with per-chunk CRC-32 and ACKs.
 *
 * Runs entirely on [handler]'s thread (the link thread).
 */
class OtaRelay(private val handler: Handler, private val link: WatchLink) {
    private var firmware: ByteArray? = null
    private var chunkSize = DEFAULT_CHUNK
    private var offset = 0
    private var expectedNext = 0
    private var retries = 0
    private var finishing = false

    val active get() = firmware != null

    private val watchdog = Runnable {
        if (firmware == null) return@Runnable
        if (finishing) {
            fail("Timed out waiting for the watch to finish verification.")
        } else if (++retries <= MAX_RETRIES) {
            Log.w(TAG, "chunk timeout at offset $offset (retry $retries)")
            link.clearBulk(Link.KIND_OTA)
            sendChunk()
        } else {
            fail("Bluetooth transfer timed out. Move the watch closer and try again.")
        }
    }

    private val retryLater = Runnable {
        if (firmware != null && !finishing) sendChunk()
    }

    fun start(bytes: ByteArray) {
        if (firmware != null) {
            Hub.otaProgress.value = OtaProgress(progress = null, status = "A Bluetooth update is already in progress.", isError = true)
            return
        }
        if (!link.canSendBulk) {
            Hub.otaProgress.value = OtaProgress(progress = null, status = "Watch is not connected over Orbit Link.", isError = true)
            return
        }
        firmware = bytes
        chunkSize = DEFAULT_CHUNK
        offset = 0
        expectedNext = 0
        retries = 0
        finishing = false
        link.holdHighPriority(true)
        Hub.otaProgress.value = OtaProgress(progress = 0f, status = "Starting Bluetooth update…", isError = false, viaBle = true)
        link.send(
            JSONObject()
                .put("t", "ota")
                .put("n", "begin")
                .put("len", bytes.size)
                .put("crc", Link.crc32Hex(bytes))
                .put("chunk", DEFAULT_CHUNK),
        )
        armWatchdog(12_000L)
    }

    fun cancel() {
        if (firmware == null) return
        clearState()
        link.clearBulk(Link.KIND_OTA)
        link.send(JSONObject().put("t", "ota").put("n", "abort"))
        Hub.otaProgress.value = OtaProgress(progress = null, status = "Bluetooth update cancelled.", isError = false)
    }

    /** Link went down. */
    fun stop() {
        val wasActive = firmware != null
        clearState()
        if (wasActive) {
            Hub.otaProgress.value = OtaProgress(
                progress = null,
                status = "Bluetooth connection lost during update.",
                isError = true,
            )
        }
    }

    fun onLine(json: JSONObject) {
        val bytes = firmware ?: return
        when (json.optString("n")) {
            "ready" -> {
                chunkSize = json.optInt("chunk", DEFAULT_CHUNK).coerceIn(4096, DEFAULT_CHUNK)
                offset = json.optInt("off", 0).coerceIn(0, bytes.size)
                retries = 0
                sendChunk()
            }
            "ack" -> {
                val ackOff = json.optInt("off", -1)
                if (ackOff != expectedNext) return
                offset = ackOff
                retries = 0
                val frac = (offset.toFloat() / bytes.size).coerceIn(0f, 0.99f)
                val pct = (frac * 100f).toInt()
                if (offset >= bytes.size) {
                    finishing = true
                    Hub.otaProgress.value = OtaProgress(progress = 0.99f, status = "Verifying firmware on watch…", isError = false, viaBle = true)
                    link.send(JSONObject().put("t", "ota").put("n", "end"))
                    armWatchdog(20_000L)
                } else {
                    Hub.otaProgress.value = OtaProgress(
                        progress = frac,
                        status = "Uploading over Bluetooth ($pct%)…",
                        isError = false,
                        viaBle = true,
                    )
                    sendChunk()
                }
            }
            "nak" -> {
                if (finishing) return
                val why = json.optString("why")
                if (++retries > MAX_RETRIES) {
                    fail("Bluetooth transfer failed ($why). Try moving the watch closer.")
                    return
                }
                Log.w(TAG, "chunk nak ($why) at $offset, retry $retries")
                handler.removeCallbacks(watchdog)
                link.clearBulk(Link.KIND_OTA)
                handler.removeCallbacks(retryLater)
                handler.postDelayed(retryLater, 120L)
            }
            "done" -> {
                val ok = json.optBoolean("ok", false)
                clearState()
                if (ok) {
                    Hub.otaProgress.value = OtaProgress(
                        progress = null,
                        status = "Installed over Bluetooth! The watch is restarting.",
                        isError = false,
                    )
                } else {
                    Hub.otaProgress.value = OtaProgress(
                        progress = null,
                        status = "Watch rejected the firmware image.",
                        isError = true,
                    )
                }
            }
            "err" -> {
                val msg = when (json.optString("why")) {
                    "allow" -> "On the watch, tap Settings > System > Allow update first."
                    "size" -> "The selected file size does not fit the watch."
                    "verify" -> "Firmware verification failed on the watch."
                    "busy" -> "Watch is busy with another update."
                    else -> "Watch error: ${json.optString("why").ifEmpty { "unknown" }}"
                }
                clearState()
                Hub.otaProgress.value = OtaProgress(progress = null, status = msg, isError = true)
            }
        }
    }

    private fun sendChunk() {
        val bytes = firmware ?: return
        val end = minOf(offset + chunkSize, bytes.size)
        val chunk = bytes.copyOfRange(offset, end)
        expectedNext = end
        val meta = JSONObject()
            .put("t", "ota")
            .put("n", "chunk")
            .put("off", offset)
            .put("len", chunk.size)
            .put("crc", Link.crc32Hex(chunk))
        link.send(meta)
        val queued = link.sendBulk(Link.frames(Link.KIND_OTA, chunk, Link.frameRoom(link.mtu)), Link.KIND_OTA)
        if (!queued) {
            fail("Bluetooth bulk channel is unavailable.")
            return
        }
        armWatchdog(12_000L)
    }

    private fun fail(message: String) {
        clearState()
        link.clearBulk(Link.KIND_OTA)
        link.send(JSONObject().put("t", "ota").put("n", "abort"))
        Hub.otaProgress.value = OtaProgress(progress = null, status = message, isError = true)
    }

    private fun clearState() {
        handler.removeCallbacks(watchdog)
        handler.removeCallbacks(retryLater)
        firmware = null
        finishing = false
        link.holdHighPriority(false)
    }

    private fun armWatchdog(ms: Long) {
        handler.removeCallbacks(watchdog)
        handler.postDelayed(watchdog, ms)
    }

    private companion object {
        const val TAG = "OrbitOta"
        const val DEFAULT_CHUNK = 16_384
        const val MAX_RETRIES = 5
    }
}
