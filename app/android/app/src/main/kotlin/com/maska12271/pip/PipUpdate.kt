package com.maska12271.pip

import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.MessageDigest

/**
 * A firmware update for Pip over the link (firmware/main/ota.c): the picked file is checked to be Pip's, announced with
 * its size and SHA-256, then sent as [offset][bytes] packets on the update characteristic, never more than a window
 * ahead of what Pip has said it has. Pip checks it all, writes it and restarts.
 */
object PipUpdate {
    private const val WINDOW = 24 * 1024
    private val main = Handler(Looper.getMainLooper())

    private var data: ByteArray? = null
    private var fileVersion: String? = null
    @Volatile var stage = "none" // none | picked | starting | sending | installing | done | error
        private set
    private var sent = 0
    private var acked = 0
    private var percent = 0 // sent to Pip
    private var installed = 0 // written by Pip
    private var note = ""
    private var heard = 0L // the last time Pip answered
    var pipVersion: String? = null // "1.2.0 · 1a2b3c4d", from "@O info"
    var onChange: (() -> Unit)? = null

    fun state(): Map<String, Any?> = mapOf(
        "type" to "update", "stage" to stage, "percent" to percent, "install" to installed, "note" to note, "file" to fileVersion, "pip" to pipVersion,
    )

    private fun set(s: String, why: String = note) {
        stage = s
        note = why
        main.post { onChange?.invoke() }
    }

    /** The picked file: only Pip's firmware is taken. */
    @Synchronized
    fun load(bytes: ByteArray) {
        data = null
        fileVersion = describe(bytes)
        if (fileVersion == null) {
            set("error", "Это не прошивка Пипа (нужен файл keypet.bin)")
            return
        }
        data = bytes
        percent = 0
        set("picked", "")
    }

    /** "version · build id" of a keypet image, or null (ESP image header, then esp_app_desc_t at 32). */
    fun describe(b: ByteArray): String? {
        if (b.size < 100_000 || b.size > 4 * 1024 * 1024 || b[0] != 0xE9.toByte()) return null
        val bb = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN)
        if (bb.getInt(32) != 0xABCD5432.toInt()) return null
        fun str(at: Int, n: Int) = String(b, at, n, Charsets.UTF_8).substringBefore('\u0000')
        if (str(80, 32) != "keypet") return null
        val id = (176 until 180).joinToString("") { "%02x".format(b[it].toInt() and 0xff) }
        return "${str(48, 32)} · $id"
    }

    fun start() {
        val d = data ?: return
        if (PipReleases.appUpdating()) { set("error", "Сначала дождись обновления приложения"); return }
        if (PipLink.state != "on") { set("error", "Брелок не на связи"); return }
        if (!PipLink.canUpdate()) { set("error", "Этот Пип пока обновляется только по кабелю"); return }
        synchronized(this) { sent = 0; acked = 0; percent = 0; installed = 0 }
        heard = SystemClock.elapsedRealtime()
        val sha = MessageDigest.getInstance("SHA-256").digest(d).joinToString("") { "%02x".format(it.toInt() and 0xff) }
        set("starting", "")
        PipLink.fast(true)
        PipLink.send("ota begin ${d.size} $sha")
        main.removeCallbacks(watch)
        main.postDelayed(watch, 1000)
    }

    fun cancel() {
        if (stage == "starting" || stage == "sending") PipLink.send("ota abort")
        finish("picked", "Отменено")
    }

    private fun finish(s: String, why: String) {
        main.removeCallbacks(watch)
        PipLink.fast(false)
        set(s, why)
    }

    fun busy() = stage == "starting" || stage == "sending" || stage == "installing"

    fun linkLost() {
        pipVersion = null // whose it was: unknown until a Pip says so again
        main.post { onChange?.invoke() }
        if (stage == "starting" || stage == "sending") finish("error", "Связь прервалась: попробуй ещё раз")
        else if (stage == "installing") finish("done", "Пип перезагружается")
    }

    private val watch = object : Runnable { // a stalled window is sent again; silence ends it
        override fun run() {
            if (stage != "starting" && stage != "sending" && stage != "installing") return
            val quiet = SystemClock.elapsedRealtime() - heard
            if (quiet > 30_000) { finish("error", "Пип не отвечает"); return }
            if (stage == "sending" && quiet > 3000) {
                synchronized(this@PipUpdate) { sent = acked }
                PipLink.kick()
            }
            main.postDelayed(this, 1000)
        }
    }

    /** "@O …" from Pip. */
    fun onLine(p: List<String>) {
        if (p.size < 2) return
        if (p[1] == "info") {
            pipVersion = p.drop(2).joinToString(" · ")
            main.post { onChange?.invoke() }
            return
        }
        if (stage == "none" || stage == "picked") return
        heard = SystemClock.elapsedRealtime()
        val n = p.getOrNull(2)?.toIntOrNull() ?: 0
        when (p[1]) {
            "ready" -> { set("sending", ""); PipLink.kick() }
            "ack" -> { synchronized(this) { if (n > acked) acked = n }; report(n); PipLink.kick() }
            "resend" -> { synchronized(this) { sent = n; acked = n }; PipLink.kick() }
            "flash" -> { percent = 100; installed = n; set("installing", "") }
            "done" -> { installed = 100; finish("done", "Готово! Пип перезагружается") }
            "error" -> finish("error", when (p.getOrNull(2)) {
                "battery" -> "Мало заряда: поставь на зарядку"
                "damaged", "check" -> "Файл дошёл с ошибкой: попробуй ещё раз"
                "not-pip" -> "Это не прошивка Пипа"
                "memory" -> "Не хватило памяти: перезагрузи Пипа"
                "busy" -> "Пип уже обновляется"
                else -> "Не получилось (${p.getOrNull(2)})"
            })
        }
    }

    private fun report(got: Int) {
        val size = data?.size ?: return
        val pct = (got.toLong() * 100 / size).toInt()
        if (stage == "sending" && pct != percent) { percent = pct; main.post { onChange?.invoke() } }
    }

    /** The next packet to send, at most `max` bytes with its offset; null: nothing now (window full or not sending). */
    @Synchronized
    fun nextPacket(max: Int): ByteArray? {
        val d = data ?: return null
        if (stage != "sending" || sent >= d.size || sent - acked >= WINDOW) return null
        val k = minOf(max - 4, d.size - sent)
        val out = ByteBuffer.allocate(4 + k).order(ByteOrder.LITTLE_ENDIAN).putInt(sent).put(d, sent, k).array()
        sent += k
        return out
    }

    /** The packet did not leave the phone: send from there again. */
    @Synchronized
    fun unsent(packet: ByteArray) {
        sent = minOf(sent, ByteBuffer.wrap(packet).order(ByteOrder.LITTLE_ENDIAN).getInt(0))
    }
}
