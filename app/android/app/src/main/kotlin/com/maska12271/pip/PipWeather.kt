package com.maska12271.pip

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.util.TimeZone
import java.util.concurrent.Executors
import kotlin.math.roundToInt

/**
 * The forecast for Pip, from Open-Meteo (free, no account; data CC BY 4.0). The city is picked by name in the app, so
 * no location permission: only the chosen city's coordinates go to the service. Fetched at most once an hour while
 * linked, kept here, and sent to Pip on every connection (Pip keeps it for the next day too). Pip's status, each
 * second, asks too (PipLink): a timer would stand still while the phone sleeps.
 */
object PipWeather {
    private val io = Executors.newSingleThreadExecutor()
    private val main = Handler(Looper.getMainLooper())
    private const val MAX_AGE_MS = 60 * 60 * 1000L
    private const val RETRY_MS = 5 * 60 * 1000L // between tries of its own, e.g. with no internet
    @Volatile private var triedAt = -RETRY_MS

    fun city(ctx: Context): String? = PipLink.prefs(ctx).getString("city", null)
    fun fetchedAt(ctx: Context): Long = PipLink.prefs(ctx).getLong("wxAt", 0)
    fun summary(ctx: Context): String? = PipLink.prefs(ctx).getString("wxSummary", null)
    fun error(ctx: Context): String? = PipLink.prefs(ctx).getString("wxError", null)

    /** Cities by name: [{name, region, lat, lon}] on the main thread; null if the service could not be reached. */
    fun search(query: String, done: (List<Map<String, Any>>?) -> Unit) {
        io.execute {
            val found = try {
                val r = get("https://geocoding-api.open-meteo.com/v1/search?count=8&language=ru&name=" + URLEncoder.encode(query, "UTF-8"))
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

    fun choose(ctx: Context, name: String, lat: Double, lon: Double) {
        triedAt = -RETRY_MS
        PipLink.prefs(ctx).edit().putString("city", name).putString("lat", lat.toString()).putString("lon", lon.toString())
            .remove("wxLine").remove("wxSummary").putLong("wxAt", 0).apply()
    }

    /** The kept forecast to Pip, if there is one. */
    fun send(ctx: Context) {
        PipLink.prefs(ctx).getString("wxLine", null)?.let { PipLink.send("weather $it") }
    }

    /** A new forecast if the kept one is older than an hour (or now, if forced); then to Pip. */
    fun refresh(ctx: Context, force: Boolean, done: (() -> Unit)? = null) {
        val app = ctx.applicationContext
        val p = PipLink.prefs(app)
        val lat = p.getString("lat", null)
        val lon = p.getString("lon", null)
        val name = p.getString("city", null)
        val recent = System.currentTimeMillis() - fetchedAt(app) < MAX_AGE_MS || SystemClock.elapsedRealtime() - triedAt < RETRY_MS
        if (lat == null || lon == null || name == null || (!force && recent)) {
            done?.invoke()
            return
        }
        triedAt = SystemClock.elapsedRealtime()
        io.execute {
            try {
                val j = get(
                    "https://api.open-meteo.com/v1/forecast?latitude=$lat&longitude=$lon&timezone=auto&forecast_days=3" +
                        "&current=temperature_2m,weather_code,is_day&hourly=temperature_2m,weather_code,is_day" +
                        "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
                )
                val (line, text) = line(j, name)
                p.edit().putString("wxLine", line).putString("wxSummary", text).putLong("wxAt", System.currentTimeMillis())
                    .remove("wxError").apply()
                main.post {
                    send(app)
                    done?.invoke()
                }
            } catch (e: Exception) {
                p.edit().putString("wxError", "не получилось загрузить: проверь интернет").apply()
                main.post { done?.invoke() }
            }
        }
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

    /** Pip's line (ui/weather.h) and a short text for this screen. */
    private fun line(j: JSONObject, city: String): Pair<String, String> {
        val now = System.currentTimeMillis()
        val local = (now + TimeZone.getDefault().getOffset(now)) / 1000 // the phone's local time, as Pip counts days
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
        // night hours: the code + 100 (Pip draws a moon)
        fun code(c: Int, isDay: Int) = if (isDay == 0) c + 100 else c
        val hours = (from until minOf(from + 24, times.length())).joinToString(";") { i ->
            "${times.getString(i).substring(11, 13).toInt()},${h.getJSONArray("temperature_2m").getDouble(i).roundToInt()}," +
                "${code(h.getJSONArray("weather_code").getInt(i), h.getJSONArray("is_day").getInt(i))}"
        }.ifEmpty { "-" }
        val t = cur.getDouble("temperature_2m").roundToInt()
        val line = "$local $t ${code(cur.getInt("weather_code"), cur.getInt("is_day"))} ${day(0)} ${day(1)} $hours " +
            city.replace('\n', ' ').take(24) // the whole line stays under Pip's 400 bytes
        val min = d.getJSONArray("temperature_2m_min").getDouble(0).roundToInt()
        val max = d.getJSONArray("temperature_2m_max").getDouble(0).roundToInt()
        return line to "$t°, сегодня $min°…$max°"
    }
}
