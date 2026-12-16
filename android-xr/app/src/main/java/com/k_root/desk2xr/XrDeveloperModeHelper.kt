package com.k_root.desk2xr

import android.content.Context
import android.content.Intent
import android.database.ContentObserver
import android.net.Uri
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.util.Log
import java.net.InetAddress
import java.net.NetworkInterface
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger

object XrDeveloperModeHelper {
    private const val TAG = "Desk2XR-DevMode"

    fun isDeveloperOptionsEnabled(context: Context): Boolean = try {
        Settings.Global.getInt(
            context.contentResolver,
            Settings.Global.DEVELOPMENT_SETTINGS_ENABLED,
            0
        ) == 1
    } catch (_: Throwable) {
        false
    }

    fun isUsbDebuggingEnabled(context: Context): Boolean = try {
        Settings.Global.getInt(
            context.contentResolver,
            Settings.Global.ADB_ENABLED,
            0
        ) == 1
    } catch (_: Throwable) {
        false
    }

    fun isWirelessDebuggingEnabled(context: Context): Boolean = try {
        Settings.Global.getInt(
            context.contentResolver,
            "adb_wifi_enabled",
            0
        ) == 1
    } catch (_: Throwable) {
        false
    }

    fun isAnyDebuggingEnabled(context: Context): Boolean =
        isUsbDebuggingEnabled(context) || isWirelessDebuggingEnabled(context)

    fun openDeviceInfoSettings(context: Context) {
        val primary = Intent(Settings.ACTION_DEVICE_INFO_SETTINGS).apply {
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        }
        val fallback = Intent(Settings.ACTION_SETTINGS).apply {
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        }
        try {
            context.startActivity(primary)
        } catch (_: Throwable) {
            try {
                context.startActivity(fallback)
            } catch (_: Throwable) {
            }
        }
    }

    fun openDeveloperOptionsSettings(context: Context) {
        val devIntent = Intent(Settings.ACTION_APPLICATION_DEVELOPMENT_SETTINGS).apply {
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        }
        try {
            context.startActivity(devIntent)
        } catch (_: Throwable) {
            openDeviceInfoSettings(context)
        }
    }

    fun registerSettingsObserver(context: Context, onChanged: () -> Unit): ContentObserver {
        val mainHandler = Handler(Looper.getMainLooper())
        val observer = object : ContentObserver(mainHandler) {
            override fun onChange(selfChange: Boolean) {
                mainHandler.post(onChanged)
            }

            override fun onChange(selfChange: Boolean, uri: Uri?) {
                mainHandler.post(onChanged)
            }
        }
        val cr = context.contentResolver
        val uris = listOfNotNull(
            Settings.Global.getUriFor(Settings.Global.DEVELOPMENT_SETTINGS_ENABLED),
            Settings.Global.getUriFor(Settings.Global.ADB_ENABLED),
            Settings.Global.getUriFor("adb_wifi_enabled"),
        )
        for (u in uris) {
            try {
                cr.registerContentObserver(u, false, observer)
            } catch (_: Throwable) {
            }
        }
        return observer
    }

    fun unregisterSettingsObserver(context: Context, observer: ContentObserver?) {
        if (observer == null) return
        try {
            context.contentResolver.unregisterContentObserver(observer)
        } catch (_: Throwable) {
        }
    }

    private fun localDeviceAddresses(): Set<String> {
        val out = HashSet<String>()
        out.add("127.0.0.1")
        out.add("::1")
        try {
            val ifaces = NetworkInterface.getNetworkInterfaces() ?: return out
            while (ifaces.hasMoreElements()) {
                val nif = ifaces.nextElement()
                val addrs = nif.inetAddresses
                while (addrs.hasMoreElements()) {
                    val addr = addrs.nextElement()
                    val host = addr.hostAddress?.substringBefore('%')
                    if (!host.isNullOrEmpty()) {
                        out.add(host)
                    }
                }
            }
        } catch (_: Throwable) {
        }
        return out
    }

