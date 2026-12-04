package com.maska12271.bib

import android.content.ComponentName
import android.content.Context
import android.database.ContentObserver
import android.media.AudioManager
import android.media.MediaMetadata
import android.media.session.MediaController
import android.media.session.MediaSessionManager
import android.media.session.PlaybackState
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.provider.Settings
import android.util.Log

/**
 * What plays on the phone, for Bib's music screen: the track, its length and place, playing or not, and the volume
 * ("track <dur s> <pos s> <0|1> title|artist", "track none", "mvol <0..100>"). Read from the phone's media sessions,
 * which Android shows to a notification listener (the access the app already has). Bib's buttons drive the same
 * session (play, pause, next, previous); the volume is the phone's music volume.
 */
object BibMedia {
    private val main = Handler(Looper.getMainLooper())
    private var ctx: Context? = null
    private var sessions: MediaSessionManager? = null
    private var controller: MediaController? = null
    private var sent = ""
    private var sentVol = -1

    /** Loading a place (after a seek) or the next track is still playing to the eye: Bib must not flash «пауза». */
    private val playingStates = setOf(PlaybackState.STATE_PLAYING, PlaybackState.STATE_BUFFERING,
        PlaybackState.STATE_CONNECTING, PlaybackState.STATE_SKIPPING_TO_NEXT,
        PlaybackState.STATE_SKIPPING_TO_PREVIOUS, PlaybackState.STATE_SKIPPING_TO_QUEUE_ITEM)

    private val callback = object : MediaController.Callback() {
        override fun onMetadataChanged(metadata: MediaMetadata?) = send()
        override fun onPlaybackStateChanged(state: PlaybackState?) = send()
        override fun onSessionDestroyed() { pick() }
    }

    private val changed = MediaSessionManager.OnActiveSessionsChangedListener { pick() }

    private val volumeWatch = object : ContentObserver(main) {
        override fun onChange(selfChange: Boolean) = sendVolume(false)
    }

    /** From the notification listener, once it is connected (the sessions need its access). */
    fun start(context: Context) {
        val c = context.applicationContext
        if (sessions != null) return
        ctx = c
        val m = c.getSystemService(MediaSessionManager::class.java)
        val me = ComponentName(c, BibNotifications::class.java)
        try {
            m.addOnActiveSessionsChangedListener(changed, me, main)
        } catch (_: SecurityException) {
            return // no notification access yet
        }
        sessions = m
        c.contentResolver.registerContentObserver(Settings.System.CONTENT_URI, true, volumeWatch)
        pick()
    }

    fun stop() {
        val c = ctx ?: return
        try { sessions?.removeOnActiveSessionsChangedListener(changed) } catch (_: Exception) {}
        c.contentResolver.unregisterContentObserver(volumeWatch)
        controller?.unregisterCallback(callback)
        controller = null
        sessions = null
    }

    /** The link came up: tell Bib everything again. */
    fun sendNow() = main.post {
        sent = ""
        sentVol = -1
        send()
        sendVolume(true)
    }

    /** The session playing now, or else the first one (the last used). */
    private fun pick() {
        val c = ctx ?: return
        val list = try {
            sessions?.getActiveSessions(ComponentName(c, BibNotifications::class.java)) ?: emptyList()
        } catch (_: SecurityException) {
            emptyList()
        }
        val best = list.firstOrNull { it.playbackState?.state == PlaybackState.STATE_PLAYING } ?: list.firstOrNull()
        if (best?.sessionToken != controller?.sessionToken) {
            controller?.unregisterCallback(callback)
            controller = best
            best?.registerCallback(callback, main)
        }
        send()
    }

    private fun send() {
        if (BibLink.state != "on") return
        val mc = controller
        val md = mc?.metadata
        val title = md?.getString(MediaMetadata.METADATA_KEY_TITLE)?.takeIf { it.isNotBlank() }
        val line = if (mc == null || title == null) "track none" else {
            val st = mc.playbackState
            val playing = st?.state in playingStates
            var pos = (st?.position ?: 0L).coerceAtLeast(0)
            if (st?.state == PlaybackState.STATE_PLAYING && st.lastPositionUpdateTime > 0) // the session says where it was, and when
                pos += ((SystemClock.elapsedRealtime() - st.lastPositionUpdateTime) * st.playbackSpeed).toLong()
            val dur = (md.getLong(MediaMetadata.METADATA_KEY_DURATION) / 1000).coerceAtLeast(0)
            val artist = md.getString(MediaMetadata.METADATA_KEY_ARTIST) ?: md.getString(MediaMetadata.METADATA_KEY_ALBUM_ARTIST) ?: ""
            "track $dur ${pos / 1000} ${if (playing) 1 else 0} ${clean(title, 63)}|${clean(artist, 47)}"
        }
        if (line == sent) return
        Log.i("Bib", "player state ${mc?.playbackState?.state}: ${line.take(24)}")
        sent = line
        BibLink.send(line)
    }

    private fun sendVolume(force: Boolean) {
        val c = ctx ?: return
        if (BibLink.state != "on") return
        val am = c.getSystemService(Context.AUDIO_SERVICE) as AudioManager
        val max = am.getStreamMaxVolume(AudioManager.STREAM_MUSIC).coerceAtLeast(1)
        val v = am.getStreamVolume(AudioManager.STREAM_MUSIC) * 100 / max
        if (v == sentVol && !force) return
        sentVol = v
        BibLink.send("mvol $v")
    }

    /** Bib's buttons; false: no session here (the media keys go out instead). */
    fun command(what: String): Boolean {
        val tc = controller?.transportControls ?: return false
        when (what) {
            "play_pause" -> if (controller?.playbackState?.state in playingStates) tc.pause() else tc.play()
            "next" -> tc.skipToNext()
            "prev" -> tc.skipToPrevious()
            else -> return false
        }
        return true
    }

    /** Play from second [s] of the track (a finger on Bib's bar). Only a session can; the media keys cannot. */
    fun seek(s: Long) {
        val mc = controller
        val can = (mc?.playbackState?.actions ?: 0L) and PlaybackState.ACTION_SEEK_TO != 0L
        Log.i("Bib", "seek to $s s in ${mc?.packageName ?: "no session"} (the player ${if (can) "takes" else "does not say it takes"} a place)")
        mc?.transportControls?.seekTo(s.coerceAtLeast(0) * 1000)
        // where it really plays now, whether the player moved or not: Bib's bar follows the truth, not the finger
        main.postDelayed({ sent = ""; send() }, 700)
    }

    /** One line, no field separator, within the bytes Bib keeps. */
    private fun clean(s: String, maxBytes: Int): String {
        val one = s.replace('|', '/').replace('\n', ' ').trim()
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
