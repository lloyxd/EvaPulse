package com.evapulse.companion

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.os.Build
import android.os.ParcelUuid
import java.util.UUID
import java.util.concurrent.CountDownLatch
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicReference

/**
 * GATT client for EvaPulse-Sync. Tuned for the Samsung Exynos BLE stack:
 * MTU 512, high connection priority, and write-busy retries when the
 * controller returns false from writeCharacteristic.
 */
@SuppressLint("MissingPermission")
class BleGattBridge(private val context: Context) {
    private val notifyQueue = LinkedBlockingQueue<String>(256)
    private val connected = AtomicBoolean(false)
    private val writeBusy = AtomicBoolean(false)
    private val lastError = AtomicReference<String?>(null)
    private val negotiatedMtu = AtomicInteger(23)

    @Volatile private var gatt: BluetoothGatt? = null
    @Volatile private var ctrlChar: BluetoothGattCharacteristic? = null
    @Volatile private var dataChar: BluetoothGattCharacteristic? = null

    private var connectLatch: CountDownLatch? = null
    private var servicesLatch: CountDownLatch? = null
    private var mtuLatch: CountDownLatch? = null
    private var cccdLatch: CountDownLatch? = null
    private var writeLatch: CountDownLatch? = null

    fun connect(timeoutMs: Long): String? {
        disconnect()
        notifyQueue.clear()
        lastError.set(null)
        val adapter = bluetoothAdapter() ?: return "Bluetooth is not available on this phone"
        if (!adapter.isEnabled) {
            return "Bluetooth is turned off"
        }
        val device = scanForDevice(adapter, timeoutMs) ?: return lastError.get()
            ?: "EvaPulse-Sync was not found. Put the box in Bluetooth mode."
        val latch = CountDownLatch(1)
        connectLatch = latch
        gatt = if (Build.VERSION.SDK_INT >= 23) {
            device.connectGatt(context, false, gattCallback, BluetoothDevice.TRANSPORT_LE)
        } else {
            @Suppress("DEPRECATION")
            device.connectGatt(context, false, gattCallback)
        }
        if (!latch.await(timeoutMs.coerceAtLeast(1000), TimeUnit.MILLISECONDS)) {
            disconnect()
            return "Timed out connecting to EvaPulse-Sync"
        }
        lastError.get()?.let {
            disconnect()
            return it
        }
        if (!connected.get()) {
            disconnect()
            return "Failed to connect to EvaPulse-Sync"
        }
        return null
    }

    fun disconnect() {
        connected.set(false)
        ctrlChar = null
        dataChar = null
        try {
            gatt?.disconnect()
        } catch (_: Exception) {
        }
        try {
            gatt?.close()
        } catch (_: Exception) {
        }
        gatt = null
        notifyQueue.clear()
        connectLatch?.countDown()
        servicesLatch?.countDown()
        mtuLatch?.countDown()
        cccdLatch?.countDown()
        writeLatch?.countDown()
    }

    fun writeCtrl(data: ByteArray): String? {
        val characteristic = ctrlChar ?: return "BLE control characteristic is not ready"
        return writeCharacteristic(characteristic, data, withResponse = true)
    }

    fun writeData(data: ByteArray, withResponse: Boolean): String? {
        val characteristic = dataChar ?: return "BLE data characteristic is not ready"
        return writeCharacteristic(characteristic, data, withResponse)
    }

    fun recvNotify(timeoutMs: Long): String? {
        return try {
            notifyQueue.poll(timeoutMs.coerceAtLeast(1), TimeUnit.MILLISECONDS)
        } catch (_: InterruptedException) {
            Thread.currentThread().interrupt()
            null
        }
    }

    fun tryRecvNotify(): String? = notifyQueue.poll()

    private fun bluetoothAdapter(): BluetoothAdapter? {
        val manager = context.getSystemService(Context.BLUETOOTH_SERVICE) as? BluetoothManager
        return manager?.adapter ?: BluetoothAdapter.getDefaultAdapter()
    }

