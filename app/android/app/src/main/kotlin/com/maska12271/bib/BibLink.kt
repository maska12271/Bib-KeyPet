package com.maska12271.bib

import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.BluetoothStatusCodes
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.media.AudioManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.view.KeyEvent
import java.util.TimeZone
import org.json.JSONException
import org.json.JSONObject
import java.util.UUID

/**
 * The link to the keychain: one BLE connection to Bib's debug service, the same text lines the web panel uses.
 * First a "knock" (no pairing needed) says we are the app, so Bib does not take the phone for an iPhone; then, once,
 * Android pairs with it (the same 6 digits on both screens, confirmed with Bib's top button). Bib's channel takes only
 * such a link. Lines out end with "\n"; lines in are split on "\n".
 * On every connection: "app" (we stand in for the iPhone), then the time, then the notifications already there.
 */
object BibLink {
    private val SVC: UUID = UUID.fromString("50495044-4247-4b45-5950-455400000001")
    private val RX: UUID = UUID.fromString("50495044-4247-4b45-5950-455400000002")
    private val TX: UUID = UUID.fromString("50495044-4247-4b45-5950-455400000003")
    private val CCCD: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")
    private val KNOCK: UUID = UUID.fromString("50495044-4247-4b45-5950-455400000010")
    private val KNOCK_RX: UUID = UUID.fromString("50495044-4247-4b45-5950-455400000011")
    private val OTA: UUID = UUID.fromString("50495044-4247-4b45-5950-455400000020")
    private val OTA_RX: UUID = UUID.fromString("50495044-4247-4b45-5950-455400000021")

    @Volatile var state = "off" // off | connecting | pairing | pairfail | old | on
        private set
    val watchers = java.util.concurrent.CopyOnWriteArraySet<() -> Unit>() // the status changed: the screen, the service's notification

    private val main = Handler(Looper.getMainLooper())
    private var app: Context? = null
    private var gatt: BluetoothGatt? = null
    private var rx: BluetoothGattCharacteristic? = null
    private var bonding: BroadcastReceiver? = null // waiting for the pairing to end
    private var ota: BluetoothGattCharacteristic? = null // the update's data
    private var mtu = 23
    private val queue = ArrayDeque<ByteArray>()
    private var writing = false
    private val incoming = StringBuilder()
    val keyByUid = HashMap<Long, String>()      // a notification's number on Bib -> its key on Android (to dismiss it)

    fun prefs(ctx: Context) = ctx.getSharedPreferences("bib", Context.MODE_PRIVATE)
    fun address(ctx: Context): String? = prefs(ctx).getString("address", null)
    fun name(ctx: Context): String? = prefs(ctx).getString("name", null)

    /** Night mode as Bib has it, [schedule on, from hour, to hour, brightness %, night now] (a Bib from before 1.20: the
     *  first three, its switch being the schedule); null until it says ("@C", the answer to "config"). */
    @Volatile var night: List<Int>? = null
        private set

    /** The schedule (and the night's brightness, if Bib knows it); it says at once whether it is night now. */
    fun setNight(sched: Boolean, from: Int, to: Int, pct: Int?) {
        if (state != "on") return
        val old = night
        night = listOfNotNull(if (sched) 1 else 0, from, to, pct ?: old?.getOrNull(3), old?.getOrNull(4)) // shown at once; Bib's answer confirms it
        send("night ${if (sched) 1 else 0} $from $to" + (pct?.let { " $it" } ?: ""))
        send("config")
        set(state)
    }

    /** Night now, by hand: till the schedule's next start or end. */
    fun setNightNow(on: Boolean) {
        if (state != "on") return
        night = night?.mapIndexed { i, v -> if (i == 4) (if (on) 1 else 0) else v }
        send("nightnow ${if (on) 1 else 0}")
        send("config")
        set(state)
    }

    /** Bib's battery, from its status line each second; -1 unknown. */
    @Volatile var bibBattery = -1
        private set
    @Volatile var bibCharging = false
        private set
    private val bat = Regex("\"bat\":(-?\\d+),\"ch\":(\\d)")

