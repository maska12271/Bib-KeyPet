package com.maska12271.bib

import android.content.Context
import android.os.Handler
import android.os.Looper
import org.json.JSONArray
import org.json.JSONObject

/**
 * «Будильник»: the alarms live on Bib (he rings them, and they can be switched and edited there); here is a copy to show
 * and edit. On connect, and whenever Bib says they changed ("@A alarm"), the app asks "alarm list" and gets
 * "@M <on> <hhmm> <days> <vol> <tune> <how> <level> <ramp> <limit> [name]" lines, then "@M end". An edit here sends the
 * whole set ("alarm begin", "alarm add …" per alarm, "alarm end"; ui/alarm.h). One made while Bib is away is kept as
 * not sent and goes to him first on the next connect.
 */
object BibAlarm {
    const val MAX = 8
    private val main = Handler(Looper.getMainLooper())
    var onChange: (() -> Unit)? = null
    private val incoming = mutableListOf<JSONObject>()

    private fun load(ctx: Context) = JSONArray(BibLink.prefs(ctx).getString("alarms", "[]"))
    private fun dirty(ctx: Context) = BibLink.prefs(ctx).getBoolean("alarmsDirty", false)
    private fun JSONArray.objects() = (0 until length()).map { getJSONObject(it) }
    private val keys = listOf("hour", "min", "days", "vol", "tune", "how", "level", "limit")

    /** [{on, hour, min, days, vol, tune, how, level, ramp, limit, name}] */
    fun all(ctx: Context): List<Map<String, Any>> = load(ctx).objects().map { o ->
        mapOf("on" to o.optBoolean("on"), "ramp" to o.optBoolean("ramp"), "name" to o.optString("name")) + keys.associateWith { o.optInt(it) }
    }

    /** The whole set from the screen. */
    @Synchronized
    fun save(ctx: Context, list: List<Map<String, Any?>>) {
        val a = JSONArray()
        list.take(MAX).forEach { a.put(JSONObject(it)) }
        BibLink.prefs(ctx).edit().putString("alarms", a.toString()).putBoolean("alarmsDirty", true).apply()
        main.post { onChange?.invoke() }
        send(ctx)
    }

    private fun send(ctx: Context) {
        if (BibLink.state != "on") return
        BibLink.send("alarm begin")
        load(ctx).objects().forEach { o ->
            val name = BibList.cut(o.optString("name").trim(), 23)
            BibLink.send("alarm add ${if (o.optBoolean("on")) 1 else 0} ${o.optInt("hour") * 100 + o.optInt("min")} ${o.optInt("days")} " +
                "${o.optInt("vol", 3)} ${o.optInt("tune")} ${o.optInt("how")} ${o.optInt("level", 1)} ${if (o.optBoolean("ramp", true)) 1 else 0} " +
                "${o.optInt("limit", 10)}" + (if (name.isNotEmpty()) " $name" else ""))
        }
        BibLink.send("alarm end")
        BibLink.prefs(ctx).edit().putBoolean("alarmsDirty", false).apply()
    }

    /** Connected: what was edited here goes first; otherwise Bib's set is the one. */
    fun connected(ctx: Context) = if (dirty(ctx)) send(ctx) else BibLink.send("alarm list")

    /** The play button by a tune: once, at that volume (tune -1: stop). */
    fun test(tune: Int, vol: Int) = BibLink.send("alarm test $tune $vol")

    @Synchronized
    fun onLine(ctx: Context, l: String) {
        val p = l.split(" ", limit = 11)
        if (p.getOrNull(1) == "end") {
            if (!dirty(ctx)) {
                BibLink.prefs(ctx).edit().putString("alarms", JSONArray(incoming).toString()).apply()
                main.post { onChange?.invoke() }
            }
            incoming.clear()
            return
        }
        val n = p.drop(1).take(9).map { it.toIntOrNull() ?: return }
        if (n.size < 9) return
        incoming.add(JSONObject().put("on", n[0] != 0).put("hour", n[1] / 100).put("min", n[1] % 100).put("days", n[2])
            .put("vol", n[3]).put("tune", n[4]).put("how", n[5]).put("level", n[6]).put("ramp", n[7] != 0).put("limit", n[8])
            .put("name", p.getOrNull(10) ?: ""))
    }
}
