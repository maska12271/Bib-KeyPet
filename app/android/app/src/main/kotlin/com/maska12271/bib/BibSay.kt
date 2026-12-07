package com.maska12271.bib

import android.content.Context
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import android.util.Log
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.Locale
import kotlin.math.abs

/**
 * An answer read aloud on Bib (ui/ask.h): tapped there, it asks "@A say". The phone's own voice (Google's engine where
 * there is one) makes a WAV, which goes to Bib as 16 kHz IMA ADPCM: "ask say <bytes>", then packets [offset, 4 bytes
 * LE][bytes] on the update characteristic, as an update's. "@A say resend <offset>" after a gap, "@A say stop".
 */
object BibSay {
    private const val TAG = "BibSay"
    private const val RATE = 16000
    private const val MAX_SAMPLES = RATE * 45
    private val main = Handler(Looper.getMainLooper())
    private var tts: TextToSpeech? = null
    private var turn = 0 // only the newest request's sound goes out
    private var data: ByteArray? = null // being sent
    private var sent = 0

    fun onBib(ctx: Context, what: String?, at: String?) = main.post {
        when (what) {
            null -> speak(ctx.applicationContext)
            "stop" -> stop()
            "resend" -> at?.toIntOrNull()?.let { from ->
                synchronized(this) { if (data != null) sent = from }
                BibLink.kick()
            }
        }
    }

    fun stop() {
        turn++
        synchronized(this) { data = null }
        tts?.stop()
    }

    private fun no(why: String) = BibLink.send("ask nosay $why")

    private fun failed() = no(tr("the phone could not say it", "telefon ei saanud seda öelda", "телефон не смог прочитать"))

    private fun speak(ctx: Context) {
        stop()
        val mine = turn
        val text = BibAsk.lastAnswer ?: return no(tr("ask again to hear it", "küsi uuesti, et kuulda", "спроси ещё раз"))
        val t = tts
        if (t != null) return synthesize(ctx, t, text, mine)
        var made: TextToSpeech? = null
        made = TextToSpeech(ctx, { status ->
            main.post {
                val engine = made
                if (status != TextToSpeech.SUCCESS || engine == null) {
                    if (mine == turn) failed()
                } else {
                    tts = engine
                    if (mine == turn) synthesize(ctx, engine, text, mine)
                }
            }
        }, "com.google.android.tts") // the one with Estonian; not there, Android takes the phone's own
    }

    private fun synthesize(ctx: Context, t: TextToSpeech, text: String, mine: Int) {
        val language = when (BibLang.code) { "et" -> Locale("et", "EE"); "ru" -> Locale("ru", "RU"); else -> Locale.US }
        if (t.setLanguage(language) < TextToSpeech.LANG_AVAILABLE)
            return no(tr("the phone has no voice for this language", "telefonis pole selle keele häält", "на телефоне нет голоса для этого языка"))
        val file = File(ctx.cacheDir, "bib-say.wav")
        val id = "say$mine"
        t.setOnUtteranceProgressListener(object : UtteranceProgressListener() {
            override fun onStart(utteranceId: String?) {}
            override fun onDone(utteranceId: String?) {
                if (utteranceId != id) return
                val packed = try { pack(file.readBytes()) } catch (e: Exception) { Log.w(TAG, "the voice's file: $e"); null }
                main.post { if (mine == turn) if (packed == null) failed() else send(packed, mine) }
            }
            @Deprecated("before Android 5")
            override fun onError(utteranceId: String?) {
                if (utteranceId == id) main.post { if (mine == turn) failed() }
            }
        })
        if (t.synthesizeToFile(text, Bundle(), file, id) != TextToSpeech.SUCCESS) failed()
    }

    private fun send(packed: ByteArray, mine: Int) {
        BibLink.fast(true)
        BibLink.send("ask say ${packed.size}")
        main.postDelayed({ // Bib has to take the line in before the packets count
            if (mine != turn) return@postDelayed
            synchronized(this) { data = packed; sent = 0 }
            BibLink.kick()
        }, 200)
        main.postDelayed({ if (mine == turn) BibLink.fast(false) }, 12_000)
    }

    /** The next piece for the link, null when there is none. */
    @Synchronized
    fun nextPacket(max: Int): ByteArray? {
        val d = data ?: return null
        if (sent >= d.size) return null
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

    /** The voice's WAV as Bib plays it: mono, 16 kHz, no deep bass (his speaker has none to give), loud, ADPCM. */
    private fun pack(wav: ByteArray): ByteArray? {
        val b = ByteBuffer.wrap(wav).order(ByteOrder.LITTLE_ENDIAN)
        var at = 12
        var rate = 0
        var channels = 1
        var pcm: ShortArray? = null
        while (at + 8 <= wav.size) {
            val name = String(wav, at, 4, Charsets.US_ASCII)
            val size = b.getInt(at + 4)
            val body = at + 8
            if (name == "fmt ") {
                channels = b.getShort(body + 2).toInt()
                rate = b.getInt(body + 4)
                if (b.getShort(body + 14).toInt() != 16) return null
            } else if (name == "data") {
                val n = (if (size < 0 || size > wav.size - body) wav.size - body else size) / 2
                pcm = ShortArray(n) { b.getShort(body + it * 2) }
                break
            }
            at = body + size + (size and 1)
        }
        val input = pcm ?: return null
        if (rate <= 0 || channels <= 0) return null
        val frames = input.size / channels
        val n = minOf((frames.toLong() * RATE / rate).toInt(), MAX_SAMPLES) and 1.inv()
        if (n < 2) return null
        val out = FloatArray(n)
        val step = rate.toDouble() / RATE
        for (i in 0 until n) {
            val x = i * step
            val j = x.toInt().coerceAtMost(frames - 1)
            val a = input[j * channels].toFloat()
            val c = input[minOf(j + 1, frames - 1) * channels].toFloat()
            out[i] = a + (c - a) * (x - j).toFloat()
        }
        var low = 0f
        var peak = 1f
        for (i in 0 until n) {
            low += (out[i] - low) * 0.09f // below about 250 Hz
            out[i] -= low
            peak = maxOf(peak, abs(out[i]))
        }
        val gain = minOf(29000f / peak, 8f)
        return adpcm(ShortArray(n) { (out[it] * gain).toInt().toShort() })
    }

    /** IMA ADPCM, low nibble first, as ask.c's. */
    private fun adpcm(pcm: ShortArray): ByteArray {
        val out = ByteArray(pcm.size / 2)
        var pred = 0
        var index = 0
        for (i in pcm.indices) {
            var step = STEPS[index]
            var diff = pcm[i] - pred
            var code = 0
            if (diff < 0) { code = 8; diff = -diff }
            var delta = step shr 3
            if (diff >= step) { code = code or 4; diff -= step; delta += step }
            step = step shr 1
            if (diff >= step) { code = code or 2; diff -= step; delta += step }
            step = step shr 1
            if (diff >= step) { code = code or 1; delta += step }
            pred = (pred + if (code and 8 != 0) -delta else delta).coerceIn(-32768, 32767)
            index = (index + INDEX[code and 7]).coerceIn(0, 88)
            out[i / 2] = (out[i / 2].toInt() or (code shl (if (i and 1 != 0) 4 else 0))).toByte()
        }
        return out
    }

    private val INDEX = intArrayOf(-1, -1, -1, -1, 2, 4, 6, 8)
    private val STEPS = intArrayOf(
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
        130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
        1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132,
        7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767)
}