    /** Whether the phone listens to Bib's keys (the camera's shutter): "@A input <1|0>"; null unknown or not asked. */
    @Volatile var input: Int? = null
        private set

    /** Bib's needs, as it answers "pet": food, energy, fun, attention, walks (%), steps today, asleep;
     *  then ("pet more", firmware 1.37.0) the steps' goal (0 off), may it be fed, may it play. Null unknown. */
    @Volatile var pet: List<Int>? = null
        private set

    /** Bib is ringing because «Найти» was pressed here (it gives up by itself after a minute). */
    @Volatile var bibFinding = false
        private set
    private val findOver = Runnable { bibFinding = false; set(state) }

    fun findBib(on: Boolean) {
        if (state != "on") return
        send(if (on) "find" else "find stop")
        bibFinding = on
        main.removeCallbacks(findOver)
        if (on) main.postDelayed(findOver, 60_000)
        set(state)
    }

    /** Bib's own settings as its "@C" says them; null until it does. */
    @Volatile var settings: Map<String, Any>? = null
        private set
    /** What Bib shows of notifications: 0 all, 1 hidden until opened, 2 off; null unknown. */
    @Volatile var privacy: Int? = null
        private set

    /** Bib's menu as it answers "menu": "<rows>|<under Other>|<hidden>", app ids with commas; null until it does. */
    @Volatile var menu: String? = null
        private set

    /** Bib's QR codes as it answers "qr list": [name, what the code says] each; null until it does. */
    @Volatile var qr: List<List<String>>? = null
        private set
    private val qrComing = ArrayList<List<String>>()

    /** The whole set to Bib, which keeps it; then back from Bib, as it took it. */
    fun saveQr(codes: List<List<String>>) {
        if (state != "on") return
        send("qr begin")
        for (c in codes) send("qr add ${c[0]}|${c[1]}")
        send("qr end")
        send("qr list")
        qr = codes // shown at once
    }

    /** One setting, as the web panel sends it ("bright 60", "feat 3 0", "btname Boba"); Bib's answer confirms it. */
    fun setting(line: String) {
        if (state != "on") return
        send(line)
        send("config")
        if (line.startsWith("menu ") && line != "menu -") menu = line.substring(5) // till Bib's answer, or the rows jump back
    }

    private fun privacyIs(p: Int) {
        val was = privacy
        privacy = p
        if (was == 2 && p != 2) main.post { BibNotifications.sendAll() } // what came while they were off
    }

    // ---- the battery log: "bat" -> "@B seq uptime mv percent flags lit" a row a minute, then "@B end" ----
    private var logRows: MutableList<List<Int>>? = null
    private var logDone: ((List<List<Int>>?) -> Unit)? = null
    private val logTimeout = Runnable { logFinish(null) }

    /** Bib's battery log, oldest first; null if it could not be read. On the main thread. */
    fun batteryLog(done: (List<List<Int>>?) -> Unit) {
        if (state != "on" || logDone != null) { done(null); return }
        logRows = mutableListOf()
        logDone = done
        fast(true) // a thousand lines: quicker on short intervals
        send("bat")
        main.postDelayed(logTimeout, 120_000)
    }

    private fun logLine(l: String) {
        val rows = logRows ?: return
        if (l == "@B end") { logFinish(rows); return }
        val p = l.substring(3).split(" ").mapNotNull { it.toIntOrNull() }
        if (p.size >= 6) rows.add(p.take(6))
    }

    private fun logFinish(rows: List<List<Int>>?) {
        main.removeCallbacks(logTimeout)
        val d = logDone ?: return
        logDone = null
        logRows = null
        if (!BibUpdate.busy()) fast(false)
        d(rows)
    }

    /** Whether Bib's firmware can have a far friend ("far" in its config); null until it says. */
    @Volatile var farCapable: Boolean? = null
        private set
    /** Whether Bib has a friend at all (introduced to another Bib). */
    @Volatile var farFriend = false
        private set
    /** The friend's name, as Bib knows it; "" none. */
    @Volatile var friendName = ""
        private set

    /** Something else the screen shows has changed. */
    fun changed() = set(state)

