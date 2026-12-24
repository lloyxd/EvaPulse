package com.evapulse.companion

import android.Manifest
import android.app.NativeActivity
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import android.view.WindowInsets
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean

/**
 * NativeActivity host for the Slint / Rust EvaPulse companion.
 * Runtime BLE permissions are requested on demand for Android 10-11
 * (location) and Android 12+ (Nearby devices).
 */
class EvaPulseActivity : NativeActivity() {
    lateinit var bleBridge: BleGattBridge
        private set
    lateinit var mediaBridge: MediaBridge
        private set
    lateinit var filePicker: FilePickerBridge
        private set
    lateinit var mdnsBridge: MdnsBridge
        private set

    private val permissionLatch = AtomicBoolean(false)
    @Volatile private var permissionWaiter: CountDownLatch? = null
    @Volatile private var permissionGranted = false

    override fun onCreate(savedInstanceState: Bundle?) {
        bleBridge = BleGattBridge(this)
        mediaBridge = MediaBridge()
        filePicker = FilePickerBridge(this)
        mdnsBridge = MdnsBridge(this)
        super.onCreate(savedInstanceState)
        requestBlePermissionsAsync()
    }

    fun getFilesDirPath(): String = filesDir.absolutePath

    fun getCacheDirPath(): String = cacheDir.absolutePath

    fun getSystemInsetsDp(): FloatArray {
        val density = resources.displayMetrics.density.coerceAtLeast(0.5f)
        var topPx = 0
        var bottomPx = 0
        val root = window?.decorView
        if (Build.VERSION.SDK_INT >= 30) {
            val insets = root?.rootWindowInsets
            val bars = insets?.getInsets(WindowInsets.Type.systemBars())
            if (bars != null) {
                topPx = bars.top
                bottomPx = bars.bottom
            }
        } else {
            @Suppress("DEPRECATION")
            val insets = root?.rootWindowInsets
            if (insets != null) {
                @Suppress("DEPRECATION")
                topPx = insets.systemWindowInsetTop
                @Suppress("DEPRECATION")
                bottomPx = insets.systemWindowInsetBottom
            }
        }
        if (topPx <= 0) {
            topPx = statusBarFallbackPx()
        }
        return floatArrayOf(topPx / density, bottomPx / density)
    }

    fun pickFile(mimeFilter: String): String? = filePicker.pickFile(mimeFilter)

    fun resolveMdns(hostname: String): String? = mdnsBridge.resolve(hostname)

    fun ensureBlePermissions(): Boolean {
        if (hasBlePermissions()) {
            return true
        }
        val latch = CountDownLatch(1)
        permissionWaiter = latch
        permissionGranted = false
        runOnUiThread { requestBlePermissionsAsync() }
        latch.await(60, TimeUnit.SECONDS)
        return hasBlePermissions()
    }

    fun bleConnect(timeoutMs: Long): String? {
        if (!ensureBlePermissions()) {
            return "Bluetooth permission was denied"
        }
        return bleBridge.connect(timeoutMs)
    }

    fun bleDisconnect() = bleBridge.disconnect()

    fun bleWriteCtrl(data: ByteArray): String? = bleBridge.writeCtrl(data)

    fun bleWriteData(data: ByteArray, withResponse: Boolean): String? =
        bleBridge.writeData(data, withResponse)

    fun bleRecvNotify(timeoutMs: Long): String? = bleBridge.recvNotify(timeoutMs)

    fun bleTryRecvNotify(): String? = bleBridge.tryRecvNotify()

    fun probeVideo(path: String): String = mediaBridge.probeVideo(path)

    fun extractPreviewRgb(path: String, maxDim: Int): ByteArray =
        mediaBridge.extractPreviewRgb(path, maxDim)

    fun decodeFrameRgb(path: String, timeUs: Long, maxDim: Int): ByteArray =
        mediaBridge.decodeFrameRgb(path, timeUs, maxDim)

    fun extractMp3Audio(
        path: String,
        outPath: String,
        trimStart: Double,
        trimEnd: Double,
        bitrateKbps: Int,
        sampleRateHz: Int,
    ) {
        mediaBridge.extractMp3Audio(path, outPath, trimStart, trimEnd, bitrateKbps, sampleRateHz)
    }

    @Deprecated("Deprecated in Java")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        filePicker.onActivityResult(requestCode, resultCode, data)
    }

    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray,
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode != REQ_BLE) {
            return
        }
        permissionGranted = grantResults.isNotEmpty() &&
            grantResults.all { it == PackageManager.PERMISSION_GRANTED }
        permissionLatch.set(permissionGranted)
        permissionWaiter?.countDown()
    }

    override fun onDestroy() {
        try {
            bleBridge.disconnect()
        } catch (_: Exception) {
        }
        super.onDestroy()
    }

    private fun requestBlePermissionsAsync() {
        val needed = missingBlePermissions()
        if (needed.isEmpty()) {
            permissionGranted = true
            permissionLatch.set(true)
            permissionWaiter?.countDown()
            return
        }
        requestPermissions(needed.toTypedArray(), REQ_BLE)
    }

    private fun hasBlePermissions(): Boolean =
        missingBlePermissions().isEmpty()

    private fun missingBlePermissions(): List<String> {
        val needed = mutableListOf<String>()
        if (Build.VERSION.SDK_INT >= 31) {
            if (checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN) != PackageManager.PERMISSION_GRANTED) {
                needed += Manifest.permission.BLUETOOTH_SCAN
            }
            if (checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) != PackageManager.PERMISSION_GRANTED) {
                needed += Manifest.permission.BLUETOOTH_CONNECT
            }
        } else {
            if (checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED) {
                needed += Manifest.permission.ACCESS_FINE_LOCATION
            }
        }
        return needed
    }

    private fun statusBarFallbackPx(): Int {
        val id = resources.getIdentifier("status_bar_height", "dimen", "android")
        return if (id > 0) resources.getDimensionPixelSize(id) else (24 * resources.displayMetrics.density).toInt()
    }

    companion object {
        private const val REQ_BLE = 0xB1E
    }
}
