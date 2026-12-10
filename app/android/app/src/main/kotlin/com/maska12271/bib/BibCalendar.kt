package com.maska12271.bib

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.database.ContentObserver
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.provider.CalendarContract
import java.util.Calendar
import java.util.Locale
import java.util.TimeZone
import java.util.concurrent.Executors
import java.util.zip.CRC32

/**
 * «Календарь»: the phone's events for the month before, this one and the next, read from Android's calendar (READ_CALENDAR; every
 * account the phone syncs, Google's included), sent to Bib whole (ui/cal.h): "cal begin <from> <to>", "cal add <start>
 * <end> <allday> <rrggbb> <title>|<place>" per event, then "cal rem <minutes>..." for its reminders, "cal end", all times local seconds. The owner switches calendars
 * off in the app (prefs `calOff`). Bib answers "@A cal <crc32> <n>" for what he holds ("cal sum" asks), so the set goes
 * only when it differs: on connect, when the phone's calendar changes, and every 15 minutes while linked (the window
 * moves on with the months; Bib's status lines wake this, a timer would stand still while the phone sleeps).
 */
object BibCalendar {
    const val MAX = 400 // ui/cal.h CAL_MAX
    private val io = Executors.newSingleThreadExecutor()
    private val main = Handler(Looper.getMainLooper())
    private const val EVERY_MS = 15 * 60 * 1000L
    @Volatile private var bibSum: String? = null // "<crc> <n>" Bib holds; null: not heard (an older Bib never answers)
    @Volatile private var builtAt = -EVERY_MS
    @Volatile private var sent: String? = null // what was last sent, and when: never the same twice in a row unasked
    @Volatile private var sentAt = 0L
    @Volatile private var reminds = false // Bib shows reminders himself (his answer says "r"; an older one does not)
    @Volatile private var due: List<Pair<Long, String>> = emptyList() // when (phone's ms) and the name of each he shows
    private var observer: ContentObserver? = null

    fun granted(ctx: Context) = ctx.checkSelfPermission(Manifest.permission.READ_CALENDAR) == PackageManager.PERMISSION_GRANTED

    private fun off(ctx: Context): Set<String> = BibLink.prefs(ctx).getStringSet("calOff", emptySet()) ?: emptySet()

    /** The phone's calendars the owner can see: [{id, name, account, color, on}]. */
    fun calendars(ctx: Context): List<Map<String, Any>> {
        if (!granted(ctx)) return emptyList()
        val off = off(ctx)
        val out = mutableListOf<Map<String, Any>>()
        try {
            ctx.contentResolver.query(
                CalendarContract.Calendars.CONTENT_URI,
                arrayOf(CalendarContract.Calendars._ID, CalendarContract.Calendars.CALENDAR_DISPLAY_NAME,
                    CalendarContract.Calendars.ACCOUNT_NAME, CalendarContract.Calendars.CALENDAR_COLOR),
                "${CalendarContract.Calendars.VISIBLE} = 1", null, CalendarContract.Calendars.ACCOUNT_NAME,
            )?.use { c ->
                while (c.moveToNext()) {
                    val id = c.getLong(0).toString()
                    out.add(mapOf("id" to id, "name" to (c.getString(1) ?: ""), "account" to (c.getString(2) ?: ""),
                        "color" to (c.getInt(3) and 0xFFFFFF), "on" to (id !in off)))
                }
            }
        } catch (_: SecurityException) {}
        return out
    }

    fun setOn(ctx: Context, id: String, on: Boolean) {
        val now = off(ctx).toMutableSet()
        if (on) now.remove(id) else now.add(id)
        BibLink.prefs(ctx).edit().putStringSet("calOff", now).apply()
        sync(ctx)
    }

    private fun local(ms: Long) = (ms + TimeZone.getDefault().getOffset(ms)) / 1000

    /** One line of at most max bytes; a longer one ends in dots. */
    private fun clean(s: String?, max: Int): String {
        val one = (s ?: "").replace('|', '/').replace('\r', ' ').trim()
        return if (one.toByteArray(Charsets.UTF_8).size <= max) BibList.cut(one, max) else BibList.cut(one, max - 3) + "..."
    }

