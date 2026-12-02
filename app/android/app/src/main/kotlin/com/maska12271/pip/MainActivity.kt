package com.maska12271.pip

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothManager
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanResult
import android.content.ComponentName
import android.content.Intent
import android.content.pm.PackageManager
import android.app.Activity
import android.net.Uri
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.PowerManager
import android.provider.Settings
import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.engine.FlutterEngine
import io.flutter.plugin.common.EventChannel
import io.flutter.plugin.common.MethodChannel

/**
 * The screen's side of the link: "pip/link" (methods) and "pip/events" (status, found keychains, Pip's lines).
 * The link itself lives in PipLink and PipService, so it goes on with the screen closed.
 */
class MainActivity : FlutterActivity() {
    private val PICK = 42 // the firmware file picker
    private var events: EventChannel.EventSink? = null
    private val main = Handler(Looper.getMainLooper())
    private val watch: () -> Unit = { emit(status()) }

    override fun configureFlutterEngine(engine: FlutterEngine) {
        super.configureFlutterEngine(engine)
        EventChannel(engine.dartExecutor.binaryMessenger, "pip/events").setStreamHandler(object : EventChannel.StreamHandler {
            override fun onListen(args: Any?, sink: EventChannel.EventSink?) {
                events = sink
                PipLink.watchers.add(watch)
                PipUpdate.onChange = { emit(PipUpdate.state()) }
                PipList.onChange = { emit(mapOf("type" to "list", "lists" to PipList.all(this@MainActivity))) }
                emit(mapOf("type" to "list", "lists" to PipList.all(this@MainActivity)))
                PipReleases.onChange = { emit(PipReleases.state(this@MainActivity)) }
                emit(PipReleases.state(this@MainActivity))
                PipReleases.check(false)
                emit(status())
                emit(PipUpdate.state())
            }

            override fun onCancel(args: Any?) {
                events = null
                PipLink.watchers.remove(watch)
                PipUpdate.onChange = null
                PipList.onChange = null
                PipReleases.onChange = null
            }
        })
        MethodChannel(engine.dartExecutor.binaryMessenger, "pip/link").setMethodCallHandler { call, result ->
            when (call.method) {
                "status" -> result.success(status())
                "permissions" -> { askPermissions(); result.success(null) }
                "micPermission" -> { askMic(); result.success(null) }
                "setTheme" -> { PipLink.prefs(this).edit().putString("theme", call.argument<String>("theme") ?: "system").apply(); result.success(null) }
                "bluetoothSettings" -> { startActivity(Intent(Settings.ACTION_BLUETOOTH_SETTINGS)); result.success(null) }
                "notificationAccess" -> { startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)); result.success(null) }
                "battery" -> { askBattery(); result.success(null) }
                "scan" -> { scan(); result.success(null) }
                "stopScan" -> { stopScan(); result.success(null) }
                "choose" -> {
                    stopScan()
                    PipLink.disconnect()
                    PipLink.prefs(this).edit().putString("address", call.argument<String>("address"))
                        .putString("name", call.argument<String>("name")).apply()
                    PipService.start(this)
                    result.success(status())
                }
                "forget" -> {
                    PipService.stop(this)
                    PipLink.disconnect()
                    PipLink.prefs(this).edit().remove("address").remove("name").remove("farCode").apply()
                    result.success(status())
                }
                "forward" -> {
                    PipLink.prefs(this).edit().putBoolean("forward", call.argument<Boolean>("on") ?: true).apply()
                    result.success(status())
                }
                "citySearch" -> PipWeather.search(call.argument<String>("query") ?: "") { result.success(it) }
                "addCity" -> {
                    PipWeather.add(this, call.argument<String>("name")!!, call.argument<Double>("lat")!!, call.argument<Double>("lon")!!)
                    PipWeather.refresh(this, true) { emit(status()) }
                    result.success(status())
                }
                "removeCity" -> { PipWeather.remove(this, call.argument<Int>("index") ?: -1); result.success(status()) }
                "listAdd" -> { PipList.add(this, call.argument<Int>("list") ?: 0, call.argument<String>("text") ?: ""); result.success(PipList.all(this)) }
                "listToggle" -> { PipList.toggle(this, call.argument<Int>("id") ?: 0); result.success(PipList.all(this)) }
                "listRemove" -> { PipList.remove(this, call.argument<Int>("id") ?: 0); result.success(PipList.all(this)) }
                "listClear" -> { PipList.clearDone(this, call.argument<Int>("list") ?: 0); result.success(PipList.all(this)) }
                "listNew" -> { PipList.newList(this, call.argument<String>("name") ?: ""); result.success(PipList.all(this)) }
                "listRename" -> { PipList.rename(this, call.argument<Int>("list") ?: 0, call.argument<String>("name") ?: ""); result.success(PipList.all(this)) }
                "listDelete" -> { PipList.deleteList(this, call.argument<Int>("list") ?: 0); result.success(PipList.all(this)) }
                "weatherRefresh" -> PipWeather.refresh(this, true) { result.success(status()) }
                "pickFirmware" -> {
                    startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), PICK)
                    result.success(null)
                }
                "night" -> {
                    PipLink.setNight(call.argument<Boolean>("on") ?: false, call.argument<Int>("from") ?: 23, call.argument<Int>("to") ?: 7)
                    result.success(status())
                }
                "pipSetting" -> {
                    val line = call.argument<String>("line") ?: ""
                    if (line.startsWith("btname ") && PipLink.state == "on") {
                        PipLink.prefs(this).edit().putString("name", line.substring(7)).apply()
                    }
                    PipLink.setting(line)
                    result.success(status())
                }
                "batteryLog" -> PipLink.batteryLog { result.success(it) }
                "findPip" -> { PipLink.findPip(call.argument<Boolean>("on") ?: true); result.success(status()) }
                "apps" -> Thread {
                    val list = PipNotifications.apps(applicationContext)
                    main.post { result.success(list) }
                }.start()
                "muteApp" -> {
                    PipNotifications.setMuted(this, call.argument<String>("pkg")!!, call.argument<Boolean>("off") ?: false)
                    result.success(status())
                }
                "checkReleases" -> { PipReleases.check(true); result.success(null) }
                "updatePip" -> { PipReleases.updatePip(this); result.success(null) }
                "updateApp" -> { PipReleases.updateApp(this, call.argument<Boolean>("thenPip") ?: false); result.success(null) }
                "startUpdate" -> { PipUpdate.start(); result.success(null) }
                "cancelUpdate" -> { PipUpdate.cancel(); result.success(null) }
                "send" -> { PipLink.send(call.argument<String>("line") ?: ""); result.success(null) }
                else -> result.notImplemented()
            }
        }
        PipService.start(this) // a keychain chosen before: back on the link
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != PICK || resultCode != Activity.RESULT_OK) return
        val uri = data?.data ?: return
        Thread {
            val bytes = try {
                contentResolver.openInputStream(uri)?.use { it.readNBytesCapped(4 * 1024 * 1024 + 1) }
            } catch (_: Exception) {
                null
            }
            main.post { PipUpdate.load(bytes ?: ByteArray(0)) }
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
        PipRing.stop(this, true) // the app is open: the phone is found
        PipService.start(this) // on the screen now: the service may take the microphone's kind (PipService)
        emit(status()) // back from the settings: the permissions may have changed
        PipReleases.check(false)
        if (PipLink.state == "on") PipLink.send("config") // night mode may have been switched on Pip itself
    }

    private fun emit(m: Map<String, Any?>) = main.post { events?.success(m) }

    private fun granted(p: String) = checkSelfPermission(p) == PackageManager.PERMISSION_GRANTED

    private fun btPermissions(): List<String> = if (Build.VERSION.SDK_INT >= 31)
        listOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
    else listOf(Manifest.permission.ACCESS_FINE_LOCATION)

    private fun notificationAccess(): Boolean {
        val all = Settings.Secure.getString(contentResolver, "enabled_notification_listeners") ?: return false
        val me = ComponentName(this, PipNotifications::class.java).flattenToString()
        return all.split(':').any { it == me }
    }

    private fun batteryFree(): Boolean = (getSystemService(POWER_SERVICE) as PowerManager).isIgnoringBatteryOptimizations(packageName)

    private fun status(): Map<String, Any?> = mapOf(
        "type" to "status",
        "state" to PipLink.state,
        "address" to PipLink.address(this),
        "name" to PipLink.name(this),
        "bluetooth" to btPermissions().all { granted(it) },
        "notify" to (Build.VERSION.SDK_INT < 33 || granted(Manifest.permission.POST_NOTIFICATIONS)),
        "access" to notificationAccess(),
        "battery" to batteryFree(),
        "mic" to granted(Manifest.permission.RECORD_AUDIO),
        "askBuilt" to PipAsk.built(),
        "askReady" to PipAsk.hasKey(this),
        "input" to PipLink.input,
        "forward" to PipLink.prefs(this).getBoolean("forward", true),
        "night" to PipLink.night,
        "pip" to PipLink.settings,
        "farReady" to PipFar.code(this).isNotEmpty(),
        "farFriend" to PipLink.farFriend,
        "friendName" to PipLink.friendName,
        "theme" to PipLink.prefs(this).getString("theme", "system"),
        "farState" to PipFar.state(),
        "farCapable" to PipLink.farCapable,
        "pipFinding" to PipLink.pipFinding,
        "muted" to PipNotifications.muted(this).size,
        "pipBattery" to PipLink.pipBattery,
        "pipCharging" to PipLink.pipCharging,
        "cities" to PipWeather.cities(this),
        "weatherError" to PipWeather.error(this),
    )

    private fun askPermissions() {
        val want = btPermissions().toMutableList()
        if (Build.VERSION.SDK_INT >= 33) want.add(Manifest.permission.POST_NOTIFICATIONS)
        requestPermissions(want.filter { !granted(it) }.toTypedArray(), 1)
    }

    private fun askMic() { // «Спросить»: Android's recognizer wants it, though the sound comes from Pip
        if (!granted(Manifest.permission.RECORD_AUDIO)) requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), 2)
    }

    override fun onRequestPermissionsResult(code: Int, perms: Array<out String>, results: IntArray) {
        super.onRequestPermissionsResult(code, perms, results)
        emit(status())
        PipService.start(this)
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
