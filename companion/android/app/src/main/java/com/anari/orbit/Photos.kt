package com.anari.orbit

import android.content.Context
import android.graphics.ImageDecoder
import android.net.Uri
import android.os.Handler
import android.util.Log
import com.anari.orbit.link.Link
import com.anari.orbit.link.Messages
import com.anari.orbit.link.WatchLink
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.update
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.concurrent.Executors

/**
 * The photos chosen for the watch, already cut to its round 466 x 466 screen.
 * The phone keeps its own copy of each so the Photos tab can show them, and
 * remembers which have reached the watch.
 */
class PhotoStore private constructor(context: Context) {
    data class Item(
        /** The picture's checksum; also its file name on the phone. */
        val key: String,
        val file: File,
        /** What the watch calls it once it has it; empty until then. */
        val watchName: String,
        /** Why the watch will never take this picture, if it said so; empty otherwise. */
        val refused: String = "",
    ) {
        val sent get() = watchName.isNotEmpty()

        /** Still to be sent. */
        val waiting get() = !sent && refused.isEmpty()
    }

    private val folder = File(context.filesDir, "photos").apply { mkdirs() }
    private val index = File(folder, "index.json")
    private val leftOnWatch = File(folder, "left-on-watch.txt")

    // The index and the delete list are small files, but they are written from the main thread (removing
    // a photo) and the link thread (marking one sent). One background thread does the disk work in order.
    private val disk = Executors.newSingleThreadExecutor { Thread(it, "orbit-photos").apply { isDaemon = true } }
    private val deletes = ArrayList<String>().apply {
        if (leftOnWatch.exists()) addAll(leftOnWatch.readLines().filter { it.isNotBlank() })
    }

    val items = MutableStateFlow(load())

    private fun load(): List<Item> = try {
        val saved = JSONArray(index.readText())
        (0 until saved.length()).map { saved.getJSONObject(it) }
            .map { Item(it.getString("key"), File(folder, it.getString("key") + ".jpg"), it.optString("name"), it.optString("refused")) }
            .filter { it.file.exists() }
    } catch (e: Exception) {
        // A missing or damaged index must not make the pictures vanish: list the files themselves, all unsent.
        folder.listFiles { f -> f.extension == "jpg" }.orEmpty().sortedBy { it.lastModified() }
            .map { Item(it.nameWithoutExtension, it, "") }
    }

    /** Shows the new list at once and writes it out in the background, through a temporary file so a crash cannot leave half an index. */
    private fun save(list: List<Item>) {
        items.value = list
        val saved = list.map { JSONObject().put("key", it.key).put("name", it.watchName).put("refused", it.refused) }
        val text = JSONArray(saved).toString()
        disk.execute {
            try {
                val temp = File(folder, "index.json.tmp")
                temp.writeText(text)
                temp.renameTo(index)
            } catch (e: Exception) {
                Log.w("OrbitPhotos", "could not save the photo list: $e")
            }
        }
    }

    /** Cuts the picture to the watch's shape, saves it and queues it. Slow: call off the main thread. */
    fun add(context: Context, picture: Uri): Boolean = try {
        val bitmap = ImageDecoder.decodeBitmap(ImageDecoder.createSource(context.contentResolver, picture)) { decoder, info, _ ->
            decoder.allocator = ImageDecoder.ALLOCATOR_SOFTWARE
            // Phone photos are far larger than the watch needs; shrink while decoding to save memory.
            val smaller = minOf(info.size.width, info.size.height)
            decoder.setTargetSampleSize(maxOf(1, smaller / (SIZE * 2)))
        }
        val jpeg = Art.jpeg(Art.fit(bitmap, SIZE, SIZE), MAX_BYTES)
        if (jpeg.size > MAX_BYTES) {
            Log.w("OrbitPhotos", "photo ${jpeg.size} bytes exceeds $MAX_BYTES limit")
            return false
        }
        val key = Link.crc32Hex(jpeg)
        synchronized(this) {
            if (items.value.none { it.key == key }) {
                val file = File(folder, "$key.jpg").apply { writeBytes(jpeg) }
                save(items.value + Item(key, file, ""))
            }
        }
        true
    } catch (e: Exception) {
        Log.w("OrbitPhotos", "could not prepare $picture: $e")
        false
    }

    /** Marks [key] as stored on the watch under [watchName]. Returns false if it was removed mid-upload. */
    @Synchronized
    fun markSent(key: String, watchName: String): Boolean {
        if (items.value.none { it.key == key }) return false
        save(items.value.map { if (it.key == key) it.copy(watchName = watchName) else it })
        return true
    }

    /** The watch said this picture is one it cannot use, so it is not offered again. */
    @Synchronized
    fun markRefused(key: String, why: String) = save(items.value.map { if (it.key == key) it.copy(refused = why) else it })