    private fun scanForDevice(adapter: BluetoothAdapter, timeoutMs: Long): BluetoothDevice? {
        val scanner = adapter.bluetoothLeScanner ?: run {
            lastError.set("BLE scanner is unavailable")
            return null
        }
        val found = AtomicReference<BluetoothDevice?>(null)
        val latch = CountDownLatch(1)
        val callback = object : ScanCallback() {
            override fun onScanResult(callbackType: Int, result: ScanResult?) {
                val device = result?.device ?: return
                val name = result.scanRecord?.deviceName ?: device.name
                val uuids = result.scanRecord?.serviceUuids.orEmpty()
                val uuidHit = uuids.any { it.uuid == SERVICE_UUID }
                if (name == DEVICE_NAME || uuidHit) {
                    found.set(device)
                    latch.countDown()
                }
            }

            override fun onScanFailed(errorCode: Int) {
                lastError.set("BLE scan failed ($errorCode)")
                latch.countDown()
            }
        }
        val filters = listOf(
            ScanFilter.Builder().setServiceUuid(ParcelUuid(SERVICE_UUID)).build(),
            ScanFilter.Builder().setDeviceName(DEVICE_NAME).build(),
        )
        val settings = ScanSettings.Builder()
            .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
            .build()
        return try {
            scanner.startScan(filters, settings, callback)
            val wait = timeoutMs.coerceIn(1000, 20_000)
            latch.await(wait, TimeUnit.MILLISECONDS)
            scanner.stopScan(callback)
            found.get()
        } catch (ex: Exception) {
            lastError.set(ex.message ?: "BLE scan failed")
            try {
                scanner.stopScan(callback)
            } catch (_: Exception) {
            }
            null
        }
    }

    private fun writeCharacteristic(
        characteristic: BluetoothGattCharacteristic,
        data: ByteArray,
        withResponse: Boolean,
    ): String? {
        val current = gatt ?: return "BLE is not connected"
        val writeType = if (withResponse) {
            BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
        } else {
            BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
        }
        var attempt = 0
        while (attempt < 40) {
            attempt += 1
            lastError.set(null)
            val latch = CountDownLatch(1)
            writeLatch = latch
            writeBusy.set(true)
            val started = writeCompat(current, characteristic, data, writeType)
            if (!started) {
                writeBusy.set(false)
                // Samsung Exynos stacks return false while a previous write is in flight.
                Thread.sleep(if (withResponse) 12 else 6)
                continue
            }
            val timeout = if (withResponse) 2500L else 800L
            if (!latch.await(timeout, TimeUnit.MILLISECONDS)) {
                writeBusy.set(false)
                if (!withResponse) {
                    // Some stacks never ack WRITE_TYPE_NO_RESPONSE; pace instead.
                    Thread.sleep(4)
                    return null
                }
                return "BLE write timed out"
            }
            writeBusy.set(false)
            lastError.get()?.let { return it }
            if (!withResponse) {
                Thread.sleep(2)
            }
            return null
        }
        return "BLE stack stayed busy; retry the transfer"
    }

    private fun writeCompat(
        gatt: BluetoothGatt,
        characteristic: BluetoothGattCharacteristic,
        data: ByteArray,
        writeType: Int,
    ): Boolean {
        return if (Build.VERSION.SDK_INT >= 33) {
            gatt.writeCharacteristic(characteristic, data, writeType) == BluetoothGatt.GATT_SUCCESS
        } else {
            @Suppress("DEPRECATION")
            characteristic.writeType = writeType
            @Suppress("DEPRECATION")
            characteristic.value = data
            @Suppress("DEPRECATION")
            gatt.writeCharacteristic(characteristic)
        }
    }

