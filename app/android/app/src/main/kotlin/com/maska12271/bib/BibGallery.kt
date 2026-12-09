package com.maska12271.bib

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Matrix
import android.graphics.Paint
import android.media.ExifInterface
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.CRC32

/**
 * «Gallery» (ui/gallery.h, firmware/main/photos.c): photos for Bib's flash. Each picked photo keeps as many pixels as fit
 * the size cap (640 KB all told, its long edge 2560 px at most: a page of text keeps more than a busy photo), cut into
 * 256 px JPEG tiles with a small overview and a thumbnail, and sent as one blob on the update characteristic
 * ("gal put <id> <bytes> <crc>", then [offset][bytes] packets, never more than a window ahead of Bib's acks). Bib shows
 * the overview and, zoomed in by two fingers, only the tiles under the screen.
 * The thumbnails of what was sent from here are kept (filesDir/gallery) for this page; what Bib holds is asked by "gal list".
 */
object BibGallery {
    const val MAX = 32
    private const val BLOB_MAX = 640 * 1024 - 4096
    private const val LONG_EDGE = 2560
    private const val SCR = 466
    private const val TILE = 256
    private const val THUMB = 112
    private const val WINDOW = 24 * 1024
    private val main = Handler(Looper.getMainLooper())

    data class Item(val id: Long, val bytes: Int)

    @Volatile var items: List<Item> = emptyList()
        private set
    @Volatile var supported: Boolean? = null // null until Bib has answered "gal list": an older firmware never does
        private set
    @Volatile var busy = false
        private set
    private var total = 0
    private var done = 0
    private var percent = 0
    private var error = ""
    private var note = ""
    var onChange: (() -> Unit)? = null
    private val coming = ArrayList<Item>()
    private var cancelled = false

    // the photo on its way
    @Suppress("PLATFORM_CLASS_MAPPED_TO_KOTLIN")
    private val lock = java.lang.Object()
    private var wire: ByteArray? = null
    private var sent = 0
    private var acked = 0
    private var sending = false
    private var outcome: String? = null
    private var heard = 0L
    private var lastId = 0L

    private fun changed() = main.post { onChange?.invoke() }

    fun state(ctx: Context): Map<String, Any?> = mapOf(
        "type" to "gallery",
        "items" to items.map { mapOf("id" to it.id, "bytes" to it.bytes, "thumb" to thumbFile(ctx, it.id).takeIf { f -> f.exists() }?.path) },
        "max" to MAX, "supported" to supported, "busy" to busy, "total" to total, "done" to done, "percent" to percent,
        "error" to error, "note" to note,
    )

    private fun thumbFile(ctx: Context, id: Long) = File(File(ctx.filesDir, "gallery"), "$id.jpg")

    fun list() = BibLink.send("gal list")

    fun delete(ctx: Context, ids: List<Long>) {
        for (id in ids) {
            BibLink.send("gal del $id")
            thumbFile(ctx, id).delete()
        }
        items = items.filter { it.id !in ids }
        changed()
    }

    fun cancel() {
        cancelled = true
        synchronized(lock) { lock.notifyAll() }
    }

    fun linkLost() {
        supported = null
        synchronized(lock) { if (outcome == null && wire != null) outcome = "link"; lock.notifyAll() }
    }

    /** The picked photos, one after the other: each prepared, sent, and waited for. */
    fun add(ctx: Context, uris: List<Uri>) {
        if (busy) return
        val app = ctx.applicationContext
        busy = true
        cancelled = false
        total = uris.size
        done = 0
        percent = 0
        error = ""
        note = ""
        changed()
        Thread {
            try {
                if (BibLink.state != "on" || !BibLink.canUpdate()) { error = tr("The keychain is not connected", "Võtmehoidja pole ühendatud", "Брелок не на связи"); return@Thread }
                if (supported != true) { list(); waitFor { supported == true || cancelled } }
                if (supported != true) { error = tr("This Bib needs a newer firmware for the gallery", "Selle Bibi püsivara on galerii jaoks liiga vana", "Для галереи нужна прошивка поновее"); return@Thread }
                for (uri in uris) {
                    if (cancelled) break
                    if (items.size >= MAX) { error = tr("Bib’s gallery is full", "Bibi galerii on täis", "Галерея Биба заполнена"); break }
                    note = tr("Preparing…", "Valmistan ette…", "Готовлю…")
                    percent = 0
                    changed()
                    val blob = try { prepare(app, uri) } catch (_: Throwable) { null }
                    if (blob == null) { error = tr("This picture could not be read", "Seda pilti ei saanud lugeda", "Не получилось прочитать картинку"); break }
                    note = tr("Sending…", "Saadan…", "Отправляю…")
                    changed()
                    val err = transfer(app, blob)
                    if (err != null) { error = err; break }
                    done++
                    changed()
                }
            } finally {
                busy = false
                note = ""
                synchronized(lock) { wire = null; sending = false }
                BibLink.fast(false)
                changed()
                if (BibLink.state == "on") list()
            }
        }.start()
    }