    /** The watch was reset or replaced: everything needs sending again. */
    @Synchronized
    fun markAllUnsent() = save(items.value.map { it.copy(watchName = "", refused = "") })

    @Synchronized
    fun remove(key: String): Item? {
        val item = items.value.firstOrNull { it.key == key } ?: return null
        save(items.value - item)
        // The same picture may be added again before the file is gone; only delete it if it is still unlisted.
        disk.execute { if (items.value.none { it.key == key }) item.file.delete() }
        // If the watch has it, it must be told; that may have to wait until it is next connected.
        if (item.sent) {
            deletes += item.watchName
            saveDeletes()
        }
        return item
    }

    /** Names of photos deleted on the phone that the watch has not yet been told to delete. */
    @Synchronized
    fun takeLeftOnWatch(): List<String> {
        if (deletes.isEmpty()) return emptyList()
        val names = deletes.toList()
        deletes.clear()
        saveDeletes()
        return names
    }

    private fun saveDeletes() {
        val text = deletes.joinToString("") { it + "\n" }
        disk.execute {
            try {
                if (text.isEmpty()) leftOnWatch.delete() else leftOnWatch.writeText(text)
            } catch (e: Exception) {
                Log.w("OrbitPhotos", "could not save the delete list: $e")
            }
        }
    }

    companion object {
        const val SIZE = 466
        const val MAX_BYTES = 100_000

        @Volatile private var instance: PhotoStore? = null

        fun get(context: Context): PhotoStore =
            instance ?: synchronized(this) { instance ?: PhotoStore(context.applicationContext).also { instance = it } }
    }
}

/** Sends queued photos to the watch one at a time over the bulk channel. Runs on the link thread. */
class PhotoRelay(private val store: PhotoStore, private val handler: Handler, private val link: WatchLink) {
    /** True once the watch has said it takes photos over Bluetooth. */
    var enabled = false

    private var sending: String? = null
    private val retried = HashSet<String>()

    /** The watch's reason for not taking more photos just now ("full", "space" and so on), or empty. */
    private var stalled = ""

    private val gaveUp = Runnable {
        sending = null // no answer; try again on the next connection rather than loop now
    }
    private val again = Runnable { pump() }

    /**
     * Catches the watch up: deletions first, then the next photo it does not
     * have, one at a time. [fresh] is for when the user has added or removed
     * something, which is worth another try even if the watch had said no.
     */
    fun pump(fresh: Boolean = false) {
        if (fresh) stall("")
        if (!enabled || !link.up || !link.bulkReady || sending != null || stalled.isNotEmpty()) return
        store.takeLeftOnWatch().forEach { link.send(Messages.photoDelete(it)) }
        val next = store.items.value.firstOrNull { it.waiting } ?: return
        val bytes = try {
            next.file.readBytes()
        } catch (e: Exception) {
            store.remove(next.key)
            return pump()
        }
        link.send(Messages.photo(next.key, bytes))
        if (!link.sendBulk(Link.frames(Link.KIND_PHOTO, bytes, Link.frameRoom(link.mtu)))) return
        sending = next.key
        handler.removeCallbacks(gaveUp)
        handler.postDelayed(gaveUp, 90_000)
    }

    /** {"t":"blob","kind":"photo","key":"..","ok":true,"name":"p0007.jpg"} */
    fun onBlobReply(json: JSONObject) {
        val key = json.optString("key")
        if (key != sending) return
        handler.removeCallbacks(gaveUp)
        sending = null
        if (json.optBoolean("ok")) {
            val watchName = json.optString("name", key)
            if (!store.markSent(key, watchName)) {
                // Removed on the phone while in flight: remove the orphan from the watch too.
                link.send(Messages.photoDelete(watchName))
            }
            return pump()
        }
        val why = json.optString("why")
        Log.w("OrbitPhotos", "the watch refused a photo: $why")
        when (why) {
            // Passing trouble: it arrived damaged, or the watch was still saving the one before. One more try.
            "lost", "busy" -> if (retried.add(key)) handler.postDelayed(again, if (why == "busy") 3000 else 200) else stall(why)
            // This picture will never do; move on to the next.
            "bad", "size" -> {
                store.markRefused(key, why)
                pump()
            }
            // Library full, no room, or the watch is in trouble: stop until something changes.
            else -> stall(why.ifEmpty { "storage" })
        }
    }

    private fun stall(why: String) {
        stalled = why
        Hub.state.update { it.copy(photoProblem = why) }
    }

    fun stop() {
        handler.removeCallbacks(gaveUp)
        handler.removeCallbacks(again)
        sending = null
        enabled = false
        retried.clear()
        stall("")
    }
}
