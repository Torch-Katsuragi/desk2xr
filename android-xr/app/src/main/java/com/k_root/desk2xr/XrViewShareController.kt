package com.k_root.desk2xr

import android.app.Activity
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import android.widget.Toast
import androidx.core.app.NotificationCompat
import androidx.core.content.ContextCompat
import java.io.BufferedInputStream
import java.io.File
import java.net.InetSocketAddress
import java.net.Socket
import java.security.SecureRandom
import java.util.concurrent.CopyOnWriteArraySet
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong
import kotlin.concurrent.thread

/**
 * Controls reverse streaming of XREAL AURA's Home Space composite to a paired Windows Host.
 * Strictly opt-in from AURA only: defaults to OFF on every session, never auto-restores,
 * and tears down on host disconnect, screen-off, heartbeat timeout, or PC preview window close.
 */
object XrViewShareController {
    private const val TAG = "Desk2XR-XrView"
    private const val LEASE_PREFIX = "xr_view_lease_"
    private const val LEASE_SUFFIX = ".txt"
    private const val PREFS_NAME = "desk2xr_prefs"
    private const val KEY_CAPTURE_MODE = "xr_view_capture_mode"
    private const val KEY_MODE_CHOSEN = "xr_view_mode_chosen"
    private const val ADB_NOTIF_CHANNEL_ID = "desk2xr_xr_view"
    private const val ADB_NOTIF_ID = 4103

    const val MODE_SINGLE_APP_NO_CAM = "single_app"
    const val MODE_FULL_MR_OS = "full_mr_os"
    const val MODE_FULL_MR_ADB = "full_mr_adb"

    const val STREAM_WIDTH = 1920
    const val STREAM_HEIGHT = 1200
    const val STREAM_BITRATE = 12_000_000

    private val mainHandler = Handler(Looper.getMainLooper())
    private val listeners = CopyOnWriteArraySet<() -> Unit>()
    private val secureRandom = SecureRandom()
    private val sessionGen = AtomicLong(0L)
    private val stopFlag = AtomicBoolean(true)

    @Volatile
    private var appCtx: Context? = null

    @Volatile
    private var activeAdbSocket: Socket? = null

    @Volatile
    private var adbThread: Thread? = null

    @Volatile
    private var screenOffReceiver: BroadcastReceiver? = null

    @Volatile
    var isRunning: Boolean = false
        private set

    @Volatile
    var isConnecting: Boolean = false
        private set

    @Volatile
    var activeMode: String = ""
        private set

    @Volatile
    var currentHostId: String = ""
        private set

    @Volatile
    var currentHostName: String = ""
        private set

    @Volatile
    private var pendingGen: Long = 0L

    @Volatile
    private var pendingPushIp: String = ""

    @Volatile
    private var pendingPushPort: Int = Desk2XRProtocol.DEFAULT_TCP_PORT

    @Volatile
    private var pendingPushToken: String = ""

    @Volatile
    private var pendingPushHostKey: String = ""

    @Volatile
    private var pendingPushHostName: String = ""

    @Volatile
    private var pendingCaptureMode: String = MODE_SINGLE_APP_NO_CAM

    fun addListener(l: () -> Unit) {
        listeners.add(l)
    }

    fun removeListener(l: () -> Unit) {
        listeners.remove(l)
    }

    private fun notifyListeners() {
        mainHandler.post {
            for (l in listeners) l.invoke()
        }
    }

    private fun showToast(ctx: Context, msg: String) {
        mainHandler.post {
            Toast.makeText(ctx.applicationContext, msg, Toast.LENGTH_SHORT).show()
        }
    }

    fun isActiveForHost(hostKey: String): Boolean {
        return (isRunning || isConnecting) && hostKey.isNotEmpty() && currentHostId == hostKey
    }

    fun isActiveForOtherHost(hostKey: String): Boolean {
        return (isRunning || isConnecting) && currentHostId.isNotEmpty() && currentHostId != hostKey
    }

