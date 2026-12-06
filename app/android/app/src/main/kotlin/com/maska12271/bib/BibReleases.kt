package com.maska12271.bib

import android.annotation.SuppressLint
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageInstaller
import android.net.Uri
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.provider.Settings
import android.util.Base64
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import java.util.concurrent.Executors

/**
 * New versions from GitHub (tools/publish.py makes them): docs/latest.json on the panel's Pages says what is newest.
 * Bib's firmware is taken out of the panel's own firmware.js and sent like a picked file (BibUpdate). The app's APK
 * comes from a GitHub release and goes to Android's installer, which asks before installing and takes it only if it
 * is signed like the app already here.
 * Never both at once: installing the app closes it, which would break Bib's update half-way. With both new, the app
 * goes first ("bibAfterApp" remembers to carry on with Bib once the new app is open).
 */
object BibReleases {
    private const val SITE = "https://maska12271.github.io/Bib-KeyPet/"
    private val io = Executors.newSingleThreadExecutor()
    private val main = Handler(Looper.getMainLooper())

    private var firmware: String? = null // the newest versions, once asked
    private var app: JSONObject? = null
    private var firmwareNotes: List<Map<String, Any>> = emptyList()

    /** What is new, newest first: [{version, new: [lines]}] (latest.json "notes"). */
    private fun notes(of: JSONObject?): List<Map<String, Any>> {
        val list = of?.optJSONArray("notes") ?: return emptyList()
        return (0 until list.length()).map { i ->
            val e = list.getJSONObject(i)
            val lines = e.getJSONArray("new")
            mapOf("version" to e.getString("version"), "new" to (0 until lines.length()).map { lines.getString(it) })
        }
    }
    private var checkedAt = 0L
    private var checking = false
    private var error = ""
    private var fwLoading = false
    private var appStage = "none" // none | loading | installing
    private var appPercent = 0
    private var appNote = ""
    private var forget: (() -> Unit)? = null // drops "bibAfterApp" if the app's update fails
    private const val THEN_BIB_MS = 30 * 60 * 1000L // longer ago than this, Bib's update asks again as usual
    var onChange: (() -> Unit)? = null
    fun bibLoading() = fwLoading // Bib's firmware is being downloaded for him

    private fun changed() = main.post { onChange?.invoke() }

    private fun installed(ctx: Context): Pair<String, Long> {
        val p = ctx.packageManager.getPackageInfo(ctx.packageName, 0)
        @Suppress("DEPRECATION")
        val code = if (Build.VERSION.SDK_INT >= 28) p.longVersionCode else p.versionCode.toLong()
        return (p.versionName ?: "?") to code
    }

    fun state(ctx: Context): Map<String, Any?> {
        val (name, code) = installed(ctx)
        val newer = app?.takeIf { it.optLong("code") > code }
        return mapOf(
            "type" to "releases", "appVersion" to name, "appNew" to newer?.optString("version"),
            "firmwareNew" to firmware, "firmwareNotes" to firmwareNotes, "appNotes" to notes(app), "checking" to checking, "error" to error, "firmwareLoading" to fwLoading,
            "appStage" to appStage, "appPercent" to appPercent, "appNote" to appNote,
            // the app was updated for this too: now Bib, by itself
            "bibNow" to (newer == null && System.currentTimeMillis() - BibLink.prefs(ctx).getLong("bibAfterApp", 0) < THEN_BIB_MS),
        )
    }

    /** Asks what is newest; on its own at most every ten minutes. */
    fun check(force: Boolean) {
        if (checking || (!force && checkedAt != 0L && SystemClock.elapsedRealtime() - checkedAt < 10 * 60 * 1000)) return
        checking = true
        error = ""
        changed()
        io.execute {
            try {
                val j = JSONObject(String(get(SITE + "latest.json?t=" + System.currentTimeMillis()) {}))
                main.post {
                    firmware = j.optJSONObject("firmware")?.optString("version")
                    firmwareNotes = notes(j.optJSONObject("firmware"))
                    app = j.optJSONObject("app")
                    checkedAt = SystemClock.elapsedRealtime()
                    checking = false
                    changed()
                }
            } catch (_: Exception) {
                main.post {
                    error = tr("Could not check for updates: internet needed", "Uuendusi ei saanud kontrollida: on vaja internetti", "Не получилось проверить обновления: нужен интернет")
                    checking = false
                    changed()
                }
            }
        }
    }

    /** The app is on its way to being replaced: nothing may start for Bib now. */
    fun appUpdating() = appStage != "none"

    /** The newest firmware from the panel, then on to Bib. */
    fun updateBib(ctx: Context) {
        if (fwLoading || BibUpdate.busy() || appUpdating()) return
        BibLink.prefs(ctx).edit().remove("bibAfterApp").apply()
        fwLoading = true
        error = ""
        changed()
        io.execute {
            val bin = try {
                val js = String(get(SITE + "firmware/firmware.js?t=" + System.currentTimeMillis()) {})
                val parts = JSONObject(js.substring(js.indexOf('{'), js.lastIndexOf('}') + 1)).getJSONArray("parts")
                (0 until parts.length()).asSequence()
                    .map { Base64.decode(parts.getJSONObject(it).getString("data"), Base64.DEFAULT) }
                    .firstOrNull { BibUpdate.describe(it) != null }
            } catch (_: Exception) {
                null
            }
            main.post {
                fwLoading = false
                if (bin == null) error = tr("Could not download the firmware: internet needed", "Püsivara ei saanud alla laadida: on vaja internetti", "Не получилось скачать прошивку: нужен интернет")
                else {
                    BibUpdate.load(bin)
                    BibUpdate.start()
                }
                changed()
            }
        }
    }