    /** A local midnight (as local() counts) back as the phone's ms. */
    private fun unlocal(s: Long): Long = Calendar.getInstance().run {
        val u = Calendar.getInstance(TimeZone.getTimeZone("UTC")).apply { timeInMillis = s * 1000 }
        clear()
        set(u.get(Calendar.YEAR), u.get(Calendar.MONTH), u.get(Calendar.DAY_OF_MONTH), 0, 0, 0)
        timeInMillis
    }

    /** Each event's reminders, minutes before it starts: the ones the phone itself shows (not emails). */
    private fun reminders(ctx: Context): Map<Long, List<Int>> {
        if (!reminds) return emptyMap()
        val out = mutableMapOf<Long, MutableSet<Int>>()
        ctx.contentResolver.query(
            CalendarContract.Reminders.CONTENT_URI,
            arrayOf(CalendarContract.Reminders.EVENT_ID, CalendarContract.Reminders.MINUTES, CalendarContract.Reminders.METHOD),
            null, null, null,
        )?.use { q ->
            while (q.moveToNext()) {
                val how = q.getInt(2)
                if (how != CalendarContract.Reminders.METHOD_ALERT && how != CalendarContract.Reminders.METHOD_DEFAULT) continue
                val min = q.getInt(1).let { if (it == CalendarContract.Reminders.MINUTES_DEFAULT) 10 else it }
                out.getOrPut(q.getLong(0)) { mutableSetOf() }.add(min)
            }
        }
        return out.mapValues { it.value.sorted().take(5) } // ui/cal.h CAL_REMS
    }

    /** A calendar app's notification of a reminder Bib shows himself now: it is not sent as well. */
    fun shown(pkg: String, title: String): Boolean {
        if (!reminds || "calendar" !in pkg) return false
        val now = System.currentTimeMillis()
        return due.any { (at, name) -> name.isNotEmpty() && name == title.trim() && now - at in -120_000L..300_000L }
    }

    /** The lines of the set, without "cal ". */
    private fun lines(ctx: Context): List<String> {
        val c = Calendar.getInstance()
        c.set(Calendar.DAY_OF_MONTH, 1); c.set(Calendar.HOUR_OF_DAY, 0); c.set(Calendar.MINUTE, 0)
        c.set(Calendar.SECOND, 0); c.set(Calendar.MILLISECOND, 0)
        c.add(Calendar.MONTH, -1)
        val fromMs = c.timeInMillis
        c.add(Calendar.MONTH, 3)
        val toMs = c.timeInMillis
        var from = local(fromMs)
        var to = local(toMs)
        val off = off(ctx)
        data class Ev(val start: Long, val end: Long, val allDay: Boolean, val color: Int, val title: String, val place: String,
            val rems: List<Int>, val startMs: Long, val name: String)
        val rems = reminders(ctx)
        val evs = mutableListOf<Ev>()
        val uri = CalendarContract.Instances.CONTENT_URI.buildUpon().appendPath(fromMs.toString()).appendPath(toMs.toString()).build()
        try {
            ctx.contentResolver.query(
                uri,
                arrayOf(CalendarContract.Instances.BEGIN, CalendarContract.Instances.END, CalendarContract.Instances.ALL_DAY,
                    CalendarContract.Instances.DISPLAY_COLOR, CalendarContract.Instances.TITLE, CalendarContract.Instances.EVENT_LOCATION,
                    CalendarContract.Instances.CALENDAR_ID, CalendarContract.Instances.SELF_ATTENDEE_STATUS, CalendarContract.Instances.EVENT_ID),
                "${CalendarContract.Instances.VISIBLE} = 1", null, "${CalendarContract.Instances.BEGIN} ASC",
            )?.use { q ->
                while (q.moveToNext()) {
                    if (q.getLong(6).toString() in off) continue
                    if (q.getInt(7) == CalendarContract.Attendees.ATTENDEE_STATUS_DECLINED) continue
                    val allDay = q.getInt(2) != 0
                    // an all-day one is stored at UTC midnights: as local seconds those are its own days' midnights
                    val start = if (allDay) q.getLong(0) / 1000 else local(q.getLong(0))
                    val end = if (allDay) q.getLong(1) / 1000 else local(q.getLong(1))
                    val title = clean(q.getString(4), 128).ifEmpty { tr("(no title)", "(pealkirjata)", "(без названия)") }
                    evs.add(Ev(start, end, allDay, q.getInt(3) and 0xFFFFFF, title, clean(q.getString(5), 96),
                        rems[q.getLong(8)].orEmpty(), if (allDay) unlocal(start) else q.getLong(0), q.getString(4)?.trim().orEmpty()))
                }
            }
        } catch (_: SecurityException) {
            return emptyList()
        }
        evs.sortWith(compareBy({ it.start }, { if (it.allDay) 0 else 1 }))
        var kept: List<Ev> = evs
        if (kept.size > MAX) { // too many: the oldest days go first, as far as yesterday...
            val today = local(System.currentTimeMillis()).let { it - Math.floorMod(it, 86400L) }
            kept.filter { it.end <= today }.take(kept.size - MAX).lastOrNull()?.let { last ->
                from = (last.start - Math.floorMod(last.start, 86400L) + 86400).coerceIn(from, today)
                kept = kept.filter { it.end > from }
            }
        }
        if (kept.size > MAX) { // ...then the last ones: the set ends at the day the first one left out begins
            val over = kept[MAX].start
            to = maxOf(from + 86400, over - Math.floorMod(over, 86400L))
            kept = kept.filter { it.start < to }.take(MAX)
        }
        due = kept.flatMap { e -> e.rems.map { (e.startMs - it * 60000L) to e.name } }
        return listOf("begin $from $to") + kept.flatMap {
            listOf("add ${it.start} ${it.end} ${if (it.allDay) 1 else 0} ${String.format(Locale.ROOT, "%06x", it.color)} ${it.title}|${it.place}") +
                (if (it.rems.isEmpty()) emptyList() else listOf("rem " + it.rems.joinToString(" ")))
        } + "end"
    }