    private fun waitFor(ms: Long = 2500, cond: () -> Boolean) {
        val end = SystemClock.elapsedRealtime() + ms
        while (!cond() && SystemClock.elapsedRealtime() < end) Thread.sleep(50)
    }

    private fun nextId(): Long {
        var id = maxOf(lastId + 1, System.currentTimeMillis() / 1000)
        while (items.any { it.id == id }) id++
        lastId = id
        return id
    }

    /** One photo to Bib; null: it is there, else why not. */
    private fun transfer(ctx: Context, blob: ByteArray): String? {
        val id = nextId()
        val crc = CRC32().apply { update(blob) }.value
        synchronized(lock) { wire = blob; sent = 0; acked = 0; sending = false; outcome = null; heard = SystemClock.elapsedRealtime() }
        BibLink.fast(true)
        BibLink.send("gal put $id ${blob.size} ${"%08x".format(crc)}")
        var result: String? = null
        while (true) {
            var resend = false
            synchronized(lock) {
                val quiet = SystemClock.elapsedRealtime() - heard
                if (outcome == null && cancelled) outcome = "cancelled"
                if (outcome == null && quiet > 20_000) outcome = "silent"
                if (outcome == null && sending && quiet > 3000) { sent = acked; resend = true }
                result = outcome
                if (result == null && !resend) lock.wait(500)
            }
            if (resend) BibLink.kick()
            if (result != null) break
        }
        synchronized(lock) { wire = null; sending = false }
        if (result == "done") {
            try {
                val dir = File(ctx.filesDir, "gallery").apply { mkdirs() }
                val bb = ByteBuffer.wrap(blob).order(ByteOrder.LITTLE_ENDIAN)
                File(dir, "$id.jpg").writeBytes(blob.copyOfRange(bb.getInt(20), bb.getInt(20) + bb.getInt(24)))
            } catch (_: Exception) {}
            return null
        }
        return when (result) {
            "cancelled" -> tr("Cancelled", "Tühistatud", "Отменено")
            "link" -> tr("The link broke: try again", "Ühendus katkes: proovi uuesti", "Связь прервалась: попробуй ещё раз")
            "silent" -> tr("Bib is not answering", "Bib ei vasta", "Биб не отвечает")
            "error:battery" -> tr("Low battery: put it on charge", "Aku on tühi: pane laadima", "Мало заряда: поставь на зарядку")
            "error:full" -> tr("Bib’s gallery is full", "Bibi galerii on täis", "Галерея Биба заполнена")
            "error:busy" -> tr("Bib is busy: try again in a moment", "Bib on hõivatud: proovi hetke pärast", "Биб занят: попробуй чуть позже")
            "error:damaged" -> tr("The photo arrived damaged: try again", "Foto jõudis vigaselt kohale: proovi uuesti", "Фото дошло с ошибкой: попробуй ещё раз")
            "error:memory" -> tr("Out of memory: restart Bib", "Mälu sai otsa: taaskäivita Bib", "Не хватило памяти: перезагрузи Биба")
            else -> tr("It did not work (${result?.removePrefix("error:")})", "Ei õnnestunud (${result?.removePrefix("error:")})", "Не получилось (${result?.removePrefix("error:")})")
        }
    }

    /** "@G …" from Bib. */
    fun onLine(p: List<String>) {
        val n = p.getOrNull(2)?.toLongOrNull() ?: 0L
        synchronized(lock) { heard = SystemClock.elapsedRealtime() }
        when (p.getOrNull(1)) {
            "item" -> p.getOrNull(3)?.toIntOrNull()?.let { coming.add(Item(n, it)) }
            "end" -> { items = coming.toList(); coming.clear(); supported = true; changed() }
            "ready" -> { synchronized(lock) { sending = true }; BibLink.kick() }
            "ack" -> {
                synchronized(lock) { if (n.toInt() > acked) acked = n.toInt(); wire?.let { percent = (acked.toLong() * 100 / it.size).toInt() } }
                changed()
                BibLink.kick()
            }
            "resend" -> { synchronized(lock) { sent = n.toInt(); acked = n.toInt() }; BibLink.kick() }
            "done" -> { synchronized(lock) { outcome = "done"; lock.notifyAll() } }
            "error" -> { synchronized(lock) { if (wire != null && outcome == null) outcome = "error:${p.getOrNull(2)}"; lock.notifyAll() } }
            "gone" -> list()
        }
    }

    /** The next packet for the link: [offset][bytes], at most `max` bytes; null: nothing now. */
    fun nextPacket(max: Int): ByteArray? = synchronized(lock) {
        val d = wire ?: return null
        if (!sending || sent >= d.size || sent - acked >= WINDOW) return null
        val k = minOf(max - 4, d.size - sent)
        val out = ByteBuffer.allocate(4 + k).order(ByteOrder.LITTLE_ENDIAN).putInt(sent).put(d, sent, k).array()
        sent += k
        out
    }

    /** The packet did not leave the phone: send from there again. */
    fun unsent(packet: ByteArray) = synchronized(lock) {
        sent = minOf(sent, ByteBuffer.wrap(packet).order(ByteOrder.LITTLE_ENDIAN).getInt(0))
    }

    // ---- making the blob ----