    private fun set(s: String) {
        if (s != "on") { farCapable = null; BibFar.link(app, false) }
        if (s != "on" && logDone != null) main.post { logFinish(null) }
        if (s != "on") bibFinding = false
        if (s != "on") { bibBattery = -1; bibCharging = false; input = null }
        state = s
        if (s != "on") night = null // whose it was: unknown until a Bib says so again
        if (s != "on") { settings = null; privacy = null; pet = null; menu = null; qr = null; qrComing.clear() }
        main.post { watchers.forEach { it() } }
    }

    @SuppressLint("MissingPermission")
    fun connect(ctx: Context) {
        val addr = address(ctx) ?: return
        app = ctx.applicationContext
        if (gatt != null) return
        val adapter = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter ?: return
        set("connecting")
        try {
            // autoConnect: Android brings it back by itself whenever the keychain is in range again
            gatt = adapter.getRemoteDevice(addr).connectGatt(ctx.applicationContext, true, callback, BluetoothDevice.TRANSPORT_LE)
        } catch (e: SecurityException) {
            set("off")
        }
    }

    @SuppressLint("MissingPermission")
    fun disconnect() {
        stopWaiting()
        try { gatt?.disconnect(); gatt?.close() } catch (_: SecurityException) {}
        gatt = null
        rx = null
        ota = null
        synchronized(queue) { queue.clear(); writing = false }
        BibUpdate.linkLost()
        BibGallery.linkLost()
        BibSay.stop()
        set("off")
    }

    /** A line to Bib (the "\n" is added). Long lines go in pieces the size of the link. */
    fun send(line: String) {
        if (rx == null) return
        val bytes = (line + "\n").toByteArray(Charsets.UTF_8)
        val piece = (mtu - 3).coerceAtLeast(20)
        synchronized(queue) {
            var at = 0
            while (at < bytes.size) {
                val end = minOf(at + piece, bytes.size)
                queue.addLast(bytes.copyOfRange(at, end))
                at = end
            }
        }
        pump()
    }

    fun sendTime() {
        val now = System.currentTimeMillis()
        send("time ${now / 1000} ${TimeZone.getDefault().getOffset(now) / 60000}")
    }

    @SuppressLint("MissingPermission")
    private fun pump() {
        val g = gatt ?: return
        val c = rx ?: return
        var next: ByteArray? = null
        var packet: ByteArray? = null
        var from = 0 // 1 an update, 2 an answer read aloud, 3 a photo
        synchronized(queue) {
            if (writing) return
            next = queue.removeFirstOrNull()
            if (next == null && ota != null) {
                packet = BibUpdate.nextPacket(mtu - 3)?.also { from = 1 } ?: BibSay.nextPacket(mtu - 3)?.also { from = 2 } ?: BibGallery.nextPacket(mtu - 3)?.also { from = 3 }
            }
            if (next == null && packet == null) return
            writing = true
        }
        try {
            val p = packet
            val ok = if (p != null) {
                val o = ota!!
                if (Build.VERSION.SDK_INT >= 33)
                    g.writeCharacteristic(o, p, BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE) == BluetoothStatusCodes.SUCCESS
                else {
                    @Suppress("DEPRECATION")
                    o.value = p
                    o.writeType = BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
                    @Suppress("DEPRECATION")
                    g.writeCharacteristic(o)
                }
            } else {
                if (Build.VERSION.SDK_INT >= 33)
                    g.writeCharacteristic(c, next!!, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) == BluetoothStatusCodes.SUCCESS
                else {
                    @Suppress("DEPRECATION")
                    c.value = next
                    @Suppress("DEPRECATION")
                    g.writeCharacteristic(c)
                }
            }
            if (!ok) { // busy: back it goes, and again in a moment
                synchronized(queue) {
                    writing = false
                    next?.let { queue.addFirst(it) }
                }
                p?.let { when (from) { 1 -> BibUpdate.unsent(it); 2 -> BibSay.unsent(it); else -> BibGallery.unsent(it) } }
                main.postDelayed({ pump() }, 20)
            }
        } catch (_: SecurityException) {
            synchronized(queue) { writing = false }
        }
    }

    fun kick() = pump()

    fun canUpdate() = ota != null

