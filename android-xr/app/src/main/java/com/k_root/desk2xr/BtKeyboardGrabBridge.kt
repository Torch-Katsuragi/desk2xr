package com.k_root.desk2xr

import android.content.Context
import android.view.InputDevice
import org.json.JSONObject
import java.io.OutputStreamWriter
import java.net.HttpURLConnection
import java.net.URL
import java.util.concurrent.Executors

object BtKeyboardGrabBridge {
    @Volatile
    var isGrabbingActive: Boolean = false
        private set

    @Volatile
    private var activeHostKey: String = ""

    @Volatile
    private var activeIp: String = ""

    @Volatile
    private var activePort: Int = 0

    @Volatile
    private var activeToken: String = ""

    private val executor = Executors.newSingleThreadExecutor { r ->
        Thread(r, "d2x-bt-grab").apply { isDaemon = true }
    }

    fun hasExternalBluetoothKeyboard(): Boolean {
        for (id in InputDevice.getDeviceIds()) {
            if (id <= 0) continue
            val d = InputDevice.getDevice(id) ?: continue
            if (d.isVirtual) continue
            if (d.name.contains("Desk2XR Spatial Keyboard", ignoreCase = true) ||
                d.name.contains("Desk2XR Spatial Mouse", ignoreCase = true)
            ) {
                continue
            }
            if (d.keyboardType == InputDevice.KEYBOARD_TYPE_ALPHABETIC) {
                return true
            }
        }
        return false
    }

    fun updateStreamFocus(
        context: Context,
        hostKey: String,
        hostIp: String,
        hostPort: Int,
        token: String,
        focused: Boolean,
    ) {
        if (focused) {
            if (!MonitorControlPrefs.isBtKbEvgrabEnabled(context)) {
                releaseIfActive(context)
                return
            }
            if (!XrDeveloperModeHelper.isAnyDebuggingEnabled(context)) {
                isGrabbingActive = false
                return
            }
            if (!hasExternalBluetoothKeyboard()) {
                releaseIfActive(context)
                return
            }
            if (hostIp.isEmpty() || hostPort <= 0 || token.isEmpty()) return
            if (isGrabbingActive && activeHostKey == hostKey) return
            if (isGrabbingActive && activeHostKey != hostKey) {
                val oldIp = activeIp
                val oldPort = activePort
                val oldTok = activeToken
                executor.execute { sendBtGrabRequest(oldIp, oldPort, oldTok, grab = false, adbPort = 0) }
            }
            val isUsb = hostIp == "127.0.0.1"
            val appCtx = context.applicationContext
            activeHostKey = hostKey
            activeIp = hostIp
            activePort = hostPort
            activeToken = token
            executor.execute {
                val adbPort = if (!isUsb && XrDeveloperModeHelper.isWirelessDebuggingEnabled(appCtx)) {
                    runCatching {
                        XrDeveloperModeHelper.discoverLocalAdbPort(appCtx, "_adb-tls-connect._tcp.", 700L)
                    }.getOrDefault(0)
                } else {
                    0
                }
                val ok = sendBtGrabRequest(hostIp, hostPort, token, grab = true, adbPort = adbPort)
                if (activeHostKey == hostKey) {
                    isGrabbingActive = ok
                }
            }
        } else {
            if (isGrabbingActive && (activeHostKey.isEmpty() || activeHostKey == hostKey)) {
                releaseIfActive(context)
            }
        }
    }

    fun releaseIfActive(context: Context? = null) {
        val wasActive = isGrabbingActive
        val ip = activeIp
        val port = activePort
        val tok = activeToken
        isGrabbingActive = false
        activeHostKey = ""
        if (!wasActive || ip.isEmpty() || port <= 0 || tok.isEmpty()) return
        executor.execute {
            sendBtGrabRequest(ip, port, tok, grab = false, adbPort = 0)
        }
    }

    private fun sendBtGrabRequest(
        ip: String,
        port: Int,
        token: String,
        grab: Boolean,
        adbPort: Int,
    ): Boolean {
        return try {
            val url = URL("http://$ip:$port/api/adb/bt_grab")
            val conn = (url.openConnection() as HttpURLConnection).apply {
                requestMethod = "POST"
                connectTimeout = 1800
                readTimeout = 2500
                doOutput = true
                setRequestProperty("Content-Type", "application/json")
                setRequestProperty("X-Desk2XR-Token", token)
            }
            val body = JSONObject().apply {
                put("grab", grab)
                put("adb_port", adbPort)
            }.toString()
            OutputStreamWriter(conn.outputStream, Charsets.UTF_8).use { it.write(body) }
            val code = conn.responseCode
            val text = try {
                (if (code in 200..299) conn.inputStream else conn.errorStream)
                    ?.bufferedReader()?.use { it.readText() }.orEmpty()
            } catch (_: Exception) {
                ""
            }
            conn.disconnect()
            if (code !in 200..299) return false
            val json = JSONObject(text)
            json.optBoolean("ok", false) && (!grab || json.optBoolean("grabbing", false))
        } catch (_: Exception) {
            false
        }
    }
}
