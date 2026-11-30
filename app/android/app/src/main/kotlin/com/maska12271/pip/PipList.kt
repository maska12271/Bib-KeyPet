package com.maska12271.pip

import android.content.Context
import android.os.Handler
import android.os.Looper
import org.json.JSONArray
import org.json.JSONObject

/**
 * «Список»: to-dos or shopping, written here and shown on Pip. This list is the one that counts and goes to Pip whole
 * ("list begin", "list item <id> <done> <text>", "list end"). Ticks made on Pip come back ("@A list_done <id>"); one
 * made while the phone was away is asked for first ("list ticks"), and only then is the list sent (ui/todo.h).
 */
object PipList {
    const val MAX = 30
    private val main = Handler(Looper.getMainLooper())
    var onChange: (() -> Unit)? = null

    private fun load(ctx: Context): MutableList<JSONObject> {
        val a = JSONArray(PipLink.prefs(ctx).getString("list", "[]"))
        return MutableList(a.length()) { a.getJSONObject(it) }
    }

    private fun save(ctx: Context, list: List<JSONObject>) {
        PipLink.prefs(ctx).edit().putString("list", JSONArray(list).toString()).apply()
        main.post { onChange?.invoke() }
    }

    fun items(ctx: Context): List<Map<String, Any>> =
        load(ctx).map { mapOf("id" to it.getInt("id"), "text" to it.getString("text"), "done" to it.getBoolean("done")) }

    @Synchronized
    fun add(ctx: Context, text: String) {
        val clean = text.replace('\n', ' ').trim()
        val list = load(ctx)
        if (clean.isEmpty() || list.size >= MAX) return
        val p = PipLink.prefs(ctx)
        val id = p.getInt("listNext", 1)
        p.edit().putInt("listNext", id + 1).apply()
        list.add(JSONObject().put("id", id).put("text", clean).put("done", false))
        save(ctx, list)
        send(ctx)
    }

    @Synchronized
    fun toggle(ctx: Context, id: Int) {
        val list = load(ctx)
        list.firstOrNull { it.getInt("id") == id }?.let { it.put("done", !it.getBoolean("done")) }
        save(ctx, list)
        send(ctx)
    }

    @Synchronized
    fun remove(ctx: Context, id: Int) {
        save(ctx, load(ctx).filter { it.getInt("id") != id })
        send(ctx)
    }

    @Synchronized
    fun clearDone(ctx: Context) {
        save(ctx, load(ctx).filter { !it.getBoolean("done") })
        send(ctx)
    }

    /** The whole list to Pip. */
    fun send(ctx: Context) {
        if (PipLink.state != "on") return
        PipLink.send("list begin")
        load(ctx).forEach {
            PipLink.send("list item ${it.getInt("id")} ${if (it.getBoolean("done")) 1 else 0} ${cut(it.getString("text"), 63)}")
        }
        PipLink.send("list end")
    }

    /** Ticked or unticked on Pip. */
    @Synchronized
    fun ticked(ctx: Context, id: Int, done: Boolean) {
        val list = load(ctx)
        list.firstOrNull { it.getInt("id") == id }?.let {
            it.put("done", done)
            save(ctx, list)
        }
        PipLink.send("list seen $id")
    }

    /** Whole letters within the bytes Pip keeps. */
    private fun cut(s: String, maxBytes: Int): String {
        val out = StringBuilder()
        var bytes = 0
        var i = 0
        while (i < s.length) {
            val cp = s.codePointAt(i)
            val len = String(Character.toChars(cp)).toByteArray(Charsets.UTF_8).size
            if (bytes + len > maxBytes) break
            out.appendCodePoint(cp)
            bytes += len
            i += Character.charCount(cp)
        }
        return out.toString()
    }
}
