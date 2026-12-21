package com.maska12271.bib

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothManager
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanResult
import android.companion.AssociationRequest
import android.companion.BluetoothDeviceFilter
import android.companion.CompanionDeviceManager
import android.content.ComponentName
import android.content.Intent
import android.content.IntentSender
import android.content.pm.PackageManager
import android.app.Activity
import android.net.Uri
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.PowerManager
import android.provider.Settings
import android.view.WindowManager
import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.engine.FlutterEngine
import io.flutter.plugin.common.EventChannel
import io.flutter.plugin.common.MethodChannel

/**
 * The screen's side of the link: "bib/link" (methods) and "bib/events" (status, found keychains, Bib's lines).
 * The link itself lives in BibLink and BibService, so it goes on with the screen closed.
 */
class MainActivity : FlutterActivity() {
    private val PICK = 42 // the firmware file picker
    private val PICK_PHOTOS = 43 // the gallery's pictures
    private val ASK_CALLS = 44 // Android's window about Bib as a companion device
    private var callsFailed = false
    private var events: EventChannel.EventSink? = null
    private val main = Handler(Looper.getMainLooper())
    private val watch: () -> Unit = { emit(status()) }

    override fun configureFlutterEngine(engine: FlutterEngine) {
        super.configureFlutterEngine(engine)
        EventChannel(engine.dartExecutor.binaryMessenger, "bib/events").setStreamHandler(object : EventChannel.StreamHandler {
            override fun onListen(args: Any?, sink: EventChannel.EventSink?) {
                events = sink
                BibLink.watchers.add(watch)
                BibUpdate.onChange = { keepAwake(); emit(BibUpdate.state()) }
                BibList.onChange = { emit(mapOf("type" to "list", "lists" to BibList.all(this@MainActivity))) }
                emit(mapOf("type" to "list", "lists" to BibList.all(this@MainActivity)))
                BibAlarm.onChange = { emit(mapOf("type" to "alarms", "alarms" to BibAlarm.all(this@MainActivity))) }
                BibGallery.onChange = { emit(BibGallery.state(this@MainActivity)) }
                emit(BibGallery.state(this@MainActivity))
                emit(mapOf("type" to "alarms", "alarms" to BibAlarm.all(this@MainActivity)))
                BibReleases.onChange = { keepAwake(); emit(BibReleases.state(this@MainActivity)) }
                keepAwake()
                emit(BibReleases.state(this@MainActivity))
                BibReleases.check(false)
                emit(status())
                emit(BibUpdate.state())
            }

            override fun onCancel(args: Any?) {
                events = null
                BibLink.watchers.remove(watch)
                BibUpdate.onChange = null
                BibList.onChange = null
                BibAlarm.onChange = null
                BibGallery.onChange = null
                BibReleases.onChange = null
            }
        })
        MethodChannel(engine.dartExecutor.binaryMessenger, "bib/link").setMethodCallHandler { call, result ->
            when (call.method) {
                "status" -> result.success(status())
                "permissions" -> { askPermissions(); result.success(null) }
                "micPermission" -> { askMic(); result.success(null) }
                "calendarPermission" -> {
                    if (!granted(Manifest.permission.READ_CALENDAR)) requestPermissions(arrayOf(Manifest.permission.READ_CALENDAR), 3)
                    result.success(null)
                }
                "calls" -> {
                    callsFailed = false
                    val on = call.argument<Boolean>("on") ?: false
                    if (on && !BibCalls.allowed(this)) askCalls() else BibCalls.setOn(this, on)
                    result.success(status())
                }
                "calendars" -> Thread { BibCalendar.calendars(this).let { main.post { result.success(it) } } }.start()
                "calendarSet" -> {
                    BibCalendar.setOn(this, call.argument<String>("id") ?: "", call.argument<Boolean>("on") ?: true)
                    result.success(null)
                }
                "setTheme" -> { BibLink.prefs(this).edit().putString("theme", call.argument<String>("theme") ?: "system").apply(); result.success(null) }
                "setLang" -> {
                    val lang = call.argument<String>("lang") ?: "en"
                    BibLang.set(this, lang)
                    BibLink.send("lang $lang")
                    BibWeather.refresh(this, true) // its words and the line under the town
                    BibService.start(this) // the notification in the new words
                    result.success(null)
                }
                "bluetoothSettings" -> { startActivity(Intent(Settings.ACTION_BLUETOOTH_SETTINGS)); result.success(null) }
                "notificationAccess" -> { startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)); result.success(null) }
                "battery" -> { askBattery(); result.success(null) }
                "scan" -> { scan(); result.success(null) }
                "stopScan" -> { stopScan(); result.success(null) }
                "choose" -> {
                    stopScan()
                    BibLink.disconnect()
                    BibLink.prefs(this).edit().putString("address", call.argument<String>("address"))
                        .putString("name", call.argument<String>("name")).apply()
                    BibService.start(this)
                    result.success(status())
                }
                "forget" -> {
                    BibService.stop(this)
                    BibLink.disconnect()
                    BibLink.prefs(this).edit().remove("address").remove("name").remove("farCode").apply()
                    result.success(status())
                }
                "forward" -> {
                    BibLink.prefs(this).edit().putBoolean("forward", call.argument<Boolean>("on") ?: true).apply()
                    result.success(status())
                }
                "notifyWhen" -> {
                    BibLink.prefs(this).edit().putInt("when", call.argument<Int>("v") ?: 0).apply()
                    result.success(status())
                }
                "citySearch" -> BibWeather.search(call.argument<String>("query") ?: "") { result.success(it) }
                "addCity" -> {
                    BibWeather.add(this, call.argument<String>("name")!!, call.argument<Double>("lat")!!, call.argument<Double>("lon")!!, call.argument<Number>("id")?.toLong() ?: 0L)
                    BibWeather.refresh(this, true) { emit(status()) }
                    result.success(status())
                }
                "removeCity" -> { BibWeather.remove(this, call.argument<Int>("index") ?: -1); result.success(status()) }
                "cityMove" -> { BibWeather.move(this, call.argument<Int>("from") ?: -1, call.argument<Int>("to") ?: -1); result.success(status()) }
                "noteSet" -> {
                    BibList.setNote(this, call.argument<Int>("list") ?: 0, call.argument<String>("name") ?: "", call.argument<List<Map<String, Any?>>>("items") ?: emptyList())
                    result.success(BibList.all(this))
                }
                "listNew" -> { BibList.newList(this); result.success(BibList.all(this)) }
                "listDelete" -> { BibList.deleteList(this, call.argument<Int>("list") ?: 0); result.success(BibList.all(this)) }
                "alarmsSave" -> {
                    BibAlarm.save(this, call.argument<List<Map<String, Any?>>>("alarms") ?: emptyList())
                    result.success(BibAlarm.all(this))
                }
                "galleryAdd" -> {
                    startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("image/*")
                        .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true), PICK_PHOTOS)
                    result.success(null)
                }
                "galleryDelete" -> { BibGallery.delete(this, (call.argument<List<Number>>("ids") ?: emptyList()).map { it.toLong() }); result.success(null) }
                "galleryCancel" -> { BibGallery.cancel(); result.success(null) }
                "galleryList" -> { BibGallery.list(); result.success(null) }
                "alarmTest" -> { BibAlarm.test(call.argument<Int>("tune") ?: 0, call.argument<Int>("vol") ?: 3); result.success(null) }
                "weatherRefresh" -> BibWeather.refresh(this, true) { result.success(status()) }
                "pickFirmware" -> {
                    startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), PICK)
                    result.success(null)
                }
                "night" -> {
                    BibLink.setNight(call.argument<Boolean>("on") ?: false, call.argument<Int>("from") ?: 23, call.argument<Int>("to") ?: 7,
                        call.argument<Int>("pct"))
                    result.success(status())
                }
                "nightNow" -> {
                    BibLink.setNightNow(call.argument<Boolean>("on") ?: false)
                    result.success(status())
                }
                "qrSave" -> {
                    BibLink.saveQr(call.argument<List<List<String>>>("codes") ?: emptyList())
                    result.success(status())
                }
                "bibSetting" -> {
                    val line = call.argument<String>("line") ?: ""
                    if (line.startsWith("btname ") && BibLink.state == "on") {
                        BibLink.prefs(this).edit().putString("name", line.substring(7)).apply()
                    }
                    BibLink.setting(line)
                    result.success(status())
                }
                "batteryLog" -> BibLink.batteryLog { result.success(it) }
                "findBib" -> { BibLink.findBib(call.argument<Boolean>("on") ?: true); result.success(status()) }
                "apps" -> Thread {
                    val list = BibNotifications.apps(applicationContext)
                    main.post { result.success(list) }
                }.start()
                "muteApp" -> {
                    BibNotifications.setMuted(this, call.argument<String>("pkg")!!, call.argument<Boolean>("off") ?: false)
                    result.success(status())
                }
                "checkReleases" -> { BibReleases.check(true); result.success(null) }
                "updateBib" -> { BibReleases.updateBib(this); result.success(null) }
                "updateApp" -> { BibReleases.updateApp(this); result.success(null) }
                "startUpdate" -> { BibUpdate.start(); result.success(null) }
                "cancelUpdate" -> { BibUpdate.cancel(); result.success(null) }
                "send" -> { BibLink.send(call.argument<String>("line") ?: ""); result.success(null) }
                else -> result.notImplemented()
            }
        }
        BibService.start(this) // a keychain chosen before: back on the link
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == ASK_CALLS) {
            if (resultCode == Activity.RESULT_OK) BibCalls.setOn(this, true)
            emit(status())
            return
        }
        if (requestCode == PICK_PHOTOS && resultCode == Activity.RESULT_OK && data != null) {
            val clip = data.clipData
            val picked = if (clip != null) List(clip.itemCount) { clip.getItemAt(it).uri } else listOfNotNull(data.data)
            BibGallery.add(this, picked.take((BibGallery.MAX - BibGallery.items.size).coerceAtLeast(0)))
            return
        }
        if (requestCode != PICK || resultCode != Activity.RESULT_OK) return
        val uri = data?.data ?: return
        Thread {
            val bytes = try {
                contentResolver.openInputStream(uri)?.use { it.readNBytesCapped(4 * 1024 * 1024 + 1) }
            } catch (_: Exception) {
                null
            }
            main.post { BibUpdate.load(bytes ?: ByteArray(0)) }
        }.start()
    }

    private fun java.io.InputStream.readNBytesCapped(cap: Int): ByteArray {
        val out = java.io.ByteArrayOutputStream()
        val buf = ByteArray(64 * 1024)
        while (out.size() < cap) {
            val n = read(buf)
            if (n < 0) break
            out.write(buf, 0, n)
        }
        return out.toByteArray()
    }

    override fun onResume() {
        super.onResume()
        BibRing.stop(this, true) // the app is open: the phone is found
        BibService.start(this) // on the screen now: the service may take the microphone's kind (BibService)
        emit(status()) // back from the settings: the permissions may have changed
        BibReleases.check(false)
        if (BibLink.state == "on") BibLink.send("config") // night mode may have been switched on Bib itself
    }

    /** The screen stays on while Bib's firmware is on its way to him. */
    private fun keepAwake() {
        if (BibUpdate.busy() || BibReleases.bibLoading() || BibGallery.busy) window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        else window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
    }

    private fun emit(m: Map<String, Any?>) = main.post { events?.success(m) }

    private fun granted(p: String) = checkSelfPermission(p) == PackageManager.PERMISSION_GRANTED

    private fun btPermissions(): List<String> = if (Build.VERSION.SDK_INT >= 31)
        listOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
    else listOf(Manifest.permission.ACCESS_FINE_LOCATION)

    private fun notificationAccess(): Boolean {
        val all = Settings.Secure.getString(contentResolver, "enabled_notification_listeners") ?: return false
        val me = ComponentName(this, BibNotifications::class.java).flattenToString()
        return all.split(':').any { it == me }
    }

    private fun batteryFree(): Boolean = (getSystemService(POWER_SERVICE) as PowerManager).isIgnoringBatteryOptimizations(packageName)

    private fun status(): Map<String, Any?> = mapOf(
        "type" to "status",
        "state" to BibLink.state,
        "address" to BibLink.address(this),
        "name" to BibLink.name(this),
        "bluetooth" to btPermissions().all { granted(it) },
        "notify" to (Build.VERSION.SDK_INT < 33 || granted(Manifest.permission.POST_NOTIFICATIONS)),
        "access" to notificationAccess(),
        "battery" to batteryFree(),
        "mic" to granted(Manifest.permission.RECORD_AUDIO),
        "callsCan" to BibCalls.possible(this),
        "calls" to BibCalls.on(this),
        "callsFailed" to callsFailed,
        "calendar" to granted(Manifest.permission.READ_CALENDAR),
        "askBuilt" to BibAsk.built(),
        "askReady" to BibAsk.hasKey(this),
        "input" to BibLink.input,
        "forward" to BibLink.prefs(this).getBoolean("forward", true),
        "when" to BibNotifications.whenSent(this),
        "night" to BibLink.night,
        "bib" to BibLink.settings,
        "menu" to BibLink.menu,
        "qr" to BibLink.qr,
        "pet" to BibLink.pet,
        "farReady" to BibFar.code(this).isNotEmpty(),
        "farFriend" to BibLink.farFriend,
        "friendName" to BibLink.friendName,
        "theme" to BibLink.prefs(this).getString("theme", "system"),
        "lang" to BibLink.prefs(this).getString("lang", null), // null: not chosen yet, the app asks
        "farState" to BibFar.state(),
        "farCapable" to BibLink.farCapable,
        "bibFinding" to BibLink.bibFinding,
        "muted" to BibNotifications.muted(this).size,
        "bibBattery" to BibLink.bibBattery,
        "bibCharging" to BibLink.bibCharging,
        "cities" to BibWeather.cities(this),
        "weatherError" to BibWeather.error(this),
    )

    private fun askPermissions() {
        val want = btPermissions().toMutableList()
        if (Build.VERSION.SDK_INT >= 33) want.add(Manifest.permission.POST_NOTIFICATIONS)
        requestPermissions(want.filter { !granted(it) }.toTypedArray(), 1)
    }

    private fun askMic() { // «Спросить»: Android's recognizer wants it, though the sound comes from Bib
        if (!granted(Manifest.permission.RECORD_AUDIO)) requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), 2)
    }

    /** Calls on Bib: Android asks the owner whether this app may be the companion of Bib, as of a watch (BibCalls). */
    private fun askCalls() {
        val address = BibLink.address(this)
        if (Build.VERSION.SDK_INT < 31 || address == null) return
        val ask = AssociationRequest.Builder() // paired already, so Android finds him at once, without looking round
            .addDeviceFilter(BluetoothDeviceFilter.Builder().setAddress(address).build())
            .setSingleDevice(true)
            .setDeviceProfile(AssociationRequest.DEVICE_PROFILE_WATCH)
            .build()
        val failed = { callsFailed = true; emit(status()) }
        try {
            getSystemService(CompanionDeviceManager::class.java).associate(ask, object : CompanionDeviceManager.Callback() {
                @Deprecated("before Android 13; newer ones call it too")
                override fun onDeviceFound(window: IntentSender) {
                    try { startIntentSenderForResult(window, ASK_CALLS, null, 0, 0, 0) } catch (_: IntentSender.SendIntentException) { failed() }
                }

                override fun onFailure(error: CharSequence?) { failed() }
            }, main)
        } catch (_: Exception) { // this phone has no such window
            failed()
        }
    }

    override fun onRequestPermissionsResult(code: Int, perms: Array<out String>, results: IntArray) {
        super.onRequestPermissionsResult(code, perms, results)
        emit(status())
        BibService.start(this)
        if (code == 3) BibCalendar.permitted(this)
    }

    @SuppressLint("BatteryLife")
    private fun askBattery() {
        startActivity(Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:$packageName")))
    }

    // ---- looking for keychains: every BLE device nearby with a name; the screen shows them, the owner picks one ----
    private var scanning = false
    private val scanCb = object : ScanCallback() {
        @SuppressLint("MissingPermission")
        override fun onScanResult(type: Int, r: ScanResult) {
            val name = r.scanRecord?.deviceName ?: try { r.device.name } catch (_: SecurityException) { null } ?: return
            emit(mapOf("type" to "found", "name" to name, "address" to r.device.address, "rssi" to r.rssi))
        }
    }

    @SuppressLint("MissingPermission")
    private fun scan() {
        val s = (getSystemService(BLUETOOTH_SERVICE) as BluetoothManager).adapter?.bluetoothLeScanner ?: return
        if (scanning) return
        try {
            s.startScan(scanCb)
            scanning = true
            main.postDelayed({ stopScan() }, 12000)
        } catch (_: SecurityException) {}
    }

    @SuppressLint("MissingPermission")
    private fun stopScan() {
        if (!scanning) return
        scanning = false
        try {
            (getSystemService(BLUETOOTH_SERVICE) as BluetoothManager).adapter?.bluetoothLeScanner?.stopScan(scanCb)
        } catch (_: SecurityException) {}
        emit(mapOf("type" to "scanDone"))
    }
}
