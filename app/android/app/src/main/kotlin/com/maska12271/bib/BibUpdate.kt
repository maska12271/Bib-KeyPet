package com.maska12271.bib

import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.MessageDigest
import java.util.zip.Deflater
import java.util.zip.DeflaterOutputStream

/**
 * A firmware update for Bib over the link (firmware/main/ota.c): the picked file is checked to be Bib's, announced with
 * its size and SHA-256, then sent as [offset][bytes] packets on the update characteristic, never more than a window
 * ahead of what Bib has said it has. A Bib that can unpack (its "ready" ends in "z") gets it compressed. Bib checks it
 * all, writes it and restarts.
 */
object BibUpdate {
    private const val WINDOW = 24 * 1024
    private val main = Handler(Looper.getMainLooper())

    private var data: ByteArray? = null
    private var packed: ByteArray? = null // the same, as a zlib stream
    private var wire: ByteArray? = null // what is being sent: one of the two
    private var fileVersion: String? = null
    @Volatile var stage = "none" // none | picked | starting | sending | installing | done | error
        private set
    private var sent = 0
    private var acked = 0
    private var percent = 0 // sent to Bib
    private var installed = 0 // written by Bib
    private var note = ""
    private var heard = 0L // the last time Bib answered
    var bibVersion: String? = null // "1.2.0 · 1a2b3c4d", from "@O info"
    var onChange: (() -> Unit)? = null

    fun state(): Map<String, Any?> = mapOf(
        "type" to "update", "stage" to stage, "percent" to percent, "install" to installed, "note" to note, "file" to fileVersion, "bib" to bibVersion,
    )

    private fun set(s: String, why: String = note) {
        stage = s
        note = why
        main.post { onChange?.invoke() }
    }

    /** The picked file: only Bib's firmware is taken. */
    @Synchronized
    fun load(bytes: ByteArray) {
        data = null
        fileVersion = describe(bytes)
        if (fileVersion == null) {
            set("error", tr("This is not Bib’s firmware (the file keypet.bin is needed)", "See pole Bibi püsivara (on vaja faili keypet.bin)", "Это не прошивка Биба (нужен файл keypet.bin)"))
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
        if (BibReleases.appUpdating()) { set("error", tr("Wait for the app’s update first", "Oota enne, kuni äpp on uuendatud", "Сначала дождись обновления приложения")); return }
        if (BibLink.state != "on") { set("error", tr("The keychain is not connected", "Võtmehoidja pole ühendatud", "Брелок не на связи")); return }
        if (!BibLink.canUpdate()) { set("error", tr("This Bib can only be updated by cable for now", "Seda Bibi saab praegu uuendada ainult kaabliga", "Этот Биб пока обновляется только по кабелю")); return }
        val z = pack(d)
        synchronized(this) { packed = z; wire = d; sent = 0; acked = 0; percent = 0; installed = 0 }
        heard = SystemClock.elapsedRealtime()
        val sha = MessageDigest.getInstance("SHA-256").digest(d).joinToString("") { "%02x".format(it.toInt() and 0xff) }
        set("starting", "")
        BibLink.fast(true)
        BibLink.send("ota begin ${d.size} $sha ${z.size}")
        main.removeCallbacks(watch)
        main.postDelayed(watch, 1000)
    }

    private fun pack(d: ByteArray): ByteArray {
        val out = ByteArrayOutputStream(d.size)
        val deflater = Deflater()
        DeflaterOutputStream(out, deflater).use { it.write(d) }
        deflater.end()
        return out.toByteArray()
    }

    fun cancel() {
        if (stage == "starting" || stage == "sending") BibLink.send("ota abort")
        finish("picked", tr("Cancelled", "Tühistatud", "Отменено"))
    }

    private fun finish(s: String, why: String) {
        main.removeCallbacks(watch)
        BibLink.fast(false)
        set(s, why)
    }

    fun busy() = stage == "starting" || stage == "sending" || stage == "installing"

    fun linkLost() {
        bibVersion = null // whose it was: unknown until a Bib says so again
        main.post { onChange?.invoke() }
        if (stage == "starting" || stage == "sending") finish("error", tr("The link broke: try again", "Ühendus katkes: proovi uuesti", "Связь прервалась: попробуй ещё раз"))
        else if (stage == "installing") finish("done", tr("Bib is restarting", "Bib taaskäivitub", "Биб перезагружается"))
    }

    private val watch = object : Runnable { // a stalled window is sent again; silence ends it
        override fun run() {
            if (stage != "starting" && stage != "sending" && stage != "installing") return
            val quiet = SystemClock.elapsedRealtime() - heard
            if (quiet > 30_000) { finish("error", tr("Bib is not answering", "Bib ei vasta", "Биб не отвечает")); return }
            if (stage == "sending" && quiet > 3000) {
                synchronized(this@BibUpdate) { sent = acked }
                BibLink.kick()
            }
            main.postDelayed(this, 1000)
        }
    }

    /** "@O …" from Bib. */
    fun onLine(p: List<String>) {
        if (p.size < 2) return
        if (p[1] == "info") {
            bibVersion = p.drop(2).joinToString(" · ")
            main.post { onChange?.invoke() }
            return
        }
        if (stage == "none" || stage == "picked") return
        heard = SystemClock.elapsedRealtime()
        val n = p.getOrNull(2)?.toIntOrNull() ?: 0
        when (p[1]) {
            "ready" -> {
                synchronized(this) { wire = if (p.getOrNull(3) == "z") packed else data }
                set("sending", "")
                BibLink.kick()
            }
            "ack" -> { synchronized(this) { if (n > acked) acked = n }; report(n); BibLink.kick() }
            "resend" -> { synchronized(this) { sent = n; acked = n }; BibLink.kick() }
            "flash" -> { percent = 100; installed = n; set("installing", "") }
            "done" -> { installed = 100; finish("done", tr("Done! Bib is restarting", "Valmis! Bib taaskäivitub", "Готово! Биб перезагружается")) }
            "error" -> finish("error", when (p.getOrNull(2)) {
                "battery" -> tr("Low battery: put it on charge", "Aku on tühi: pane laadima", "Мало заряда: поставь на зарядку")
                "damaged", "check" -> tr("The file arrived damaged: try again", "Fail jõudis kohale vigaselt: proovi uuesti", "Файл дошёл с ошибкой: попробуй ещё раз")
                "not-bib" -> tr("This is not Bib’s firmware", "See pole Bibi püsivara", "Это не прошивка Биба")
                "memory" -> tr("Out of memory: restart Bib", "Mälu sai otsa: taaskäivita Bib", "Не хватило памяти: перезагрузи Биба")
                "busy" -> tr("Bib is already updating", "Bib juba uueneb", "Биб уже обновляется")
                else -> tr("It did not work (${p.getOrNull(2)})", "Ei õnnestunud (${p.getOrNull(2)})", "Не получилось (${p.getOrNull(2)})")
            })
        }
    }

    private fun report(got: Int) {
        val size = wire?.size ?: return
        val pct = (got.toLong() * 100 / size).toInt()
        if (stage == "sending" && pct != percent) { percent = pct; main.post { onChange?.invoke() } }
    }

    /** The next packet to send, at most `max` bytes with its offset; null: nothing now (window full or not sending). */
    @Synchronized
    fun nextPacket(max: Int): ByteArray? {
        val d = wire ?: return null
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
