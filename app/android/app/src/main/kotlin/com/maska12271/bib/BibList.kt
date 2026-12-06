package com.maska12271.bib

import android.content.Context
import android.os.Handler
import android.os.Looper
import org.json.JSONArray
import org.json.JSONObject

/**
 * «Список»: up to three named lists (to-dos, shopping), written here and shown on Bib. These are the ones that count
 * and go to Bib whole ("list begin", then per list "list name <name>" and "list item <id> <done> <text>", "list end").
 * Ticks made on Bib come back ("@A list_done <id>"); one made while the phone was away is asked for first
 * ("list ticks"), and only then are the lists sent (ui/todo.h).
 */
object BibList {
    const val MAX_LISTS = 3
    private const val MAX_LINES = 60 // in all lists together: what Bib keeps
    private val main = Handler(Looper.getMainLooper())
    var onChange: (() -> Unit)? = null

    /** [{name, items: [{id, text, done}]}]; the one list of the version before becomes the first. */
    private fun load(ctx: Context): JSONArray {
        val p = BibLink.prefs(ctx)
        p.getString("lists", null)?.let { return JSONArray(it) }
        val first = JSONObject().put("name", tr("List", "Nimekiri", "Список")).put("items", JSONArray(p.getString("list", "[]")))
        return JSONArray().put(first)
    }

    private fun save(ctx: Context, lists: JSONArray) {
        BibLink.prefs(ctx).edit().putString("lists", lists.toString()).apply()
        main.post { onChange?.invoke() }
        send(ctx)
    }

    private fun JSONArray.objects() = (0 until length()).map { getJSONObject(it) }

    fun all(ctx: Context): List<Map<String, Any>> = load(ctx).objects().map { l ->
        mapOf("name" to l.getString("name"), "items" to l.getJSONArray("items").objects().map {
            mapOf("id" to it.getInt("id"), "text" to it.getString("text"), "done" to it.getBoolean("done"))
        })
    }

    @Synchronized
    fun newList(ctx: Context, name: String) {
        val lists = load(ctx)
        if (lists.length() >= MAX_LISTS || name.isBlank()) return
        save(ctx, lists.put(JSONObject().put("name", name.trim()).put("items", JSONArray())))
    }

    @Synchronized
    fun rename(ctx: Context, list: Int, name: String) {
        val lists = load(ctx)
        if (list !in 0 until lists.length() || name.isBlank()) return
        lists.getJSONObject(list).put("name", name.trim())
        save(ctx, lists)
    }

    @Synchronized
    fun deleteList(ctx: Context, list: Int) {
        val lists = load(ctx)
        if (list !in 0 until lists.length() || lists.length() == 1) return // the last one stays
        lists.remove(list)
        save(ctx, lists)
    }

    @Synchronized
    fun add(ctx: Context, list: Int, text: String) {
        val clean = text.replace('\n', ' ').trim()
        val lists = load(ctx)
        if (clean.isEmpty() || list !in 0 until lists.length()) return
        if (lists.objects().sumOf { it.getJSONArray("items").length() } >= MAX_LINES) return
        val p = BibLink.prefs(ctx)
        val id = p.getInt("listNext", 1) // one numbering for all lists: Bib's ticks name only the line
        p.edit().putInt("listNext", id + 1).apply()
        lists.getJSONObject(list).getJSONArray("items").put(JSONObject().put("id", id).put("text", clean).put("done", false))
        save(ctx, lists)
    }

    private fun find(lists: JSONArray, id: Int): JSONObject? =
        lists.objects().flatMap { it.getJSONArray("items").objects() }.firstOrNull { it.getInt("id") == id }

    @Synchronized
    fun toggle(ctx: Context, id: Int) {
        val lists = load(ctx)
        find(lists, id)?.let { it.put("done", !it.getBoolean("done")) }
        save(ctx, lists)
    }

    private fun keepIf(ctx: Context, lists: JSONArray, which: (Int, JSONObject) -> Boolean) {
        lists.objects().forEachIndexed { i, l ->
            l.put("items", JSONArray(l.getJSONArray("items").objects().filter { which(i, it) }))
        }
        save(ctx, lists)
    }

    @Synchronized
    fun remove(ctx: Context, id: Int) = keepIf(ctx, load(ctx)) { _, it -> it.getInt("id") != id }

    @Synchronized
    fun clearDone(ctx: Context, list: Int) = keepIf(ctx, load(ctx)) { i, it -> i != list || !it.getBoolean("done") }

    /** All the lists to Bib. */
    fun send(ctx: Context) {
        if (BibLink.state != "on") return
        BibLink.send("list begin")
        load(ctx).objects().forEach { l ->
            BibLink.send("list name ${cut(l.getString("name"), 39)}")
            l.getJSONArray("items").objects().forEach {
                BibLink.send("list item ${it.getInt("id")} ${if (it.getBoolean("done")) 1 else 0} ${cut(it.getString("text"), 63)}")
            }
        }
        BibLink.send("list end")
    }

    /** Ticked or unticked on Bib. */
    @Synchronized
    fun ticked(ctx: Context, id: Int, done: Boolean) {
        val lists = load(ctx)
        find(lists, id)?.let {
            it.put("done", done)
            BibLink.prefs(ctx).edit().putString("lists", lists.toString()).apply() // Bib has it already: nothing to send
            main.post { onChange?.invoke() }
        }
        BibLink.send("list seen $id")
    }

    /** Whole letters within the bytes Bib keeps, on one line. */
    fun cut(s: String, maxBytes: Int): String {
        val one = s.replace('\n', ' ')
        val out = StringBuilder()
        var bytes = 0
        var i = 0
        while (i < one.length) {
            val cp = one.codePointAt(i)
            val len = String(Character.toChars(cp)).toByteArray(Charsets.UTF_8).size
            if (bytes + len > maxBytes) break
            out.appendCodePoint(cp)
            bytes += len
            i += Character.charCount(cp)
        }
        return out.toString()
    }
}