    private fun sumOf(lines: List<String>): String {
        val crc = CRC32()
        lines.forEach { crc.update((it + "\n").toByteArray(Charsets.UTF_8)) }
        return String.format(Locale.ROOT, "%08x %d", crc.value, lines.count { it.startsWith("add ") })
    }

    /** Builds the set and sends it if Bib holds another one. */
    fun sync(ctx: Context) {
        val app = ctx.applicationContext
        if (BibLink.state != "on" || !granted(app) || bibSum == null) return
        builtAt = SystemClock.elapsedRealtime()
        io.execute {
            val l = lines(app)
            if (l.isEmpty()) return@execute
            val want = sumOf(l)
            if (want == bibSum) return@execute
            if (want == sent && SystemClock.elapsedRealtime() - sentAt < EVERY_MS) return@execute // he took it otherwise: not again and again
            sent = want; sentAt = SystemClock.elapsedRealtime()
            l.forEach { BibLink.send("cal $it") }
        }
    }

    /** Connected: what does Bib hold? His answer starts the rest. */
    fun connected(ctx: Context) {
        bibSum = null
        watch(ctx.applicationContext)
        if (granted(ctx)) BibLink.send("cal sum")
    }

    /** "@A cal <crc> <n> [r]": what Bib holds now; r: he shows reminders. */
    fun fromBib(ctx: Context, crc: String, n: String, reminds: Boolean) {
        this.reminds = reminds
        bibSum = "$crc $n"
        sync(ctx)
    }

    /** Bib's status lines: a set older than 15 minutes is built again (it goes only if it changed). */
    fun tick(ctx: Context) {
        if (SystemClock.elapsedRealtime() - builtAt > EVERY_MS) sync(ctx)
    }

    /** Asked for the permission just now: the first set. */
    fun permitted(ctx: Context) {
        if (granted(ctx) && BibLink.state == "on" && bibSum == null) BibLink.send("cal sum") else sync(ctx)
    }

    private fun watch(ctx: Context) {
        if (observer != null || !granted(ctx)) return
        val o = object : ContentObserver(main) {
            override fun onChange(selfChange: Boolean) { // changes come in bursts while an account syncs
                main.removeCallbacksAndMessages(this)
                main.postAtTime({ sync(ctx) }, this, SystemClock.uptimeMillis() + 3000)
            }
        }
        try {
            ctx.contentResolver.registerContentObserver(CalendarContract.CONTENT_URI, true, o)
            observer = o
        } catch (_: SecurityException) {}
    }
}
