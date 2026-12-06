package com.maska12271.bib

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.media.AudioAttributes
import android.media.AudioManager
import android.media.MediaPlayer
import android.media.RingtoneManager
import android.os.Build
import android.os.Handler
import android.os.Looper

/**
 * «Найти телефон» from Bib: the alarm sound at full volume, heard even with the phone on silent, for half a minute or
 * until «Нашёл» (the notification), the app is opened, or Bib says stop.
 */
object BibRing {
    private const val CHANNEL = "find"
    private const val ID = 7
    private val main = Handler(Looper.getMainLooper())
    private var player: MediaPlayer? = null
    private var volumeBefore = 0
    private var app: Context? = null
    private val giveUp = Runnable { app?.let { stop(it, true) } }

    fun start(ctx: Context): Boolean = main.post {
        val c = ctx.applicationContext
        app = c
        main.removeCallbacks(giveUp)
        main.postDelayed(giveUp, 30_000)
        if (player != null) return@post
        val audio = c.getSystemService(Context.AUDIO_SERVICE) as AudioManager
        volumeBefore = audio.getStreamVolume(AudioManager.STREAM_ALARM)
        try {
            audio.setStreamVolume(AudioManager.STREAM_ALARM, audio.getStreamMaxVolume(AudioManager.STREAM_ALARM), 0)
        } catch (_: SecurityException) {} // do not disturb may forbid it: the sound plays at the volume there is
        try {
            val sound = RingtoneManager.getActualDefaultRingtoneUri(c, RingtoneManager.TYPE_ALARM)
                ?: RingtoneManager.getDefaultUri(RingtoneManager.TYPE_RINGTONE)
            player = MediaPlayer().apply {
                setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_ALARM)
                    .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build())
                setDataSource(c, sound)
                isLooping = true
                prepare()
                start()
            }
        } catch (_: Exception) {
            player = null
        }
        show(c)
    }

    /** `tell`: Bib should know it is over (not when Bib itself said stop). */
    fun stop(ctx: Context, tell: Boolean): Boolean = main.post {
        val c = ctx.applicationContext
        main.removeCallbacks(giveUp)
        val p = player ?: return@post
        player = null
        try { p.stop() } catch (_: IllegalStateException) {}
        p.release()
        try {
            (c.getSystemService(Context.AUDIO_SERVICE) as AudioManager).setStreamVolume(AudioManager.STREAM_ALARM, volumeBefore, 0)
        } catch (_: SecurityException) {}
        c.getSystemService(NotificationManager::class.java).cancel(ID)
        if (tell) BibLink.send("findover")
    }

    private fun show(c: Context) {
        val nm = c.getSystemService(NotificationManager::class.java)
        if (Build.VERSION.SDK_INT >= 26)
            nm.createNotificationChannel(NotificationChannel(CHANNEL, tr("Finding the phone", "Telefoni otsimine", "Поиск телефона"), NotificationManager.IMPORTANCE_HIGH)
                .apply { setSound(null, null) })
        val open = PendingIntent.getActivity(c, 1, Intent(c, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val found = PendingIntent.getBroadcast(c, 2, Intent(c, StopRingReceiver::class.java), PendingIntent.FLAG_IMMUTABLE)
        val b = if (Build.VERSION.SDK_INT >= 26) Notification.Builder(c, CHANNEL) else @Suppress("DEPRECATION") Notification.Builder(c)
        @Suppress("DEPRECATION")
        nm.notify(ID, b.setContentTitle(tr("Bib is looking for the phone", "Bib otsib telefoni", "Биб ищет телефон"))
            .setContentText(tr("Tap “Found” to switch it off", "Väljalülitamiseks vajuta „Leidsin“", "Нажми «Нашёл», чтобы выключить"))
            .setSmallIcon(android.R.drawable.ic_lock_idle_alarm)
            .setCategory(Notification.CATEGORY_ALARM)
            .setContentIntent(open)
            .setOngoing(true)
            .addAction(Notification.Action.Builder(android.R.drawable.ic_menu_close_clear_cancel, tr("Found", "Leidsin", "Нашёл"), found).build())
            .build())
    }
}

class StopRingReceiver : BroadcastReceiver() {
    override fun onReceive(ctx: Context, intent: Intent) {
        BibRing.stop(ctx, true)
    }
}
