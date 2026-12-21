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
import android.telecom.CallAudioState
import android.telecom.DisconnectCause
import android.telecom.InCallService

/**
 * Phone calls on Bib: who is calling, answer, decline. Android tells a wearable's companion app about calls: the owner
 * agrees once, in Android's own window (MainActivity.askCalls), and from then on Telecom binds this service while there
 * is a call. The call's sound is closed to apps, so a call answered on Bib goes on the phone's loudspeaker, and Bib's
 * "to phone" button takes it to the earpiece. Only calls answered on Bib stay on his screen; calls in other apps
 * (WhatsApp, Telegram) are not told here.
 * To Bib: "call ring <uid> name|number", "call talk <uid> <s> name", "call over <missed 0|1>"; from him: "@A call_answer",
 * "call_decline", "call_end", "call_phone", "call_mute" and the uid.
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
        var answered = false // on Bib
        var loud = false     // its loudspeaker was seen to
        var done = false     // nothing of it on Bib any more: declined, hung up, gone to the phone
    }

    private val entries = ArrayList<Entry>()
    private var shown: String? = null // what Bib was told last, without the seconds; null nothing
    private var shownEntry: Entry? = null

    private val callback = object : Call.Callback() {
        override fun onStateChanged(call: Call, state: Int) {
            entries.find { it.call == call }?.let { if (state == Call.STATE_ACTIVE && it.answered) loud(it) }
            tell()
        }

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
        val e = if (!on) null else entries.find { ringing(it) } ?: entries.find { talking(it) }
        val who = e?.let { BibNotifications.clean(name(it.call), 47) } ?: ""
        val line = when {
            e == null -> null
            ringing(e) -> "call ring ${e.uid} $who|${BibNotifications.clean(number(e.call).takeIf { it != who } ?: "", 23)}"
            else -> "call talk ${e.uid} $who"
        }
        if (entries.none { it.call.details.state == Call.STATE_RINGING }) unhush()
        if (line == shown) return
        val was = shownEntry
        shown = line
        shownEntry = e
        if (e == null) {
            val missed = on && was != null && !was.answered && !was.done && was.call.details.disconnectCause?.code == DisconnectCause.MISSED
            BibLink.send("call over ${if (missed) 1 else 0}")
        } else if (ringing(e)) BibLink.send(line!!)
        else BibLink.send("call talk ${e.uid} ${seconds(e.call)} $who")
    }

    private fun ringing(e: Entry) = !e.done && !e.answered && e.call.details.state == Call.STATE_RINGING

    private fun talking(e: Entry) = !e.done && e.answered &&
        (e.call.details.state == Call.STATE_ACTIVE || e.call.details.state == Call.STATE_HOLDING)

    private fun number(c: Call): String = c.details.handle?.schemeSpecificPart.orEmpty()

    private fun name(c: Call): String = listOf(c.details.contactDisplayName, c.details.callerDisplayName, number(c))
        .firstOrNull { !it.isNullOrBlank() } ?: tr("Unknown", "Tundmatu", "Неизвестный")

    private fun seconds(c: Call): Long = c.details.connectTimeMillis.let { if (it > 0) (System.currentTimeMillis() - it) / 1000 else 0L }.coerceAtLeast(0L)

    /** Answered on Bib: on the loudspeaker, unless headphones have it. Once, so the owner may switch it back. */
    @Suppress("DEPRECATION")
    private fun loud(e: Entry) {
        if (e.loud) return
        e.loud = true
        main.postDelayed({ // Android settles the sound just after the answer, and would undo it
            if (!e.done && callAudioState?.route == CallAudioState.ROUTE_EARPIECE) setAudioRoute(CallAudioState.ROUTE_SPEAKER)
        }, 500)
    }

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

    @Suppress("DEPRECATION")
    private fun act(what: String, uid: Long) {
        val e = entries.find { it.uid == uid } ?: return
        val ringing = e.call.details.state == Call.STATE_RINGING
        when (what) {
            "call_answer" -> if (ringing) { e.answered = true; e.call.answer(0) }
            "call_decline" -> if (ringing) { e.done = true; e.call.reject(false, null) }
            "call_end" -> { e.done = true; e.call.disconnect() }
            "call_mute" -> if (ringing && BibLink.input != 1) hush()
            "call_phone" -> { e.done = true; setAudioRoute(CallAudioState.ROUTE_WIRED_OR_EARPIECE) }
        }
        tell()
    }
}