    private fun normalizeCaptureMode(mode: String?): String = when (mode) {
        MODE_FULL_MR_OS -> MODE_FULL_MR_OS
        MODE_FULL_MR_ADB -> MODE_FULL_MR_ADB
        else -> MODE_SINGLE_APP_NO_CAM
    }

    fun getCaptureMode(ctx: Context): String {
        val raw = ctx.applicationContext
            .getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getString(KEY_CAPTURE_MODE, MODE_SINGLE_APP_NO_CAM)
        return normalizeCaptureMode(raw)
    }

    fun hasChosenCaptureMode(ctx: Context): Boolean {
        return ctx.applicationContext
            .getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getBoolean(KEY_MODE_CHOSEN, false)
    }

    fun setCaptureMode(ctx: Context, mode: String) {
        val norm = normalizeCaptureMode(mode)
        ctx.applicationContext
            .getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit()
            .putString(KEY_CAPTURE_MODE, norm)
            .putBoolean(KEY_MODE_CHOSEN, true)
            .apply()
    }

    private fun postAdbOngoingNotification(ctx: Context, hostName: String) {
        try {
            val nm = ctx.getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager ?: return
            val ch = NotificationChannel(
                ADB_NOTIF_CHANNEL_ID,
                "Desk2XR AURA View",
                NotificationManager.IMPORTANCE_LOW
            )
            nm.createNotificationChannel(ch)

            val stopIntent = Intent(ctx, XrViewShareService::class.java).apply {
                action = XrViewShareService.ACTION_STOP
            }
            val stopPending = PendingIntent.getService(
                ctx,
                ADB_NOTIF_ID,
                stopIntent,
                PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
            )
            val st = AppI18n.s(ctx)
            val notif = NotificationCompat.Builder(ctx, ADB_NOTIF_CHANNEL_ID)
                .setSmallIcon(android.R.drawable.presence_video_online)
                .setContentTitle(st.xrViewNotifTitle)
                .setContentText(AppI18n.fmt(st.xrViewNotifTextFmt, hostName))
                .setOngoing(true)
                .addAction(0, st.xrViewStopBtn, stopPending)
                .build()
            nm.notify(ADB_NOTIF_ID, notif)
        } catch (_: Throwable) {
        }
    }

    private fun cancelAdbOngoingNotification(ctx: Context?) {
        val app = ctx?.applicationContext ?: appCtx ?: return
        try {
            val nm = app.getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager ?: return
            nm.cancel(ADB_NOTIF_ID)
        } catch (_: Throwable) {
        }
    }

    fun cleanupStaleLeaseFile(ctx: Context) {
        try {
            val dir = ctx.getExternalFilesDir(null) ?: return
            val files = dir.listFiles() ?: return
            for (f in files) {
                if (f.name.startsWith("xr_view_lease") && f.name.endsWith(LEASE_SUFFIX)) {
                    try {
                        f.writeText("")
                        f.delete()
                    } catch (_: Throwable) {
                    }
                }
            }
        } catch (_: Throwable) {
        }
    }

    private fun deleteLeaseFileForNonce(ctx: Context, nonce: String) {
        if (nonce.isEmpty()) return
        try {
            val f = File(ctx.getExternalFilesDir(null) ?: return, "$LEASE_PREFIX$nonce$LEASE_SUFFIX")
            if (f.exists()) {
                f.writeText("")
                f.delete()
            }
        } catch (_: Throwable) {
        }
    }

    private fun writeLeaseNonce(ctx: Context, nonce: String): Boolean {
        return try {
            val dir = ctx.getExternalFilesDir(null) ?: return false
            if (!dir.exists()) dir.mkdirs()
            val f = File(dir, "$LEASE_PREFIX$nonce$LEASE_SUFFIX")
            f.writeText("$nonce\n")
            true
        } catch (t: Throwable) {
            Log.w(TAG, "writeLeaseNonce failed: ${t.message}")
            false
        }
    }

