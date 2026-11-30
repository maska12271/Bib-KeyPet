package com.maska12271.pip

import android.app.Notification
import android.content.Context
import android.content.Intent
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * The phone's notifications to Pip: Android has nothing like the iPhone's ANCS for accessories, so the app reads
 * them (with the owner's leave: Settings -> notification access) and sends each as a "note" line. Gone here, gone on
 * Pip; marked read on Pip ("@A note_dismiss"), cleared here. Ongoing ones (music, downloads, navigation) and group
 * summaries are left out. Pip's own privacy setting still decides what its screen shows.
 */
class PipNotifications : NotificationListenerService() {
    companion object {
        private var instance: PipNotifications? = null

        fun forwarding(svc: NotificationListenerService) = PipLink.prefs(svc).getBoolean("forward", true)

        /** Everything already in the shade, quietly (no banner): when the link comes up. */
        fun sendAll() {
            val s = instance ?: return
            if (!forwarding(s) || PipLink.state != "on") return
            try {
                s.activeNotifications?.sortedBy { it.postTime }?.forEach { s.forward(it, true) }
            } catch (_: SecurityException) {}
        }

        fun dismiss(uid: Long) {
            val s = instance ?: return
            val key = PipLink.keyByUid[uid] ?: return
            try { s.cancelNotification(key) } catch (_: SecurityException) {}
        }

        fun uid(sbn: StatusBarNotification): Long = sbn.key.hashCode().toLong() and 0xffffffffL

        // ---- which apps: all, but the ones switched off ("muted"); "seen" are those that have notified ----
        private fun set(ctx: Context, key: String): Set<String> = PipLink.prefs(ctx).getStringSet(key, null) ?: emptySet()

        fun muted(ctx: Context): Set<String> = set(ctx, "muted")

        private fun saw(ctx: Context, pkg: String) {
            val seen = set(ctx, "seen")
            if (pkg !in seen) PipLink.prefs(ctx).edit().putStringSet("seen", seen + pkg).apply()
        }

        /** Off: its notifications leave Pip too. On again: what is in the shade comes back, quietly. */
        fun setMuted(ctx: Context, pkg: String, off: Boolean) {
            val now = muted(ctx)
            PipLink.prefs(ctx).edit().putStringSet("muted", if (off) now + pkg else now - pkg).apply()
            if (!off) { sendAll(); return }
            try {
                instance?.activeNotifications?.filter { it.packageName == pkg }?.forEach {
                    if (PipLink.keyByUid.remove(uid(it)) != null) PipLink.send("notegone ${uid(it)}")
                }
            } catch (_: SecurityException) {}
        }

        /** Every app to choose from: [{pkg, name, on, seen}], the ones that have notified first. Not on the main thread. */
        fun apps(ctx: Context): List<Map<String, Any>> {
            val pm = ctx.packageManager
            val launchable = pm.queryIntentActivities(Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER), 0)
                .map { it.activityInfo.packageName }
            val active = try { instance?.activeNotifications?.map { it.packageName } } catch (_: SecurityException) { null }
            val seen = set(ctx, "seen") + (active ?: emptyList())
            val off = muted(ctx)
            return (launchable + seen + off).distinct().filter { it != ctx.packageName }.map { pkg ->
                mapOf("pkg" to pkg, "name" to label(ctx, pkg), "on" to (pkg !in off), "seen" to (pkg in seen))
            }.sortedWith(compareBy({ it["seen"] != true }, { (it["name"] as String).lowercase() }))
        }

        private fun label(ctx: Context, pkg: String): String = try {
            ctx.packageManager.getApplicationLabel(ctx.packageManager.getApplicationInfo(pkg, 0)).toString()
        } catch (_: Exception) {
            pkg
        }
    }

    override fun onListenerConnected() {
        instance = this
        PipMedia.start(this) // the phone's media sessions need this access too
        sendAll()
    }

    override fun onListenerDisconnected() {
        if (instance === this) instance = null
        PipMedia.stop()
    }

    override fun onNotificationPosted(sbn: StatusBarNotification) {
        if (forwarding(this) && PipLink.state == "on") forward(sbn, false)
    }

    override fun onNotificationRemoved(sbn: StatusBarNotification) {
        val uid = uid(sbn)
        if (PipLink.keyByUid.remove(uid) != null) PipLink.send("notegone $uid")
    }

    fun forward(sbn: StatusBarNotification, quiet: Boolean) {
        if (sbn.packageName == packageName) return
        val n = sbn.notification
        if (n.flags and Notification.FLAG_ONGOING_EVENT != 0 || n.flags and Notification.FLAG_GROUP_SUMMARY != 0) return
        saw(this, sbn.packageName)
        if (sbn.packageName in muted(this)) return
        val ex = n.extras
        val title = ex.getCharSequence(Notification.EXTRA_TITLE)?.toString().orEmpty()
        val text = (ex.getCharSequence(Notification.EXTRA_BIG_TEXT) ?: ex.getCharSequence(Notification.EXTRA_TEXT))?.toString().orEmpty()
        if (title.isBlank() && text.isBlank()) return
        val app = label(this, sbn.packageName)
        val uid = uid(sbn)
        PipLink.keyByUid[uid] = sbn.key
        val at = SimpleDateFormat("HH:mm", Locale.US).format(Date(sbn.postTime))
        // Pip keeps 23 bytes of the app's name, 47 of the title; the whole line must stay under its 400
        PipLink.send("note $uid $at ${if (quiet) 1 else 0} ${clean(app, 23)}|${clean(title, 47)}|${clean(text, 280)}")
    }

    /** One line, no field separators, cut to whole characters within the bytes Pip keeps. */
    private fun clean(s: String, maxBytes: Int): String {
        val one = s.replace('|', '/').replace('\n', ' ').replace('\r', ' ').trim()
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
