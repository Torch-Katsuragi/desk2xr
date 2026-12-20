package com.k_root.desk2xr

import android.app.Activity
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.widget.Toast
import androidx.core.content.ContextCompat
import java.io.File
import java.util.concurrent.CopyOnWriteArraySet
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong

/**
 * Controls reverse streaming of XREAL AURA's screen/space to a paired PC host via standard
 * Android [android.media.projection.MediaProjection]. Strictly opt-in from AURA only:
 * defaults to OFF on every session, never auto-restores, and works without Developer Mode.
 */
object XrViewShareController {
    private const val TAG = "Desk2XR-XrView"
    private const val LEASE_SUFFIX = ".txt"
    private const val PREFS_NAME = "desk2xr_prefs"

    private const val KEY_EXCLUDE_CAPTURE = "xr_view_exclude_capture"
    private const val KEY_STOP_ON_SCREEN_OFF = "xr_view_stop_on_screen_off"

    const val DEFAULT_WIDTH = 1920
    const val DEFAULT_HEIGHT = 1200
    const val DEFAULT_DENSITY_DPI = 240
    const val DEFAULT_FPS = 60
    const val DEFAULT_BITRATE_BPS = 16_000_000

    data class CaptureMetrics(
        val width: Int,
        val height: Int,
        val densityDpi: Int,
        val fps: Int,
        val bitrateBps: Int,
    )

    private val mainHandler = Handler(Looper.getMainLooper())
    private val listeners = CopyOnWriteArraySet<() -> Unit>()
    private val sessionGen = AtomicLong(0L)
    private val stopFlag = AtomicBoolean(true)

    @Volatile
    private var appCtx: Context? = null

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
    var liveExcludeFromPcCapture: Boolean = false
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
    private var pendingMetrics: CaptureMetrics? = null

    @Volatile
    private var pendingExcludeCapture: Boolean = false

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

    private fun prefs(ctx: Context) =
        ctx.applicationContext.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    @Suppress("DEPRECATION")
    fun resolveDeviceCaptureMetrics(ctx: Context): CaptureMetrics {
        val dm = android.util.DisplayMetrics()
        val displayMgr = ctx.getSystemService(Context.DISPLAY_SERVICE) as? android.hardware.display.DisplayManager
        val display = displayMgr?.getDisplay(android.view.Display.DEFAULT_DISPLAY)
        if (display != null) {
            display.getRealMetrics(dm)
        } else {
            dm.setTo(ctx.resources.displayMetrics)
        }
        var w = if (dm.widthPixels > 0) dm.widthPixels else DEFAULT_WIDTH
        var h = if (dm.heightPixels > 0) dm.heightPixels else DEFAULT_HEIGHT
        val dpi = dm.densityDpi.coerceIn(120, 480)
        // Guard against raw side-by-side stereo displays (e.g. 3840x1200 -> 1920x1200 single-eye).
        if (w >= (h * 2.5f).toInt()) {
            w /= 2
        }
        val maxEdge = maxOf(w, h)
        if (maxEdge > 1920) {
            val scale = 1920.0 / maxEdge.toDouble()
            w = (w * scale).toInt()
            h = (h * scale).toInt()
        }
        w = (w and 1.inv()).coerceAtLeast(640)
        h = (h and 1.inv()).coerceAtLeast(360)
        val fps = DEFAULT_FPS
        val bitrateBps = ((w.toLong() * h.toLong() * DEFAULT_BITRATE_BPS.toLong()) /
            (DEFAULT_WIDTH.toLong() * DEFAULT_HEIGHT.toLong()))
            .toInt()
            .coerceIn(6_000_000, 24_000_000)
        return CaptureMetrics(
            width = w,
            height = h,
            densityDpi = dpi,
            fps = fps,
            bitrateBps = bitrateBps,
        )
    }

    fun getExcludeFromPcCapture(ctx: Context): Boolean {
        val v = prefs(ctx).getBoolean(KEY_EXCLUDE_CAPTURE, false)
        liveExcludeFromPcCapture = v
        return v
    }

    fun setExcludeFromPcCapture(ctx: Context, exclude: Boolean) {
        liveExcludeFromPcCapture = exclude
        prefs(ctx).edit().putBoolean(KEY_EXCLUDE_CAPTURE, exclude).apply()
    }