    /** Short connection intervals while an update goes: several times quicker. */
    @SuppressLint("MissingPermission")
    fun fast(on: Boolean) {
        try {
            gatt?.requestConnectionPriority(if (on) BluetoothGatt.CONNECTION_PRIORITY_HIGH else BluetoothGatt.CONNECTION_PRIORITY_BALANCED)
        } catch (_: SecurityException) {}
    }

    private fun line(l: String) {
        if (l.startsWith("@V ")) { app?.let { BibVoice.onLine(it, l) }; return } // «Спросить»: a recording
        if (l.startsWith("@B ")) { main.post { logLine(l) }; return }
        if (l.startsWith("@M ")) { app?.let { BibAlarm.onLine(it, l) }; return } // the alarms, as Bib keeps them
        if (l.startsWith("@S ")) {
            BibFar.tick()
            app?.let { BibWeather.refresh(it, false) } // only once the forecast has aged; this wakes with the phone
            app?.let { BibCalendar.tick(it) }
            val m = bat.find(l) ?: return
            val pct = m.groupValues[1].toInt()
            val ch = m.groupValues[2] == "1"
            if (pct != bibBattery || ch != bibCharging) { bibBattery = pct; bibCharging = ch; set(state) }
            return
        }
        if (l.startsWith("@C ")) {
            try {
                val c = JSONObject(l.substring(3))
                farCapable = c.has("far")
                friendName = c.optString("friend").trim()
                farFriend = friendName.isNotEmpty()
                // the secret the two Bibs share, "" none (an older firmware says 1: no news)
                (c.opt("far") as? String)?.let { code -> app?.let { BibFar.fromBib(it, code, farFriend) } }
                val n = c.optJSONArray("night")
                night = n?.let { a -> (0 until a.length()).map { a.getInt(it) } }
                if (c.has("bright")) {
                    val feat = c.optJSONArray("feat")
                    settings = mapOf(
                        "btname" to c.optString("btname"), "power" to c.optInt("power"), "bright" to c.optInt("bright"),
                        "eco" to (c.optInt("eco") != 0), "privacy" to c.optInt("privacy"),
                        "feat" to List(feat?.length() ?: 0) { feat!!.optInt(it) != 0 },
                    )
                    privacyIs(c.optInt("privacy"))
                }
                set(state)
            } catch (_: JSONException) {}
            return
        }
        if (l.startsWith("@A qr ")) { // a code's text may hold spaces: the line is not split
            val c = l.substring(6)
            val bar = c.indexOf('|')
            if (bar >= 0) qrComing.add(listOf(c.substring(0, bar), c.substring(bar + 1)))
            return
        }
        val p = l.split(" ")
        if (p.firstOrNull() == "@O") { BibUpdate.onLine(p); return }
        if (p.firstOrNull() == "@G") { BibGallery.onLine(p); return }
        if (p.size < 2 || p[0] != "@A") return
        val ctx = app ?: return
        when (p[1]) {
            "far" -> p.getOrNull(2)?.let { BibFar.marker(it) }
            "say" -> BibSay.onBib(ctx, p.getOrNull(2), p.getOrNull(3)) // an answer tapped on Bib
            "friend" -> send("config") // introduced, or forgotten: what do they share now?
            "pet" -> p.drop(2).mapNotNull { it.toIntOrNull() }.takeIf { it.size >= 7 }?.let { pet = it; set(state) }
            "night" -> send("config") // switched on Bib, or by its clock
            "menu" -> p.getOrNull(2)?.let { menu = it; set(state) }
            "qr_end" -> { qr = qrComing.toList(); qrComing.clear(); set(state) }
            "input" -> p.getOrNull(2)?.toIntOrNull()?.let { input = if (it < 0) null else it; set(state) }
            "askkey" -> p.getOrNull(2)?.let { BibAsk.setKey(ctx, it); set(state) }
            "privacy" -> p.getOrNull(2)?.toIntOrNull()?.let { privacyIs(it); send("config") }
            "list_done", "list_undone" -> p.getOrNull(2)?.toIntOrNull()?.let { BibList.ticked(ctx, it, p[1] == "list_done") }
            "list_ticks_end" -> BibList.send(ctx) // its ticks are in: now the list
            "alarm" -> send("alarm list") // switched or edited on Bib
            "cal" -> if (p.size >= 4) BibCalendar.fromBib(ctx, p[2], p[3], p.getOrNull(4) == "r") // what Bib holds of the calendar
            "find_phone" -> { BibRing.start(ctx); send("findack") }
            "find_stop" -> BibRing.stop(ctx, false)
            "found" -> main.post { findOver.run() } // switched off on Bib
            "note_dismiss" -> p.getOrNull(2)?.toLongOrNull()?.let { BibNotifications.dismiss(it) }
            "call_answer", "call_decline", "call_end", "call_phone", "call_mute" -> p.getOrNull(2)?.toLongOrNull()?.let { BibCalls.onBib(p[1], it) }
            "play_pause" -> main.post { if (!BibMedia.command("play_pause")) mediaKey(ctx, KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE) }
            "next" -> main.post { if (!BibMedia.command("next")) mediaKey(ctx, KeyEvent.KEYCODE_MEDIA_NEXT) }
            "prev" -> main.post { if (!BibMedia.command("prev")) mediaKey(ctx, KeyEvent.KEYCODE_MEDIA_PREVIOUS) }
            "seek" -> p.getOrNull(2)?.toLongOrNull()?.let { s -> main.post { BibMedia.seek(s) } } // a place on Bib's bar
            "vol_up" -> volume(ctx, AudioManager.ADJUST_RAISE)
            "vol_down" -> volume(ctx, AudioManager.ADJUST_LOWER)
        }
    }

