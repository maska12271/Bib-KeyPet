package com.maska12271.bib

import android.Manifest
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.Handler
import android.os.IBinder
import android.os.Looper

/**
 * Keeps the link while the app is closed: a foreground service (its small notification is what lets Android keep it
 * alive). Started when a keychain is chosen, and again after the phone restarts.
 */
class BibService : Service() {
    companion object {
        private const val CHANNEL = "link"
        private const val ID = 1

        fun start(ctx: Context) {
            if (BibLink.address(ctx) == null) return
            val i = Intent(ctx, BibService::class.java)
            if (Build.VERSION.SDK_INT >= 26) ctx.startForegroundService(i) else ctx.startService(i)
        }

        fun stop(ctx: Context) {
            ctx.stopService(Intent(ctx, BibService::class.java))
        }
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val nm = getSystemService(NotificationManager::class.java)
        if (Build.VERSION.SDK_INT >= 26)
            nm.createNotificationChannel(NotificationChannel(CHANNEL, tr("Link to the keychain", "Ühendus võtmehoidjaga", "Связь с брелоком"), NotificationManager.IMPORTANCE_LOW))
        val n = notification()
        try {
            if (Build.VERSION.SDK_INT >= 29) foreground(n) else startForeground(ID, n)
        } catch (e: Exception) { // no Bluetooth permission yet: nothing to keep
            stopSelf()
            return START_NOT_STICKY
        }
        BibLink.watchers.add(watch)
        BibLink.connect(this)
        main.removeCallbacks(weather)
        main.post(weather)
        return START_STICKY
    }

    /**
     * «Спросить» with the app closed: Android lets an app in the background use speech recognition only through a
     * service of the microphone's kind, and gives that only to one started while the app is on the screen. So it is
     * asked for at every start, and done without if refused: after the phone restarts, until the app is opened once.
     * The phone's own microphone is not recorded: the sound comes from Bib.
     */
    private fun foreground(n: Notification) {
        val link = ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
        if (Build.VERSION.SDK_INT >= 30 && checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED) {
            try {
                startForeground(ID, n, link or ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE)
                return
            } catch (_: Exception) {} // started from the background: not this time
        }
        startForeground(ID, n, link)
    }

    private val watch: () -> Unit = { getSystemService(NotificationManager::class.java).notify(ID, notification()) }

    private val main = Handler(Looper.getMainLooper())
    private val weather = object : Runnable { // a fresh forecast about once an hour while linked
        override fun run() {
            if (BibLink.state == "on") BibWeather.refresh(this@BibService, false)
            main.postDelayed(this, 20 * 60 * 1000L)
        }
    }

    override fun onDestroy() {
        main.removeCallbacks(weather)
        BibLink.watchers.remove(watch)
        BibLink.disconnect()
        super.onDestroy()
    }

    private fun notification(): Notification {
        val name = BibLink.name(this) ?: tr("Bib", "Bib", "Биб")
        val text = when (BibLink.state) {
            "on" -> tr("$name is connected", "$name on ühendatud", "$name на связи")
            "connecting" -> tr("Looking for $name…", "Otsin: $name…", "Ищу $name…")
            "pairing" -> tr("Confirm the code on $name and here", "Kinnita kood: $name ja siin", "Подтверди код на $name и здесь")
            "pairfail" -> tr("Pairing failed: open the app", "Sidumine ei õnnestunud: ava äpp", "Пара не получилась: открой приложение")
            "old" -> tr("$name: new firmware needed", "$name: on vaja uut püsivara", "$name: нужна новая прошивка")
            else -> tr("Not connected", "Pole ühendatud", "Не подключено")
        }
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val b = if (Build.VERSION.SDK_INT >= 26) Notification.Builder(this, CHANNEL) else @Suppress("DEPRECATION") Notification.Builder(this)
        return b.setContentTitle(tr("Bib", "Bib", "Биб"))
            .setContentText(text)
            .setSmallIcon(android.R.drawable.stat_sys_data_bluetooth)
            .setContentIntent(open)
            .setOngoing(true)
            .build()
    }
}

/** After the phone restarts: back on the link, if a keychain was chosen. */
class BootReceiver : BroadcastReceiver() {
    override fun onReceive(ctx: Context, intent: Intent) {
        // after a restart of the phone, and after the app has updated itself
        if (intent.action == Intent.ACTION_BOOT_COMPLETED || intent.action == Intent.ACTION_MY_PACKAGE_REPLACED) BibService.start(ctx)
    }
}
