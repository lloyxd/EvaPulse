package com.evapulse.companion

import android.content.Context
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.net.wifi.WifiManager
import java.net.InetAddress
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicReference

/**
 * Resolves `evapulse.local` (and other `.local` names) to an IPv4 address.
 * Uses a Wi-Fi multicast lock plus NsdManager, then falls back to InetAddress.
 */
class MdnsBridge(private val context: Context) {
    fun resolve(hostname: String): String? {
        val host = hostname.trim().removePrefix("http://").removePrefix("https://")
            .substringBefore('/')
            .substringBefore(':')
            .ifBlank { return null }
        if (looksLikeIpv4(host)) {
            return host
        }
        val wifi = context.applicationContext.getSystemService(Context.WIFI_SERVICE) as? WifiManager
        val lock = wifi?.createMulticastLock("evapulse-mdns")?.apply {
            setReferenceCounted(false)
            acquire()
        }
        return try {
            resolveViaNsd(host) ?: resolveViaInet(host)
        } finally {
            try {
                if (lock?.isHeld == true) {
                    lock.release()
                }
            } catch (_: Exception) {
            }
        }
    }

    private fun resolveViaInet(host: String): String? {
        return try {
            val addresses = InetAddress.getAllByName(host)
            addresses.firstOrNull { it.hostAddress?.contains(':') != true }?.hostAddress
                ?: addresses.firstOrNull()?.hostAddress
        } catch (_: Exception) {
            null
        }
    }

    private fun resolveViaNsd(host: String): String? {
        val nsd = context.applicationContext.getSystemService(Context.NSD_SERVICE) as? NsdManager
            ?: return null
        val serviceName = host.removeSuffix(".local").removeSuffix(".")
        val found = AtomicReference<String?>(null)
        val latch = CountDownLatch(1)
        val listener = object : NsdManager.DiscoveryListener {
            override fun onStartDiscoveryFailed(serviceType: String?, errorCode: Int) {
                latch.countDown()
            }

            override fun onStopDiscoveryFailed(serviceType: String?, errorCode: Int) {}
            override fun onDiscoveryStarted(serviceType: String?) {}
            override fun onDiscoveryStopped(serviceType: String?) {}
            override fun onServiceLost(serviceInfo: NsdServiceInfo?) {}

            override fun onServiceFound(serviceInfo: NsdServiceInfo?) {
                if (serviceInfo == null) {
                    return
                }
                val name = serviceInfo.serviceName ?: return
                if (!name.equals(serviceName, ignoreCase = true) &&
                    !name.contains("evapulse", ignoreCase = true)
                ) {
                    return
                }
                try {
                    nsd.resolveService(serviceInfo, object : NsdManager.ResolveListener {
                        override fun onResolveFailed(serviceInfo: NsdServiceInfo?, errorCode: Int) {}
                        override fun onServiceResolved(resolved: NsdServiceInfo?) {
                            val addr = resolved?.host?.hostAddress
                            if (!addr.isNullOrBlank()) {
                                found.set(addr)
                                latch.countDown()
                            }
                        }
                    })
                } catch (_: Exception) {
                }
            }
        }
        return try {
            nsd.discoverServices("_http._tcp.", NsdManager.PROTOCOL_DNS_SD, listener)
            latch.await(1800, TimeUnit.MILLISECONDS)
            try {
                nsd.stopServiceDiscovery(listener)
            } catch (_: Exception) {
            }
            found.get()
        } catch (_: Exception) {
            null
        }
    }

    private fun looksLikeIpv4(value: String): Boolean {
        val parts = value.split('.')
        if (parts.size != 4) {
            return false
        }
        return parts.all { part -> part.toIntOrNull()?.let { it in 0..255 } == true }
    }
}