    private fun mediaKey(ctx: Context, code: Int) {
        val am = ctx.getSystemService(Context.AUDIO_SERVICE) as AudioManager
        am.dispatchMediaKeyEvent(KeyEvent(KeyEvent.ACTION_DOWN, code))
        am.dispatchMediaKeyEvent(KeyEvent(KeyEvent.ACTION_UP, code))
    }

    private fun volume(ctx: Context, dir: Int) {
        val am = ctx.getSystemService(Context.AUDIO_SERVICE) as AudioManager
        am.adjustStreamVolume(AudioManager.STREAM_MUSIC, dir, 0)
    }

    private fun received(bytes: ByteArray) {
        incoming.append(String(bytes, Charsets.UTF_8))
        while (true) {
            val i = incoming.indexOf("\n")
            if (i < 0) break
            val l = incoming.substring(0, i).trimEnd('\r')
            incoming.delete(0, i + 1)
            line(l)
        }
        if (incoming.length > 4096) incoming.setLength(0) // never grows without end
    }

    @SuppressLint("MissingPermission")
    private fun write(g: BluetoothGatt, c: BluetoothGattCharacteristic, bytes: ByteArray) {
        if (Build.VERSION.SDK_INT >= 33) g.writeCharacteristic(c, bytes, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT)
        else {
            @Suppress("DEPRECATION")
            c.value = bytes
            @Suppress("DEPRECATION")
            g.writeCharacteristic(c)
        }
    }

    /** Paired already: on to the channel. Not yet: Android pairs (the code shows here and on Bib), then on. */
    @SuppressLint("MissingPermission")
    private fun pairThenListen(g: BluetoothGatt) {
        val ctx = app ?: return
        try {
            if (g.device.bondState == BluetoothDevice.BOND_BONDED) { listen(g); return }
            set("pairing")
            stopWaiting()
            val r = object : BroadcastReceiver() {
                override fun onReceive(c: Context, i: Intent) {
                    @Suppress("DEPRECATION")
                    val d = i.getParcelableExtra<BluetoothDevice>(BluetoothDevice.EXTRA_DEVICE)
                    if (d?.address != g.device.address) return
                    when (i.getIntExtra(BluetoothDevice.EXTRA_BOND_STATE, BluetoothDevice.BOND_NONE)) {
                        BluetoothDevice.BOND_BONDED -> { stopWaiting(); listen(g) }
                        BluetoothDevice.BOND_NONE -> { stopWaiting(); set("pairfail") }
                    }
                }
            }
            bonding = r
            val f = IntentFilter(BluetoothDevice.ACTION_BOND_STATE_CHANGED)
            if (Build.VERSION.SDK_INT >= 33) ctx.registerReceiver(r, f, Context.RECEIVER_EXPORTED) else ctx.registerReceiver(r, f)
            if (g.device.bondState != BluetoothDevice.BOND_BONDING) g.device.createBond()
        } catch (_: SecurityException) {
            set("pairfail")
        }
    }

