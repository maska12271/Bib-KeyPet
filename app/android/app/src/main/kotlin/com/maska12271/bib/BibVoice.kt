package com.maska12271.bib

import android.Manifest
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.media.AudioFormat
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.ParcelFileDescriptor
import android.speech.RecognitionListener
import android.speech.RecognizerIntent
import android.speech.SpeechRecognizer
import android.util.Base64
import android.util.Log
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * «Спросить» on Bib (ui/ask.c): a recording made on Bib comes as "@V begin <samples> <rate> <bytes>", "@V d <base64>"...,
 * "@V end" (IMA ADPCM, 4 bits a sample, low nibble first). It is unpacked, kept as files/bib-voice.wav (to listen to
 * with adb pull), and given to Android's speech recognizer as its audio (Android 13+, EXTRA_AUDIO_SOURCE, in a segmented
 * session: Google's recognizer hears nothing in supplied audio without it, tried on Android 17). The text goes on to
 * BibAsk (the AI's answer, and Bib is told); if there is none, "ask error <why>" goes back to Bib.
 */
object BibVoice {
    private const val TAG = "BibVoice"
    private const val GIVE_UP_MS = 20_000L
    private val main = Handler(Looper.getMainLooper())
    private var data = ByteArrayOutputStream()
    private var samples = 0
    private var rate = 16000
    private var recognizer: SpeechRecognizer? = null
    private var pipe: Array<ParcelFileDescriptor>? = null
    private var answered = true
    private var app: Context? = null
    private val pieces = mutableListOf<String>()
    @Volatile var last = "" // what was understood last, for the screen

    fun onLine(ctx: Context, l: String) {
        when {
            l.startsWith("@V begin") -> {
                val p = l.split(" ")
                samples = p.getOrNull(2)?.toIntOrNull() ?: 0
                rate = p.getOrNull(3)?.toIntOrNull() ?: 16000
                data = ByteArrayOutputStream()
                main.post { BibAsk.forget() }
                BibLink.fast(true)
            }
            l.startsWith("@V d ") -> try {
                data.write(Base64.decode(l.substring(5), Base64.DEFAULT))
            } catch (_: IllegalArgumentException) {}
            l == "@V end" -> {
                BibLink.fast(false)
                val pcm = decode(data.toByteArray(), samples)
                Log.i(TAG, "recording: ${pcm.size} samples (${pcm.size * 1000L / rate} ms), ${data.size()} bytes came")
                val app = ctx.applicationContext
                main.post { heard(app, pcm) }
            }
        }
    }

    // ---- IMA ADPCM, the mirror of ui/ask.c ----
    private val steps = intArrayOf(
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
        130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
        1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132,
        7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
    )
    private val indexStep = intArrayOf(-1, -1, -1, -1, 2, 4, 6, 8)

    fun decode(d: ByteArray, n: Int): ShortArray {
        val out = ShortArray(minOf(n, d.size * 2))
        var pred = 0
        var index = 0
        for (i in out.indices) {
            val code = (d[i / 2].toInt() shr (if (i % 2 == 1) 4 else 0)) and 15
            val step = steps[index]
            var delta = step shr 3
            if (code and 4 != 0) delta += step
            if (code and 2 != 0) delta += step shr 1
            if (code and 1 != 0) delta += step shr 2
            pred = (pred + if (code and 8 != 0) -delta else delta).coerceIn(-32768, 32767)
            index = (index + indexStep[code and 7]).coerceIn(0, 88)
            out[i] = pred.toShort()
        }
        return out
    }

    private fun bytes(pcm: ShortArray): ByteArray {
        val b = ByteBuffer.allocate(pcm.size * 2).order(ByteOrder.LITTLE_ENDIAN)
        pcm.forEach { b.putShort(it) }
        return b.array()
    }

    private fun keepWav(ctx: Context, pcm: ShortArray) = try {
        val body = bytes(pcm)
        val h = ByteBuffer.allocate(44).order(ByteOrder.LITTLE_ENDIAN)
        h.put("RIFF".toByteArray()).putInt(36 + body.size).put("WAVEfmt ".toByteArray()).putInt(16).putShort(1).putShort(1)
            .putInt(rate).putInt(rate * 2).putShort(2).putShort(16).put("data".toByteArray()).putInt(body.size)
        FileOutputStream(File(ctx.getExternalFilesDir(null), "bib-voice.wav")).use { it.write(h.array()); it.write(body) }
    } catch (e: Exception) {
        Log.w(TAG, "could not keep the WAV: $e")
    }

    private fun reply(kind: String, text: String) {
        if (answered) return
        answered = true
        val one = text.replace('\n', ' ').replace('\r', ' ').trim()
        val cut = if (one.toByteArray().size > 300) one.take(140) else one
        Log.i(TAG, "ask $kind $cut")
        val ctx = app
        if (kind == "heard" && ctx != null) {
            last = cut
            main.post { BibAsk.heard(ctx, one, cut) }
        } else BibLink.send("ask $kind $cut")
        main.removeCallbacks(giveUp)
        main.post { finish() }
    }

    private val giveUp = Runnable { reply("error", tr("the phone could not make it out in time", "telefon ei jõudnud õigeks ajaks aru saada", "телефон не смог распознать вовремя")) }

    private fun finish() {
        recognizer?.destroy()
        recognizer = null
        pipe?.forEach { try { it.close() } catch (_: Exception) {} }
        pipe = null
    }

    private fun why(e: Int): String = when (e) {
        SpeechRecognizer.ERROR_NO_MATCH, SpeechRecognizer.ERROR_SPEECH_TIMEOUT -> tr("did not catch that, say it again", "ei kuulnud, ütle uuesti", "не расслышал, скажи ещё раз")
        SpeechRecognizer.ERROR_NETWORK, SpeechRecognizer.ERROR_NETWORK_TIMEOUT -> tr("no internet on the phone", "telefonis pole internetti", "нет интернета на телефоне")
        // the permission was checked before: this is Android refusing an app it has only in the background
        SpeechRecognizer.ERROR_INSUFFICIENT_PERMISSIONS -> tr("open the Bib app on the phone", "ava telefonis äpp „Bib“", "открой на телефоне приложение «Биб»")
        SpeechRecognizer.ERROR_LANGUAGE_NOT_SUPPORTED -> tr("English is not supported here", "eesti keelt siin ei toetata", "русский тут не поддерживается")
        SpeechRecognizer.ERROR_LANGUAGE_UNAVAILABLE -> tr("English speech recognition is not downloaded", "eesti keele kõnetuvastus pole alla laaditud", "русский язык распознавания не скачан")
        SpeechRecognizer.ERROR_RECOGNIZER_BUSY -> tr("recognition is busy, try again", "kõnetuvastus on hõivatud, proovi uuesti", "распознавание занято, попробуй ещё раз")
        else -> tr("recognition error ($e)", "kõnetuvastuse viga ($e)", "ошибка распознавания ($e)")
    }

    private data class Opts(val lang: String? = tr("en-US", "et-EE", "ru-RU"), val onDevice: Boolean = false, val speed: Int = 2, val segmented: Boolean = true)
    private val opts get() = Opts() // the language as it is now

    /** On the main thread: the recording to Android's recognizer, as its audio. */
    private fun heard(ctx: Context, pcm: ShortArray) {
        finish()
        answered = false
        app = ctx
        keepWav(ctx, pcm)
        if (Build.VERSION.SDK_INT < 33) return reply("error", tr("Android 13 or newer is needed", "on vaja Android 13 või uuemat", "нужен Android 13 или новее"))
        if (ctx.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED)
            return reply("error", tr("allow the Bib app to use the microphone", "luba äpile „Bib“ mikrofon", "разреши приложению «Биб» микрофон"))
        if (!SpeechRecognizer.isRecognitionAvailable(ctx)) return reply("error", tr("the phone has no speech recognition", "telefonis pole kõnetuvastust", "на телефоне нет распознавания речи"))
        val r = try {
            if (opts.onDevice) SpeechRecognizer.createOnDeviceSpeechRecognizer(ctx) else SpeechRecognizer.createSpeechRecognizer(ctx)
        } catch (e: Exception) { Log.w(TAG, "no recognizer: $e"); null }
            ?: return reply("error", tr("the phone has no speech recognition", "telefonis pole kõnetuvastust", "на телефоне нет распознавания речи"))
        recognizer = r
        val p = ParcelFileDescriptor.createPipe()
        pipe = p
        r.setRecognitionListener(object : RecognitionListener {
            override fun onResults(b: Bundle) {
                val t = b.getStringArrayList(SpeechRecognizer.RESULTS_RECOGNITION)?.firstOrNull()
                if (t.isNullOrBlank()) reply("error", why(SpeechRecognizer.ERROR_NO_MATCH)) else reply("heard", t)
            }
            override fun onError(error: Int) = reply("error", "${why(error)} [$error]")
            override fun onReadyForSpeech(params: Bundle?) { Log.i(TAG, "recognizer ready") }
            override fun onBeginningOfSpeech() {}
            override fun onRmsChanged(rmsdB: Float) {}
            override fun onBufferReceived(buffer: ByteArray?) {}
            override fun onEndOfSpeech() {}
            override fun onPartialResults(partialResults: Bundle?) {}
            override fun onEvent(eventType: Int, params: Bundle?) {}
            override fun onSegmentResults(b: Bundle) { /* segmented: a piece at a time */
                val t = b.getStringArrayList(SpeechRecognizer.RESULTS_RECOGNITION)?.firstOrNull()
                Log.i(TAG, "segment: $t")
                if (!t.isNullOrBlank()) pieces.add(t)
            }
            override fun onEndOfSegmentedSession() {
                if (pieces.isEmpty()) reply("error", why(SpeechRecognizer.ERROR_NO_MATCH)) else reply("heard", pieces.joinToString(" "))
            }
        })
        pieces.clear()
        val intent = Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH).apply {
            if (opts.segmented) putExtra(RecognizerIntent.EXTRA_SEGMENTED_SESSION, RecognizerIntent.EXTRA_AUDIO_SOURCE)
            putExtra(RecognizerIntent.EXTRA_LANGUAGE_MODEL, RecognizerIntent.LANGUAGE_MODEL_FREE_FORM)
            opts.lang?.let { putExtra(RecognizerIntent.EXTRA_LANGUAGE, it) }
            putExtra(RecognizerIntent.EXTRA_MAX_RESULTS, 1)
            putExtra(RecognizerIntent.EXTRA_AUDIO_SOURCE, p[0])
            putExtra(RecognizerIntent.EXTRA_AUDIO_SOURCE_CHANNEL_COUNT, 1)
            putExtra(RecognizerIntent.EXTRA_AUDIO_SOURCE_ENCODING, AudioFormat.ENCODING_PCM_16BIT)
            putExtra(RecognizerIntent.EXTRA_AUDIO_SOURCE_SAMPLING_RATE, rate)
        }
        r.startListening(intent)
        main.postDelayed(giveUp, GIVE_UP_MS)
        val body = bytes(pcm) + ByteArray(rate * 2) // a second of silence after: the end of the question
        Thread {
            try {
                ParcelFileDescriptor.AutoCloseOutputStream(p[1]).use { out ->
                    var at = 0
                    while (at < body.size) { // at about real time, as from a microphone
                        val k = minOf(rate / 5 * 2, body.size - at)
                        out.write(body, at, k)
                        at += k
                        Thread.sleep(200L / opts.speed)
                    }
                }
                Log.i(TAG, "fed ${body.size} bytes")
            } catch (e: Exception) {
                Log.w(TAG, "feeding the recognizer: $e")
            }
        }.start()
    }
}
