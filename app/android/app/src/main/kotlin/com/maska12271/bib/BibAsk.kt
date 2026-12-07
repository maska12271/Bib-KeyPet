package com.maska12271.bib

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
 * goes to Bib. The Worker lets in whoever has a key: each keychain carries its own, written at the factory (tools/askkey.py),
 * and the app asks Bib for it ("askkey" -> "@A askkey <key>"), so nothing is typed. To Bib (ui/ask.h): "ask think"
 * (an answer will follow), "ask heard <question>", then "ask part <piece>"... "ask done", or "ask error <why>".
 * The last few exchanges go along for ten minutes, so "and why?" means something; they are kept in memory only.
 */
object BibAsk {
    private const val TAG = "BibAsk"

    /** The Worker's address (https://pip-ask.<name>.workers.dev): no secret. Empty: no AI, Bib shows the question only. */
    private const val WORKER = "https://pip-ask.misha12.workers.dev"

    private const val PIECE = 180 // bytes: a line to Bib holds 399 over Bluetooth, 199 over the cable
    private const val REMEMBER_MS = 10 * 60_000L
    private val main = Handler(Looper.getMainLooper())
    private var asked = 0 // only the newest question's answer counts
    private val history = ArrayList<Pair<String, String>>()
    private var talkedAt = 0L

    fun built() = WORKER.isNotEmpty()
    fun hasKey(ctx: Context) = !key(ctx).isNullOrEmpty()

    /** The keychain's own key; a password typed in an older app still works when the keychain has none. */
    private fun key(ctx: Context): String? {
        val p = BibLink.prefs(ctx)
        return p.getString("askKey", null)?.takeIf { it.isNotEmpty() } ?: p.getString("askPassword", null)
    }

    /** What Bib says it carries ("-": nothing). */
    fun setKey(ctx: Context, k: String) {
        BibLink.prefs(ctx).edit().putString("askKey", if (k == "-") "" else k).apply()
    }

    /** A new recording is coming: an answer still on its way is for nobody. */
    fun forget() {
        asked++
        BibSay.stop()
    }

    @Volatile var lastAnswer: String? = null // what a tap on Bib reads aloud (BibSay)


    /** On the main thread: the whole question as understood, and the cut of it that Bib shows. */
    fun heard(ctx: Context, question: String, shown: String) {
        if (!built()) return BibLink.send("ask heard $shown")
        BibLink.send("ask think")
        BibLink.send("ask heard $shown")
        val key = key(ctx)
        if (key.isNullOrEmpty()) return BibLink.send(tr("ask error this keychain has no key for answers", "ask error sellel võtmehoidjal pole vastuste võtit", "ask error у этого брелока нет ключа для ответов"))
        if (SystemClock.elapsedRealtime() - talkedAt > REMEMBER_MS) history.clear()
        val body = JSONObject()
            .put("text", question)
            .put("time", SimpleDateFormat("EEEE, d MMMM yyyy, HH:mm", Locale(BibLang.code)).format(Date()))
            .put("lang", BibLang.code)
            .put("history", JSONArray(history.map { JSONObject().put("q", it.first).put("a", it.second) }))
        val mine = ++asked
        Thread {
            val (answer, why) = post(key, body.toString())
            main.post {
                if (mine != asked) return@post
                if (answer == null) {
                    BibLink.send("ask error $why")
                    return@post
                }
                history.add(question to answer)
                lastAnswer = answer.substringBefore(" ¦ ") // the source is shown, not said
                while (history.size > 3) history.removeAt(0)
                talkedAt = SystemClock.elapsedRealtime()
                pieces(answer).forEach { BibLink.send("ask part $it") }
                BibLink.send("ask done")
            }
        }.start()
    }

    /** The answer, or null and why not, in words for Bib's screen. */
    private fun post(key: String, body: String): Pair<String?, String> {
        var c: HttpURLConnection? = null
        return try {
            c = URL("$WORKER/ask").openConnection() as HttpURLConnection
            c.requestMethod = "POST"
            c.connectTimeout = 8_000
            c.readTimeout = 28_000 // Bib itself gives up at 40 s
            c.doOutput = true
            c.setRequestProperty("Authorization", "Bearer $key")
            c.setRequestProperty("Content-Type", "application/json; charset=utf-8")
            c.setRequestProperty("User-Agent", "BibApp")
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
                is UnknownHostException, is ConnectException, is NoRouteToHostException -> tr("no internet on the phone", "telefonis pole internetti", "нет интернета на телефоне")
                is SocketTimeoutException -> tr("the answer is taking too long, try again", "vastus võtab liiga kaua, proovi uuesti", "ответ идёт слишком долго, попробуй ещё раз")
                else -> tr("could not connect, check the internet", "ühendus ei õnnestunud, kontrolli internetti", "не получилось связаться, проверь интернет")
            }
        } finally {
            c?.disconnect()
        }
    }

    private fun why(code: Int, error: String) = when {
        code == 401 -> tr("this keychain’s key was not accepted", "selle võtmehoidja võti ei sobinud", "ключ этого брелока не подошёл")
        error == "user_limit" -> tr("no questions left for today", "tänased küsimused on otsas", "на сегодня твои вопросы кончились")
        error == "total_limit" -> tr("everyone’s questions for today are used up", "tänane ühine küsimuste hulk on otsas", "на сегодня общие вопросы кончились")
        code == 429 -> tr("too many questions, wait a little", "liiga palju küsimusi, oota veidi", "слишком много вопросов, подожди немного")
        error == "ai_busy" -> tr("the AI is busy, ask a bit later", "tehisaru on hõivatud, küsi veidi hiljem", "ИИ занят, спроси чуть позже")
        error == "ai" -> tr("the AI is not answering now", "tehisaru praegu ei vasta", "ИИ сейчас не отвечает")
        error == "setup" -> tr("the server is not set up yet", "server pole veel seadistatud", "сервер ещё не настроен")
        else -> tr("server error ($code)", "serveri viga ($code)", "ошибка сервера ($code)")
    }

    /** Cut into lines Bib can take, never inside a letter; the spaces stay, Bib puts the pieces back end to end. */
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