    private val gattCallback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(gatt: BluetoothGatt, status: Int, newState: Int) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                lastError.set("GATT connection error $status")
                connected.set(false)
                connectLatch?.countDown()
                return
            }
            if (newState == BluetoothProfile.STATE_CONNECTED) {
                connected.set(true)
                gatt.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH)
                val mtuLatchLocal = CountDownLatch(1)
                mtuLatch = mtuLatchLocal
                if (!gatt.requestMtu(512)) {
                    mtuLatchLocal.countDown()
                }
                Thread {
                    mtuLatchLocal.await(1500, TimeUnit.MILLISECONDS)
                    val servicesLatchLocal = CountDownLatch(1)
                    servicesLatch = servicesLatchLocal
                    if (!gatt.discoverServices()) {
                        lastError.set("Failed to discover EvaPulse GATT services")
                        connectLatch?.countDown()
                    }
                }.start()
            } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                connected.set(false)
                connectLatch?.countDown()
            }
        }

        override fun onMtuChanged(gatt: BluetoothGatt, mtu: Int, status: Int) {
            if (status == BluetoothGatt.GATT_SUCCESS) {
                negotiatedMtu.set(mtu)
            }
            mtuLatch?.countDown()
        }

        override fun onServicesDiscovered(gatt: BluetoothGatt, status: Int) {
            servicesLatch?.countDown()
            if (status != BluetoothGatt.GATT_SUCCESS) {
                lastError.set("GATT service discovery failed ($status)")
                connectLatch?.countDown()
                return
            }
            val service = gatt.getService(SERVICE_UUID)
            if (service == null) {
                lastError.set("EvaPulse GATT service was not found")
                connectLatch?.countDown()
                return
            }
            ctrlChar = service.getCharacteristic(CTRL_UUID)
            dataChar = service.getCharacteristic(DATA_UUID)
            val ctrl = ctrlChar
            if (ctrl == null || dataChar == null) {
                lastError.set("EvaPulse GATT characteristics were not found")
                connectLatch?.countDown()
                return
            }
            gatt.setCharacteristicNotification(ctrl, true)
            val cccd = ctrl.getDescriptor(CCCD_UUID)
            if (cccd == null) {
                lastError.set("EvaPulse notify descriptor is missing")
                connectLatch?.countDown()
                return
            }
            val cccdLatchLocal = CountDownLatch(1)
            cccdLatch = cccdLatchLocal
            val wrote = writeDescriptorCompat(gatt, cccd)
            if (!wrote) {
                lastError.set("Failed to enable EvaPulse notifications")
                connectLatch?.countDown()
                return
            }
            Thread {
                if (!cccdLatchLocal.await(2000, TimeUnit.MILLISECONDS)) {
                    lastError.compareAndSet(null, "Timed out enabling EvaPulse notifications")
                }
                connectLatch?.countDown()
            }.start()
        }

        override fun onDescriptorWrite(
            gatt: BluetoothGatt,
            descriptor: BluetoothGattDescriptor,
            status: Int,
        ) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                lastError.set("Failed to write CCCD ($status)")
            }
            cccdLatch?.countDown()
        }

        override fun onCharacteristicWrite(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            status: Int,
        ) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                lastError.set("BLE write failed ($status)")
            } else {
                lastError.set(null)
            }
            writeLatch?.countDown()
        }

        @Deprecated("Deprecated in Java")
        override fun onCharacteristicChanged(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
        ) {
            @Suppress("DEPRECATION")
            enqueueNotify(characteristic.value)
        }

        override fun onCharacteristicChanged(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray,
        ) {
            enqueueNotify(value)
        }
    }

    private fun writeDescriptorCompat(gatt: BluetoothGatt, descriptor: BluetoothGattDescriptor): Boolean {
        val value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
        return if (Build.VERSION.SDK_INT >= 33) {
            gatt.writeDescriptor(descriptor, value) == BluetoothGatt.GATT_SUCCESS
        } else {
            @Suppress("DEPRECATION")
            descriptor.value = value
            @Suppress("DEPRECATION")
            gatt.writeDescriptor(descriptor)
        }
    }

    private fun enqueueNotify(value: ByteArray?) {
        if (value == null || value.isEmpty()) {
            return
        }
        val text = value.toString(Charsets.UTF_8)
        if (!notifyQueue.offer(text)) {
            notifyQueue.poll()
            notifyQueue.offer(text)
        }
    }

    companion object {
        const val DEVICE_NAME = "EvaPulse-Sync"
        val SERVICE_UUID: UUID = UUID.fromString("e7a00001-5055-4c53-4500-000000000001")
        val CTRL_UUID: UUID = UUID.fromString("e7a00002-5055-4c53-4500-000000000001")
        val DATA_UUID: UUID = UUID.fromString("e7a00003-5055-4c53-4500-000000000001")
        val CCCD_UUID: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")
    }
}
