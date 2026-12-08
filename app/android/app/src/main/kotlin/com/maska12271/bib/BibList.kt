package com.maska12271.bib

import android.content.Context
import android.os.Handler
import android.os.Looper
import org.json.JSONArray
import org.json.JSONObject

/**
 * «Заметки» (Notes): up to thirty named notes, written here and shown on Bib, each a run of lines of four kinds: "check"
 * (a box, ticked here or on Bib), "bullet", "number", "text". These are the ones that count and go to Bib whole ("list
 * begin", then per note "list name <name>" and "list item <id> <state> <text>", state 0/1 a box, 2 text, 3 a bullet,
 * 4 numbered, "list end"; a line longer than a piece goes on in "list more <text>" lines). Ticks made on Bib come back
 * ("@A list_done <id>"); one made while the phone was away is asked for first ("list ticks"), and only then are the
 * notes sent (ui/todo.h). Kept as "lists": the lists before were notes of boxes.
 */
object BibList {
    const val MAX_NOTES = 30
    private const val MAX_LINES = 1000 // in all notes together: what Bib keeps
    const val MAX_CHARS = 5000 // a line, in letters: a note's (the editor keeps the whole note to it)
    private const val MAX_BYTES = 15000 // a line on Bib
    private const val POOL = 96 * 1024 // bytes of text Bib keeps in all (each line one more)
    private const val PIECE = 360 // bytes of a line's text in one line to Bib: Bluetooth's lines hold 399
    private val KINDS = setOf("check", "text", "bullet", "number")
    private val main = Handler(Looper.getMainLooper())
    var onChange: (() -> Unit)? = null

    /** [{name, items: [{id, text, done, kind}]}]; the one list of the version before becomes the first. */
    private fun load(ctx: Context): JSONArray {
        val p = BibLink.prefs(ctx)
        p.getString("lists", null)?.let { return JSONArray(it) }
        val old = JSONArray(p.getString("list", "[]"))
        if (old.length() == 0) return JSONArray()
        val first = JSONObject().put("name", tr("List", "Nimekiri", "Список")).put("items", old)
        return JSONArray().put(first)
    }

    private fun save(ctx: Context, lists: JSONArray) {
        BibLink.prefs(ctx).edit().putString("lists", lists.toString()).apply()
        main.post { onChange?.invoke() }
        send(ctx)
    }

    private fun JSONArray.objects() = (0 until length()).map { getJSONObject(it) }
    private fun JSONObject.kind() = optString("kind", "check").takeIf { it in KINDS } ?: "check"

    fun all(ctx: Context): List<Map<String, Any>> = load(ctx).objects().map { l ->
        mapOf("name" to l.getString("name"), "items" to l.getJSONArray("items").objects().map {
            mapOf("id" to it.getInt("id"), "text" to it.getString("text"), "done" to it.optBoolean("done"), "kind" to it.kind())
        })
    }

    private fun nextId(ctx: Context): Int { // one numbering for all notes: Bib's ticks name only the line
        val p = BibLink.prefs(ctx)
        val id = p.getInt("listNext", 1)
        p.edit().putInt("listNext", id + 1).apply()
        return id
    }

    private fun lines(lists: JSONArray, except: Int = -1) =
        lists.objects().filterIndexed { i, _ -> i != except }.sumOf { it.getJSONArray("items").length() }

    private fun bytes(lists: JSONArray, except: Int = -1) = lists.objects().filterIndexed { i, _ -> i != except }
        .sumOf { l -> l.getJSONArray("items").objects().sumOf { it.getString("text").toByteArray().size + 1 } }

    /** Up to [MAX_CHARS] letters, within [MAX_BYTES], on one line. */
    private fun clip(s: String): String {
        val one = s.replace('\n', ' ')
        val n = one.codePointCount(0, one.length)
        return cut(if (n > MAX_CHARS) one.substring(0, one.offsetByCodePoints(0, MAX_CHARS)) else one, MAX_BYTES)
    }

    /** A line's text in pieces of whole letters, none ending in a space (a line's end may lose it). */
    private fun pieces(text: String): List<String> {
        val out = mutableListOf<String>()
        var rest = text
        while (rest.isNotEmpty()) {
            var piece = cut(rest, PIECE)
            while (piece.length < rest.length && piece.length > 1 && piece.last().isWhitespace()) piece = piece.dropLast(1)
            out.add(piece)
            rest = rest.substring(piece.length)
        }
        return out.ifEmpty { listOf("") }
    }

    @Synchronized
    fun newList(ctx: Context) {
        val lists = load(ctx)
        if (lists.length() >= MAX_NOTES) return
        save(ctx, lists.put(JSONObject().put("name", "").put("items", JSONArray())))
    }

    @Synchronized
    fun deleteList(ctx: Context, list: Int) {
        val lists = load(ctx)
        if (list !in 0 until lists.length()) return
        lists.remove(list)
        save(ctx, lists)
    }

    /** A note as its editor has it now: its name and lines ([{id (0: new), text, done, kind}]). */
    @Synchronized
    fun setNote(ctx: Context, list: Int, name: String, items: List<Map<String, Any?>>) {
        val lists = load(ctx)
        if (list !in 0 until lists.length()) return
        val room = MAX_LINES - lines(lists, except = list)
        var pool = POOL - bytes(lists, except = list)
        val out = JSONArray()
        for (it in items.take(maxOf(room, 0))) {
            val kind = (it["kind"] as? String)?.takeIf { k -> k in KINDS } ?: "check"
            val text = clip(it["text"] as? String ?: "")
            pool -= text.toByteArray().size + 1
            if (pool < 0) break // what Bib can keep
            val id = (it["id"] as? Number)?.toInt()?.takeIf { i -> i > 0 } ?: nextId(ctx)
            out.put(JSONObject().put("id", id).put("text", text).put("done", kind == "check" && it["done"] == true).put("kind", kind))
        }
        val note = lists.getJSONObject(list)
        note.put("name", name.trim())
        note.put("items", out)
        save(ctx, lists)
    }

    private fun find(lists: JSONArray, id: Int): JSONObject? =
        lists.objects().flatMap { it.getJSONArray("items").objects() }.firstOrNull { it.getInt("id") == id }

    /** All the notes to Bib. */
    fun send(ctx: Context) {
        if (BibLink.state != "on") return
        BibLink.send("list begin")
        load(ctx).objects().forEach { l ->
            BibLink.send("list name ${cut(l.getString("name"), 79)}")
            l.getJSONArray("items").objects().forEach {
                val state = when (it.kind()) { "text" -> 2; "bullet" -> 3; "number" -> 4; else -> if (it.optBoolean("done")) 1 else 0 }
                val parts = pieces(cut(it.getString("text"), MAX_BYTES))
                BibLink.send("list item ${it.getInt("id")} $state ${parts[0]}")
                parts.drop(1).forEach { p -> BibLink.send("list more $p") }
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