    private fun generateHexNonce32(): String {
        val bytes = ByteArray(16)
        secureRandom.nextBytes(bytes)
        val sb = StringBuilder(32)
        for (b in bytes) {
            val v = b.toInt() and 0xFF
            sb.append(Character.forDigit(v ushr 4, 16))
            sb.append(Character.forDigit(v and 0x0F, 16))
        }
        return sb.toString()
    }

    private fun ensureScreenOffReceiverRegistered(ctx: Context) {
        val app = ctx.applicationContext
        appCtx = app
        if (screenOffReceiver != null) return
        val recv = object : BroadcastReceiver() {
            override fun onReceive(context: Context?, intent: Intent?) {
                if (intent?.action == Intent.ACTION_SCREEN_OFF) {
                    Log.i(TAG, "Screen OFF detected — stopping AURA view stream")
                    stop(app)
                }
            }
        }
        screenOffReceiver = recv
        try {
            ContextCompat.registerReceiver(
                app,
                recv,
                IntentFilter(Intent.ACTION_SCREEN_OFF),
                ContextCompat.RECEIVER_NOT_EXPORTED
            )
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to register SCREEN_OFF receiver: ${t.message}")
        }
    }

    private fun unregisterScreenOffReceiver(ctx: Context?) {
        val app = ctx?.applicationContext ?: appCtx
        val recv = screenOffReceiver ?: return
        screenOffReceiver = null
        try {
            app?.unregisterReceiver(recv)
        } catch (_: Throwable) {
        }
    }

