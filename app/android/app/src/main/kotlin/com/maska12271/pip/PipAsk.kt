package com.maska12271.pip

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import java.io.IOException
import java.net.ConnectException
import java.net.HttpURLConnection
import java.net.NoRouteToHostException
import java.net.SocketTimeoutException
import java.net.URL
import java.net.UnknownHostException
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * «Спросить», step 2: what was understood goes to the Cloudflare Worker (worker/), which holds the Claude key; the answer
 * goes to Pip. The Worker lets in whoever has a password: it is typed once in the app. To Pip (ui/ask.h): "ask think"
 * (an answer will follow), "ask heard <question>", then "ask part <piece>"... "ask done", or "ask error <why>".
 * The last few exchanges go along for ten minutes, so "and why?" means something; they are kept in memory only.
 */
object PipAsk {
    private const val TAG = "PipAsk"

    /** The Worker's address (https://pip-ask.<name>.workers.dev): no secret. Empty: no AI, Pip shows the question only. */
    private const val WORKER = "https://pip-ask.misha12.workers.dev"

    private const val PIECE = 180 // bytes: a line to Pip holds 399 over Bluetooth, 199 over the cable
    private const val REMEMBER_MS = 10 * 60_000L
    private val main = Handler(Looper.getMainLooper())
    private var asked = 0 // only the newest question's answer counts
    private val history = ArrayList<Pair<String, String>>()
    private var talkedAt = 0L

    fun built() = WORKER.isNotEmpty()
    fun hasPassword(ctx: Context) = !password(ctx).isNullOrEmpty()
    private fun password(ctx: Context) = PipLink.prefs(ctx).getString("askPassword", null)

    fun setPassword(ctx: Context, p: String) {
        PipLink.prefs(ctx).edit().putString("askPassword", p.filterNot { it.isWhitespace() }).apply()
    }

    /** A new recording is coming: an answer still on its way is for nobody. */
    fun forget() { asked++ }

    /** On the main thread: the whole question as understood, and the cut of it that Pip shows. */
    fun heard(ctx: Context, question: String, shown: String) {
        if (!built()) return PipLink.send("ask heard $shown")
        PipLink.send("ask think")
        PipLink.send("ask heard $shown")
        val key = password(ctx)
        if (key.isNullOrEmpty()) return PipLink.send("ask error впиши пароль в приложении «Пип»")
        if (SystemClock.elapsedRealtime() - talkedAt > REMEMBER_MS) history.clear()
        val body = JSONObject()
            .put("text", question)
            .put("time", SimpleDateFormat("EEEE, d MMMM yyyy, HH:mm", Locale("ru")).format(Date()))
            .put("history", JSONArray(history.map { JSONObject().put("q", it.first).put("a", it.second) }))
        val mine = ++asked
        Thread {
            val (answer, why) = post(key, body.toString())
            main.post {
                if (mine != asked) return@post
                if (answer == null) {
                    PipLink.send("ask error $why")
                    return@post
                }
                history.add(question to answer)
                while (history.size > 3) history.removeAt(0)
                talkedAt = SystemClock.elapsedRealtime()
                pieces(answer).forEach { PipLink.send("ask part $it") }
                PipLink.send("ask done")
            }
        }.start()
    }

    /** The answer, or null and why not, in words for Pip's screen. */
    private fun post(key: String, body: String): Pair<String?, String> {
        var c: HttpURLConnection? = null
        return try {
            c = URL("$WORKER/ask").openConnection() as HttpURLConnection
            c.requestMethod = "POST"
            c.connectTimeout = 8_000
            c.readTimeout = 28_000 // Pip itself gives up at 40 s
            c.doOutput = true
            c.setRequestProperty("Authorization", "Bearer $key")
            c.setRequestProperty("Content-Type", "application/json; charset=utf-8")
            c.setRequestProperty("User-Agent", "PipApp")
            c.outputStream.use { it.write(body.toByteArray()) }
            val code = c.responseCode
            val text = (if (code < 400) c.inputStream else c.errorStream)?.bufferedReader()?.use { it.readText() } ?: ""
            val json = try { JSONObject(text) } catch (_: Exception) { JSONObject() }
            val answer = json.optString("answer")
            Log.i(TAG, "worker: $code ${json.optString("error")}")
            if (code == 200 && answer.isNotEmpty()) answer to "" else null to why(code, json.optString("error"))
        } catch (e: IOException) {
            Log.w(TAG, "worker: $e")
            null to when (e) {
                is UnknownHostException, is ConnectException, is NoRouteToHostException -> "нет интернета на телефоне"
                is SocketTimeoutException -> "ответ идёт слишком долго, попробуй ещё раз"
                else -> "не получилось связаться, проверь интернет"
            }
        } finally {
            c?.disconnect()
        }
    }

    private fun why(code: Int, error: String) = when {
        code == 401 -> "пароль не подходит: поправь в приложении «Пип»"
        error == "user_limit" -> "на сегодня твои вопросы кончились"
        error == "total_limit" -> "на сегодня общие вопросы кончились"
        code == 429 -> "слишком много вопросов, подожди немного"
        error == "ai_busy" -> "ИИ занят, спроси чуть позже"
        error == "ai" -> "ИИ сейчас не отвечает"
        error == "setup" -> "сервер ещё не настроен: нет ключа или пароля"
        else -> "ошибка сервера ($code)"
    }

    /** Cut into lines Pip can take, never inside a letter; the spaces stay, Pip puts the pieces back end to end. */
    private fun pieces(s: String): List<String> {
        val out = ArrayList<String>()
        val piece = StringBuilder()
        var size = 0
        var i = 0
        while (i < s.length) {
            val cp = s.codePointAt(i)
            i += Character.charCount(cp)
            val ch = if (cp < 0x20) " " else String(Character.toChars(cp))
            val n = ch.toByteArray().size
            if (size + n > PIECE) {
                out.add(piece.toString())
                piece.setLength(0)
                size = 0
            }
            piece.append(ch)
            size += n
        }
        if (piece.isNotEmpty()) out.add(piece.toString())
        return out
    }
}