    private fun prepare(ctx: Context, uri: Uri): ByteArray? {
        val cr = ctx.contentResolver
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        cr.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, bounds) }
        if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return null
        var sample = 1
        while (maxOf(bounds.outWidth, bounds.outHeight) / (sample * 2) >= LONG_EDGE) sample *= 2 // never below the cap
        var bmp = cr.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, BitmapFactory.Options().apply { inSampleSize = sample }) } ?: return null
        val orientation = try {
            cr.openInputStream(uri)?.use { ExifInterface(it).getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL) }
        } catch (_: Exception) { null } ?: ExifInterface.ORIENTATION_NORMAL
        bmp = upright(bmp, orientation)
        bmp = flat(bmp)
        return fit(bmp)
    }

    private fun upright(b: Bitmap, orientation: Int): Bitmap {
        val m = Matrix()
        when (orientation) {
            ExifInterface.ORIENTATION_ROTATE_90 -> m.postRotate(90f)
            ExifInterface.ORIENTATION_ROTATE_180 -> m.postRotate(180f)
            ExifInterface.ORIENTATION_ROTATE_270 -> m.postRotate(270f)
            ExifInterface.ORIENTATION_FLIP_HORIZONTAL -> m.postScale(-1f, 1f)
            ExifInterface.ORIENTATION_FLIP_VERTICAL -> m.postScale(1f, -1f)
            ExifInterface.ORIENTATION_TRANSPOSE -> { m.postRotate(90f); m.postScale(-1f, 1f) }
            ExifInterface.ORIENTATION_TRANSVERSE -> { m.postRotate(270f); m.postScale(-1f, 1f) }
            else -> return b
        }
        return Bitmap.createBitmap(b, 0, 0, b.width, b.height, m, true)
    }

    /** On white: a JPEG has no see-through. */
    private fun flat(b: Bitmap): Bitmap {
        if (!b.hasAlpha()) return b
        val out = Bitmap.createBitmap(b.width, b.height, Bitmap.Config.ARGB_8888)
        val c = Canvas(out)
        c.drawColor(0xFFFFFFFF.toInt())
        c.drawBitmap(b, 0f, 0f, Paint(Paint.FILTER_BITMAP_FLAG))
        return out
    }

    /** The size cap: a little lower quality first, then fewer pixels, until the blob fits Bib's slot (tools/galpack.py alike). */
    private fun fit(src: Bitmap): ByteArray? {
        var edge = minOf(LONG_EDGE, maxOf(src.width, src.height))
        while (edge >= 200) {
            val k = edge.toFloat() / maxOf(src.width, src.height)
            val cur = if (k >= 1f) src else Bitmap.createScaledBitmap(src, Math.round(src.width * k), Math.round(src.height * k), true)
            for (q in intArrayOf(82, 74, 66)) {
                val blob = build(cur, q)
                if (blob.size <= BLOB_MAX) return blob
            }
            edge = (edge * 0.9f).toInt()
        }
        return null
    }

    private fun jpeg(b: Bitmap, q: Int): ByteArray {
        val out = ByteArrayOutputStream()
        b.compress(Bitmap.CompressFormat.JPEG, q, out)
        return out.toByteArray()
    }

    private fun build(b: Bitmap, q: Int): ByteArray {
        val w = b.width
        val h = b.height
        val side = minOf(w, h)
        val square = Bitmap.createBitmap(b, (w - side) / 2, (h - side) / 2, side, side)
        val thumb = Bitmap.createScaledBitmap(square, THUMB, THUMB, true)
        val big = maxOf(w, h) > SCR
        val fit = if (big) SCR.toFloat() / maxOf(w, h) else 1f
        val ov = if (!big) b else Bitmap.createScaledBitmap(b, maxOf(1, Math.round(w * fit)), maxOf(1, Math.round(h * fit)), true)
        val cols = if (big) (w + TILE - 1) / TILE else 0
        val rows = if (big) (h + TILE - 1) / TILE else 0
        val parts = ArrayList<ByteArray>()
        parts.add(jpeg(thumb, 80))
        parts.add(jpeg(ov, 82))
        for (r in 0 until rows) for (c in 0 until cols) {
            val t = Bitmap.createBitmap(b, c * TILE, r * TILE, minOf(TILE, w - c * TILE), minOf(TILE, h - r * TILE))
            parts.add(jpeg(t, q))
            t.recycle()
        }
        var off = 20 + 8 * parts.size
        val bb = ByteBuffer.allocate(off + parts.sumOf { it.size }).order(ByteOrder.LITTLE_ENDIAN)
        bb.putInt(0x50424942).putShort(w.toShort()).putShort(h.toShort()).putShort(ov.width.toShort()).putShort(ov.height.toShort())
            .putShort((if (big) TILE else 0).toShort()).put(cols.toByte()).put(rows.toByte()).putInt(0)
        for (p in parts) { bb.putInt(off).putInt(p.size); off += p.size }
        for (p in parts) bb.put(p)
        if (thumb !== b) thumb.recycle()
        if (square !== b) square.recycle()
        if (ov !== b) ov.recycle()
        return bb.array()
    }
}