    fun start(
        ctx: Context,
        ip: String,
        port: Int,
        token: String,
        hostKey: String,
        hostName: String,
        adbPort: Int,
        captureMode: String = getCaptureMode(ctx),
        onNeedMediaProjection: (String) -> Unit,
    ) {
        stop(ctx, silent = true)

        val normMode = normalizeCaptureMode(captureMode)
        val app = ctx.applicationContext
        appCtx = app
        val gen = sessionGen.incrementAndGet()
        stopFlag.set(false)
        isConnecting = (normMode == MODE_FULL_MR_ADB)
        isRunning = false
        activeMode = ""
        currentHostId = hostKey
        currentHostName = hostName.ifEmpty { ip }
        pendingGen = gen
        pendingPushIp = ip
        pendingPushPort = port
        pendingPushToken = token
        pendingPushHostKey = hostKey
        pendingPushHostName = hostName.ifEmpty { ip }
        pendingCaptureMode = normMode
        notifyListeners()

        if (normMode != MODE_FULL_MR_ADB) {
            mainHandler.post {
                if (sessionGen.get() == gen && pendingGen == gen && !stopFlag.get()) {
                    onNeedMediaProjection(normMode)
                }
            }
            return
        }

        thread(start = true, name = "Desk2XR-XrView-Adb") {
            val nonce = generateHexNonce32()
            val leaseWritten = writeLeaseNonce(app, nonce)
            var sock: Socket? = null
            var handoffToPush = false
            var userStopped = false

            try {
                if (!leaseWritten) {
                    handoffToPush = true
                    return@thread
                }
                val s = Socket()
                s.tcpNoDelay = true
                sock = s
                activeAdbSocket = s
                if (stopFlag.get() || sessionGen.get() != gen) {
                    userStopped = true
                    return@thread
                }
                s.connect(InetSocketAddress(ip, port), 2500)
                if (stopFlag.get() || sessionGen.get() != gen) {
                    userStopped = true
                    return@thread
                }
                // Allow up to 15s for host ADB mDNS connect + SurfaceFlinger + screenrecord warmup
                s.soTimeout = 15000

                val path = "/xr_view?mode=adb&cap=$normMode&nonce=$nonce&adb_port=$adbPort&w=$STREAM_WIDTH&h=$STREAM_HEIGHT&bitrate=$STREAM_BITRATE"
                val req = buildString {
                    append("GET ").append(path).append(" HTTP/1.1\r\n")
                    append("Host: ").append(ip).append(":").append(port).append("\r\n")
                    append("Authorization: Bearer ").append(token).append("\r\n")
                    append("Connection: keep-alive\r\n\r\n")
                }
                val os = s.getOutputStream()
                os.write(req.toByteArray(Charsets.UTF_8))
                os.flush()

                val bis = BufferedInputStream(s.getInputStream())
                val statusLine = readHttpStatusLine(bis)
                val headers = readHttpHeaders(bis)

                if (stopFlag.get() || sessionGen.get() != gen) {
                    userStopped = true
                    return@thread
                }

                when {
                    statusLine.contains(" 200 ") -> {
                        activeMode = "adb"
                        isConnecting = false
                        isRunning = true
                        ensureScreenOffReceiverRegistered(app)
                        postAdbOngoingNotification(app, currentHostName)
                        notifyListeners()
                        val st = AppI18n.s(app)
                        showToast(app, AppI18n.fmt(st.xrViewStartedAdbToastFmt, currentHostName))

                        // Bidirectional keepalive & PC-initiated STOP watcher
                        s.soTimeout = 900
                        val buf = ByteArray(64)
                        val hbByte = byteArrayOf(0x01)
                        var stopTail = ""
                        var lastHostRxMs = SystemClock.elapsedRealtime()
                        var lastTxMs = lastHostRxMs
                        while (!stopFlag.get() && sessionGen.get() == gen) {
                            val nowMs = SystemClock.elapsedRealtime()
                            if (nowMs - lastTxMs >= 900L) {
                                os.write(hbByte)
                                os.flush()
                                lastTxMs = nowMs
                            }
                            val n = try {
                                bis.read(buf)
                            } catch (_: java.net.SocketTimeoutException) {
                                if (SystemClock.elapsedRealtime() - lastHostRxMs >= 3500L) {
                                    Log.i(TAG, "Host heartbeat timeout in ADB XR view mode")
                                    break
                                }
                                continue
                            }
                            if (n <= 0) break
                            lastHostRxMs = SystemClock.elapsedRealtime()
                            stopTail += String(buf, 0, n, Charsets.US_ASCII)
                            if (stopTail.contains("STOP")) break
                            if (stopTail.length > 3) {
                                stopTail = stopTail.takeLast(3)
                            }
                        }
                    }
                    statusLine.contains(" 404 ") -> {
                        val st = AppI18n.s(app)
                        showToast(app, st.xrViewHostUnsupportedToast)
                    }
                    statusLine.contains(" 409 ") -> {
                        val errBody = readSmallBody(bis, headers)
                        val errTag = extractJsonErrorTag(errBody)
                        if (errTag == "decoder_unavailable") {
                            val st = AppI18n.s(app)
                            showToast(app, AppI18n.fmt(st.xrViewFailedToastFmt, errTag))
                        } else {
                            handoffToPush = true
                        }
                    }
                    else -> {
                        val errBody = readSmallBody(bis, headers)
                        val errTag = extractJsonErrorTag(errBody).ifEmpty { statusLine.ifEmpty { "http_error" } }
                        val st = AppI18n.s(app)
                        showToast(app, AppI18n.fmt(st.xrViewFailedToastFmt, errTag))
                    }
                }
            } catch (t: Throwable) {
                if (!stopFlag.get() && sessionGen.get() == gen) {
                    Log.w(TAG, "ADB XR view stream ended: ${t.message}")
                    if (!isRunning && t is java.net.SocketTimeoutException) {
                        handoffToPush = true
                    } else if (!isRunning) {
                        val st = AppI18n.s(app)
                        showToast(app, AppI18n.fmt(st.xrViewFailedToastFmt, t.javaClass.simpleName))
                    }
                }
            } finally {
                // Only remove this specific session's lease file so rapid reconnect never races
                deleteLeaseFileForNonce(app, nonce)
                cancelAdbOngoingNotification(app)
                try {
                    sock?.close()
                } catch (_: Throwable) {
                }
                if (activeAdbSocket === sock) {
                    activeAdbSocket = null
                }
                val wasRunning = isRunning
                if (sessionGen.get() == gen) {
                    isConnecting = false
                    isRunning = false
                    activeMode = ""
                    if (handoffToPush && !stopFlag.get() && !userStopped && pendingGen == gen) {
                        notifyListeners()
                        mainHandler.post {
                            if (sessionGen.get() == gen && pendingGen == gen && !stopFlag.get()) {
                                onNeedMediaProjection(MODE_FULL_MR_OS)
                            }
                        }
                    } else {
                        clearPendingPush()
                        currentHostId = ""
                        currentHostName = ""
                        unregisterScreenOffReceiver(app)
                        notifyListeners()
                        if (wasRunning && !stopFlag.get()) {
                            showToast(app, AppI18n.s(app).xrViewStoppedToast)
                        }
                    }
                }
            }
        }.also { adbThread = it }
    }