    fun getStopOnScreenOff(ctx: Context): Boolean =
        prefs(ctx).getBoolean(KEY_STOP_ON_SCREEN_OFF, true)

    fun setStopOnScreenOff(ctx: Context, enabled: Boolean) {
        prefs(ctx).edit().putBoolean(KEY_STOP_ON_SCREEN_OFF, enabled).apply()
    }

    // Best-effort cleanup of legacy lease files left by older app versions.
    fun cleanupStaleLeaseFile(ctx: Context) {
        try {
            val dir = ctx.getExternalFilesDir(null) ?: return
            val files = dir.listFiles() ?: return
            for (f: File in files) {
                if (f.name.startsWith("xr_view_lease") && f.name.endsWith(LEASE_SUFFIX)) {
                    try {
                        f.delete()
                    } catch (_: Throwable) {
                    }
                }
            }
        } catch (_: Throwable) {
        }
    }

    private fun ensureScreenOffReceiverRegistered(ctx: Context) {
        val app = ctx.applicationContext
        appCtx = app
        if (screenOffReceiver != null) return
        val recv = object : BroadcastReceiver() {
            override fun onReceive(context: Context?, intent: Intent?) {
                if (intent?.action == Intent.ACTION_SCREEN_OFF) {
                    if (getStopOnScreenOff(app)) {
                        Log.i(TAG, "Screen OFF detected — stopping AURA view stream")
                        stop(app)
                    } else {
                        Log.i(TAG, "Screen OFF detected — keeping AURA view stream active (setting OFF)")
                    }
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
        onNeedMediaProjection: () -> Unit,
    ) {
        stop(ctx, silent = true)

        val metrics = resolveDeviceCaptureMetrics(ctx)
        val excl = getExcludeFromPcCapture(ctx)
        liveExcludeFromPcCapture = excl

        val app = ctx.applicationContext
        appCtx = app
        val gen = sessionGen.incrementAndGet()
        stopFlag.set(false)
        isConnecting = true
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
        pendingMetrics = metrics
        pendingExcludeCapture = excl
        notifyListeners()

        mainHandler.post {
            if (sessionGen.get() == gen && pendingGen == gen && !stopFlag.get()) {
                onNeedMediaProjection()
            }
        }
    }

    fun onMediaProjectionResult(ctx: Context, resultCode: Int, data: Intent?) {
        val app = ctx.applicationContext
        appCtx = app
        val curGen = sessionGen.get()
        val metrics = pendingMetrics
        val excl = pendingExcludeCapture
        if (resultCode != Activity.RESULT_OK ||
            data == null ||
            metrics == null ||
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
        clearPendingPush()

        val gen = sessionGen.incrementAndGet()
        stopFlag.set(false)
        isConnecting = true
        isRunning = false
        activeMode = ""
        currentHostId = hKey
        currentHostName = hName
        liveExcludeFromPcCapture = excl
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
            putExtra(XrViewShareService.EXTRA_WIDTH, metrics.width)
            putExtra(XrViewShareService.EXTRA_HEIGHT, metrics.height)
            putExtra(XrViewShareService.EXTRA_DENSITY_DPI, metrics.densityDpi)
            putExtra(XrViewShareService.EXTRA_FPS, metrics.fps)
            putExtra(XrViewShareService.EXTRA_BITRATE_BPS, metrics.bitrateBps)
            putExtra(XrViewShareService.EXTRA_EXCLUDE_CAPTURE, excl)
            putExtra(XrViewShareService.EXTRA_SESSION_GEN, gen)
        }
        ContextCompat.startForegroundService(app, svcIntent)
    }

    internal fun onPushServiceRunning(gen: Long, hostName: String) {
        if (sessionGen.get() != gen || stopFlag.get()) return
        isConnecting = false
        isRunning = true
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
                val msg = if (errorDetail.contains(" 404 ")) {
                    AppI18n.s(app).xrViewHostUnsupportedToast
                } else {
                    AppI18n.fmt(AppI18n.s(app).xrViewFailedToastFmt, errorDetail)
                }
                showToast(app, msg)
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
        pendingMetrics = null
        pendingExcludeCapture = false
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

        if (app != null) {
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
}