    private fun stopWaiting() {
        val r = bonding ?: return
        bonding = null
        try { app?.unregisterReceiver(r) } catch (_: IllegalArgumentException) {}
    }

    /** Bib's lines back: turn on the notifications, then say hello. */
    @SuppressLint("MissingPermission")
    private fun listen(g: BluetoothGatt) {
        val svc = g.getService(SVC) ?: return
        val tx = svc.getCharacteristic(TX) ?: return
        rx = svc.getCharacteristic(RX)
        ota = g.getService(OTA)?.getCharacteristic(OTA_RX)
        try {
            g.setCharacteristicNotification(tx, true)
            val d = tx.getDescriptor(CCCD)
            if (d == null) { hello(); return }
            if (Build.VERSION.SDK_INT >= 33) g.writeDescriptor(d, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE)
            else {
                @Suppress("DEPRECATION")
                d.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                @Suppress("DEPRECATION")
                g.writeDescriptor(d)
            }
        } catch (_: SecurityException) {}
    }

    private val callback = object : BluetoothGattCallback() {
        @SuppressLint("MissingPermission")
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            try {
                if (newState == BluetoothProfile.STATE_CONNECTED) {
                    if (!g.requestMtu(247)) g.discoverServices()
                } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                    rx = null
                    ota = null
                    BibUpdate.linkLost()
                    BibGallery.linkLost()
                    synchronized(queue) { queue.clear(); writing = false }
                    if (gatt === g) {
                        set("connecting")
                        g.connect() // autoConnect: waits for it to come back
                    }
                }
            } catch (_: SecurityException) {}
        }

        @SuppressLint("MissingPermission")
        override fun onMtuChanged(g: BluetoothGatt, m: Int, status: Int) {
            if (status == BluetoothGatt.GATT_SUCCESS) mtu = m
            try { g.discoverServices() } catch (_: SecurityException) {}
        }

        @SuppressLint("MissingPermission")
        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            val knock = g.getService(KNOCK)?.getCharacteristic(KNOCK_RX)
            if (knock == null) { set("old"); return } // a Bib without the secure link: it needs the new firmware
            try { write(g, knock, "app".toByteArray()) } catch (_: SecurityException) {}
        }

        override fun onDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, status: Int) = hello()

        override fun onCharacteristicWrite(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
            if (c.uuid == KNOCK_RX) { pairThenListen(g); return }
            synchronized(queue) { writing = false }
            if (status != BluetoothGatt.GATT_SUCCESS) { set("pairfail"); return } // refused: not paired as it should be
            pump()
        }

        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray) = received(value)

        @Deprecated("before Android 13")
        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic) {
            @Suppress("DEPRECATION")
            if (Build.VERSION.SDK_INT < 33) received(c.value ?: return)
        }
    }

    /** Connected and listening: say who we are (within Bib's 4 s), the time, and what is already in the shade. */
    private fun hello() {
        send("app android")
        sendTime()
        app?.let { prefs(it).getString("lang", null) }?.let { send("lang $it") }
        send("ota info")
        send("askkey")
        set("on")
        send("config")
        send("menu")
        qrComing.clear()
        send("qr list")
        send("gal list") // the photos Bib holds
        BibFar.link(app, true)
        app?.let { BibWeather.send(it); BibWeather.refresh(it, false) }
        main.postDelayed({ BibNotifications.sendAll() }, 500)
        BibMedia.sendNow() // what plays, for Bib's music screen
        send("list ticks") // what was ticked on Bib meanwhile; then the list goes to him
        app?.let { BibAlarm.connected(it) }
        app?.let { BibCalendar.connected(it) }
        BibCalls.connected()
    }
}
