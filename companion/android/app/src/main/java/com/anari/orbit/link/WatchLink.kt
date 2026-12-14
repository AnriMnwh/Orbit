package com.anari.orbit.link

import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.BluetoothStatusCodes
import android.content.Context
import android.os.Handler
import android.util.Log
import org.json.JSONObject

/**
 * The Bluetooth connection to the watch.
 *
 * Everything here runs on [handler]'s thread: Android's callbacks are
 * delivered there, and callers must call in from there too. Android allows
 * one Bluetooth operation at a time, so writes wait in two queues; control
 * lines always go ahead of bulk frames.
 */
@SuppressLint("MissingPermission") // The service checks BLUETOOTH_CONNECT before it creates the link.
class WatchLink(
    private val context: Context,
    private val handler: Handler,
    private val events: Events,
) {
    interface Events {
        /** Connected and listening; lines can flow. */
        fun onUp()
        fun onDown()
        fun onLine(json: JSONObject)
        fun onBulk(frame: ByteArray)
    }

    private sealed interface Op {
        val kind: Int get() = 0
    }
    private class Subscribe(val characteristic: BluetoothGattCharacteristic) : Op
    private class Write(
        val characteristic: BluetoothGattCharacteristic,
        val data: ByteArray,
        val wait: Boolean,
        override val kind: Int = 0,
    ) : Op
    private class Then(override val kind: Int = 0, val run: () -> Unit) : Op

    private var address: String? = null
    private var gatt: BluetoothGatt? = null
    private var rx: BluetoothGattCharacteristic? = null
    private var bulkIn: BluetoothGattCharacteristic? = null
    private val control = ArrayDeque<Op>()
    private val bulk = ArrayDeque<Op>()
    private var inFlight: ArrayDeque<Op>? = null
    private var retries = 0

    /** Wait before the next reconnect attempt; doubles on each failure, resets once the link is up. */
    private var backoffMs = RECONNECT_MIN_MS

    /** True between asking for the fast connection rate and asking for the frugal one again. */
    private var fast = false
    /** Keeps high connection priority across multi-chunk transfers (BLE OTA). */
    private var holdFast = false

    @Volatile var up = false
        private set
    @Volatile var mtu = 23
        private set

    /** Whether bulk frames can be queued right now. */
    val canSendBulk get() = up && bulkIn != null && bulkReady

    /** Whether this watch offers the bulk channel (older firmware does not). */
    val hasBulk get() = bulkIn != null

    /**
     * Set by the owner once the watch has answered the app's hello, which it
     * does only on an encrypted link. Before that the watch throws bulk frames
     * away without saying so, so none are sent.
     */
    var bulkReady = false

    private val lines = LineReader { text ->
        try {
            events.onLine(JSONObject(text))
        } catch (e: Exception) {
            Log.w(TAG, "unreadable line from watch (${text.length} chars)")
        }
    }

    /** Connects and keeps reconnecting until [close]. [quick] trades battery for a faster first connection. */
    fun connect(address: String, quick: Boolean) {
        close()
        this.address = address
        backoffMs = RECONNECT_MIN_MS
        open(quick)
    }

    /** True while the link is up to this very watch, so there is nothing to restart. */
    fun isUpTo(address: String) = up && this.address == address

    fun close() {
        address = null
        handler.removeCallbacksAndMessages(TOKEN)
        drop()
    }

    private fun open(quick: Boolean) {
        val address = address ?: return
        val adapter = context.getSystemService(BluetoothManager::class.java)?.adapter ?: return
        if (!adapter.isEnabled) return // the service calls connect() again when Bluetooth comes back
        try {
            val device = adapter.getRemoteDevice(address)
            // The newer way to connect needs a later Android than the oldest this app supports.
            @Suppress("DEPRECATION")
            gatt = device.connectGatt(context, !quick, callback, BluetoothDevice.TRANSPORT_LE, BluetoothDevice.PHY_LE_1M_MASK, handler)
        } catch (e: Exception) {
            Log.w(TAG, "could not start connecting: $e")
        }
    }

    /** Lets go of the current connection, telling the owner if it was up. */
    private fun drop() {
        val wasUp = up
        up = false
        bulkReady = false
        mtu = 23
        rx = null
        bulkIn = null
        control.clear()
        bulk.clear()
        inFlight = null
        retries = 0
        fast = false
        holdFast = false
        lines.reset()
        gatt?.let {
            try {
                it.disconnect()
                it.close()
            } catch (e: Exception) {
                Log.w(TAG, "closing: $e")
            }
        }
        gatt = null
        if (wasUp) events.onDown()
    }

    /**
     * A fresh connection attempt is the one recovery that works on every phone.
     * Repeated failures (a watch that is off, or being a keyboard) wait longer each time.
     */
    private fun reopenSoon() {
        drop()
        handler.removeCallbacksAndMessages(TOKEN)
        handler.postDelayed({ open(false) }, TOKEN, backoffMs)
        backoffMs = (backoffMs * 2).coerceAtMost(RECONNECT_MAX_MS)
    }

    // ---------------------------------------------------------------- sending

    fun send(json: JSONObject, done: (() -> Unit)? = null) = sendRaw(Link.line(json), done)

    fun sendRaw(line: ByteArray, done: (() -> Unit)? = null) {
        val rx = rx ?: return
        if (!up) return
        if (line.size > Link.MAX_LINE) {
            Log.w(TAG, "line of ${line.size} bytes is too long for the watch; dropped")
            return
        }
        for (piece in Link.split(line, mtu - 3)) control += Write(rx, piece, wait = true)
        if (done != null) control += Then { done() }
        pump()
    }

    /**
     * Queues frames for the bulk channel and runs [done] once the last one has
     * left. Returns false, sending nothing, while the channel is not usable.
     */
    fun sendBulk(
        frames: List<ByteArray>,
        kind: Int = frames.firstOrNull()?.firstOrNull()?.toInt()?.and(0xFF) ?: 0,
        done: () -> Unit = {},
    ): Boolean {
        val bulkIn = bulkIn
        if (bulkIn == null || !canSendBulk) return false
        // A short burst at the fastest connection rate, then back to the frugal one.
        bulk += Then(kind) {
            fast = true
            gatt?.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH)
        }
        for (frame in frames) bulk += Write(bulkIn, frame, wait = false, kind = kind)
        bulk += Then(kind) {
            relax()
            done()
        }
        pump()
        return true
    }

    fun holdHighPriority(on: Boolean) {
        holdFast = on
        if (on) {
            if (!fast) {
                fast = true
                gatt?.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH)
            }
        } else if (fast && bulk.none { it is Write }) {
            relax()
        }
    }

    private fun relax() {
        if (holdFast) return
        fast = false
        gatt?.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_BALANCED)
    }

    /**
     * Forgets bulk frames not yet sent (for [kind], or all kinds if null). Their
     * completion callbacks do not run, and the frugal connection rate is restored
     * if no bulk writes remain queued.
     */
    fun clearBulk(kind: Int? = null) {
        if (kind == null) {
            if (inFlight === bulk) {
                val current = bulk.first()
                bulk.clear()
                bulk += current
            } else {
                bulk.clear()
            }
        } else {
            val keepFirst = inFlight === bulk && bulk.isNotEmpty()
            val first = if (keepFirst) bulk.removeFirst() else null
            bulk.removeAll { it.kind == kind }
            if (first != null) bulk.addFirst(first)
        }
        if (fast && bulk.none { it is Write }) bulk += Then { relax() }
        pump()
    }

    private fun pump() {
        val gatt = gatt ?: return
        while (inFlight == null) {
            val queue = if (control.isNotEmpty()) control else bulk
            val started = when (val op = queue.firstOrNull() ?: return) {
                is Then -> {
                    queue.removeFirst()
                    op.run()
                    continue
                }
                is Subscribe -> {
                    val descriptor = op.characteristic.getDescriptor(Link.CCCD)
                    if (descriptor == null) {
                        queue.removeFirst()
                        continue
                    }
                    gatt.setCharacteristicNotification(op.characteristic, true)
                    gatt.writeDescriptor(descriptor, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE)
                }
                is Write -> gatt.writeCharacteristic(
                    op.characteristic, op.data,
                    if (op.wait) BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT else BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE,
                )
            }
            if (started == BluetoothStatusCodes.SUCCESS) {
                inFlight = queue
                retries = 0
            } else if (++retries > 200) {
                Log.w(TAG, "the phone keeps refusing writes ($started); reconnecting")
                reopenSoon()
            } else {
                handler.postDelayed({ pump() }, TOKEN, 25)
            }
            return
        }
    }

    private fun finished() {
        inFlight?.removeFirstOrNull()
        inFlight = null
        pump()
    }

    // --------------------------------------------------------------- callbacks

    private val callback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            if (g !== gatt) return
            if (newState == BluetoothProfile.STATE_CONNECTED) {
                if (!g.requestMtu(517)) g.discoverServices()
            } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                Log.i(TAG, "disconnected ($status)")
                reopenSoon()
            }
        }

        override fun onMtuChanged(g: BluetoothGatt, value: Int, status: Int) {
            if (g !== gatt) return
            if (status == BluetoothGatt.GATT_SUCCESS) mtu = value
            if (!up && rx == null) g.discoverServices()
        }

        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            if (g !== gatt) return
            val serial = g.getService(Link.NUS)
            val tx = serial?.getCharacteristic(Link.NUS_TX)
            rx = serial?.getCharacteristic(Link.NUS_RX)
            if (status != BluetoothGatt.GATT_SUCCESS || tx == null || rx == null) {
                // Most likely the watch is being a keyboard or an instrument right now.
                Log.w(TAG, "the watch's phone link is not on offer ($status)")
                reopenSoon()
                return
            }
            control += Subscribe(tx)
            val bulkService = g.getService(Link.BULK)
            bulkIn = bulkService?.getCharacteristic(Link.BULK_IN)
            bulkService?.getCharacteristic(Link.BULK_OUT)?.let { control += Subscribe(it) }
            control += Then {
                // The watch only lets a phone it paired with (the owner confirmed
                // the number on both screens) subscribe; anything else is not it.
                if (g.device.bondState != BluetoothDevice.BOND_BONDED) {
                    Log.w(TAG, "the watch is not paired with this phone")
                    reopenSoon()
                    return@Then
                }
                backoffMs = RECONNECT_MIN_MS
                up = true
                events.onUp()
            }
            pump()
        }

        override fun onDescriptorWrite(g: BluetoothGatt, descriptor: BluetoothGattDescriptor, status: Int) {
            if (g !== gatt) return
            if (status != BluetoothGatt.GATT_SUCCESS) {
                // Usually pairing was declined or not finished; Android asks again next time.
                Log.w(TAG, "the watch refused the subscription ($status)")
                reopenSoon()
                return
            }
            finished()
        }

        override fun onCharacteristicWrite(g: BluetoothGatt, characteristic: BluetoothGattCharacteristic, status: Int) {
            if (g !== gatt) return
            if (status != BluetoothGatt.GATT_SUCCESS) {
                Log.w(TAG, "characteristic write failed ($status)")
            }
            finished()
        }

        override fun onCharacteristicChanged(g: BluetoothGatt, characteristic: BluetoothGattCharacteristic, value: ByteArray) {
            if (g !== gatt) return
            when (characteristic.uuid) {
                Link.NUS_TX -> lines.feed(value)
                Link.BULK_OUT -> events.onBulk(value)
            }
        }
    }

    private companion object {
        const val TAG = "OrbitLink"
        const val RECONNECT_MIN_MS = 1_500L
        const val RECONNECT_MAX_MS = 60_000L
        val TOKEN = Any()
    }
}
