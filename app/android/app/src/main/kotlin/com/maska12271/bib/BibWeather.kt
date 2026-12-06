package com.maska12271.bib

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import org.json.JSONArray
import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.util.TimeZone
import java.util.concurrent.Executors
import kotlin.math.roundToInt

/**
 * The forecasts for Bib, from Open-Meteo (free, no account; data CC BY 4.0), for up to three towns. A town is picked by
 * name in the app, so no location permission: only its coordinates go to the service. Each is fetched at most once an
 * hour while linked, kept here, and sent to Bib on every connection (Bib keeps them for the next day too): "weather
 * <line>" the first, "weather2", "weather3" the others, "wxcount <n>". Bib's status, each second, asks too (BibLink):
 * a timer would stand still while the phone sleeps.
 */
object BibWeather {
    const val MAX = 3
    private val io = Executors.newSingleThreadExecutor()
    private val main = Handler(Looper.getMainLooper())
    private const val MAX_AGE_MS = 60 * 60 * 1000L
    private const val RETRY_MS = 5 * 60 * 1000L // between tries of its own, e.g. with no internet
    @Volatile private var triedAt = -RETRY_MS

    /** The towns kept: {name, lat, lon, line?, text?, at}. The one town of earlier versions becomes the first. */
    @Synchronized
    private fun load(ctx: Context): MutableList<JSONObject> {
        val p = BibLink.prefs(ctx)
        val kept = p.getString("cities", null)
        if (kept == null) {
            val name = p.getString("city", null) ?: return mutableListOf()
            val one = JSONObject().put("name", name).put("lat", p.getString("lat", "0")).put("lon", p.getString("lon", "0"))
                .put("at", 0L)
            p.edit().putString("cities", JSONArray(listOf(one)).toString()).apply()
            return mutableListOf(one)
        }
        val a = JSONArray(kept)
        return MutableList(a.length()) { a.getJSONObject(it) }
    }

    @Synchronized
    private fun save(ctx: Context, list: List<JSONObject>) {
        BibLink.prefs(ctx).edit().putString("cities", JSONArray(list).toString()).apply()
    }

    fun cities(ctx: Context): List<Map<String, Any?>> = load(ctx).map {
        mapOf("name" to it.getString("name"), "text" to it.optString("text", ""), "line" to it.optString("line", ""), "at" to it.optLong("at"))
    }

    fun error(ctx: Context): String? = BibLink.prefs(ctx).getString("wxError", null)

    /** Cities by name: [{name, region, lat, lon}] on the main thread; null if the service could not be reached. */
    fun search(query: String, done: (List<Map<String, Any>>?) -> Unit) {
        io.execute {
            val found = try {
                val r = get("https://geocoding-api.open-meteo.com/v1/search?count=8&language=${BibLang.code}&name=" + URLEncoder.encode(query, "UTF-8"))
                    .optJSONArray("results")
                (0 until (r?.length() ?: 0)).map { i ->
                    val c = r!!.getJSONObject(i)
                    mapOf(
                        "name" to c.getString("name"),
                        "region" to listOf(c.optString("admin1"), c.optString("country")).filter { it.isNotEmpty() }.joinToString(", "),
                        "lat" to c.getDouble("latitude"),
                        "lon" to c.getDouble("longitude"),
                    )
                }
            } catch (e: Exception) {
                null
            }
            main.post { done(found) }
        }
    }

    fun add(ctx: Context, name: String, lat: Double, lon: Double) {
        val list = load(ctx)
        if (list.size >= MAX || list.any { it.getString("lat") == lat.toString() && it.getString("lon") == lon.toString() }) return
        list.add(JSONObject().put("name", name).put("lat", lat.toString()).put("lon", lon.toString()).put("at", 0L))
        save(ctx, list)
        triedAt = -RETRY_MS
    }

    fun remove(ctx: Context, index: Int) {
        val list = load(ctx)
        if (index !in list.indices) return
        list.removeAt(index)
        save(ctx, list)
        send(ctx)
    }

    /** The kept forecasts to Bib, the towns in their order. */
    fun send(ctx: Context) {
        if (BibLink.state != "on") return
        val p = BibLink.prefs(ctx)
        if (p.getString("cities", null) == null && p.getString("city", null) == null) return // never set here: leave Bib's
        val lines = load(ctx).mapNotNull { it.optString("line", "").ifEmpty { null } }
        if (lines.isEmpty() && load(ctx).isNotEmpty()) return // not fetched yet
        lines.forEachIndexed { i, line -> BibLink.send(if (i == 0) "weather $line" else "weather${i + 1} $line") }
        BibLink.send("wxcount ${lines.size}")
    }

