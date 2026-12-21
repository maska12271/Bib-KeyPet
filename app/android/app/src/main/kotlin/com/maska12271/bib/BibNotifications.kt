package com.maska12271.bib

import android.app.KeyguardManager
import android.app.Notification
import android.content.Context
import android.content.Intent
import android.content.pm.ApplicationInfo
import android.graphics.Bitmap
import android.graphics.Canvas
import android.os.PowerManager
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification
import java.io.ByteArrayOutputStream
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * The phone's notifications to Bib: Android has nothing like the iPhone's ANCS for accessories, so the app reads
 * them (with the owner's leave: Settings -> notification access) and sends each as a "note" line. Gone here, gone on
 * Bib; marked read on Bib ("@A note_dismiss"), cleared here. Ongoing ones (music, downloads, navigation) and group
 * summaries are left out. Bib's own privacy setting still decides what its screen shows. "when" 1: only while the phone
 * is put away (locked, or its screen off), so what you are reading on the phone does not buzz on Bib too.
 */
class BibNotifications : NotificationListenerService() {
    companion object {
        private var instance: BibNotifications? = null

        fun forwarding(svc: NotificationListenerService) = BibLink.prefs(svc).getBoolean("forward", true)

        /** 0 always, 1 only while the phone is put away */
        fun whenSent(ctx: Context) = BibLink.prefs(ctx).getInt("when", 0)

        /** Locked (a notification may light the lock screen: still locked), or the screen off with no lock at all. */
        private fun putAway(ctx: Context): Boolean {
            val lock = ctx.getSystemService(KeyguardManager::class.java)
            val power = ctx.getSystemService(PowerManager::class.java)
            return lock?.isKeyguardLocked == true || power?.isInteractive == false
        }

        /** Everything already in the shade, quietly (no banner): when the link comes up. */
        fun sendAll() {
            val s = instance ?: return
            if (!forwarding(s) || BibLink.state != "on") return
            try {
                s.activeNotifications?.sortedBy { it.postTime }?.forEach { s.forward(it, true) }
            } catch (_: SecurityException) {}
        }

        fun dismiss(uid: Long) {
            val s = instance ?: return
            val key = BibLink.keyByUid[uid] ?: return
            try { s.cancelNotification(key) } catch (_: SecurityException) {}
        }

        fun uid(sbn: StatusBarNotification): Long = sbn.key.hashCode().toLong() and 0xffffffffL

        // ---- which apps: all, but the ones switched off ("muted"); "seen" are those that have notified ----
        private fun set(ctx: Context, key: String): Set<String> = BibLink.prefs(ctx).getStringSet(key, null) ?: emptySet()

        fun muted(ctx: Context): Set<String> = set(ctx, "muted")

        private fun saw(ctx: Context, pkg: String) {
            val seen = set(ctx, "seen")
            if (pkg !in seen) BibLink.prefs(ctx).edit().putStringSet("seen", seen + pkg).apply()
        }

        /** Off: its notifications leave Bib too. On again: what is in the shade comes back, quietly. */
        fun setMuted(ctx: Context, pkg: String, off: Boolean) {
            val now = muted(ctx)
            BibLink.prefs(ctx).edit().putStringSet("muted", if (off) now + pkg else now - pkg).apply()
            if (!off) { sendAll(); return }
            try {
                instance?.activeNotifications?.filter { it.packageName == pkg }?.forEach {
                    if (BibLink.keyByUid.remove(uid(it)) != null) BibLink.send("notegone ${uid(it)}")
                }
            } catch (_: SecurityException) {}
        }

        /** Every app to choose from: [{pkg, name, on, seen, category, icon}], the ones that have notified first. Not on
         *  the main thread. */
        fun apps(ctx: Context): List<Map<String, Any>> {
            val pm = ctx.packageManager
            val launchable = pm.queryIntentActivities(Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER), 0)
                .map { it.activityInfo.packageName }
            val active = try { instance?.activeNotifications?.map { it.packageName } } catch (_: SecurityException) { null }
            val seen = set(ctx, "seen") + (active ?: emptyList())
            val off = muted(ctx)
            return (launchable + seen + off).distinct().filter { it != ctx.packageName }.map { pkg ->
                val app = mutableMapOf<String, Any>("pkg" to pkg, "name" to label(ctx, pkg), "on" to (pkg !in off),
                    "seen" to (pkg in seen), "category" to category(ctx, pkg))
                icon(ctx, pkg)?.let { app["icon"] = it }
                app
            }.sortedWith(compareBy({ it["seen"] != true }, { (it["name"] as String).lowercase() }))
        }

        // ---- the picker's groups. Many apps do not say what they are, and some say it loosely: the common ones are told
        // by a word in their package name first (a whole part of it for the short, ambiguous words), then Android's own
        private val words = listOf(
            "Общение" to listOf("whatsapp", "telegram", "securesms", "viber", "discord", "orca", "messaging", "messenger",
                "=mms", "dialer", "incallui", "telecom", "contacts", "skype", "=tencent", "=gm", "mail", "outlook"),
            "Соцсети" to listOf("instagram", "facebook", "twitter", "musically", "=trill", "snapchat", "reddit", "vkontakte",
                "linkedin", "pinterest", "=barcelona", "bereal", "tumblr"),
            "Деньги" to listOf("bank", "wallet", "paypal", "revolut", "transferwise", "=lhv", "=seb", "swedbank", "smartid",
                "smart_id", "sber", "tinkoff", "binance", "walletnfcrel"),
            "Покупки и доставка" to listOf("=mshop", "shopping", "=eats", "aliexpress", "alibaba", "ebay", "einnovation", "zzkko",
                "wolt", "glovo", "delivery", "=ozon", "wildberries", "=olx", "vinted", "omniva", "dpd", "smartpost"),
            "Работа и учёба" to listOf("slack", "teams", "zoom", "meetings", "calendar", "=docs", "notion", "trello",
                "classroom", "office", "jira", "keep", "duolingo", "github"),
            "Музыка и видео" to listOf("spotify", "youtube", "netflix", "music", "video", "soundcloud", "deezer", "twitch",
                "podcast"),
            "Карты и поездки" to listOf("maps", "waze", "=ubercab", "mtakso", "taxi", "booking", "airbnb", "ryanair", "airline",
                "transport"),
        )

        private fun category(ctx: Context, pkg: String): String {
            val own = try { ctx.packageManager.getApplicationInfo(pkg, 0).category } catch (_: Exception) { -1 }
            if (own == ApplicationInfo.CATEGORY_GAME) return "Игры"
            val parts = pkg.lowercase().split('.')
            words.firstOrNull { (_, list) ->
                list.any { w -> if (w.startsWith("=")) w.drop(1) in parts else parts.any { w in it } }
            }?.let { return it.first }
            return when (own) {
                ApplicationInfo.CATEGORY_SOCIAL -> "Соцсети"
                ApplicationInfo.CATEGORY_AUDIO, ApplicationInfo.CATEGORY_VIDEO -> "Музыка и видео"
                ApplicationInfo.CATEGORY_MAPS -> "Карты и поездки"
                ApplicationInfo.CATEGORY_PRODUCTIVITY -> "Работа и учёба"
                else -> "Другое"
            }
        }

        private const val ICON_PX = 96

        private fun icon(ctx: Context, pkg: String): ByteArray? = try {
            val d = ctx.packageManager.getApplicationIcon(pkg)
            val b = Bitmap.createBitmap(ICON_PX, ICON_PX, Bitmap.Config.ARGB_8888)
            d.setBounds(0, 0, ICON_PX, ICON_PX)
            d.draw(Canvas(b))
            val out = ByteArrayOutputStream()
            b.compress(Bitmap.CompressFormat.PNG, 100, out)
            b.recycle()
            out.toByteArray()
        } catch (_: Exception) {
            null
        }

        private fun label(ctx: Context, pkg: String): String = try {
            ctx.packageManager.getApplicationLabel(ctx.packageManager.getApplicationInfo(pkg, 0)).toString()
        } catch (_: Exception) {
            pkg
        }

        /** One line, no field separators, cut to whole characters within the bytes Bib keeps. */
        fun clean(s: String, maxBytes: Int): String {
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

    override fun onListenerConnected() {
        instance = this
        BibMedia.start(this) // the phone's media sessions need this access too
        sendAll()
    }

    override fun onListenerDisconnected() {
        if (instance === this) instance = null
        BibMedia.stop()
    }

    override fun onNotificationPosted(sbn: StatusBarNotification) {
        if (forwarding(this) && BibLink.state == "on") forward(sbn, false)
    }

    override fun onNotificationRemoved(sbn: StatusBarNotification) {
        val uid = uid(sbn)
        if (BibLink.keyByUid.remove(uid) != null) BibLink.send("notegone $uid")
    }

    fun forward(sbn: StatusBarNotification, quiet: Boolean) {
        if (sbn.packageName == packageName) return
        val n = sbn.notification
        if (n.flags and Notification.FLAG_ONGOING_EVENT != 0 || n.flags and Notification.FLAG_GROUP_SUMMARY != 0) return
        saw(this, sbn.packageName)
        if (sbn.packageName in muted(this)) return
        if (!quiet && whenSent(this) == 1 && !putAway(this)) return // in your hand: you see it there
        if (BibLink.privacy == 2) return // off on Bib: their words do not leave the phone
        val ex = n.extras
        val title = ex.getCharSequence(Notification.EXTRA_TITLE)?.toString().orEmpty()
        val text = (ex.getCharSequence(Notification.EXTRA_BIG_TEXT) ?: ex.getCharSequence(Notification.EXTRA_TEXT))?.toString().orEmpty()
        if (title.isBlank() && text.isBlank()) return
        if (BibCalendar.shown(sbn.packageName, title)) return // Bib's own card says it
        val app = label(this, sbn.packageName)
        val uid = uid(sbn)
        BibLink.keyByUid[uid] = sbn.key
        val at = SimpleDateFormat("HH:mm", Locale.US).format(Date(sbn.postTime))
        // Bib keeps 23 bytes of the app's name, 47 of the title; the whole line must stay under its 400
        BibLink.send("note $uid $at ${if (quiet) 1 else 0} ${clean(app, 23)}|${clean(title, 47)}|${clean(text, 280)}")
    }
}