    @Suppress("DEPRECATION")
    private fun extractAddresses(info: NsdServiceInfo): List<InetAddress> {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            val list = info.hostAddresses
            if (list.isNotEmpty()) return list
        }
        val single = info.host
        return if (single != null) listOf(single) else emptyList()
    }

    private fun isLocalServiceInfo(info: NsdServiceInfo, localAddrs: Set<String>): Boolean {
        val addrs = extractAddresses(info)
        if (addrs.isEmpty()) return false
        return addrs.any { addr ->
            val host = addr.hostAddress?.substringBefore('%') ?: ""
            addr.isLoopbackAddress || (host.isNotEmpty() && host in localAddrs)
        }
    }

    /**
     * Discovers this device's own local mDNS ADB port (e.g. `_adb-tls-connect._tcp.` or
     * `_adb-tls-pairing._tcp.`). Must be called off the main thread.
     */
    @Suppress("DEPRECATION")
    fun discoverLocalAdbPort(
        context: Context,
        serviceType: String = "_adb-tls-connect._tcp.",
        timeoutMs: Long = 700L,
    ): Int {
        val nsd = context.applicationContext.getSystemService(Context.NSD_SERVICE) as? NsdManager ?: return 0
        val localAddrs = localDeviceAddresses()
        val foundPort = AtomicInteger(0)
        val latch = CountDownLatch(1)
        val stopped = AtomicBoolean(false)

        val discListener = object : NsdManager.DiscoveryListener {
            override fun onDiscoveryStarted(regType: String) {}
            override fun onStartDiscoveryFailed(serviceType: String, errorCode: Int) {
                latch.countDown()
            }
            override fun onStopDiscoveryFailed(serviceType: String, errorCode: Int) {}
            override fun onDiscoveryStopped(serviceType: String) {}
            override fun onServiceLost(serviceInfo: NsdServiceInfo) {}

            override fun onServiceFound(serviceInfo: NsdServiceInfo) {
                if (stopped.get() || foundPort.get() > 0) return
                try {
                    nsd.resolveService(serviceInfo, object : NsdManager.ResolveListener {
                        override fun onResolveFailed(si: NsdServiceInfo, errorCode: Int) {}
                        override fun onServiceResolved(resolved: NsdServiceInfo) {
                            if (resolved.port in 1024..65535 && isLocalServiceInfo(resolved, localAddrs)) {
                                if (foundPort.compareAndSet(0, resolved.port)) {
                                    latch.countDown()
                                }
                            }
                        }
                    })
                } catch (_: Throwable) {
                }
            }
        }

        try {
            nsd.discoverServices(serviceType, NsdManager.PROTOCOL_DNS_SD, discListener)
            latch.await(timeoutMs, TimeUnit.MILLISECONDS)
        } catch (t: Throwable) {
            Log.d(TAG, "discoverLocalAdbPort failed ($serviceType): ${t.message}")
        } finally {
            stopped.set(true)
            try {
                nsd.stopServiceDiscovery(discListener)
            } catch (_: Throwable) {
            }
        }
        return foundPort.get()
    }

    /**
     * Watches this device's `_adb-tls-pairing._tcp.` mDNS service and invokes [onPortFound] on the
     * main thread as soon as a local pairing port appears. Returns a cleanup closure.
     */
    @Suppress("DEPRECATION")
    fun watchLocalPairingPort(context: Context, onPortFound: (Int) -> Unit): () -> Unit {
        val nsd = context.applicationContext.getSystemService(Context.NSD_SERVICE) as? NsdManager
            ?: return {}
        val mainHandler = Handler(Looper.getMainLooper())
        val stopped = AtomicBoolean(false)
        val localAddrs = localDeviceAddresses()

        val discListener = object : NsdManager.DiscoveryListener {
            override fun onDiscoveryStarted(regType: String) {}
            override fun onStartDiscoveryFailed(serviceType: String, errorCode: Int) {}
            override fun onStopDiscoveryFailed(serviceType: String, errorCode: Int) {}
            override fun onDiscoveryStopped(serviceType: String) {}
            override fun onServiceLost(serviceInfo: NsdServiceInfo) {}

            override fun onServiceFound(serviceInfo: NsdServiceInfo) {
                if (stopped.get()) return
                try {
                    nsd.resolveService(serviceInfo, object : NsdManager.ResolveListener {
                        override fun onResolveFailed(si: NsdServiceInfo, errorCode: Int) {}
                        override fun onServiceResolved(resolved: NsdServiceInfo) {
                            if (stopped.get()) return
                            val port = resolved.port
                            if (port in 1024..65535 && isLocalServiceInfo(resolved, localAddrs)) {
                                mainHandler.post {
                                    if (!stopped.get()) {
                                        onPortFound(port)
                                    }
                                }
                            }
                        }
                    })
                } catch (_: Throwable) {
                }
            }
        }

        try {
            nsd.discoverServices("_adb-tls-pairing._tcp.", NsdManager.PROTOCOL_DNS_SD, discListener)
        } catch (t: Throwable) {
            Log.d(TAG, "watchLocalPairingPort start failed: ${t.message}")
        }

        return {
            if (stopped.compareAndSet(false, true)) {
                try {
                    nsd.stopServiceDiscovery(discListener)
                } catch (_: Throwable) {
                }
            }
        }
    }
}