    /** New forecasts for the towns whose one is older than an hour (or for all, if forced); then to Bib. */
    fun refresh(ctx: Context, force: Boolean, done: (() -> Unit)? = null) {
        val app = ctx.applicationContext
        if (!force && SystemClock.elapsedRealtime() - triedAt < RETRY_MS) {
            done?.invoke()
            return
        }
        val old = load(app).filter { force || System.currentTimeMillis() - it.optLong("at") >= MAX_AGE_MS }
        if (old.isEmpty()) {
            done?.invoke()
            return
        }
        triedAt = SystemClock.elapsedRealtime()
        io.execute {
            var failed = false
            for (town in old) {
                try {
                    val j = get(
                        "https://api.open-meteo.com/v1/forecast?latitude=${town.getString("lat")}&longitude=${town.getString("lon")}" +
                            "&timezone=auto&forecast_days=3&current=temperature_2m,weather_code,is_day" +
                            "&hourly=temperature_2m,weather_code,is_day" +
                            "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,sunrise,sunset"
                    )
                    val (line, text) = line(j, town.getString("name"))
                    keep(app, town, line, text)
                } catch (e: Exception) {
                    failed = true
                }
            }
            BibLink.prefs(app).edit().apply {
                if (failed) putString("wxError", tr("could not load: check the internet", "laadimine ei õnnestunud: kontrolli internetti", "не получилось загрузить: проверь интернет")) else remove("wxError")
            }.apply()
            main.post {
                send(app)
                done?.invoke()
            }
        }
    }

    /** Into the town it was fetched for, wherever it stands in the list by now. */
    @Synchronized
    private fun keep(ctx: Context, town: JSONObject, line: String, text: String) {
        val list = load(ctx)
        val it = list.firstOrNull { t -> t.getString("lat") == town.getString("lat") && t.getString("lon") == town.getString("lon") }
            ?: return
        it.put("line", line).put("text", text).put("at", System.currentTimeMillis())
        save(ctx, list)
    }

    private fun get(url: String): JSONObject {
        val c = URL(url).openConnection() as HttpURLConnection
        c.connectTimeout = 10000
        c.readTimeout = 10000
        try {
            if (c.responseCode != 200) throw IllegalStateException("HTTP ${c.responseCode}")
            return JSONObject(c.inputStream.bufferedReader().readText())
        } finally {
            c.disconnect()
        }
    }

    /** Bib's line (ui/weather.h) and a short text for this screen. */
    private fun line(j: JSONObject, city: String): Pair<String, String> {
        val now = System.currentTimeMillis()
        val local = (now + TimeZone.getDefault().getOffset(now)) / 1000 // the phone's local time, as Bib counts days
        val cur = j.getJSONObject("current")
        val d = j.getJSONObject("daily")
        fun day(i: Int) = listOf(
            d.getJSONArray("temperature_2m_min").getDouble(i).roundToInt(),
            d.getJSONArray("temperature_2m_max").getDouble(i).roundToInt(),
            d.getJSONArray("weather_code").getInt(i),
            d.getJSONArray("precipitation_probability_max").optInt(i, 0),
        ).joinToString(" ")

        val h = j.getJSONObject("hourly")
        val times = h.getJSONArray("time")
        val curTime = cur.getString("time") // "2026-11-29T20:15", the city's local time: so are the hourly ones
        val from = (0 until times.length()).firstOrNull { times.getString(it) > curTime } ?: times.length()
        // night hours: the code + 100 (Bib draws a moon)
        fun code(c: Int, isDay: Int) = if (isDay == 0) c + 100 else c
        val hourly = (from until minOf(from + 24, times.length())).joinToString(";") { i ->
            "${times.getString(i).substring(11, 13).toInt()},${h.getJSONArray("temperature_2m").getDouble(i).roundToInt()}," +
                "${code(h.getJSONArray("weather_code").getInt(i), h.getJSONArray("is_day").getInt(i))}"
        }
        // today's sunrise and sunset ("2026-12-05T09:58", local) as the hours' last item: older Bibs stop reading there
        val sun = runCatching {
            fun hm(k: String) = d.getJSONArray(k).getString(0).let { it.substring(11, 13) + it.substring(14, 16) }
            "sun${hm("sunrise")}-${hm("sunset")}"
        }.getOrNull()
        val hours = listOfNotNull(hourly.ifEmpty { null }, sun).joinToString(";").ifEmpty { "-" }
        val t = cur.getDouble("temperature_2m").roundToInt()
        val line = "$local $t ${code(cur.getInt("weather_code"), cur.getInt("is_day"))} ${day(0)} ${day(1)} $hours " +
            city.replace('\n', ' ').take(24) // the whole line stays under Bib's 400 bytes
        val min = d.getJSONArray("temperature_2m_min").getDouble(0).roundToInt()
        val max = d.getJSONArray("temperature_2m_max").getDouble(0).roundToInt()
        return line to tr("$t°, today $min°…$max°", "$t°, täna $min°…$max°", "$t°, сегодня $min°…$max°")
    }
}