    fun onMediaProjectionResult(ctx: Context, resultCode: Int, data: Intent?) {
        val app = ctx.applicationContext
        appCtx = app
        val curGen = sessionGen.get()
        if (resultCode != Activity.RESULT_OK ||
            data == null ||
            stopFlag.get() ||
            pendingGen != curGen ||
            pendingPushIp.isEmpty() ||
            pendingPushToken.isEmpty()
        ) {
            if (pendingGen == curGen) {
                clearStateAfterCancel(app)
            }
            return
        }
        val ip = pendingPushIp
        val port = pendingPushPort
        val token = pendingPushToken
        val hKey = pendingPushHostKey
        val hName = pendingPushHostName
        val capMode = pendingCaptureMode
        clearPendingPush()

        val gen = sessionGen.incrementAndGet()
        stopFlag.set(false)
        isConnecting = true
        isRunning = false
        activeMode = "push"
        currentHostId = hKey
        currentHostName = hName
        ensureScreenOffReceiverRegistered(app)
        notifyListeners()

        val svcIntent = Intent(app, XrViewShareService::class.java).apply {
            action = XrViewShareService.ACTION_START
            putExtra(XrViewShareService.EXTRA_RESULT_CODE, resultCode)
            putExtra(XrViewShareService.EXTRA_RESULT_DATA, data)
            putExtra(XrViewShareService.EXTRA_HOST_IP, ip)
            putExtra(XrViewShareService.EXTRA_HOST_PORT, port)
            putExtra(XrViewShareService.EXTRA_HOST_TOKEN, token)
            putExtra(XrViewShareService.EXTRA_HOST_ID, hKey)
            putExtra(XrViewShareService.EXTRA_HOST_NAME, hName)
            putExtra(XrViewShareService.EXTRA_CAPTURE_MODE, capMode)
            putExtra(XrViewShareService.EXTRA_SESSION_GEN, gen)
        }
        ContextCompat.startForegroundService(app, svcIntent)
    }

    internal fun onPushServiceRunning(gen: Long, hostName: String) {
        if (sessionGen.get() != gen || stopFlag.get()) return
        isConnecting = false
        isRunning = true
        activeMode = "push"
        currentHostName = hostName
        notifyListeners()
        appCtx?.let { app ->
            showToast(app, AppI18n.fmt(AppI18n.s(app).xrViewStartedPushToastFmt, hostName))
        }
    }

    internal fun onPushServiceStopped(gen: Long, errorDetail: String? = null) {
        if (sessionGen.get() != gen) return
        val wasRunning = isRunning
        clearPendingPush()
        isConnecting = false
        isRunning = false
        activeMode = ""
        currentHostId = ""
        currentHostName = ""
        unregisterScreenOffReceiver(appCtx)
        notifyListeners()
        appCtx?.let { app ->
            if (!errorDetail.isNullOrEmpty() && !stopFlag.get()) {
                showToast(app, AppI18n.fmt(AppI18n.s(app).xrViewFailedToastFmt, errorDetail))
            } else if (wasRunning && !stopFlag.get()) {
                showToast(app, AppI18n.s(app).xrViewStoppedToast)
            }
        }
    }

