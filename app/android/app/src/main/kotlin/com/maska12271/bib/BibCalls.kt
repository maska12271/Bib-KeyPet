package com.maska12271.bib

import android.annotation.TargetApi
import android.companion.CompanionDeviceManager
import android.content.Context
import android.content.pm.PackageManager
import android.media.AudioManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.telecom.Call
import android.telecom.DisconnectCause
import android.telecom.InCallService

/**
 * Phone calls on Bib, as on a watch: who is calling, silence it, decline it. Android tells a wearable's companion app about calls: the owner
 * agrees once, in Android's own window (MainActivity.askCalls), and from then on Telecom binds this service while there
 * is a call. It is answered on the phone: the call's sound is closed to apps, and Bib cannot carry it. Calls in other
 * apps (WhatsApp, Telegram) are not told here.
 * To Bib: "call ring <uid> name|number", "call over <missed 0|1>"; from him: "@A call_decline", "call_mute" and the uid.
 * Silencing: Bib also presses its volume-down key, and Android silences a ringing phone on a volume key, but only if it
 * listens to Bib's keys («Ввод» in the Bluetooth settings, `BibLink.input`). Otherwise the phone is put on vibrate while it
 * rings (an app may not silence the ringer itself), and back once it stops; prefs `hushed` remembers it across a crash.
 */
@TargetApi(31)
class BibCalls : InCallService() {
    companion object {
        private var instance: BibCalls? = null
        private val main = Handler(Looper.getMainLooper())

        fun possible(ctx: Context) =
            Build.VERSION.SDK_INT >= 31 && ctx.packageManager.hasSystemFeature(PackageManager.FEATURE_COMPANION_DEVICE_SETUP)

        /** Whether the owner has agreed in Android's window (and not taken it back in Android's settings). */
        @Suppress("DEPRECATION")
        fun allowed(ctx: Context) = possible(ctx) &&
            ctx.getSystemService(CompanionDeviceManager::class.java)?.associations?.isNotEmpty() == true

        fun on(ctx: Context) = BibLink.prefs(ctx).getBoolean("calls", false) && allowed(ctx)

        fun setOn(ctx: Context, on: Boolean) {
            BibLink.prefs(ctx).edit().putBoolean("calls", on).apply()
            main.post { instance?.tell() }
        }

        /** Bib is back on the link: what is going on now. */
        fun connected() {
            main.post { instance?.let { it.shown = null; it.tell() } }
        }

        fun onBib(what: String, uid: Long) {
            main.post { instance?.act(what, uid) }
        }
    }

    private class Entry(val uid: Long, val call: Call) {
        var done = false // declined on Bib
    }

    private val entries = ArrayList<Entry>()
    private var shown: String? = null // what Bib was told last; null nothing
    private var shownEntry: Entry? = null

    private val callback = object : Call.Callback() {
        override fun onStateChanged(call: Call, state: Int) = tell()

        override fun onDetailsChanged(call: Call, details: Call.Details) = tell() // the name is looked up a little later
    }

    override fun onCreate() {
        super.onCreate()
        instance = this
        unhush() // left on vibrate by a process that died while a call rang
    }

    override fun onDestroy() {
        if (instance === this) instance = null
        entries.clear()
        tell()
        super.onDestroy()
    }

    override fun onCallAdded(call: Call) {
        // by the clock, so that a new process does not give a new call an old one's number
        entries.add(Entry((System.currentTimeMillis() / 100) and 0x7fffffffL, call))
        call.registerCallback(callback, main)
        tell()
    }

    override fun onCallRemoved(call: Call) {
        call.unregisterCallback(callback)
        tell() // while it is still known: missed, or not
        entries.removeAll { it.call == call }
    }

    private fun tell() {
        val on = on(this)
        val e = if (!on) null else entries.find { ringing(it) }
        val line = e?.let {
            val who = BibNotifications.clean(name(it.call), 47)
            "call ring ${it.uid} $who|${BibNotifications.clean(number(it.call).takeIf { n -> n != who } ?: "", 23)}"
        }
        if (entries.none { it.call.details.state == Call.STATE_RINGING }) unhush()
        if (line == shown) return
        val was = shownEntry
        shown = line
        shownEntry = e
        if (line == null) {
            val missed = on && was != null && !was.done && was.call.details.disconnectCause?.code == DisconnectCause.MISSED
            BibLink.send("call over ${if (missed) 1 else 0}")
        } else BibLink.send(line)
    }

    private fun ringing(e: Entry) = !e.done && e.call.details.state == Call.STATE_RINGING

    private fun number(c: Call): String = c.details.handle?.schemeSpecificPart.orEmpty()

    private fun name(c: Call): String = listOf(c.details.contactDisplayName, c.details.callerDisplayName, number(c))
        .firstOrNull { !it.isNullOrBlank() } ?: tr("Unknown", "Tundmatu", "Неизвестный")

    private fun audio() = getSystemService(AudioManager::class.java)

    /** The ringtone off: vibrate while it rings. Only from the sound on: never touches silent, nor Do Not Disturb. */
    private fun hush() {
        val a = audio() ?: return
        if (a.ringerMode != AudioManager.RINGER_MODE_NORMAL) return
        try {
            a.ringerMode = AudioManager.RINGER_MODE_VIBRATE
            BibLink.prefs(this).edit().putBoolean("hushed", true).apply()
        } catch (_: SecurityException) {}
    }

    private fun unhush() {
        val p = BibLink.prefs(this)
        if (!p.getBoolean("hushed", false)) return
        p.edit().putBoolean("hushed", false).apply()
        val a = audio() ?: return
        try { if (a.ringerMode == AudioManager.RINGER_MODE_VIBRATE) a.ringerMode = AudioManager.RINGER_MODE_NORMAL } catch (_: SecurityException) {}
    }

    private fun act(what: String, uid: Long) {
        val e = entries.find { it.uid == uid } ?: return
        val ringing = e.call.details.state == Call.STATE_RINGING
        when (what) {
            "call_decline" -> if (ringing) { e.done = true; e.call.reject(false, null) }
            "call_mute" -> if (ringing && BibLink.input != 1) hush()
        }
        tell()
    }
}