    /** The newest APK: downloaded, checked, handed to Android's installer. thenBib: Bib's update is to follow. */
    fun updateApp(ctx: Context, thenBib: Boolean) {
        val a = app ?: return
        val c = ctx.applicationContext
        if (appStage == "loading") return
        if (fwLoading || BibUpdate.busy()) {
            appNote = tr("Wait for Bib’s update to finish first", "Oota enne, kuni Bibi uuendus lõpeb", "Сначала дождись конца обновления Биба")
            changed()
            return
        }
        val prefs = BibLink.prefs(c)
        prefs.edit().apply { if (thenBib) putLong("bibAfterApp", System.currentTimeMillis()) else remove("bibAfterApp") }.apply()
        forget = { prefs.edit().remove("bibAfterApp").apply() }
        if (!c.packageManager.canRequestPackageInstalls()) {
            appNote = tr("Allow Bib to install apps, then come back and tap “Update” again", "Luba Bibil äppe paigaldada, siis tule tagasi ja vajuta uuesti „Uuenda“", "Разреши «Бибу» устанавливать приложения, потом вернись и нажми «Обновить» ещё раз")
            changed()
            ctx.startActivity(Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + c.packageName)))
            return
        }
        appStage = "loading"
        appPercent = 0
        appNote = ""
        changed()
        io.execute {
            try {
                val apk = get(a.getString("url")) { pct ->
                    if (pct != appPercent) { appPercent = pct; changed() }
                }
                val sha = MessageDigest.getInstance("SHA-256").digest(apk).joinToString("") { "%02x".format(it.toInt() and 0xff) }
                if (sha != a.getString("sha256")) throw IllegalStateException("damaged")
                install(c, apk)
                main.post { appStage = "installing"; changed() }
            } catch (_: Exception) {
                main.post { installFailed(tr("Could not download the update: check the internet and try again", "Uuendust ei saanud alla laadida: kontrolli internetti ja proovi uuesti", "Не получилось скачать обновление: проверь интернет и попробуй ещё раз")) }
            }
        }
    }

    fun installFailed(why: String) {
        forget?.invoke() // no new app: nothing to carry on with
        appStage = "none"
        appNote = why
        changed()
    }

    @SuppressLint("RequestInstallPackagesPolicy")
    private fun install(ctx: Context, apk: ByteArray) {
        val installer = ctx.packageManager.packageInstaller
        val params = PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL)
        params.setAppPackageName(ctx.packageName)
        val id = installer.createSession(params)
        installer.openSession(id).use { s ->
            s.openWrite("bib.apk", 0, apk.size.toLong()).use { out ->
                out.write(apk)
                s.fsync(out)
            }
            val flags = PendingIntent.FLAG_UPDATE_CURRENT or (if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0)
            s.commit(PendingIntent.getBroadcast(ctx, id, Intent(ctx, InstallReceiver::class.java), flags).intentSender)
        }
    }

    private fun get(url: String, progress: (Int) -> Unit): ByteArray {
        val c = URL(url).openConnection() as HttpURLConnection
        c.connectTimeout = 15000
        c.readTimeout = 30000
        try {
            if (c.responseCode != 200) throw IllegalStateException("HTTP ${c.responseCode}")
            val size = c.contentLength
            val out = ByteArrayOutputStream()
            val buf = ByteArray(64 * 1024)
            c.inputStream.use { input ->
                while (true) {
                    val n = input.read(buf)
                    if (n < 0) break
                    out.write(buf, 0, n)
                    if (out.size() > 100 * 1024 * 1024) throw IllegalStateException("too big")
                    if (size > 0) progress((out.size().toLong() * 100 / size).toInt())
                }
            }
            return out.toByteArray()
        } finally {
            c.disconnect()
        }
    }
}

/** What Android's installer says: first "ask the owner" (its own window), then how it went (on success we are gone). */
class InstallReceiver : BroadcastReceiver() {
    override fun onReceive(ctx: Context, intent: Intent) {
        when (intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE)) {
            PackageInstaller.STATUS_PENDING_USER_ACTION -> {
                @Suppress("DEPRECATION")
                val ask = intent.getParcelableExtra<Intent>(Intent.EXTRA_INTENT) ?: return
                ctx.startActivity(ask.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
            }
            PackageInstaller.STATUS_SUCCESS -> {}
            PackageInstaller.STATUS_FAILURE_ABORTED -> BibReleases.installFailed(tr("Installation cancelled", "Paigaldamine tühistati", "Установка отменена"))
            else -> BibReleases.installFailed(
                tr("Android did not allow the install. Turn off “Auto Blocker” in the security settings and try again", "Android ei lubanud paigaldada. Lülita turvaseadetes „Auto Blocker“ välja ja proovi uuesti", "Android не дал установить. Выключи «Автоблокировку» в настройках безопасности и попробуй ещё раз"))
        }
    }
}