    fun isCurrentGeneration(gen: Long): Boolean = sessionGen.get() == gen && !stopFlag.get()

    private fun clearPendingPush() {
        pendingGen = 0L
        pendingPushIp = ""
        pendingPushToken = ""
        pendingPushHostKey = ""
        pendingPushHostName = ""
        pendingCaptureMode = MODE_SINGLE_APP_NO_CAM
    }

    private fun clearStateAfterCancel(ctx: Context) {
        sessionGen.incrementAndGet()
        clearPendingPush()
        isConnecting = false
        isRunning = false
        activeMode = ""
        currentHostId = ""
        currentHostName = ""
        unregisterScreenOffReceiver(ctx)
        notifyListeners()
    }

    fun stop(ctx: Context? = null, silent: Boolean = false) {
        val app = ctx?.applicationContext ?: appCtx
        val wasActive = isRunning || isConnecting
        stopFlag.set(true)
        sessionGen.incrementAndGet()
        clearPendingPush()

        val adbSock = activeAdbSocket
        activeAdbSocket = null
        if (adbSock != null) {
            thread(start = true, name = "Desk2XR-XrView-Close") {
                try {
                    adbSock.getOutputStream().write("STOP".toByteArray(Charsets.US_ASCII))
                    adbSock.getOutputStream().flush()
                } catch (_: Throwable) {
                }
                try {
                    adbSock.close()
                } catch (_: Throwable) {
                }
            }
        }

        if (app != null) {
            cleanupStaleLeaseFile(app)
            cancelAdbOngoingNotification(app)
            unregisterScreenOffReceiver(app)
            try {
                app.stopService(Intent(app, XrViewShareService::class.java))
            } catch (_: Throwable) {
            }
        }

        isConnecting = false
        isRunning = false
        activeMode = ""
        currentHostId = ""
        currentHostName = ""
        notifyListeners()
        if (!silent && wasActive && app != null) {
            showToast(app, AppI18n.s(app).xrViewStoppedToast)
        }
    }

    private fun readHttpStatusLine(bis: BufferedInputStream): String {
        val sb = StringBuilder()
        while (sb.length < 1024) {
            val b = bis.read()
            if (b < 0) break
            if (b == '\n'.code) break
            if (b != '\r'.code) sb.append(b.toChar())
        }
        return sb.toString()
    }

    private fun readHttpHeaders(bis: BufferedInputStream): Map<String, String> {
        val map = HashMap<String, String>()
        val line = StringBuilder()
        while (true) {
            line.clear()
            while (line.length < 4096) {
                val b = bis.read()
                if (b < 0) return map
                if (b == '\n'.code) break
                if (b != '\r'.code) line.append(b.toChar())
            }
            if (line.isEmpty()) return map
            val idx = line.indexOf(':')
            if (idx > 0) {
                map[line.substring(0, idx).trim().lowercase()] = line.substring(idx + 1).trim()
            }
        }
    }

    private fun readSmallBody(bis: BufferedInputStream, headers: Map<String, String>): String {
        val cl = headers["content-length"]?.toIntOrNull() ?: return ""
        if (cl <= 0 || cl > 4096) return ""
        val buf = ByteArray(cl)
        var off = 0
        while (off < cl) {
            val n = bis.read(buf, off, cl - off)
            if (n <= 0) break
            off += n
        }
        return String(buf, 0, off, Charsets.UTF_8)
    }

    private fun extractJsonErrorTag(json: String): String {
        val m = Regex("\"error\"\\s*:\\s*\"([^\"]{1,64})\"").find(json)
        return m?.groupValues?.getOrNull(1) ?: ""
    }
}
