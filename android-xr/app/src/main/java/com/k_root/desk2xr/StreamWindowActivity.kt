package com.k_root.desk2xr

import android.annotation.SuppressLint
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.SurfaceTexture
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.media.MediaFormat
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.Process
import android.os.SystemClock
import android.text.Editable
import android.text.InputType
import android.text.TextWatcher
import android.util.TypedValue
import android.view.Gravity
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.PointerIcon
import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.TextureView
import android.view.View
import android.view.WindowManager
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AppCompatActivity
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.OutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketTimeoutException
import java.net.URLEncoder
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.ln
import kotlin.math.sqrt

data class StreamLaunchParams(
    val launchSeq: Long,
    val uriStr: String,
    val ip: String,
    val hostId: String,
    val hostName: String,
    val port: Int,
    val token: String,
    val type: String,
    val id: String,
    val label: String,
    val isPrimary: Boolean,
    val fps: Int,
    val bitrate: Int,
    val codec: String,
    val srcWidth: Int,
    val srcHeight: Int,
    val isUsbWired: Boolean,
    val hostTopologyJson: String?,
    val showPlacementOverlay: Boolean,
    val overlayMonitorsJson: String?,
    val wasRestoredFromKill: Boolean = false,
) {
    companion object {
        fun fromIntent(intent: Intent, wasRestoredFromKill: Boolean): StreamLaunchParams {
            val ip = intent.getStringExtra("ip") ?: ""
            val hostId = intent.getStringExtra("hostId") ?: ""
            val hostKey = hostId.ifEmpty { ip }
            val srcType = intent.getStringExtra("type") ?: "monitor"
            val srcId = intent.getStringExtra("id") ?: "0"
            val uriStr = intent.dataString ?: StreamWindowRegistry.buildUri(hostKey, srcType, srcId).toString()
            return StreamLaunchParams(
                launchSeq = intent.getLongExtra("launchSeq", 0L),
                uriStr = uriStr,
                ip = ip,
                hostId = hostId,
                hostName = intent.getStringExtra("hostName") ?: "",
                port = intent.getIntExtra("port", Desk2XRProtocol.DEFAULT_TCP_PORT),
                token = intent.getStringExtra("token") ?: "",
                type = srcType,
                id = srcId,
                label = intent.getStringExtra("label") ?: "$srcType:$srcId",
                isPrimary = intent.getBooleanExtra("is_primary", false),
                fps = intent.getIntExtra("fps", 72),
                bitrate = intent.getIntExtra("bitrate", 50_000_000),
                codec = intent.getStringExtra("codec") ?: "h264",
                srcWidth = intent.getIntExtra("srcWidth", 1920),
                srcHeight = intent.getIntExtra("srcHeight", 1080),
                isUsbWired = intent.getBooleanExtra("isUsbWired", ip == "127.0.0.1") || ip == "127.0.0.1",
                hostTopologyJson = intent.getStringExtra("hostTopologyJson") ?: intent.getStringExtra("overlayMonitorsJson"),
                showPlacementOverlay = intent.getBooleanExtra("showPlacementOverlay", false),
                overlayMonitorsJson = intent.getStringExtra("overlayMonitorsJson"),
                wasRestoredFromKill = wasRestoredFromKill,
            )
        }

        fun fromFullSpaceSpec(
            spec: FullSpaceStreamSpec,
            launchSeq: Long,
            resolvedTopology: List<MonitorItem>,
        ): StreamLaunchParams {
            val topoJson = if (resolvedTopology.isNotEmpty()) {
                FullSpaceSessionController.encodeMonitorsTopologyJson(resolvedTopology)
            } else {
                spec.overlayMonitorsJson
            }
            return StreamLaunchParams(
                launchSeq = launchSeq,
                uriStr = spec.uriStr,
                ip = spec.ip,
                hostId = spec.hostId,
                hostName = spec.hostName,
                port = spec.port,
                token = spec.token,
                type = spec.type,
                id = spec.id,
                label = spec.label,
                isPrimary = spec.isPrimary,
                fps = spec.fps,
                bitrate = spec.bitrate,
                codec = spec.codec,
                srcWidth = spec.srcWidth,
                srcHeight = spec.srcHeight,
                isUsbWired = spec.isUsbWired,
                hostTopologyJson = topoJson,
                showPlacementOverlay = spec.showPlacementOverlay,
                overlayMonitorsJson = spec.overlayMonitorsJson,
                wasRestoredFromKill = false,
            )
        }
    }
}

open class StreamWindowActivity : AppCompatActivity() {
    internal var session: StreamPanelSession? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val params = StreamLaunchParams.fromIntent(intent, wasRestoredFromKill = (savedInstanceState != null))
        val s = StreamPanelSession(
            hostActivity = this,
            isFullSpacePanel = false,
            params = params,
            ownerHomeActivity = this,
        )
        session = s
        if (!s.start()) {
            return
        }
        setContentView(s.rootView)
    }

    override fun onStart() {
        super.onStart()
        session?.onHostStart()
    }

    override fun onResume() {
        super.onResume()
        session?.onHostResume()
    }

    override fun onPause() {
        super.onPause()
        session?.onHostPause()
    }

    override fun onStop() {
        super.onStop()
        session?.onHostStop()
    }

    override fun onDestroy() {
        super.onDestroy()
        session?.dispose()
        session = null
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        session?.onHostWindowFocusChanged(hasFocus)
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (session?.dispatchKeyEvent(event) == true) return true
        return super.dispatchKeyEvent(event)
    }

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
        if (session?.dispatchGenericMotionEvent(event) == true) return true
        return super.dispatchGenericMotionEvent(event)
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == StreamPanelSession.REQ_RECORD_AUDIO_VOICE_DECK &&
            grantResults.isNotEmpty() &&
            grantResults[0] == PackageManager.PERMISSION_GRANTED
        ) {
            session?.onRecordAudioPermissionGranted()
        }
    }
}

class StreamPanelSession(
    val hostActivity: AppCompatActivity,
    val isFullSpacePanel: Boolean,
    private val params: StreamLaunchParams,
    val ownerHomeActivity: StreamWindowActivity? = null,
) : SurfaceHolder.Callback {

    val isEmbeddedInFullSpacePanel: Boolean get() = isFullSpacePanel

    private val appContext: Context get() = hostActivity.applicationContext
    private val applicationContext: Context get() = hostActivity.applicationContext
    private val resources get() = hostActivity.resources
    private val mainExecutor get() = hostActivity.mainExecutor
    internal val isFinishing: Boolean get() = isDisposed || hostActivity.isFinishing
    internal val isDestroyed: Boolean get() = isDisposed || hostActivity.isDestroyed
    internal val isChangingConfigurations: Boolean get() = ownerHomeActivity?.isChangingConfigurations == true
    val taskId: Int get() = ownerHomeActivity?.taskId ?: -1

    @Volatile
    var isDisposed: Boolean = false
        private set

    private val disposedOnce = AtomicBoolean(false)

    val isAlive: Boolean
        get() = !isDisposed && !hostActivity.isFinishing && !hostActivity.isDestroyed

    private fun runOnMain(block: () -> Unit) {
        if (Looper.myLooper() == Looper.getMainLooper()) {
            block()
        } else {
            mainHandler.post(block)
        }
    }

    private fun runOnUiThread(block: () -> Unit) = runOnMain(block)

    private fun hasWindowFocus(): Boolean =
        if (isFullSpacePanel) {
            ::rootFrame.isInitialized && rootFrame.hasWindowFocus()
        } else {
            ownerHomeActivity?.hasWindowFocus() == true
        }

    private fun getSharedPreferences(name: String, mode: Int) =
        hostActivity.getSharedPreferences(name, mode)

    private fun getSystemService(name: String) =
        hostActivity.getSystemService(name)

    private fun checkSelfPermission(permission: String) =
        hostActivity.checkSelfPermission(permission)

    val rootView: FrameLayout
        get() = rootFrame

    fun closeSelfWindow() {
        if (isFullSpacePanel) {
            if (streamUriStr.isNotEmpty()) {
                FullSpaceSessionController.disposePanelOnly(streamUriStr)
            }
            dispose()
        } else {
            ownerHomeActivity?.finishAndRemoveTask()
        }
    }

    companion object {
        const val REQ_RECORD_AUDIO_VOICE_DECK = 1002
        private val rawKeyPacerHandler: Handler by lazy {
            val ht = android.os.HandlerThread("Desk2XR-RawKeyPacer", Process.THREAD_PRIORITY_URGENT_DISPLAY)
            ht.isDaemon = true
            ht.start()
            Handler(ht.looper)
        }
    }

    private lateinit var rootFrame: FrameLayout
    private lateinit var videoView: View
    private var surfaceView: SurfaceView? = null
    private var textureView: TextureView? = null
    private var ownedTextureSurface: Surface? = null
    private lateinit var imeCatcher: EditText
    private var settingsPageCtrl: MonitorSettingsPageController? = null
    private var settingsMonitorItem: MonitorItem? = null

    private var streamWaitBanner: TextView? = null
    private var placementOverlayView: View? = null
    private var fullSpaceChromeMenuHost: FrameLayout? = null
    private var quickDeckWrap: FrameLayout? = null
    private var quickDeckRow: LinearLayout? = null
    private val deckPills = ArrayList<TextView>()
    @Volatile
    private var viGEmPromptShown = false
    @Volatile
    private var pendingQualitySwitchToast = false
    private var deckCtrlBtn: TextView? = null
    private var deckShiftBtn: TextView? = null
    private var deckAltBtn: TextView? = null
    private var deckWinBtn: TextView? = null
    private var deckRightClickBtn: TextView? = null
    private var deckAltTabBtn: TextView? = null
    private var deckVoiceBtn: TextView? = null
    private var quickDeckEnabled = false
    private val deckPacketQueue = LinkedBlockingQueue<Pair<Int, ByteArray>>()
    private val controlPacketQueue = LinkedBlockingQueue<Pair<Int, ByteArray>>()
    private val pendingGamepadBySlot = Array(4) { java.util.concurrent.atomic.AtomicReference<ByteArray?>(null) }
    @Volatile
    private var isHostProtoV2 = false
    private var placementOverlayActive = false
    private var placementOverlayDismissing = false
    private var overlayMonitorBoxes: List<OverlayMonitorBox> = emptyList()
    private var hostTopologyJson: String? = null
    private val hasRenderedFirstFrame = AtomicBoolean(false)
    private val streamDisconnectedOverlay = AtomicBoolean(false)
    private var cachedNullPointerIcon: PointerIcon? = null

    private val mainHandler = Handler(Looper.getMainLooper())
    private val stopFlag = AtomicBoolean(false)
    private var surfaceReady = false
    private var currentSurface: Surface? = null

    private var streamSocket: Socket? = null
    private val sendQueue = LinkedBlockingQueue<ByteArray>()
    private var netThread: Thread? = null
    private var sendThread: Thread? = null

    private var codec: MediaCodec? = null
    private val codecLock = Any()
    private val codecRunning = AtomicBoolean(false)
    private var drainThread: Thread? = null
    @Volatile
    private var needKeyframe = true
    private val renderedFrames = AtomicInteger(0)
    private val inFlightDecFrames = AtomicInteger(0)
    private var wifiLowLatencyLock: WifiManager.WifiLock? = null
    private val wifiLockGuard = Any()
    private val usbUpgradeProbing = AtomicBoolean(false)
    private var statsTickCount = 0
    private val submitPtsUs = LongArray(64)
    private val submitNano = LongArray(64)
    private var submitIdx = 0
    private val decTimeLock = Any()
    private var decAccumNs = 0L
    private var decCount = 0
    private var codecWidth = 0
    private var codecHeight = 0
    private var codecIsHevc = false
    private var codecIs10Bit = false
    private var codecIsAv1 = false
    private var lastAppliedXrW = 0
    private var lastAppliedXrH = 0
    private var suppressAspectAdaptUntilMs = 0L
    private var aspectSnapGeneration = 0
    private var pendingDeferredHsmResizeW = 0
    private var pendingDeferredHsmResizeH = 0
    private var lastUserDragW = 0
    private var lastUserDragH = 0
    private var pendingSnapToUserArea = false
    private val aspectAdaptInFlight = AtomicBoolean(false)
    private val aspectAdaptRunnable = Runnable { performDebouncedAspectAdapt() }

    private var touchInputEnabled = true
    private var preferTouchMode = true
    private var aspectRatioLocked = true
    private var currentGestureIsTouch = true
    private val touchSlotOwner = IntArray(10) { -1 }
    private var rightClickArmed = false
    private var activeTouchBtn: Short = 1
    private var mouseDownSentBtn: Short = 0
    private var twoFingerRightArmed = false
    private data class HeldDispatchKey(val vk: Int, val isExt: Boolean)
    private val heldDispatchKeys = HashMap<Int, HeldDispatchKey>()
    private var isResettingIme = false
    private var softKbRequested = false

    private val pinchHoverStabilizer = PinchHoverStabilizer()

    @Volatile
    var isEffectiveWindowFocused: Boolean = false
        private set

    @Volatile
    var isHostCursorLocked: Boolean = false
        private set

    @Volatile
    private var fastUdpGamepadSender: ((ByteArray) -> Boolean)? = null

    @Volatile
    var isActivityStarted: Boolean = false
        private set
    private var groupPlacementVisualActive = false
    private var groupPlacementBanner: LinearLayout? = null

    @Volatile
    var stoppedAtUptimeMs: Long = 0L
        private set

    private val evictionCheckRunnable = Runnable { checkAndAutoCloseIfEvicted() }

    private val rawKeyPacerLock = Any()
    private val lastModTapUptimeByBit = HashMap<Int, Long>()
    private var deckScrollRepeatRunnable: Runnable? = null
    private val deckAltTabTimeoutRunnable = Runnable {
        val hk = hostKeyForRegistry()
        val cur = StreamWindowRegistry.getHostDeckState(hk)
        if (cur.altTab) {
            StreamWindowRegistry.setHostDeckState(hk, cur.copy(altTab = false))
        }
    }
    private val deckHeartbeatRunnable = object : Runnable {
        override fun run() {
            if (stopFlag.get() || isFinishing || isDestroyed) return
            val st = StreamWindowRegistry.getHostDeckState(hostKeyForRegistry())
            if (st.latched != 0 || st.altTab) {
                enqueueDeckStateToHost(Desk2XRProtocol.TYPE_DECK_STATE, st.latched, st.locked, 0)
                mainHandler.postDelayed(this, 900L)
            }
        }
    }
    private val deckStateListener: (String, StreamWindowRegistry.HostDeckState) -> Unit = { hk, st ->
        if (hk == hostKeyForRegistry() && !isFinishing && !isDestroyed) {
            updateQuickDeckButtonsUi()
            mainHandler.removeCallbacks(deckHeartbeatRunnable)
            if (st.latched != 0 || st.altTab) {
                mainHandler.postDelayed(deckHeartbeatRunnable, 900L)
            }
            if (!st.altTab) {
                mainHandler.removeCallbacks(deckAltTabTimeoutRunnable)
            }
        }
    }
    private val audioDeckListener: () -> Unit = {
        mainHandler.post {
            if (!isFinishing && !isDestroyed) {
                updateQuickDeckButtonsUi()
            }
        }
    }
    private val lastSlotScheduledUptimeMs = LongArray(512)
    private var minGlobalRawKeyUptimeMs = 0L
    @Volatile
    private var lastAndroidFallbackImeTapMs = 0L
    @Volatile
    private var isCrossStreamSelected = false

    private val crossDragLock = Any()
    @Volatile
    private var isCrossMonitorMouseDrag = false
    @Volatile
    private var cpmExtrapolatesOutOfBounds = false
    private var dragVirtualNx = 0f
    private var dragVirtualNy = 0f
    private var prevMotionNx = 0f
    private var prevMotionNy = 0f
    @Volatile
    private var dragDetachedByEdgeClamp = false
    private var lastUnclampedMotionMs = 0L
    private var cachedHasExternalMouse = false
    private var lastExtMouseCheckMs = 0L
    private var cachedHasDirectPhysMouse = false
    private var lastDirectPhysMouseCheckMs = 0L
    private var isLocalPointerCaptured = false
    private var localCapturedBtnMask = 0
    private var localCapturedFracX = 0f
    private var localCapturedFracY = 0f
    private var localCapturedWheelAccumV = 0f
    private var localCapturedWheelAccumH = 0f
    private val kbBridgeCursorListener: () -> Unit = {
        mainHandler.post {
            refreshSurfacePointerIcon()
            syncLocalPointerCaptureState()
        }
    }

    @Volatile
    var onStateChanged: (() -> Unit)? = null

    @Volatile
    var latestStatsLine: String = AppI18n.s().streamConnecting
        private set

    private var streamUriStr = ""
    @Volatile
    private var hostIp = ""
    private var hostId = ""
    private var hostKey = ""
    private var hostName = ""
    private var hostPort = Desk2XRProtocol.DEFAULT_TCP_PORT
    @Volatile
    private var token = ""
    @Volatile
    private var pendingHandover = false
    @Volatile
    private var currentIsUsb = false
    private var srcType = "monitor"
    private var srcId = "0"
    private var srcLabel = "Desk2XR"
    private var isPrimaryMonitorHint = false
    private var reqFps = 72
    private var reqBitrate = 50_000_000
    @Volatile
    private var reqCodec = "h264"
    private var initSrcW = 1920
    private var initSrcH = 1080
    private var wasRestoredFromKill = false
    private var launchSeq = 0L

    fun start(): Boolean {
        wasRestoredFromKill = params.wasRestoredFromKill
        launchSeq = params.launchSeq
        hostIp = params.ip
        hostId = params.hostId
        hostKey = hostId.ifEmpty { hostIp }
        hostName = params.hostName
        hostPort = params.port
        token = params.token
        srcType = params.type
        srcId = params.id
        srcLabel = params.label
        isPrimaryMonitorHint = params.isPrimary
        reqFps = params.fps
        reqBitrate = params.bitrate
        reqCodec = params.codec
        initSrcW = params.srcWidth
        initSrcH = params.srcHeight
        currentIsUsb = params.isUsbWired || hostIp == "127.0.0.1"
        touchInputEnabled = MonitorControlPrefs.isTouchEnabled(hostActivity, srcType, srcId, hostKey)
        preferTouchMode = MonitorControlPrefs.isPreferTouchMode(hostActivity, srcType, srcId, hostKey)
        aspectRatioLocked = MonitorControlPrefs.isAspectLocked(hostActivity, srcType, srcId, hostKey)
        quickDeckEnabled = MonitorControlPrefs.isQuickDeckEnabled(hostActivity, srcType, srcId, hostKey)
        streamUriStr = params.uriStr.ifEmpty { StreamWindowRegistry.buildUri(hostKey, srcType, srcId).toString() }
        if (hostIp.isEmpty() || token.isEmpty()) {
            closeSelfWindow()
            return false
        }
        hostTopologyJson = params.hostTopologyJson ?: params.overlayMonitorsJson
        val wantPlacementOverlay = !wasRestoredFromKill &&
            srcType == "monitor" &&
            params.showPlacementOverlay
        if (wantPlacementOverlay) {
            overlayMonitorBoxes = parseOverlayMonitorsJson(params.overlayMonitorsJson)
            placementOverlayActive = overlayMonitorBoxes.size >= 2 && overlayMonitorBoxes.any { it.id == srcId }
        }
        if (!isFullSpacePanel) {
            ownerHomeActivity?.title = if (hostName.isNotEmpty()) "[$hostName] $srcLabel" else srcLabel
        } else {
            isActivityStarted = true
            stoppedAtUptimeMs = 0L
        }

        StreamWindowRegistry.register(streamUriStr, this, launchSeq)
        StreamWindowRegistry.addListener(multiPcBorderListener)
        StreamWindowRegistry.addDeckListener(deckStateListener)
        AudioBridge.addListener(audioDeckListener)
        PcKeyboardBridge.addListener(kbBridgeCursorListener)
        ClipboardSyncCoordinator.init(hostActivity)
        PcKeyboardBridge.init(hostActivity)
        PcKeyboardBridge.ensureRestoredIfInactive(hostActivity)
        buildUi()
        updateMultiPcBorderUi()
        if (!isFullSpacePanel) {
            applyXrPreferredAspectRatio(initSrcW, initSrcH, aspectRatioLocked, snapNowIfUnlocked = true) {
                if (initSrcW > 3408 && aspectRatioLocked && !stopFlag.get() && !isFinishing && !isDestroyed) {
                    requestXrSpatialPixelSize(initSrcW, initSrcH)
                }
            }
            requestXrSpatialPixelSize(initSrcW, initSrcH)
            suppressAspectAdaptUntilMs = SystemClock.uptimeMillis() + 1800L
            mainHandler.postDelayed({ StreamWindowRegistry.purgeZombieTasks(hostActivity) }, 1200)
        } else {
            suppressAspectAdaptUntilMs = SystemClock.uptimeMillis() + 1800L
            setGroupPlacementVisualMode(FullSpaceSessionController.isGroupPlacementActiveForUri(streamUriStr))
        }
        return true
    }

    fun hostKeyForRegistry(): String = hostKey.ifEmpty { hostIp }

    fun sourceIdForRegistry(): String = srcId

    fun isPrimaryMonitor(): Boolean = (srcType == "monitor" && isPrimaryMonitorHint)

    fun isMonitorStream(): Boolean = (srcType == "monitor")

    private fun isPlacementOverlayShowing(): Boolean =
        placementOverlayActive && !placementOverlayDismissing && placementOverlayView?.visibility == View.VISIBLE

    fun updateOverlayMonitorLayout(monitors: List<MonitorItem>) {
        if (monitors.isNotEmpty()) {
            hostTopologyJson = FullSpaceSessionController.encodeMonitorsTopologyJson(monitors)
        }
        if (!isPlacementOverlayShowing()) return
        val next = monitors.mapNotNull { m ->
            if (m.id.isNotEmpty() && m.width > 0 && m.height > 0) {
                OverlayMonitorBox(m.id, m.x, m.y, m.width, m.height)
            } else null
        }
        if (next.size >= 2 && next.any { it.id == srcId } && next != overlayMonitorBoxes) {
            overlayMonitorBoxes = next
            placementOverlayView?.invalidate()
        }
    }

    private fun updatePlacementOverlayLayoutSize(pw: Int, ph: Int) {
        val ov = placementOverlayView ?: return
        if (pw <= 0 || ph <= 0) return
        val targetW = (pw * 0.27f).toInt().coerceIn(dp(150), dp(320))
        val targetH = (ph * 0.27f).toInt().coerceIn(dp(105), dp(220))
        val lp = (ov.layoutParams as? FrameLayout.LayoutParams) ?: return
        if (lp.width != targetW || lp.height != targetH) {
            lp.width = targetW
            lp.height = targetH
            ov.layoutParams = lp
        }
    }

    private fun dismissPlacementOverlay() {
        if (!placementOverlayActive || placementOverlayDismissing) return
        placementOverlayDismissing = true
        placementOverlayActive = false
        val view = placementOverlayView ?: return
        view.isClickable = false
        view.animate()
            .alpha(0f)
            .setDuration(160L)
            .withEndAction { view.visibility = View.GONE }
            .start()
    }

    private val multiPcBorderListener: () -> Unit = {
        runOnUiThread { updateMultiPcBorderUi() }
    }

    private fun computeMultiPcBorderPx(): Int {
        val density = resources.displayMetrics.density
        if (isEmbeddedInFullSpacePanel) {
            return (8.5f * density).toInt().coerceIn(8, 12)
        }
        val minPx = (7f * density).toInt().coerceAtLeast(7)
        val maxPx = (17f * density).toInt().coerceAtLeast(minPx)
        val w = if (::rootFrame.isInitialized && rootFrame.width > 0) rootFrame.width else initSrcW
        val h = if (::rootFrame.isInitialized && rootFrame.height > 0) rootFrame.height else initSrcH
        val minEdge = minOf(w, h).coerceAtLeast(1)
        return (minEdge * 0.008f).toInt().coerceIn(minPx, maxPx)
    }

    private fun updateMultiPcBorderUi() {
        if (!::rootFrame.isInitialized || isFinishing || isDestroyed) return
        val fullSpaceRim = isEmbeddedInFullSpacePanel
        rootFrame.setBackgroundColor(if (fullSpaceRim) Color.TRANSPARENT else Color.BLACK)
        val pad = computeMultiPcBorderPx()
        if (rootFrame.paddingLeft != pad || rootFrame.paddingTop != pad ||
            rootFrame.paddingRight != pad || rootFrame.paddingBottom != pad) {
            rootFrame.setPadding(pad, pad, pad, pad)
            updateSurfaceAspectRatio()
        }
        val showBorder = HostColorStore.isMultiPcBorderEnabled(hostActivity) &&
            StreamWindowRegistry.activeHostKeys().size >= 2
        val accent = HostColorStore.colorIntForHost(hostActivity, hostKeyForRegistry())
        val density = resources.displayMetrics.density
        val existing = rootFrame.foreground as? MultiPcBorderDrawable
        if (existing != null && existing.accentColor == accent && existing.isColored == showBorder && existing.drawXrSystemRim == fullSpaceRim) {
            existing.padPx = pad
            existing.invalidateSelf()
        } else {
            rootFrame.foreground = MultiPcBorderDrawable(
                accent,
                showBorder,
                pad,
                density,
                { if (::videoView.isInitialized) videoView else null },
                { quickDeckWrap },
                drawXrSystemRim = fullSpaceRim,
            )
        }
    }

    fun onHostStart() {
        isActivityStarted = true
        stoppedAtUptimeMs = 0L
        mainHandler.removeCallbacks(evictionCheckRunnable)
    }

    fun onHostResume() {
        updateMultiPcBorderUi()
        if (isFullSpacePanel) {
            setGroupPlacementVisualMode(FullSpaceSessionController.isGroupPlacementActiveForUri(streamUriStr))
        }
    }

    fun setGroupPlacementVisualMode(active: Boolean) {
        val apply = {
            groupPlacementVisualActive = active
            if (active) {
                releaseLocalWindowHeldInputs(cancelTouchAndMouse = true)
            }
            if (::rootFrame.isInitialized) {
                rootFrame.alpha = if (active) 0.62f else 1.0f
            }
            if (::videoView.isInitialized) {
                videoView.alpha = if (active) 0.58f else if (streamDisconnectedOverlay.get()) 0.45f else 1.0f
            }
            if (active && ::rootFrame.isInitialized) {
                val s = AppI18n.s(hostActivity)
                val banner = groupPlacementBanner ?: LinearLayout(hostActivity).apply {
                    orientation = LinearLayout.VERTICAL
                    gravity = Gravity.CENTER
                    isClickable = false
                    isFocusable = false
                    val accent = HostColorStore.colorIntForHost(hostActivity, hostKeyForRegistry())
                    background = GradientDrawable().apply {
                        setColor(Color.parseColor("#DD141820"))
                        cornerRadius = dp(18).toFloat()
                        setStroke(dp(2), accent)
                    }
                    setPadding(dp(28), dp(18), dp(28), dp(18))
                    addView(TextView(hostActivity).apply {
                        text = s.groupMoveBannerTitle
                        textSize = 22f
                        setTypeface(null, Typeface.BOLD)
                        setTextColor(Color.parseColor("#F8FAFC"))
                        gravity = Gravity.CENTER
                    })
                    addView(TextView(hostActivity).apply {
                        text = s.groupMoveBannerSub
                        textSize = 14f
                        setTextColor(Color.parseColor("#CBD5E1"))
                        gravity = Gravity.CENTER
                        setPadding(0, dp(6), 0, 0)
                    })
                    layoutParams = FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.WRAP_CONTENT,
                        FrameLayout.LayoutParams.WRAP_CONTENT,
                        Gravity.CENTER
                    )
                }.also {
                    groupPlacementBanner = it
                    rootFrame.addView(it)
                }
                banner.visibility = View.VISIBLE
                banner.bringToFront()
            } else {
                groupPlacementBanner?.visibility = View.GONE
            }
        }
        runOnMain(apply)
    }

    fun matchesHostKey(targetKey: String): Boolean {
        return targetKey.isNotEmpty() && (hostKey == targetKey || hostId == targetKey || hostIp == targetKey)
    }

    fun getSyncEndpointSnapshot(): ClipboardSyncCoordinator.SyncHostEndpoint? {
        val key = hostKey.ifEmpty { hostIp }
        val ip = hostIp
        val tok = token
        if (key.isEmpty() || ip.isEmpty() || tok.isEmpty()) return null
        return ClipboardSyncCoordinator.SyncHostEndpoint(key, ip, hostPort, tok)
    }

    fun onTransportUpdated(newIp: String, newToken: String, isUsbWired: Boolean = newIp == "127.0.0.1") {
        if (newIp.isEmpty() || newIp == hostIp) return
        hostIp = newIp
        currentIsUsb = isUsbWired || newIp == "127.0.0.1"
        if (newToken.isNotEmpty()) {
            token = newToken
        }
        pendingHandover = true
        notifyStatsChanged(AppI18n.s(hostActivity).streamSwitchingRoute)
        Thread {
            try { streamSocket?.close() } catch (_: Exception) {}
        }.start()
    }

    private fun persistHostCodecFallback(fallbackCodec: String) {
        reqCodec = fallbackCodec
        if (hostKey.isNotEmpty()) {
            getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                .edit()
                .putString("selected_codec_$hostKey", fallbackCodec)
                .apply()
        }
        notifyStateChanged()
    }

    fun onStreamQualityUpdated(newCodec: String, newBitrateMbps: Int) {
        val nextCodec = newCodec.lowercase().trim().ifEmpty { reqCodec }
        val nextBitrate = (newBitrateMbps.coerceIn(5, 300) * 1_000_000)
        val changed = (nextCodec != reqCodec || nextBitrate != reqBitrate)
        reqCodec = nextCodec
        reqBitrate = nextBitrate
        if (!changed) return
        pendingQualitySwitchToast = true
        notifyStateChanged()
        pendingHandover = true
        Thread {
            try { streamSocket?.close() } catch (_: Exception) {}
        }.start()
    }

    fun promptViGEmInstallDialog() {
        mainHandler.post {
            if (viGEmPromptShown || stopFlag.get() || isFinishing || isDestroyed) return@post
            if (hostIp.isEmpty() || token.isEmpty()) return@post
            viGEmPromptShown = true
            val s = AppI18n.s(hostActivity)
            MaterialAlertDialogBuilder(hostActivity)
                .setTitle(s.vigemInstallDialogTitle)
                .setMessage(s.vigemInstallDialogBody)
                .setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(s.vigemInstallNowBtn) { _, _ ->
                    Toast.makeText(hostActivity, s.vigemInstallLaunching, Toast.LENGTH_LONG).show()
                    val ipSnap = hostIp
                    val portSnap = hostPort
                    val tokSnap = token
                    Thread {
                        val msg = try {
                            val res = Desk2XRProtocol.triggerHostSetupAction(ipSnap, portSnap, tokSnap, "install_vigem")
                            if (res.ok) s.vigemInstallLaunched else "${s.vigemInstallFailed}: ${res.error}"
                        } catch (e: Exception) {
                            "${s.vigemInstallFailed}: ${e.message ?: "error"}"
                        }
                        mainHandler.post {
                            if (!isFinishing && !isDestroyed) {
                                Toast.makeText(hostActivity, msg, Toast.LENGTH_LONG).show()
                            }
                        }
                    }.apply { isDaemon = true; start() }
                }
                .show()
        }
    }

    private fun cancelCrossMonitorMouseDrag() {
        synchronized(crossDragLock) {
            isCrossMonitorMouseDrag = false
            dragDetachedByEdgeClamp = false
        }
        StreamWindowRegistry.clearActiveMouseDragStream(this)
    }

    fun onHostPause() {
        cancelCrossMonitorMouseDrag()
        releaseLocalWindowHeldInputs(cancelTouchAndMouse = true)
        pushWindowFocusState(forceUnfocused = true)
    }

    fun onHostStop() {
        isActivityStarted = false
        stoppedAtUptimeMs = SystemClock.uptimeMillis()
        mainHandler.removeCallbacks(evictionCheckRunnable)
        if (!isFullSpacePanel && !isFinishing && !isDestroyed && !isChangingConfigurations) {
            mainHandler.postDelayed(evictionCheckRunnable, 450L)
        }
    }

    private fun checkAndAutoCloseIfEvicted() {
        if (isFullSpacePanel || isActivityStarted || isFinishing || isDestroyed || isChangingConfigurations) return
        if (StreamWindowRegistry.shouldAutoCloseStoppedStream(this)) {
            android.util.Log.i("Desk2XR", "Auto-closing evicted/minimized XR stream window: $streamUriStr")
            if (!StreamWindowRegistry.close(applicationContext, android.net.Uri.parse(streamUriStr))) {
                closeSelfWindow()
            }
        }
    }

    fun dispose() {
        if (!disposedOnce.compareAndSet(false, true)) return
        isDisposed = true
        stopFlag.set(true)
        isActivityStarted = false
        mainHandler.removeCallbacks(evictionCheckRunnable)
        mainHandler.removeCallbacks(deckHeartbeatRunnable)
        mainHandler.removeCallbacks(deckAltTabTimeoutRunnable)
        stopDeckScrollRepeat()
        cancelCrossMonitorMouseDrag()
        isCrossStreamSelected = false
        isEffectiveWindowFocused = false
        isHostCursorLocked = false
        fastUdpGamepadSender = null
        syncLocalPointerCaptureState()
        PcKeyboardBridge.refreshRemoteStreamFocusState()
        mainHandler.removeCallbacks(aspectAdaptRunnable)
        rawKeyPacerHandler.removeCallbacksAndMessages(this)
        onStateChanged = null
        MonitorSettingsCoordinator.clearIfMatches(srcId, hostKey)
        AudioBridge.removeListener(audioDeckListener)
        PcKeyboardBridge.removeListener(kbBridgeCursorListener)
        StreamWindowRegistry.removeListener(multiPcBorderListener)
        StreamWindowRegistry.removeDeckListener(deckStateListener)
        StreamWindowRegistry.unregister(streamUriStr, this)
        StreamWindowRegistry.clearHostDeckStateIfNoWindows(hostKeyForRegistry())
        if (StreamWindowRegistry.findGamepadTargetWindow() == null) {
            GamepadRouter.releaseAllToNeutral()
        }
        try { streamSocket?.close() } catch (_: Exception) {}
        releaseCodec()
        try { ownedTextureSurface?.release() } catch (_: Throwable) {}
        ownedTextureSurface = null
        surfaceReady = false
        currentSurface = null
        updateLowLatencyWifiLock(false)
    }

    private fun updateLowLatencyWifiLock(activeWifiStream: Boolean) {
        synchronized(wifiLockGuard) {
            if (activeWifiStream && Build.VERSION.SDK_INT >= 29) {
                try {
                    if (wifiLowLatencyLock == null) {
                        val wm = applicationContext.getSystemService(WifiManager::class.java)
                        @Suppress("DEPRECATION")
                        wifiLowLatencyLock = wm?.createWifiLock(WifiManager.WIFI_MODE_FULL_LOW_LATENCY, "Desk2XR:LowLatencyStream")?.apply {
                            setReferenceCounted(false)
                        }
                    }
                    if (wifiLowLatencyLock?.isHeld == false) {
                        wifiLowLatencyLock?.acquire()
                    }
                } catch (_: Exception) {
                }
            } else {
                try {
                    if (wifiLowLatencyLock?.isHeld == true) {
                        wifiLowLatencyLock?.release()
                    }
                } catch (_: Exception) {
                }
            }
        }
    }

    fun buildHostSessionSnapshot(curMonitor: MonitorItem? = null): MonitorSettingsCoordinator.SessionSnapshot {
        val globalSnap = MonitorSettingsCoordinator.snapshot
        if (globalSnap.hostKey == hostKey) {
            return globalSnap.copy(
                ip = hostIp,
                port = hostPort,
                token = token,
                hostKey = hostKey,
                hostName = hostName.ifEmpty { globalSnap.hostName }
            )
        }
        val savedProf = HostDisplayProfileStore.load(applicationContext, hostKey)
        return MonitorSettingsCoordinator.SessionSnapshot(
            ip = hostIp,
            port = hostPort,
            token = token,
            hostKey = hostKey,
            hostName = hostName,
            arOnlyMode = savedProf?.arOnlyMode ?: false,
            virtualCount = savedProf?.virtualMonitors?.size ?: 2,
            selectedFps = reqFps,
            selectedBitrateMbps = (reqBitrate / 1_000_000).coerceAtLeast(1),
            selectedCodec = reqCodec,
            monitors = listOfNotNull(curMonitor ?: settingsMonitorItem)
        )
    }

    fun buildTestTelemetryJson(): org.json.JSONObject = org.json.JSONObject().apply {
        put("uri", streamUriStr)
        put("hostKey", hostKeyForRegistry())
        put("type", srcType)
        put("id", srcId)
        put("label", srcLabel)
        put("embeddedInFullSpace", isEmbeddedInFullSpacePanel)
        put("activityStarted", isActivityStarted)
        put("surfaceReady", surfaceReady)
        put("hasFirstFrame", hasRenderedFirstFrame.get())
        put("renderedFrames", renderedFrames.get())
        put("codecWidth", codecWidth)
        put("codecHeight", codecHeight)
        put("windowWidthPx", if (::rootFrame.isInitialized) rootFrame.width else 0)
        put("windowHeightPx", if (::rootFrame.isInitialized) rootFrame.height else 0)
        put("taskId", taskId)
        put("isWindowVisible", if (isFullSpacePanel) (::rootFrame.isInitialized && rootFrame.visibility == View.VISIBLE) else (ownerHomeActivity?.window?.decorView?.visibility == View.VISIBLE))
    }

    fun buildSnapshotSpec(): FullSpaceStreamSpec {
        val resolvedUri = streamUriStr.ifEmpty { StreamWindowRegistry.buildUri(hostKeyForRegistry(), srcType, srcId).toString() }
        val (homeW, homeH) = if (!isEmbeddedInFullSpacePanel && ::rootFrame.isInitialized && rootFrame.width > 0 && rootFrame.height > 0) {
            rootFrame.width to rootFrame.height
        } else {
            FullSpaceSessionController.getSavedHomeBoundsForUri(resolvedUri) ?: (0 to 0)
        }
        return FullSpaceStreamSpec(
            uriStr = resolvedUri,
            hostKey = hostKeyForRegistry(),
            ip = hostIp,
            hostId = hostId,
            hostName = hostName,
            isUsbWired = currentIsUsb,
            port = hostPort,
            token = token,
            type = srcType,
            id = srcId,
            label = srcLabel,
            fps = reqFps,
            bitrate = reqBitrate,
            codec = reqCodec,
            srcWidth = if (codecWidth > 0) codecWidth else initSrcW,
            srcHeight = if (codecHeight > 0) codecHeight else initSrcH,
            isPrimary = isPrimaryMonitorHint,
            overlayMonitorsJson = hostTopologyJson,
            homeWindowWidthPx = homeW,
            homeWindowHeightPx = homeH,
        )
    }

    fun openMonitorSettingsFromChrome() {
        val existing = settingsMonitorItem
        if (existing != null) {
            showSettingsOverlay(existing)
            return
        }
        val fallback = MonitorItem(
            id = srcId,
            name = srcLabel,
            device = srcId,
            x = 0,
            y = 0,
            width = if (codecWidth > 0) codecWidth else initSrcW,
            height = if (codecHeight > 0) codecHeight else initSrcH,
            refreshHz = reqFps.coerceAtLeast(30),
            dpiPercent = 100,
            isPrimary = isPrimaryMonitorHint,
            isVirtual = srcId.startsWith("VIRTUAL"),
        )
        showSettingsOverlay(fallback)
        Thread {
            try {
                val res = Desk2XRProtocol.fetchSources(hostIp, hostPort, token)
                val live = res.monitors.firstOrNull { it.id == srcId || it.device == srcId }
                if (live != null) {
                    refreshSettingsOverlayIfOpen(res.monitors)
                }
            } catch (_: Exception) {
            }
        }.apply { isDaemon = true; start() }
    }

    fun isSettingsOverlayVisible(): Boolean =
        settingsPageCtrl?.rootView?.visibility == View.VISIBLE

    fun isChromeMenuOverlayVisible(): Boolean =
        fullSpaceChromeMenuHost?.visibility == View.VISIBLE

    fun presentFullSpaceChromeMenu(menuOverlay: View, open: Boolean): Int {
        if (isFinishing || isDestroyed) return 0
        val host = fullSpaceChromeMenuHost ?: return 0
        if (open) {
            (menuOverlay.parent as? android.view.ViewGroup)?.let {
                if (it !== host) it.removeView(menuOverlay)
            }
            if (menuOverlay.parent !== host) {
                host.addView(
                    menuOverlay,
                    FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.MATCH_PARENT,
                        FrameLayout.LayoutParams.MATCH_PARENT
                    )
                )
            }
            dismissPlacementOverlay()
            releaseLocalWindowHeldInputs(cancelTouchAndMouse = true)
            host.visibility = View.VISIBLE
            host.bringToFront()
            pushWindowFocusState(forceUnfocused = true)
            refreshSurfacePointerIcon()
        } else {
            host.visibility = View.GONE
            refreshSurfacePointerIcon()
        }
        return host.width.takeIf { it > 0 } ?: rootFrame.width
    }

    fun showSettingsOverlay(monitor: MonitorItem) {
        mainHandler.post {
            if (isFinishing || isDestroyed) return@post
            dismissPlacementOverlay()
            val ctrl = settingsPageCtrl ?: return@post
            settingsMonitorItem = monitor
            releaseLocalWindowHeldInputs(cancelTouchAndMouse = true)
            ctrl.bind(monitor, this, resetScroll = true)
            ctrl.rootView.visibility = View.VISIBLE
            ctrl.rootView.bringToFront()
            MonitorSettingsCoordinator.setActiveMonitor(monitor.id, hostKey)
            pushWindowFocusState(forceUnfocused = true)
            refreshSurfacePointerIcon()
        }
    }

    fun refreshSettingsOverlayIfOpen(monitors: List<MonitorItem>) {
        mainHandler.post {
            if (!isSettingsOverlayVisible()) return@post
            val cur = monitors.firstOrNull { it.id == srcId || it.device == srcId }
                ?: settingsMonitorItem
                ?: return@post
            settingsMonitorItem = cur
            settingsPageCtrl?.bind(cur, this, resetScroll = false)
        }
    }

    fun hideSettingsOverlay() {
        mainHandler.post {
            val view = settingsPageCtrl?.rootView ?: return@post
            if (view.visibility != View.GONE) {
                view.visibility = View.GONE
            }
            MonitorSettingsCoordinator.clearIfMatches(srcId, hostKey)
            pushWindowFocusState()
            refreshSurfacePointerIcon()
        }
    }

    private fun refreshOpenOverlayButtons() {
        if (!isSettingsOverlayVisible()) return
        val cur = buildHostSessionSnapshot().monitors.firstOrNull { it.id == srcId || it.device == srcId }
            ?: settingsMonitorItem
            ?: return
        settingsMonitorItem = cur
        settingsPageCtrl?.bind(cur, this, resetScroll = false)
    }

    private fun notifyStateChanged() {
        val cb = onStateChanged
        mainHandler.post {
            updateQuickDeckButtonsUi()
            refreshOpenOverlayButtons()
            cb?.invoke()
        }
    }

    private fun notifyStatsChanged(line: String) {
        latestStatsLine = line
        val cb = onStateChanged
        mainHandler.post {
            if (!hasRenderedFirstFrame.get() || streamDisconnectedOverlay.get()) {
                streamWaitBanner?.let {
                    it.text = if (hostName.isNotEmpty()) "[$hostName] $line" else line
                    if (it.visibility != View.VISIBLE) it.visibility = View.VISIBLE
                }
                if (::videoView.isInitialized) {
                    videoView.alpha = if (groupPlacementVisualActive) 0.58f else if (streamDisconnectedOverlay.get()) 0.45f else 1.0f
                }
            }
            if (isSettingsOverlayVisible()) {
                val cur = buildHostSessionSnapshot().monitors.firstOrNull { it.id == srcId || it.device == srcId }
                    ?: settingsMonitorItem
                if (cur != null) {
                    settingsPageCtrl?.updateHeaderStatsOnly(cur, this, true, hostName)
                }
            }
            cb?.invoke()
        }
    }

    fun isTouchEnabled(): Boolean = touchInputEnabled

    fun setTouchEnabledFromControl(enabled: Boolean) {
        mainHandler.post {
            touchInputEnabled = enabled
            MonitorControlPrefs.setTouchEnabled(hostActivity, srcType, srcId, enabled, hostKey)
            if (srcType == "monitor" && srcId.startsWith("VIRTUAL")) {
                HostDisplayProfileStore.updateVirtualMonitorInputPrefs(applicationContext, hostKey, srcId)
            }
            if (!enabled) {
                cancelCrossMonitorMouseDrag()
                releaseLocalWindowHeldInputs(cancelTouchAndMouse = true)
                isCrossStreamSelected = false
            }
            isEffectiveWindowFocused = enabled && !isFinishing && !isDestroyed && (hasWindowFocus() || isCrossStreamSelected) && !isSettingsOverlayVisible()
            enqueueKdi(Desk2XRProtocol.CMD_WINDOW_FOCUS, if (isEffectiveWindowFocused) 1 else 0, 0f, 0f)
            PcKeyboardBridge.refreshRemoteStreamFocusState()
            refreshSurfacePointerIcon()
            syncLocalPointerCaptureState()
            notifyStateChanged()
        }
    }

    fun isPreferTouchModeNow(): Boolean = preferTouchMode

    fun setPreferTouchModeFromControl(preferTouch: Boolean) {
        mainHandler.post {
            preferTouchMode = preferTouch
            MonitorControlPrefs.setPreferTouchMode(hostActivity, srcType, srcId, preferTouch, hostKey)
            if (srcType == "monitor" && srcId.startsWith("VIRTUAL")) {
                HostDisplayProfileStore.updateVirtualMonitorInputPrefs(applicationContext, hostKey, srcId)
            }
            clearTouchSlots()
            enqueueKdi(Desk2XRProtocol.CMD_TOUCH_CANCEL, (-1).toShort(), 0f, 0f)
            refreshSurfacePointerIcon()
            notifyStateChanged()
        }
    }

    fun isAspectLockedNow(): Boolean = aspectRatioLocked

    fun setAspectLockedFromControl(locked: Boolean) {
        mainHandler.post {
            aspectRatioLocked = locked
            MonitorControlPrefs.setAspectLocked(hostActivity, srcType, srcId, locked, hostKey)
            if (srcType == "monitor" && srcId.startsWith("VIRTUAL")) {
                HostDisplayProfileStore.updateVirtualMonitorInputPrefs(applicationContext, hostKey, srcId)
            }
            mainHandler.removeCallbacks(aspectAdaptRunnable)
            suppressAspectAdaptUntilMs = SystemClock.uptimeMillis() + 1800L
            val w = if (codecWidth > 0) codecWidth else initSrcW
            val h = if (codecHeight > 0) codecHeight else initSrcH
            applyXrPreferredAspectRatio(w, h, locked)
            notifyStateChanged()
        }
    }

    fun notifyExplicitResolutionRequested(targetW: Int, targetH: Int) {
        mainHandler.post {
            if (targetW <= 0 || targetH <= 0 || isFinishing || isDestroyed) return@post
            pendingSnapToUserArea = false
            mainHandler.removeCallbacks(aspectAdaptRunnable)
            suppressAspectAdaptUntilMs = SystemClock.uptimeMillis() + 3200L
            applyXrPreferredAspectRatio(targetW, targetH, aspectRatioLocked, snapNowIfUnlocked = true, snapHsmSize = true) {
                if (targetW > 3408 && aspectRatioLocked && !stopFlag.get() && !isFinishing && !isDestroyed) {
                    requestXrSpatialPixelSize(targetW, targetH)
                }
            }
            requestXrSpatialPixelSize(targetW, targetH)
        }
    }

    fun isRightClickArmedNow(): Boolean = rightClickArmed

    fun setRightClickArmedFromControl(armed: Boolean) {
        mainHandler.post {
            rightClickArmed = armed
            notifyStateChanged()
        }
    }

    fun setQuickDeckEnabledFromControl(enabled: Boolean) {
        mainHandler.post {
            quickDeckEnabled = enabled
            MonitorControlPrefs.setQuickDeckEnabled(hostActivity, srcType, srcId, enabled, hostKey)
            quickDeckWrap?.visibility = if (enabled && isMonitorStream()) View.VISIBLE else View.GONE
            updateSurfaceAspectRatio()
            updateQuickDeckButtonsUi()
            if (isMonitorStream()) {
                mainHandler.removeCallbacks(aspectAdaptRunnable)
                suppressAspectAdaptUntilMs = SystemClock.uptimeMillis() + 2600L
                val w = if (codecWidth > 0) codecWidth else initSrcW
                val h = if (codecHeight > 0) codecHeight else initSrcH
                val curWinW = if (::rootFrame.isInitialized && rootFrame.width > 0) rootFrame.width else 0
                applyXrPreferredAspectRatio(
                    w,
                    h,
                    aspectRatioLocked,
                    snapNowIfUnlocked = true,
                    snapHsmSize = true,
                    overridePinnedWidthPx = curWinW
                ) {
                    if (w > 3408 && aspectRatioLocked && !stopFlag.get() && !isFinishing && !isDestroyed) {
                        requestXrSpatialPixelSize(w, h)
                    }
                }
            }
            notifyStateChanged()
        }
    }

    fun dispatchExternalHardwareKey(event: KeyEvent): Boolean {
        if (!touchInputEnabled || isSettingsOverlayVisible()) return false
        return dispatchKeyEvent(event)
    }

    private fun enqueueDeckStateToHost(type: Int, latched: Int, locked: Int, actionId: Int) {
        if (isHostProtoV2) {
            val payload = Desk2XRProtocol.buildDeckPayload(latched, locked, actionId)
            deckPacketQueue.offer(type to payload)
            sendQueue.offer(ByteArray(0))
            return
        }
        if (type == Desk2XRProtocol.TYPE_DECK_ACTION && actionId != 0) {
            dispatchV1FallbackDeckAction(actionId)
        }
    }

    fun enqueueGamepadSnapshot(slot: Int, payload16: ByteArray) {
        if (!isHostProtoV2 || stopFlag.get()) return
        val idx = slot and 3
        val fastSender = fastUdpGamepadSender
        if (fastSender != null && Looper.myLooper() != Looper.getMainLooper()) {
            pendingGamepadBySlot[idx].set(null)
            if (fastSender.invoke(payload16)) {
                return
            }
        }
        pendingGamepadBySlot[idx].set(payload16)
        sendQueue.offer(ByteArray(0))
    }

    private fun dispatchV1FallbackDeckAction(actionId: Int) {
        fun tapChord(modVk: Int, vk: Int, ext: Boolean = false, modExt: Boolean = false) {
            if (modVk != 0) sendVkEvent(modVk, true, modExt)
            sendVkEvent(vk, true, ext)
            mainHandler.postDelayed({
                sendVkEvent(vk, false, ext)
                if (modVk != 0) sendVkEvent(modVk, false, modExt)
            }, 28L)
        }
        when (actionId) {
            Desk2XRProtocol.ACT_ESC -> tapChord(0, 0x1B)
            Desk2XRProtocol.ACT_TAB -> tapChord(0, 0x09)
            Desk2XRProtocol.ACT_ENTER -> tapChord(0, 0x0D)
            Desk2XRProtocol.ACT_BACKSPACE -> tapChord(0, 0x08)
            Desk2XRProtocol.ACT_COPY -> tapChord(0xA2, 0x43)
            Desk2XRProtocol.ACT_PASTE -> tapChord(0xA2, 0x56)
            Desk2XRProtocol.ACT_CUT -> tapChord(0xA2, 0x58)
            Desk2XRProtocol.ACT_UNDO -> tapChord(0xA2, 0x5A)
            Desk2XRProtocol.ACT_REDO -> tapChord(0xA2, 0x59)
            Desk2XRProtocol.ACT_SELECT_ALL -> tapChord(0xA2, 0x41)
            Desk2XRProtocol.ACT_ALT_TAB_STEP -> tapChord(0xA4, 0x09)
            Desk2XRProtocol.ACT_SNIP -> {
                sendVkEvent(0x5B, true, true)
                sendVkEvent(0xA0, true, false)
                sendVkEvent(0x53, true, false)
                mainHandler.postDelayed({
                    sendVkEvent(0x53, false, false)
                    sendVkEvent(0xA0, false, false)
                    sendVkEvent(0x5B, false, true)
                }, 32L)
            }
            Desk2XRProtocol.ACT_TASK_VIEW -> tapChord(0x5B, 0x09, ext = true, modExt = true)
            Desk2XRProtocol.ACT_VOICE_TYPING -> tapChord(0x5B, 0x48, ext = false, modExt = true)
        }
    }

    fun enqueueWinHInterceptControl(enabled: Boolean) {
        if (!isHostProtoV2 || stopFlag.get()) return
        controlPacketQueue.offer(
            Desk2XRProtocol.TYPE_CTRL_SET_WIN_H_HOOK to byteArrayOf(if (enabled) 1 else 0)
        )
        sendQueue.offer(ByteArray(0))
    }

    fun refreshQuickDeckVoiceState() {
        updateQuickDeckButtonsUi()
    }

    private fun triggerVoiceTypingFromDeck() {
        if (AuraVoiceTypingController.isInterceptWinHEnabled(hostActivity)) {
            AuraVoiceTypingController.launch(
                context = hostActivity,
                hostIp = hostIp,
                hostPort = hostPort,
                hostToken = token,
                hostKey = hostKeyForRegistry(),
            )
            return
        }
        val hk = hostKeyForRegistry()
        if (AudioBridge.isMicOn(hk)) {
            triggerDeckAction(Desk2XRProtocol.ACT_VOICE_TYPING)
            return
        }
        if (checkSelfPermission(android.Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            hostActivity.requestPermissions(arrayOf(android.Manifest.permission.RECORD_AUDIO), REQ_RECORD_AUDIO_VOICE_DECK)
            return
        }
        if (hostIp.isNotEmpty() && token.isNotEmpty()) {
            AudioBridge.updateConfig(
                hostIp,
                hostPort,
                token,
                AudioBridge.isSpeakerOn(hk),
                true,
                AudioBridge.mutePcOn,
                context = applicationContext,
                hostId = hk,
                hostName = hostName,
            )
            Toast.makeText(hostActivity, AppI18n.s(hostActivity).voiceTypingMicEnabledToast, Toast.LENGTH_SHORT).show()
            updateQuickDeckButtonsUi()
            mainHandler.postDelayed({
                if (!stopFlag.get() && !isFinishing && !isDestroyed) {
                    triggerDeckAction(Desk2XRProtocol.ACT_VOICE_TYPING)
                }
            }, 320L)
        } else {
            triggerDeckAction(Desk2XRProtocol.ACT_VOICE_TYPING)
        }
    }

    fun onRecordAudioPermissionGranted() {
        triggerVoiceTypingFromDeck()
    }

    private fun handleModifierPillTap(bit: Int) {
        val hk = hostKeyForRegistry()
        val cur = StreamWindowRegistry.getHostDeckState(hk)
        val now = SystemClock.uptimeMillis()
        val prevTap = lastModTapUptimeByBit[bit] ?: 0L
        lastModTapUptimeByBit[bit] = now

        val isLatched = (cur.latched and bit) != 0
        val isLocked = (cur.locked and bit) != 0
        val next = when {
            isLocked -> cur.copy(latched = cur.latched and bit.inv(), locked = cur.locked and bit.inv())
            isLatched && (now - prevTap) <= 380L -> cur.copy(latched = cur.latched or bit, locked = cur.locked or bit)
            isLatched -> cur.copy(latched = cur.latched and bit.inv(), locked = cur.locked and bit.inv())
            else -> cur.copy(latched = cur.latched or bit)
        }
        StreamWindowRegistry.setHostDeckState(hk, next)
        enqueueDeckStateToHost(Desk2XRProtocol.TYPE_DECK_STATE, next.latched, next.locked, 0)
    }

    private fun handleModifierPillLongPress(bit: Int) {
        val hk = hostKeyForRegistry()
        val cur = StreamWindowRegistry.getHostDeckState(hk)
        val isLocked = (cur.locked and bit) != 0
        val next = if (isLocked) {
            cur.copy(latched = cur.latched and bit.inv(), locked = cur.locked and bit.inv())
        } else {
            cur.copy(latched = cur.latched or bit, locked = cur.locked or bit)
        }
        StreamWindowRegistry.setHostDeckState(hk, next)
        enqueueDeckStateToHost(Desk2XRProtocol.TYPE_DECK_STATE, next.latched, next.locked, 0)
    }

    private fun triggerDeckAction(actionId: Int) {
        val hk = hostKeyForRegistry()
        val cur = StreamWindowRegistry.getHostDeckState(hk)
        if (actionId == Desk2XRProtocol.ACT_ALT_TAB_STEP) {
            val next = cur.copy(altTab = true)
            StreamWindowRegistry.setHostDeckState(hk, next)
            mainHandler.removeCallbacks(deckAltTabTimeoutRunnable)
            mainHandler.postDelayed(deckAltTabTimeoutRunnable, 2400L)
            enqueueDeckStateToHost(Desk2XRProtocol.TYPE_DECK_ACTION, next.latched, next.locked, actionId)
            return
        }
        enqueueDeckStateToHost(Desk2XRProtocol.TYPE_DECK_ACTION, cur.latched, cur.locked, actionId)
        val cleared = cur.copy(latched = cur.latched and cur.locked, altTab = false)
        if (cleared != cur) {
            StreamWindowRegistry.setHostDeckState(hk, cleared)
        }
    }

    private fun stopDeckScrollRepeat() {
        deckScrollRepeatRunnable?.let { mainHandler.removeCallbacks(it) }
        deckScrollRepeatRunnable = null
    }

    private fun startDeckScrollRepeat(delta: Int) {
        stopDeckScrollRepeat()
        val (nx, ny) = pinchHoverStabilizer.latestHoverCoordOrCenter()
        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_WHEEL, delta.toShort(), nx, ny)
        val runner = object : Runnable {
            override fun run() {
                if (stopFlag.get() || isFinishing || isDestroyed) return
                val (sx, sy) = pinchHoverStabilizer.latestHoverCoordOrCenter()
                enqueueKdi(Desk2XRProtocol.CMD_MOUSE_WHEEL, delta.toShort(), sx, sy)
                mainHandler.postDelayed(this, 75L)
            }
        }
        deckScrollRepeatRunnable = runner
        mainHandler.postDelayed(runner, 220L)
    }

    private fun styleDeckPill(btn: TextView?, baseLabel: String, active: Boolean, locked: Boolean = false) {
        btn ?: return
        btn.text = if (locked) "● $baseLabel" else baseLabel
        btn.background = GradientDrawable().apply {
            setColor(Color.parseColor(if (active) "#FFE2E8F0" else "#FF333B4D"))
            cornerRadius = dp(8).toFloat()
            setStroke(dp(1), Color.parseColor(if (active) "#FFFFFFFF" else "#FF64748B"))
        }
        btn.setTextColor(Color.parseColor(if (active) "#FF0B0E14" else "#FFF8FAFC"))
    }

    private fun updateQuickDeckButtonsUi() {
        val st = StreamWindowRegistry.getHostDeckState(hostKeyForRegistry())
        val s = AppI18n.s(hostActivity)
        styleDeckPill(deckCtrlBtn, "Ctrl", (st.latched and Desk2XRProtocol.MOD_CTRL) != 0, (st.locked and Desk2XRProtocol.MOD_CTRL) != 0)
        styleDeckPill(deckShiftBtn, "Shift", (st.latched and Desk2XRProtocol.MOD_SHIFT) != 0, (st.locked and Desk2XRProtocol.MOD_SHIFT) != 0)
        styleDeckPill(deckAltBtn, "Alt", (st.latched and Desk2XRProtocol.MOD_ALT) != 0, (st.locked and Desk2XRProtocol.MOD_ALT) != 0)
        styleDeckPill(deckWinBtn, "Win", (st.latched and Desk2XRProtocol.MOD_WIN) != 0, (st.locked and Desk2XRProtocol.MOD_WIN) != 0)
        styleDeckPill(deckRightClickBtn, s.quickDeckRightClickBtn, rightClickArmed)
        styleDeckPill(deckAltTabBtn, "Alt+Tab", st.altTab)
        val voiceActive = AuraVoiceTypingController.isInterceptWinHEnabled(hostActivity) ||
            AudioBridge.isMicOn(hostKeyForRegistry())
        styleDeckPill(deckVoiceBtn, s.quickDeckVoiceBtn, voiceActive)
    }

    fun applyNative1To1FromControl() {
        mainHandler.post {
            val w = if (codecWidth > 0) codecWidth else initSrcW
            val h = if (codecHeight > 0) codecHeight else initSrcH
            applyXrPreferredAspectRatio(w, h, aspectRatioLocked, snapNowIfUnlocked = true, snapHsmSize = true) {
                if (w > 3408 && aspectRatioLocked && !stopFlag.get() && !isFinishing && !isDestroyed) {
                    requestXrSpatialPixelSize(w, h)
                }
            }
            requestXrSpatialPixelSize(w, h)
        }
    }

    fun requestIdrFromControl() {
        enqueueKdi(Desk2XRProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
    }

    fun handleProxySoftKeyboardText(text: String) {
        if (text.isEmpty() || !touchInputEnabled || isSettingsOverlayVisible()) return
        if (text.length >= 2 || text.any { it.code > 0x7F }) {
            sendAtomicTextToHost(text)
        } else {
            for (i in text.indices) {
                val ch = text[i]
                if (ch == '\n') {
                    sendVkEvent(0x0D, true, false)
                    sendVkEvent(0x0D, false, false)
                } else {
                    enqueueKdi(Desk2XRProtocol.CMD_UNICODE_CHAR, ch.code.toShort(), 0f, 0f)
                }
            }
        }
    }

    fun handleProxySoftKeyboardBackspace() {
        if (!touchInputEnabled || isSettingsOverlayVisible()) return
        sendVkEvent(0x08, true, false)
        sendVkEvent(0x08, false, false)
    }

    fun handleProxySoftKeyboardEnter() {
        if (!touchInputEnabled || isSettingsOverlayVisible()) return
        sendVkEvent(0x0D, true, false)
        sendVkEvent(0x0D, false, false)
    }

    fun openSoftKeyboardFromControl() {
        if (isFullSpacePanel) {
            mainHandler.post {
                (hostActivity as? LauncherActivity)?.openProxySoftKeyboardForStream(this)
            }
            return
        }
        mainHandler.post {
            softKbRequested = true
            imeCatcher.requestFocus()
            mainHandler.postDelayed({
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    imeCatcher.windowInsetsController?.show(android.view.WindowInsets.Type.ime())
                }
                val imm = getSystemService(AppCompatActivity.INPUT_METHOD_SERVICE) as? InputMethodManager
                imm?.showSoftInput(imeCatcher, InputMethodManager.SHOW_IMPLICIT)
            }, 120)
        }
    }

    fun isEligibleForKeyboardInput(): Boolean =
        touchInputEnabled && !isFinishing && !isDestroyed && !isSettingsOverlayVisible() &&
            (isEffectiveWindowFocused || isCrossStreamSelected)

    fun pushWindowFocusState(forceUnfocused: Boolean = false) {
        if (forceUnfocused) {
            isCrossStreamSelected = false
        }
        val effectiveFocus = !forceUnfocused && !isFinishing && !isDestroyed &&
            (hasWindowFocus() || isCrossStreamSelected) && !isSettingsOverlayVisible()
        isEffectiveWindowFocused = effectiveFocus && touchInputEnabled
        enqueueKdi(Desk2XRProtocol.CMD_WINDOW_FOCUS, if (isEffectiveWindowFocused) 1 else 0, 0f, 0f)
        PcKeyboardBridge.refreshRemoteStreamFocusState()
        if (Looper.myLooper() == Looper.getMainLooper()) {
            syncLocalPointerCaptureState()
        } else {
            mainHandler.post { syncLocalPointerCaptureState() }
        }
    }

    private fun markThisStreamInteracted() {
        if (!touchInputEnabled || isSettingsOverlayVisible() || isFinishing || isDestroyed) return
        val alreadyActive = isCrossStreamSelected && isEffectiveWindowFocused
        isCrossStreamSelected = true
        StreamWindowRegistry.notifyStreamWindowInteracted(this, streamUriStr)
        if (!alreadyActive) {
            pushWindowFocusState(forceUnfocused = false)
        } else {
            PcKeyboardBridge.refreshRemoteStreamFocusState()
        }
    }

    fun onHostWindowFocusChanged(hasFocus: Boolean) {
        if (hasFocus) {
            if (isFullSpacePanel && FullSpaceSessionController.shouldSuppressAutoWindowFocus(streamUriStr)) {
                return
            }
            markThisStreamInteracted()
            ClipboardSyncCoordinator.checkLocalXrClipboardNow(hostActivity)
            if (pendingDeferredHsmResizeW > 0 && pendingDeferredHsmResizeH > 0) {
                val dw = pendingDeferredHsmResizeW
                val dh = pendingDeferredHsmResizeH
                pendingDeferredHsmResizeW = 0
                pendingDeferredHsmResizeH = 0
                applyXrPreferredAspectRatio(dw, dh, aspectRatioLocked, snapNowIfUnlocked = true, snapHsmSize = true)
            }
        } else {
            releaseLocalWindowHeldInputs(cancelTouchAndMouse = false)
            pushWindowFocusState(forceUnfocused = true)
        }
    }

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics
    ).toInt()

    private fun resolveNullPointerIcon(): PointerIcon {
        var ic = cachedNullPointerIcon
        if (ic == null) {
            ic = PointerIcon.getSystemIcon(hostActivity, PointerIcon.TYPE_NULL)
            cachedNullPointerIcon = ic
        }
        return ic
    }

    private fun shouldHideXrCursor(ev: MotionEvent? = null): Boolean {
        if (!touchInputEnabled || isSettingsOverlayVisible() || isChromeMenuOverlayVisible() || !hasRenderedFirstFrame.get()) return false
        if (isHostCursorLocked && isEffectiveWindowFocused) return true
        if (!preferTouchMode) return true
        if (ev != null) return isHardwareMouseEvent(ev)
        return PcKeyboardBridge.isRunning && PcKeyboardBridge.mouseActive && !PcKeyboardBridge.clipboardOnly
    }

    private fun refreshSurfacePointerIcon(ev: MotionEvent? = null) {
        if (!::videoView.isInitialized) return
        val desired = if (shouldHideXrCursor(ev)) resolveNullPointerIcon() else null
        if (videoView.pointerIcon != desired) {
            videoView.pointerIcon = desired
        }
        if (::rootFrame.isInitialized && rootFrame.pointerIcon != desired) {
            rootFrame.pointerIcon = desired
        }
    }

    @SuppressLint("ClickableViewAccessibility")
    private fun buildUi() {
        if (!isFullSpacePanel && Build.VERSION.SDK_INT >= 26) {
            ownerHomeActivity?.window?.decorView?.defaultFocusHighlightEnabled = false
        }
        rootFrame = object : FrameLayout(hostActivity) {
            override fun onResolvePointerIcon(event: MotionEvent, pointerIndex: Int): PointerIcon? {
                if (shouldHideXrCursor(event)) {
                    return resolveNullPointerIcon()
                }
                return super.onResolvePointerIcon(event, pointerIndex)
            }

            override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
                if (isFullSpacePanel && FullSpaceSessionController.isGroupPlacementActiveForUri(streamUriStr)) {
                    return FullSpaceSessionController.onGroupPlacementSurfaceTouch(streamUriStr, width, height, ev)
                }
                return super.dispatchTouchEvent(ev)
            }

            override fun dispatchKeyEvent(event: KeyEvent): Boolean {
                if (this@StreamPanelSession.dispatchKeyEvent(event)) return true
                return super.dispatchKeyEvent(event)
            }

            override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
                if (isFullSpacePanel && touchInputEnabled && !isSettingsOverlayVisible() &&
                    GamepadRouter.handleGenericMotionEvent(hostActivity, event)
                ) {
                    return true
                }
                return super.dispatchGenericMotionEvent(event)
            }
        }.apply {
            if (isEmbeddedInFullSpacePanel) {
                setBackgroundColor(Color.TRANSPARENT)
                val cornerPx = 32f * resources.displayMetrics.density
                outlineProvider = object : android.view.ViewOutlineProvider() {
                    override fun getOutline(view: View, outline: android.graphics.Outline) {
                        outline.setRoundRect(0, 0, view.width, view.height, cornerPx)
                    }
                }
                clipToOutline = true
            } else {
                setBackgroundColor(Color.BLACK)
            }
            if (Build.VERSION.SDK_INT >= 26) {
                defaultFocusHighlightEnabled = false
            }
        }

        if (isFullSpacePanel) {
            val tv = object : TextureView(hostActivity) {
                override fun onResolvePointerIcon(event: MotionEvent, pointerIndex: Int): PointerIcon? {
                    if (shouldHideXrCursor(event)) {
                        return resolveNullPointerIcon()
                    }
                    return super.onResolvePointerIcon(event, pointerIndex)
                }
            }.apply {
                isOpaque = false
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    Gravity.CENTER
                )
                isFocusable = true
                isFocusableInTouchMode = true
                if (Build.VERSION.SDK_INT >= 26) {
                    defaultFocusHighlightEnabled = false
                }
                surfaceTextureListener = object : TextureView.SurfaceTextureListener {
                    override fun onSurfaceTextureAvailable(st: SurfaceTexture, width: Int, height: Int) {
                        val bw = if (codecWidth > 0) codecWidth else initSrcW.coerceAtLeast(1)
                        val bh = if (codecHeight > 0) codecHeight else initSrcH.coerceAtLeast(1)
                        st.setDefaultBufferSize(bw, bh)
                        ownedTextureSurface?.release()
                        val surf = Surface(st)
                        ownedTextureSurface = surf
                        currentSurface = surf
                        applyTargetSurfaceFrameRate(surf)
                        surfaceReady = true
                        if (netThread == null && !stopFlag.get()) {
                            startStreamLoop()
                        }
                    }

                    override fun onSurfaceTextureSizeChanged(st: SurfaceTexture, width: Int, height: Int) {
                        currentSurface?.let { applyTargetSurfaceFrameRate(it) }
                    }

                    override fun onSurfaceTextureDestroyed(st: SurfaceTexture): Boolean {
                        surfaceReady = false
                        currentSurface = null
                        releaseCodec()
                        ownedTextureSurface?.release()
                        ownedTextureSurface = null
                        return true
                    }

                    override fun onSurfaceTextureUpdated(st: SurfaceTexture) {}
                }
            }
            textureView = tv
            videoView = tv
        } else {
            val sv = object : SurfaceView(hostActivity) {
                override fun onResolvePointerIcon(event: MotionEvent, pointerIndex: Int): PointerIcon? {
                    if (shouldHideXrCursor(event)) {
                        return resolveNullPointerIcon()
                    }
                    return super.onResolvePointerIcon(event, pointerIndex)
                }

                override fun onPointerCaptureChange(hasCapture: Boolean) {
                    super.onPointerCaptureChange(hasCapture)
                    isLocalPointerCaptured = hasCapture
                    if (!hasCapture) {
                        localCapturedFracX = 0f
                        localCapturedFracY = 0f
                        localCapturedWheelAccumV = 0f
                        localCapturedWheelAccumH = 0f
                        if (localCapturedBtnMask != 0) {
                            localCapturedBtnMask = 0
                            handleForwardedRemoteRelativeMouse(0, true, 0, 0, 0, 0)
                        }
                    }
                }
            }.apply {
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    Gravity.CENTER
                )
                isFocusable = true
                isFocusableInTouchMode = true
                if (Build.VERSION.SDK_INT >= 26) {
                    defaultFocusHighlightEnabled = false
                }
                holder.addCallback(this@StreamPanelSession)
            }
            surfaceView = sv
            videoView = sv
            attachCapturedPointerListener(sv)
        }
        attachVideoInputListeners(videoView)
        rootFrame.addView(videoView)

        val waitBanner = TextView(hostActivity).apply {
            text = "${if (hostName.isNotEmpty()) "[$hostName] " else ""}${AppI18n.s(hostActivity).streamConnecting}"
            textSize = 13.5f
            setTextColor(Color.parseColor("#E2E8F0"))
            gravity = Gravity.CENTER
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#D914161C"))
                cornerRadius = dp(12).toFloat()
                setStroke(dp(1), Color.parseColor("#334155"))
            }
            setPadding(dp(18), dp(10), dp(18), dp(10))
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                if (placementOverlayActive) (Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL) else Gravity.CENTER
            ).apply {
                if (placementOverlayActive) {
                    bottomMargin = dp(28)
                }
            }
            isClickable = false
            isFocusable = false
        }
        streamWaitBanner = waitBanner
        rootFrame.addView(waitBanner)

        if (placementOverlayActive) {
            val density = resources.displayMetrics.density
            val overlayView = object : View(hostActivity) {
                private val cardBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor("#C40E1117")
                    style = Paint.Style.FILL
                }
                private val cardBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor("#3DFFFFFF")
                    style = Paint.Style.STROKE
                    strokeWidth = (1f * density).coerceAtLeast(1f)
                }
                private val fillWhitePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.WHITE
                    style = Paint.Style.FILL
                }
                private val outlineWhitePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                    color = Color.parseColor("#EBFFFFFF")
                    style = Paint.Style.STROKE
                    strokeWidth = (2.2f * density).coerceAtLeast(2f)
                }
                private val cardRect = RectF()
                private val monRect = RectF()

                override fun onDraw(canvas: Canvas) {
                    super.onDraw(canvas)
                    val w = width.toFloat()
                    val h = height.toFloat()
                    if (w <= 0f || h <= 0f) return
                    val sw = cardBorderPaint.strokeWidth * 0.5f
                    val cardRad = 16f * density
                    cardRect.set(sw, sw, w - sw, h - sw)
                    canvas.drawRoundRect(cardRect, cardRad, cardRad, cardBgPaint)
                    canvas.drawRoundRect(cardRect, cardRad, cardRad, cardBorderPaint)

                    val boxes = overlayMonitorBoxes
                    if (boxes.isEmpty()) return
                    var minX = Int.MAX_VALUE
                    var minY = Int.MAX_VALUE
                    var maxX = Int.MIN_VALUE
                    var maxY = Int.MIN_VALUE
                    for (b in boxes) {
                        minX = minOf(minX, b.x)
                        minY = minOf(minY, b.y)
                        maxX = maxOf(maxX, b.x + b.width)
                        maxY = maxOf(maxY, b.y + b.height)
                    }
                    val totalW = (maxX - minX).coerceAtLeast(1).toFloat()
                    val totalH = (maxY - minY).coerceAtLeast(1).toFloat()
                    val padH = 18f * density
                    val padV = 16f * density
                    val availW = (w - padH * 2f).coerceAtLeast(20f)
                    val availH = (h - padV * 2f).coerceAtLeast(20f)
                    val scale = minOf(availW / totalW, availH / totalH)
                    val drawW = totalW * scale
                    val drawH = totalH * scale
                    val offX = (w - drawW) * 0.5f - minX * scale
                    val offY = (h - drawH) * 0.5f - minY * scale
                    val gap = if (boxes.size > 1) 2.5f * density else 0f
                    val boxRad = 5f * density

                    for (b in boxes) {
                        var l = offX + b.x * scale + gap
                        var t = offY + b.y * scale + gap
                        var r = offX + (b.x + b.width) * scale - gap
                        var bt = offY + (b.y + b.height) * scale - gap
                        if (r - l < 8f * density) {
                            val cx = (l + r) * 0.5f
                            l = cx - 4f * density
                            r = cx + 4f * density
                        }
                        if (bt - t < 8f * density) {
                            val cy = (t + bt) * 0.5f
                            t = cy - 4f * density
                            bt = cy + 4f * density
                        }
                        monRect.set(l, t, r, bt)
                        if (b.id == srcId) {
                            canvas.drawRoundRect(monRect, boxRad, boxRad, fillWhitePaint)
                        } else {
                            val strokeInset = outlineWhitePaint.strokeWidth * 0.5f
                            monRect.inset(strokeInset, strokeInset)
                            canvas.drawRoundRect(monRect, boxRad, boxRad, outlineWhitePaint)
                        }
                    }
                }
            }.apply {
                isClickable = true
                isFocusable = false
                layoutParams = FrameLayout.LayoutParams(dp(220), dp(150), Gravity.CENTER)
                setOnTouchListener { _, ev ->
                    if (ev.actionMasked == MotionEvent.ACTION_DOWN) {
                        dismissPlacementOverlay()
                    }
                    true
                }
            }
            placementOverlayView = overlayView
            rootFrame.addView(overlayView)
        }

        imeCatcher = EditText(hostActivity).apply {
            layoutParams = FrameLayout.LayoutParams(1, 1)
            alpha = 0f
            setBackgroundColor(Color.TRANSPARENT)
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
            imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI or EditorInfo.IME_ACTION_NONE
            isFocusable = true
            isFocusableInTouchMode = true
            isResettingIme = true
            setText(" ")
            setSelection(1)
            isResettingIme = false
            addTextChangedListener(object : TextWatcher {
                override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
                override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {}
                override fun afterTextChanged(s: Editable?) {
                    if (isResettingIme || s == null) return
                    val str = s.toString()
                    if (str.isEmpty()) {
                        sendVkEvent(0x08, true, false)
                        sendVkEvent(0x08, false, false)
                        resetImeSentinel(s)
                    } else if (str != " ") {
                        val committed = if (str.startsWith(" ")) str.substring(1) else str
                        if (committed.length >= 2 || committed.any { it.code > 0x7F }) {
                            sendAtomicTextToHost(committed)
                        } else {
                            for (i in committed.indices) {
                                val ch = committed[i]
                                if (ch == '\n') {
                                    sendVkEvent(0x0D, true, false)
                                    sendVkEvent(0x0D, false, false)
                                } else {
                                    enqueueKdi(Desk2XRProtocol.CMD_UNICODE_CHAR, ch.code.toShort(), 0f, 0f)
                                }
                            }
                        }
                        resetImeSentinel(s)
                    }
                }
            })
        }
        rootFrame.addView(imeCatcher)

        val sUi = AppI18n.s(hostActivity)
        val deckBar = FrameLayout(hostActivity).apply {
            setBackgroundColor(Color.parseColor("#FF222733"))
            isFocusable = false
            isFocusableInTouchMode = false
            if (Build.VERSION.SDK_INT >= 26) {
                defaultFocusHighlightEnabled = false
            }
            isClickable = true
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                deckBarHeightForWidth(0).coerceAtLeast(dp(64)),
                Gravity.BOTTOM
            )
            visibility = if (quickDeckEnabled && isMonitorStream()) View.VISIBLE else View.GONE
        }
        deckBar.addView(View(hostActivity).apply {
            setBackgroundColor(Color.parseColor("#FF475569"))
            layoutParams = FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, dp(1), Gravity.TOP)
        })
        val deckScroll = HorizontalScrollView(hostActivity).apply {
            isHorizontalScrollBarEnabled = false
            isFocusable = false
            isFocusableInTouchMode = false
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
        }
        val deckRow = LinearLayout(hostActivity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(10), dp(4), dp(10), dp(4))
            isFocusable = false
            isFocusableInTouchMode = false
        }
        quickDeckRow = deckRow
        deckPills.clear()
        fun addDeckSpacer(dpVal: Int = 6) {
            deckRow.addView(View(hostActivity).apply {
                layoutParams = LinearLayout.LayoutParams(dp(dpVal), 1)
            })
        }
        fun makeDeckPill(label: String, onClick: (() -> Unit)? = null): TextView {
            return TextView(hostActivity).apply {
                text = label
                textSize = 14f
                typeface = Typeface.DEFAULT_BOLD
                gravity = Gravity.CENTER
                minWidth = dp(48)
                minHeight = dp(44)
                setPadding(dp(14), dp(8), dp(14), dp(8))
                isFocusable = false
                isFocusableInTouchMode = false
                if (Build.VERSION.SDK_INT >= 26) {
                    defaultFocusHighlightEnabled = false
                }
                isClickable = true
                background = GradientDrawable().apply {
                    setColor(Color.parseColor("#FF333B4D"))
                    cornerRadius = dp(8).toFloat()
                    setStroke(dp(1), Color.parseColor("#FF64748B"))
                }
                setTextColor(Color.parseColor("#FFF8FAFC"))
                if (onClick != null) {
                    setOnClickListener { onClick() }
                }
            }.also { deckPills.add(it) }
        }
        fun makeModPill(label: String, bit: Int): TextView {
            return makeDeckPill(label) { handleModifierPillTap(bit) }.apply {
                setOnLongClickListener {
                    handleModifierPillLongPress(bit)
                    true
                }
            }
        }
        fun makeScrollPill(label: String, delta: Int): TextView {
            return makeDeckPill(label).apply {
                setOnTouchListener { v, ev ->
                    when (ev.actionMasked) {
                        MotionEvent.ACTION_DOWN -> {
                            v.isPressed = true
                            startDeckScrollRepeat(delta)
                            true
                        }
                        MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                            v.isPressed = false
                            stopDeckScrollRepeat()
                            true
                        }
                        else -> false
                    }
                }
            }
        }
        deckCtrlBtn = makeModPill("Ctrl", Desk2XRProtocol.MOD_CTRL)
        deckShiftBtn = makeModPill("Shift", Desk2XRProtocol.MOD_SHIFT)
        deckAltBtn = makeModPill("Alt", Desk2XRProtocol.MOD_ALT)
        deckWinBtn = makeModPill("Win", Desk2XRProtocol.MOD_WIN)
        deckRightClickBtn = makeDeckPill(sUi.quickDeckRightClickBtn) {
            setRightClickArmedFromControl(!rightClickArmed)
        }
        deckAltTabBtn = makeDeckPill("Alt+Tab") {
            triggerDeckAction(Desk2XRProtocol.ACT_ALT_TAB_STEP)
        }
        deckVoiceBtn = makeDeckPill(sUi.quickDeckVoiceBtn) {
            triggerVoiceTypingFromDeck()
        }

        val deckWidgets = listOf(
            deckCtrlBtn!!,
            deckShiftBtn!!,
            deckAltBtn!!,
            deckWinBtn!!,
            deckRightClickBtn!!,
            makeScrollPill("▲", 120),
            makeScrollPill("▼", -120),
            makeDeckPill("Esc") { triggerDeckAction(Desk2XRProtocol.ACT_ESC) },
            makeDeckPill("Tab") { triggerDeckAction(Desk2XRProtocol.ACT_TAB) },
            deckAltTabBtn!!,
            makeDeckPill(sUi.quickDeckCopyBtn) { triggerDeckAction(Desk2XRProtocol.ACT_COPY) },
            makeDeckPill(sUi.quickDeckPasteBtn) { triggerDeckAction(Desk2XRProtocol.ACT_PASTE) },
            makeDeckPill(sUi.quickDeckUndoBtn) { triggerDeckAction(Desk2XRProtocol.ACT_UNDO) },
            makeDeckPill(sUi.quickDeckSnipBtn) { triggerDeckAction(Desk2XRProtocol.ACT_SNIP) },
            deckVoiceBtn!!,
            makeDeckPill("⌨") { openSoftKeyboardFromControl() },
            makeDeckPill("✕") {
                setQuickDeckEnabledFromControl(false)
                Toast.makeText(hostActivity, AppI18n.s(hostActivity).quickDeckHiddenToast, Toast.LENGTH_SHORT).show()
            },
        )
        for ((idx, w) in deckWidgets.withIndex()) {
            if (idx > 0) addDeckSpacer(6)
            deckRow.addView(w)
        }
        deckScroll.addView(deckRow)
        deckBar.addView(deckScroll)
        quickDeckWrap = deckBar
        rootFrame.addView(deckBar)
        updateQuickDeckButtonsUi()

        val ctrl = MonitorSettingsPageController(hostActivity) { hideSettingsOverlay() }
        settingsPageCtrl = ctrl
        ctrl.rootView.visibility = View.GONE
        ctrl.rootView.layoutParams = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.MATCH_PARENT
        )
        rootFrame.addView(ctrl.rootView)

        rootFrame.addOnLayoutChangeListener { _, l, t, r, b, ol, ot, or_, ob ->
            val nw = r - l
            val nh = b - t
            val ow = or_ - ol
            val obh = ob - ot
            if (nw != ow || nh != obh) {
                updateMultiPcBorderUi()
                updateSurfaceAspectRatio()
                updatePlacementOverlayLayoutSize(nw, nh)
                if (pendingDeferredHsmResizeW > 0 && pendingDeferredHsmResizeH > 0) {
                    val (targetHsmW, _) = computeHsmTargetBounds(pendingDeferredHsmResizeW, pendingDeferredHsmResizeH)
                    if (abs(nw - targetHsmW) <= 24) {
                        val genNow = aspectSnapGeneration
                        pendingDeferredHsmResizeW = 0
                        pendingDeferredHsmResizeH = 0
                        mainHandler.postDelayed({
                            if (!stopFlag.get() && !isFinishing && !isDestroyed && aspectSnapGeneration == genNow) {
                                suppressAspectAdaptUntilMs = maxOf(suppressAspectAdaptUntilMs, SystemClock.uptimeMillis() + 1200L)
                                val (effCw, effCh) = effectiveWindowDims(codecWidth, codecHeight)
                                val relaxRatio = if (effCw > 0 && effCh > 0) {
                                    (effCw.toFloat() / effCh.toFloat()).coerceIn(0.1f, 10f)
                                } else {
                                    0f
                                }
                                if (aspectRatioLocked && relaxRatio > 0f) {
                                    sendXrHsmAspectConfig(relaxRatio, pinnedWidthPx = 0)
                                } else {
                                    sendXrHsmAspectConfig(0f)
                                }
                            }
                        }, 240L)
                    }
                }
                scheduleAspectAdaptIfNeeded(nw, nh)
            } else {
                updateSurfaceAspectRatio()
            }
            rootFrame.foreground?.invalidateSelf()
        }

        if (isEmbeddedInFullSpacePanel) {
            fullSpaceChromeMenuHost = FrameLayout(hostActivity).apply {
                visibility = View.GONE
                clipChildren = false
                clipToPadding = false
                layoutParams = FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT,
                    FrameLayout.LayoutParams.MATCH_PARENT
                )
            }.also { rootFrame.addView(it) }
        }

    }

    private fun deckBarHeightForWidth(winW: Int): Int {
        if (!quickDeckEnabled || !isMonitorStream()) return 0
        val refW = if (winW > 0) winW else dp(960)
        return (refW * 0.085f).toInt().coerceIn(dp(64), dp(144))
    }

    private fun effectiveWindowDims(videoW: Int, videoH: Int, refWinW: Int = 0): Pair<Int, Int> {
        if (videoW <= 0 || videoH <= 0) return videoW to videoH
        if (!quickDeckEnabled || !isMonitorStream()) return videoW to videoH
        val wRef = when {
            refWinW > 0 -> refWinW
            ::rootFrame.isInitialized && rootFrame.width > 0 -> rootFrame.width
            else -> computeHsmTargetBounds(videoW, videoH).first
        }
        val deckH = deckBarHeightForWidth(wRef)
        val extraUnits = (deckH.toFloat() * videoW.toFloat() / wRef.toFloat()).toInt().coerceAtLeast(1)
        return videoW to (videoH + extraUnits)
    }

    private fun applyQuickDeckSizing(winW: Int, deckH: Int, targetW: Int, targetH: Int) {
        val bar = quickDeckWrap ?: return
        if (deckH <= 0) {
            if (bar.visibility != View.GONE) bar.visibility = View.GONE
            return
        }
        if (bar.visibility != View.VISIBLE) bar.visibility = View.VISIBLE
        val blp = bar.layoutParams as? FrameLayout.LayoutParams
        val wantW = if (targetW > 0) targetW else FrameLayout.LayoutParams.MATCH_PARENT
        val wantTop = targetH.coerceAtLeast(0)
        val wantGrav = Gravity.TOP or Gravity.CENTER_HORIZONTAL
        if (blp != null && (blp.width != wantW || blp.height != deckH || blp.gravity != wantGrav || blp.topMargin != wantTop || blp.bottomMargin != 0)) {
            blp.width = wantW
            blp.height = deckH
            blp.gravity = wantGrav
            blp.topMargin = wantTop
            blp.bottomMargin = 0
            bar.layoutParams = blp
        }
        val rowHPad = maxOf(dp(26), (deckH * 0.34f).toInt())
        quickDeckRow?.setPadding(rowHPad, dp(4), rowHPad, dp(4))
        val density = resources.displayMetrics.density.coerceAtLeast(1f)
        val deckDp = deckH / density
        val pillSp = (deckDp * 0.21f).coerceIn(13f, 20f)
        val pillMinH = (deckH * 0.72f).toInt().coerceAtLeast(dp(42))
        val pillMinW = (deckH * 0.85f).toInt().coerceAtLeast(dp(48))
        val hPad = (deckH * 0.20f).toInt().coerceIn(dp(12), dp(24))
        val vPad = (deckH * 0.10f).toInt().coerceIn(dp(6), dp(14))
        for (pill in deckPills) {
            pill.setTextSize(TypedValue.COMPLEX_UNIT_SP, pillSp)
            pill.minHeight = pillMinH
            pill.minWidth = pillMinW
            pill.setPadding(hPad, vPad, hPad, vPad)
        }
    }

    private fun updateSurfaceAspectRatio() {
        val pw = rootFrame.width
        val ph = rootFrame.height
        if (pw <= 0 || ph <= 0 || codecWidth <= 0 || codecHeight <= 0) return
        val innerW = (pw - rootFrame.paddingLeft - rootFrame.paddingRight).coerceAtLeast(1)
        val innerH = (ph - rootFrame.paddingTop - rootFrame.paddingBottom).coerceAtLeast(1)
        val deckH = if (quickDeckEnabled && isMonitorStream()) deckBarHeightForWidth(pw) else 0
        val availH = (innerH - deckH).coerceAtLeast(1)

        val videoRatio = codecWidth.toFloat() / codecHeight.toFloat()
        val innerRatio = innerW.toFloat() / availH.toFloat()
        val targetW: Int
        val targetH: Int
        if (kotlin.math.abs(videoRatio - innerRatio) / videoRatio.coerceAtLeast(0.01f) <= 0.02f) {
            targetW = innerW
            targetH = availH
        } else if (videoRatio > innerRatio) {
            targetW = innerW
            targetH = (innerW / videoRatio).toInt().coerceAtLeast(1)
        } else {
            targetH = availH
            targetW = (availH * videoRatio).toInt().coerceAtLeast(1)
        }
        applyQuickDeckSizing(pw, deckH, targetW, targetH)
        val wantGravity = if (deckH > 0) (Gravity.TOP or Gravity.CENTER_HORIZONTAL) else Gravity.CENTER
        val lp = videoView.layoutParams as FrameLayout.LayoutParams
        if (lp.width != targetW || lp.height != targetH || lp.gravity != wantGravity || lp.topMargin != 0) {
            lp.width = targetW
            lp.height = targetH
            lp.gravity = wantGravity
            lp.topMargin = 0
            videoView.layoutParams = lp
        }
        rootFrame.foreground?.invalidateSelf()
    }

    private fun applyTargetSurfaceFrameRate(surf: Surface?) {
        if (surf == null || !surf.isValid) return
        val targetHz = reqFps.coerceIn(30, 120).toFloat()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            try {
                surf.setFrameRate(
                    targetHz,
                    Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE,
                    Surface.CHANGE_FRAME_RATE_ALWAYS,
                )
            } catch (_: Throwable) {
            }
        } else if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            try {
                surf.setFrameRate(
                    targetHz,
                    Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE,
                )
            } catch (_: Throwable) {
            }
        }
    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        currentSurface = holder.surface
        applyTargetSurfaceFrameRate(holder.surface)
        surfaceReady = true
        syncLocalPointerCaptureState()
        if (netThread == null && !stopFlag.get()) {
            startStreamLoop()
        }
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        currentSurface = holder.surface
        applyTargetSurfaceFrameRate(holder.surface)
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        surfaceReady = false
        currentSurface = null
        syncLocalPointerCaptureState()
        releaseCodec()
    }

    private fun sendAtomicTextToHost(text: String) {
        if (text.isEmpty() || hostIp.isEmpty() || token.isEmpty()) return
        Thread {
            try {
                Desk2XRProtocol.pushHostClipboard(hostIp, hostPort, token, text, paste = true, preserve = true)
            } catch (_: Exception) {}
        }.start()
    }

    fun onRawMouseDragDelta(dx: Int, dy: Int) {
        if (!isCrossMonitorMouseDrag || srcType != "monitor") return
        if (!touchInputEnabled || isSettingsOverlayVisible() || isFinishing || isDestroyed) return
        val now = SystemClock.uptimeMillis()
        var sendNx = 0f
        var sendNy = 0f
        var shouldSend = false
        synchronized(crossDragLock) {
            if (!isCrossMonitorMouseDrag) return
            val motionFreshOutOfBounds = cpmExtrapolatesOutOfBounds && (now - lastUnclampedMotionMs) < 32L
            if (motionFreshOutOfBounds) return
            val nearEdgeX = (dragVirtualNx <= 0.01f && dx < 0) || (dragVirtualNx >= 0.99f && dx > 0)
            val nearEdgeY = (dragVirtualNy <= 0.01f && dy < 0) || (dragVirtualNy >= 0.99f && dy > 0)
            val motionStalled = (now - lastUnclampedMotionMs) >= 28L
            if (dragDetachedByEdgeClamp || nearEdgeX || nearEdgeY || motionStalled) {
                dragDetachedByEdgeClamp = true
                val effW = (if (codecWidth > 0) codecWidth else initSrcW).coerceAtLeast(640).toFloat()
                val effH = (if (codecHeight > 0) codecHeight else initSrcH).coerceAtLeast(480).toFloat()
                dragVirtualNx = (dragVirtualNx + dx.toFloat() / effW).coerceIn(-8f, 9f)
                dragVirtualNy = (dragVirtualNy + dy.toFloat() / effH).coerceIn(-8f, 9f)
                if (dragVirtualNx in 0.015f..0.985f && dragVirtualNy in 0.015f..0.985f) {
                    dragDetachedByEdgeClamp = false
                }
                sendNx = dragVirtualNx
                sendNy = dragVirtualNy
                shouldSend = true
            }
        }
        if (shouldSend) {
            enqueueKdi(Desk2XRProtocol.CMD_MOUSE_MOVE, 0, sendNx, sendNy)
        }
    }

    @SuppressLint("ClickableViewAccessibility")
    private fun attachVideoInputListeners(targetView: View) {
        targetView.setOnTouchListener { v, ev ->
            if (ev.actionMasked == MotionEvent.ACTION_DOWN && isPlacementOverlayShowing()) {
                dismissPlacementOverlay()
            }
            if (!touchInputEnabled || isSettingsOverlayVisible()) return@setOnTouchListener false
            softKbRequested = false
            val w = v.width.coerceAtLeast(1).toFloat()
            val h = v.height.coerceAtLeast(1).toFloat()
            val action = ev.actionMasked
            val hwMouse = isHardwareMouseEvent(ev)

            if (action == MotionEvent.ACTION_DOWN) {
                if (!videoView.isFocused) {
                    videoView.requestFocus()
                }
                markThisStreamInteracted()
                currentGestureIsTouch = preferTouchMode && !rightClickArmed && !hwMouse
                val rawNx = (ev.getX(0) / w).coerceIn(0f, 1f)
                val rawNy = (ev.getY(0) / h).coerceIn(0f, 1f)
                val (stabNx, stabNy) = pinchHoverStabilizer.onPointerDown(
                    ev.eventTime, ev.getX(0), ev.getY(0), rawNx, rawNy, hwMouse
                )

                if (currentGestureIsTouch) {
                    clearTouchSlots()
                    val slot = allocTouchSlot(ev.getPointerId(0))
                    if (slot >= 0) {
                        enqueueKdi(Desk2XRProtocol.CMD_TOUCH_DOWN, (slot or Desk2XRProtocol.TOUCH_FLAG_FLUSH).toShort(), stabNx, stabNy)
                    }
                    return@setOnTouchListener true
                }
                twoFingerRightArmed = false
                activeTouchBtn = when {
                    rightClickArmed -> {
                        rightClickArmed = false
                        notifyStateChanged()
                        2
                    }
                    (ev.buttonState and MotionEvent.BUTTON_SECONDARY) != 0 -> 2
                    (ev.buttonState and MotionEvent.BUTTON_TERTIARY) != 0 -> 3
                    else -> 1
                }
                if (srcType == "monitor") {
                    synchronized(crossDragLock) {
                        isCrossMonitorMouseDrag = true
                        cpmExtrapolatesOutOfBounds = false
                        dragDetachedByEdgeClamp = false
                        prevMotionNx = stabNx
                        prevMotionNy = stabNy
                        dragVirtualNx = stabNx
                        dragVirtualNy = stabNy
                        lastUnclampedMotionMs = SystemClock.uptimeMillis()
                    }
                    StreamWindowRegistry.setActiveMouseDragStream(this)
                } else {
                    cancelCrossMonitorMouseDrag()
                }
                enqueueKdi(Desk2XRProtocol.CMD_MOUSE_DOWN, activeTouchBtn, stabNx, stabNy)
                mouseDownSentBtn = activeTouchBtn
                return@setOnTouchListener true
            }

            fun stabilizeSinglePointer(rawX: Float, rawY: Float, allowOutOfBounds: Boolean = false): Pair<Float, Float> =
                pinchHoverStabilizer.stabilizePointer(
                    ev.eventTime, rawX, rawY, w, h, dp(12).toFloat(), hwMouse, allowOutOfBounds
                )

            if (currentGestureIsTouch) {
                when (action) {
                    MotionEvent.ACTION_POINTER_DOWN -> {
                        val idx = ev.actionIndex
                        val slot = allocTouchSlot(ev.getPointerId(idx))
                        if (slot >= 0) {
                            val nx = (ev.getX(idx) / w).coerceIn(0f, 1f)
                            val ny = (ev.getY(idx) / h).coerceIn(0f, 1f)
                            enqueueKdi(Desk2XRProtocol.CMD_TOUCH_DOWN, (slot or Desk2XRProtocol.TOUCH_FLAG_FLUSH).toShort(), nx, ny)
                        }
                    }
                    MotionEvent.ACTION_MOVE -> {
                        val moves = ArrayList<Triple<Int, Float, Float>>(ev.pointerCount)
                        for (i in 0 until ev.pointerCount) {
                            val slot = findTouchSlot(ev.getPointerId(i))
                            if (slot >= 0) {
                                val (nx, ny) = if (i == 0 && ev.pointerCount == 1) {
                                    stabilizeSinglePointer(ev.getX(i), ev.getY(i))
                                } else {
                                    (ev.getX(i) / w).coerceIn(0f, 1f) to (ev.getY(i) / h).coerceIn(0f, 1f)
                                }
                                moves.add(Triple(slot, nx, ny))
                            }
                        }
                        for (k in moves.indices) {
                            val (slot, nx, ny) = moves[k]
                            val flag = if (k == moves.lastIndex) Desk2XRProtocol.TOUCH_FLAG_FLUSH else 0
                            enqueueKdi(Desk2XRProtocol.CMD_TOUCH_MOVE, (slot or flag).toShort(), nx, ny)
                        }
                    }
                    MotionEvent.ACTION_POINTER_UP -> {
                        val idx = ev.actionIndex
                        val slot = freeTouchSlot(ev.getPointerId(idx))
                        if (slot >= 0) {
                            val nx = (ev.getX(idx) / w).coerceIn(0f, 1f)
                            val ny = (ev.getY(idx) / h).coerceIn(0f, 1f)
                            enqueueKdi(Desk2XRProtocol.CMD_TOUCH_UP, (slot or Desk2XRProtocol.TOUCH_FLAG_FLUSH).toShort(), nx, ny)
                        }
                    }
                    MotionEvent.ACTION_UP -> {
                        val idx = ev.actionIndex
                        val slot = freeTouchSlot(ev.getPointerId(idx))
                        if (slot >= 0) {
                            val (nx, ny) = stabilizeSinglePointer(ev.getX(idx), ev.getY(idx))
                            enqueueKdi(Desk2XRProtocol.CMD_TOUCH_UP, (slot or Desk2XRProtocol.TOUCH_FLAG_FLUSH).toShort(), nx, ny)
                        }
                        clearTouchSlots()
                        StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
                    }
                    MotionEvent.ACTION_CANCEL -> {
                        clearTouchSlots()
                        enqueueKdi(Desk2XRProtocol.CMD_TOUCH_CANCEL, (-1).toShort(), 0f, 0f)
                    }
                }
                return@setOnTouchListener true
            }

            val allowCrossMonitor = (srcType == "monitor")
            val (nx, ny) = stabilizeSinglePointer(ev.getX(0), ev.getY(0), allowOutOfBounds = allowCrossMonitor)
            if (allowCrossMonitor && (nx < -0.04f || nx > 1.04f || ny < -0.04f || ny > 1.04f)) {
                cpmExtrapolatesOutOfBounds = true
            }
            when (action) {
                MotionEvent.ACTION_POINTER_DOWN -> {
                    if (ev.pointerCount == 2 && activeTouchBtn == 1.toShort()) {
                        twoFingerRightArmed = true
                    }
                }
                MotionEvent.ACTION_MOVE -> {
                    var sendNx = nx
                    var sendNy = ny
                    var shouldSend = true
                    if (allowCrossMonitor) {
                        val now = SystemClock.uptimeMillis()
                        synchronized(crossDragLock) {
                            val motionAdvanced = kotlin.math.abs(nx - prevMotionNx) > 0.0003f ||
                                kotlin.math.abs(ny - prevMotionNy) > 0.0003f
                            prevMotionNx = nx
                            prevMotionNy = ny
                            if (cpmExtrapolatesOutOfBounds) {
                                if (motionAdvanced) {
                                    dragDetachedByEdgeClamp = false
                                    dragVirtualNx = nx
                                    dragVirtualNy = ny
                                    lastUnclampedMotionMs = now
                                } else if (dragDetachedByEdgeClamp) {
                                    shouldSend = false
                                }
                            } else if (nx in 0.004f..0.996f && ny in 0.004f..0.996f) {
                                if (motionAdvanced) {
                                    lastUnclampedMotionMs = now
                                }
                                if (!dragDetachedByEdgeClamp || (dragVirtualNx in -0.02f..1.02f && dragVirtualNy in -0.02f..1.02f)) {
                                    dragDetachedByEdgeClamp = false
                                    dragVirtualNx = nx
                                    dragVirtualNy = ny
                                } else {
                                    shouldSend = false
                                }
                            } else if (dragDetachedByEdgeClamp) {
                                shouldSend = false
                            } else {
                                dragVirtualNx = nx
                                dragVirtualNy = ny
                            }
                        }
                    }
                    if (shouldSend) {
                        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_MOVE, 0, sendNx, sendNy)
                    }
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    var upNx = nx
                    var upNy = ny
                    if (allowCrossMonitor) {
                        synchronized(crossDragLock) {
                            if (dragDetachedByEdgeClamp && !cpmExtrapolatesOutOfBounds) {
                                upNx = dragVirtualNx
                                upNy = dragVirtualNy
                            }
                            isCrossMonitorMouseDrag = false
                            dragDetachedByEdgeClamp = false
                        }
                        StreamWindowRegistry.clearActiveMouseDragStream(this)
                    }
                    enqueueKdi(Desk2XRProtocol.CMD_MOUSE_UP, activeTouchBtn, upNx, upNy)
                    mouseDownSentBtn = 0
                    if (twoFingerRightArmed) {
                        twoFingerRightArmed = false
                        val rcNx = upNx.coerceIn(-8f, 9f)
                        val rcNy = upNy.coerceIn(-8f, 9f)
                        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_DOWN, 2, rcNx, rcNy)
                        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_UP, 2, rcNx, rcNy)
                    }
                    activeTouchBtn = 1
                    StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
                }
            }
            true
        }

        targetView.setOnGenericMotionListener { v, ev ->
            if (!touchInputEnabled || isSettingsOverlayVisible()) return@setOnGenericMotionListener false
            val w = v.width.coerceAtLeast(1).toFloat()
            val h = v.height.coerceAtLeast(1).toFloat()
            val rawHoverX = ev.x / w
            val rawHoverY = ev.y / h
            val hoverInBounds = rawHoverX in -0.002f..1.002f && rawHoverY in -0.002f..1.002f
            val nx = rawHoverX.coerceIn(0f, 1f)
            val ny = rawHoverY.coerceIn(0f, 1f)
            when (ev.actionMasked) {
                MotionEvent.ACTION_HOVER_MOVE, MotionEvent.ACTION_HOVER_ENTER -> {
                    if (!hoverInBounds) {
                        videoView.pointerIcon = null
                        if (::rootFrame.isInitialized) {
                            rootFrame.pointerIcon = null
                        }
                        return@setOnGenericMotionListener false
                    }
                    val hwMouse = isHardwareMouseEvent(ev)
                    refreshSurfacePointerIcon(ev)
                    if (hwMouse && !PcKeyboardBridge.isExternalEditorActiveNow() &&
                        (!isCrossStreamSelected || !isEffectiveWindowFocused)) {
                        markThisStreamInteracted()
                    }
                    if (!hwMouse) {
                        pinchHoverStabilizer.recordHoverSample(ev.eventTime, nx, ny)
                    }
                    if (!preferTouchMode || hwMouse) {
                        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_MOVE, 0, nx, ny)
                        return@setOnGenericMotionListener true
                    }
                    false
                }
                MotionEvent.ACTION_SCROLL -> {
                    val vScroll = ev.getAxisValue(MotionEvent.AXIS_VSCROLL)
                    val hScroll = ev.getAxisValue(MotionEvent.AXIS_HSCROLL)
                    val wheelPct = PcKeyboardBridge.getWheelSpeedPct(hostActivity)
                    if (vScroll != 0f) {
                        val delta = normalizeAndroidScrollAxis(vScroll, wheelPct)
                        if (delta.toInt() != 0) {
                            enqueueKdi(Desk2XRProtocol.CMD_MOUSE_WHEEL, delta, nx, ny)
                        }
                    }
                    if (hScroll != 0f) {
                        val delta = normalizeAndroidScrollAxis(hScroll, wheelPct)
                        if (delta.toInt() != 0) {
                            enqueueKdi(Desk2XRProtocol.CMD_MOUSE_HWHEEL, delta, nx, ny)
                        }
                    }
                    true
                }
                MotionEvent.ACTION_HOVER_EXIT -> {
                    videoView.pointerIcon = null
                    if (::rootFrame.isInitialized) {
                        rootFrame.pointerIcon = null
                    }
                    false
                }
                else -> false
            }
        }
    }

    private fun normalizeAndroidScrollAxis(rawAxis: Float, wheelPct: Int): Short {
        if (rawAxis == 0f || !rawAxis.isFinite()) return 0
        val a = kotlin.math.abs(rawAxis)
        val deAccel = if (a <= 1f) a else (1f + kotlin.math.ln(a) * 0.35f)
        val baseDelta = 72f * (wheelPct.coerceIn(25, 200) / 100f)
        val scaled = kotlin.math.sign(rawAxis) * deAccel * baseDelta
        val rounded = kotlin.math.round(scaled).toInt()
        val nonZero = if (rounded == 0) (if (rawAxis > 0f) 1 else -1) else rounded
        return nonZero.coerceIn(-3600, 3600).toShort()
    }

    private fun hasDirectLocalPhysicalMouseCached(): Boolean {
        val now = SystemClock.uptimeMillis()
        if (now - lastDirectPhysMouseCheckMs < 1000L) {
            return cachedHasDirectPhysMouse
        }
        lastDirectPhysMouseCheckMs = now
        var found = false
        for (id in InputDevice.getDeviceIds()) {
            if (id <= 0) continue
            val d = InputDevice.getDevice(id) ?: continue
            if (d.isVirtual) continue
            if ((d.vendorId == 6353 && d.productId == 20479) ||
                d.name.contains("Desk2XR Spatial Mouse", ignoreCase = true)
            ) {
                continue
            }
            val hasMouse = d.supportsSource(InputDevice.SOURCE_MOUSE) ||
                (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && d.supportsSource(InputDevice.SOURCE_MOUSE_RELATIVE))
            val hasTouch = d.supportsSource(InputDevice.SOURCE_TOUCHPAD) ||
                d.supportsSource(InputDevice.SOURCE_TOUCHSCREEN)
            if (hasMouse && !hasTouch) {
                found = true
                break
            }
        }
        cachedHasDirectPhysMouse = found
        return found
    }

    fun syncLocalPointerCaptureState() {
        val sv = surfaceView ?: return
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
        val kbBridgeOwnsMouse = PcKeyboardBridge.isRunning && PcKeyboardBridge.mouseActive && !PcKeyboardBridge.clipboardOnly
        val wantCapture = !stopFlag.get() && !isFinishing && !isDestroyed &&
            surfaceReady && isHostCursorLocked && isEffectiveWindowFocused &&
            touchInputEnabled && !isSettingsOverlayVisible() &&
            !kbBridgeOwnsMouse && hasDirectLocalPhysicalMouseCached()
        if (wantCapture && !isLocalPointerCaptured) {
            cancelCrossMonitorMouseDrag()
            isLocalPointerCaptured = true
            localCapturedBtnMask = 0
            localCapturedFracX = 0f
            localCapturedFracY = 0f
            localCapturedWheelAccumV = 0f
            localCapturedWheelAccumH = 0f
            try {
                if (!sv.isFocused) {
                    sv.requestFocus()
                }
                sv.requestPointerCapture()
            } catch (_: Throwable) {
                isLocalPointerCaptured = false
            }
        } else if (!wantCapture && isLocalPointerCaptured) {
            isLocalPointerCaptured = false
            localCapturedFracX = 0f
            localCapturedFracY = 0f
            localCapturedWheelAccumV = 0f
            localCapturedWheelAccumH = 0f
            try {
                sv.releasePointerCapture()
            } catch (_: Throwable) {
            }
            if (localCapturedBtnMask != 0) {
                localCapturedBtnMask = 0
                handleForwardedRemoteRelativeMouse(0, true, 0, 0, 0, 0)
            }
        }
    }

    private fun attachCapturedPointerListener(targetView: View) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
        targetView.setOnCapturedPointerListener { _, ev ->
            if (!touchInputEnabled || isSettingsOverlayVisible() || stopFlag.get() || isFinishing || isDestroyed) {
                return@setOnCapturedPointerListener false
            }
            val bs = ev.buttonState
            var btnMask = 0
            if ((bs and MotionEvent.BUTTON_PRIMARY) != 0) btnMask = btnMask or 0x01
            if ((bs and MotionEvent.BUTTON_SECONDARY) != 0) btnMask = btnMask or 0x02
            if ((bs and MotionEvent.BUTTON_TERTIARY) != 0) btnMask = btnMask or 0x04
            if ((bs and MotionEvent.BUTTON_BACK) != 0) btnMask = btnMask or 0x08
            if ((bs and MotionEvent.BUTTON_FORWARD) != 0) btnMask = btnMask or 0x10

            var dx = 0
            var dy = 0
            var wSteps = 0
            var hwSteps = 0
            when (ev.actionMasked) {
                MotionEvent.ACTION_SCROLL -> {
                    localCapturedWheelAccumV += ev.getAxisValue(MotionEvent.AXIS_VSCROLL)
                    localCapturedWheelAccumH += ev.getAxisValue(MotionEvent.AXIS_HSCROLL)
                    val sv = localCapturedWheelAccumV.toInt()
                    val sh = localCapturedWheelAccumH.toInt()
                    if (sv != 0) {
                        localCapturedWheelAccumV -= sv.toFloat()
                        wSteps = sv.coerceIn(-64, 64)
                    }
                    if (sh != 0) {
                        localCapturedWheelAccumH -= sh.toFloat()
                        hwSteps = sh.coerceIn(-64, 64)
                    }
                }
                else -> {
                    val rx = ev.x
                    val ry = ev.y
                    if (rx.isFinite()) localCapturedFracX += rx
                    if (ry.isFinite()) localCapturedFracY += ry
                    dx = localCapturedFracX.toInt()
                    dy = localCapturedFracY.toInt()
                    if (dx != 0) localCapturedFracX -= dx.toFloat()
                    if (dy != 0) localCapturedFracY -= dy.toFloat()
                }
            }
            val btnChanged = btnMask != localCapturedBtnMask
            localCapturedBtnMask = btnMask
            if (btnChanged || dx != 0 || dy != 0 || wSteps != 0 || hwSteps != 0) {
                handleForwardedRemoteRelativeMouse(btnMask, true, dx, dy, wSteps, hwSteps)
            }
            true
        }
    }

    fun handleForwardedRemoteRelativeMouse(
        btnMask: Int,
        hasBtnMask: Boolean,
        dx: Int,
        dy: Int,
        wheelSteps: Int,
        hwheelSteps: Int,
    ) {
        if (stopFlag.get()) return
        val isPureRelease = hasBtnMask && (btnMask and Desk2XRProtocol.REL_MOUSE_BTN_MASK) == 0 &&
            dx == 0 && dy == 0 && wheelSteps == 0 && hwheelSteps == 0
        if (!isPureRelease && (!isHostCursorLocked || !touchInputEnabled || isSettingsOverlayVisible() || isFinishing || isDestroyed)) {
            return
        }
        val cleanMask = btnMask and Desk2XRProtocol.REL_MOUSE_BTN_MASK
        if (wheelSteps != 0 && hwheelSteps != 0) {
            val p1 = Desk2XRProtocol.packRelativeMouseParam(cleanMask, hasBtnMask, wheelSteps, false)
            enqueueKdi(Desk2XRProtocol.CMD_MOUSE_REL, p1, dx.toFloat(), dy.toFloat())
            val p2 = Desk2XRProtocol.packRelativeMouseParam(cleanMask, hasBtnMask, hwheelSteps, true)
            enqueueKdi(Desk2XRProtocol.CMD_MOUSE_REL, p2, 0f, 0f)
            return
        }
        val useHWheel = hwheelSteps != 0
        val wVal = if (useHWheel) hwheelSteps else wheelSteps
        val packed = Desk2XRProtocol.packRelativeMouseParam(cleanMask, hasBtnMask, wVal, useHWheel)
        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_REL, packed, dx.toFloat(), dy.toFloat())
    }

    private fun hasExternalMouseDeviceCached(): Boolean {
        if (PcKeyboardBridge.isRunning && PcKeyboardBridge.mouseActive && !PcKeyboardBridge.clipboardOnly) {
            return true
        }
        val now = SystemClock.uptimeMillis()
        if (now - lastExtMouseCheckMs < 1000L) {
            return cachedHasExternalMouse
        }
        lastExtMouseCheckMs = now
        var found = false
        for (id in InputDevice.getDeviceIds()) {
            if (id <= 0) continue
            val d = InputDevice.getDevice(id) ?: continue
            val hasMouse = d.supportsSource(InputDevice.SOURCE_MOUSE)
            val hasTouch = d.supportsSource(InputDevice.SOURCE_TOUCHPAD) ||
                d.supportsSource(InputDevice.SOURCE_TOUCHSCREEN)
            if (hasMouse && !hasTouch) {
                found = true
                break
            }
        }
        cachedHasExternalMouse = found
        return found
    }

    private fun isHardwareMouseEvent(ev: MotionEvent): Boolean {
        if (ev.isFromSource(InputDevice.SOURCE_TOUCHSCREEN) || ev.isFromSource(InputDevice.SOURCE_TOUCHPAD)) {
            return false
        }
        if (ev.pointerCount > 0 && ev.getToolType(0) == MotionEvent.TOOL_TYPE_STYLUS) {
            return false
        }
        if (ev.deviceId > 0) {
            val dev = InputDevice.getDevice(ev.deviceId) ?: return false
            if (dev.supportsSource(InputDevice.SOURCE_TOUCHSCREEN) ||
                dev.supportsSource(InputDevice.SOURCE_TOUCHPAD)) {
                return false
            }
        } else {
            if (!hasExternalMouseDeviceCached()) return false
        }
        if (ev.pointerCount > 0 && ev.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE) return true
        if (ev.isFromSource(InputDevice.SOURCE_MOUSE)) return true
        return (ev.buttonState and (MotionEvent.BUTTON_SECONDARY or MotionEvent.BUTTON_TERTIARY)) != 0
    }

    private fun allocTouchSlot(pointerId: Int): Int {
        for (i in touchSlotOwner.indices) {
            if (touchSlotOwner[i] == pointerId) return i
        }
        for (i in touchSlotOwner.indices) {
            if (touchSlotOwner[i] == -1) {
                touchSlotOwner[i] = pointerId
                return i
            }
        }
        return -1
    }

    private fun findTouchSlot(pointerId: Int): Int {
        for (i in touchSlotOwner.indices) {
            if (touchSlotOwner[i] == pointerId) return i
        }
        return -1
    }

    private fun freeTouchSlot(pointerId: Int): Int {
        for (i in touchSlotOwner.indices) {
            if (touchSlotOwner[i] == pointerId) {
                touchSlotOwner[i] = -1
                return i
            }
        }
        return -1
    }

    private fun clearTouchSlots() {
        for (i in touchSlotOwner.indices) {
            touchSlotOwner[i] = -1
        }
    }

    private fun resetImeSentinel(s: Editable) {
        isResettingIme = true
        s.replace(0, s.length, " ")
        imeCatcher.setSelection(1)
        isResettingIme = false
    }

    private fun releaseLocalWindowHeldInputs(cancelTouchAndMouse: Boolean) {
        if (localCapturedBtnMask != 0) {
            localCapturedBtnMask = 0
            localCapturedFracX = 0f
            localCapturedFracY = 0f
            localCapturedWheelAccumV = 0f
            localCapturedWheelAccumH = 0f
            handleForwardedRemoteRelativeMouse(0, true, 0, 0, 0, 0)
        }
        if (heldDispatchKeys.isNotEmpty()) {
            val snapshot = ArrayList(heldDispatchKeys.values)
            heldDispatchKeys.clear()
            for (hk in snapshot) {
                sendVkEvent(hk.vk, false, hk.isExt)
            }
        }
        if (cancelTouchAndMouse) {
            val hadTouch = touchSlotOwner.any { it != -1 }
            clearTouchSlots()
            if (hadTouch) {
                enqueueKdi(Desk2XRProtocol.CMD_TOUCH_CANCEL, (-1).toShort(), 0f, 0f)
            }
            val heldBtn = mouseDownSentBtn
            if (heldBtn != 0.toShort() && !isCrossMonitorMouseDrag) {
                mouseDownSentBtn = 0
                enqueueKdi(
                    Desk2XRProtocol.CMD_MOUSE_UP,
                    heldBtn,
                    pinchHoverStabilizer.anchorNx.coerceIn(0f, 1f),
                    pinchHoverStabilizer.anchorNy.coerceIn(0f, 1f)
                )
            }
        }
    }

    private fun sendVkEvent(vk: Int, isDown: Boolean, isExtended: Boolean, scanCode: Int = 0) {
        val packed = (vk and 0xFF) or (if (isDown) 0x0100 else 0) or (if (isExtended) 0x0200 else 0)
        val scFloat = if (scanCode in 1..255) scanCode.toFloat() else 0f
        enqueueKdi(Desk2XRProtocol.CMD_KEY_EVENT, packed.toShort(), scFloat, 0f)
    }

    fun handleForwardedPcRawKey(
        vk: Int,
        scanCode: Int,
        isDown: Boolean,
        isExt: Boolean,
        bypassFocusGuard: Boolean = false,
    ) {
        if (isDown && !bypassFocusGuard && (!touchInputEnabled || isSettingsOverlayVisible())) return
        val normVk = when (vk) {
            0x10 -> 0xA0
            0x11 -> 0xA2
            0x12 -> 0xA4
            else -> vk
        }
        if (normVk !in 1..254 && scanCode !in 1..255) return
        val normExt = isExt && scanCode != 0x2A && scanCode != 0x36 &&
            normVk != 0xA0 && normVk != 0xA1 && normVk != 0x10
        val isJisToggle = normVk == 0x15 || normVk == 0x16 || normVk == 0x19 || normVk == 0x1A ||
            normVk in 0xF0..0xF6 || scanCode == 0x29 || scanCode == 0x3A || scanCode == 0x70
        if (!isJisToggle) {
            val now = SystemClock.uptimeMillis()
            val deferUntil: Long = synchronized(rawKeyPacerLock) {
                if (now < minGlobalRawKeyUptimeMs) minGlobalRawKeyUptimeMs else 0L
            }
            if (deferUntil > 0L) {
                rawKeyPacerHandler.postAtTime(
                    Runnable {
                        if (!stopFlag.get() && !isFinishing && !isDestroyed) {
                            sendVkEvent(normVk, isDown, normExt, scanCode)
                        }
                    },
                    this,
                    deferUntil
                )
            } else if (!stopFlag.get() && !isFinishing && !isDestroyed) {
                sendVkEvent(normVk, isDown, normExt, scanCode)
            }
            return
        }
        val slot = if (scanCode in 1..255) {
            scanCode + (if (normExt) 256 else 0)
        } else {
            normVk and 0xFF
        }
        val now = SystemClock.uptimeMillis()
        val targetAt: Long
        synchronized(rawKeyPacerLock) {
            val prevSlotAt = lastSlotScheduledUptimeMs[slot]
            val minForSlot = if (prevSlotAt > 0L) prevSlotAt + 24L else now
            targetAt = maxOf(now, minForSlot, minGlobalRawKeyUptimeMs)
            lastSlotScheduledUptimeMs[slot] = targetAt
            minGlobalRawKeyUptimeMs = targetAt
        }
        rawKeyPacerHandler.postAtTime(
            Runnable {
                if (!stopFlag.get() && !isFinishing && !isDestroyed) {
                    sendVkEvent(normVk, isDown, normExt, scanCode)
                }
            },
            this,
            targetAt
        )
    }

    private fun pulseAndroidFallbackImeKey(vk: Int, scanCode: Int) {
        val now = SystemClock.uptimeMillis()
        if (now - lastAndroidFallbackImeTapMs >= 150L) {
            lastAndroidFallbackImeTapMs = now
            sendVkEvent(vk, true, false, scanCode)
            mainHandler.postDelayed({
                sendVkEvent(vk, false, false, scanCode)
            }, 24L)
        }
    }

    fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (isSettingsOverlayVisible()) {
            if (event.keyCode == KeyEvent.KEYCODE_BACK) {
                if (event.action == KeyEvent.ACTION_UP) {
                    if (settingsPageCtrl?.handleBackPressed() != true) {
                        hideSettingsOverlay()
                    }
                }
                return true
            }
            return false
        }
        if (touchInputEnabled && GamepadRouter.handleKeyEvent(hostActivity, event)) {
            return true
        }
        if (touchInputEnabled && event.keyCode != KeyEvent.KEYCODE_BACK && event.keyCode != KeyEvent.KEYCODE_VOLUME_UP && event.keyCode != KeyEvent.KEYCODE_VOLUME_DOWN) {
            val dev = event.device
            val isPhysicalKeyboard = event.deviceId > 0 && dev != null && !dev.isVirtual &&
                dev.keyboardType == InputDevice.KEYBOARD_TYPE_ALPHABETIC
            if (isPhysicalKeyboard && !softKbRequested && ::imeCatcher.isInitialized && imeCatcher.hasFocus()) {
                imeCatcher.clearFocus()
                videoView.requestFocus()
            }
            val isDown = event.action == KeyEvent.ACTION_DOWN
            val isUp = event.action == KeyEvent.ACTION_UP
            if (isDown || isUp) {
                if (AuraVoiceTypingController.isInterceptWinHEnabled(hostActivity)) {
                    val deckMods = StreamWindowRegistry.getHostDeckState(hostKeyForRegistry()).latched
                    val winDown = event.isMetaPressed || (deckMods and Desk2XRProtocol.MOD_WIN) != 0
                    val ctrlShiftVoice = event.isCtrlPressed && event.isShiftPressed && !event.isAltPressed && !event.isMetaPressed
                    if (event.keyCode == KeyEvent.KEYCODE_H && (winDown || ctrlShiftVoice)) {
                        if (isDown && event.repeatCount == 0) {
                            StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
                            AuraVoiceTypingController.launch(
                                context = hostActivity,
                                hostIp = hostIp,
                                hostPort = hostPort,
                                hostToken = token,
                                hostKey = hostKeyForRegistry(),
                            )
                        }
                        return true
                    }
                }
                when (event.keyCode) {
                    KeyEvent.KEYCODE_ZENKAKU_HANKAKU, KeyEvent.KEYCODE_NUMPAD_LEFT_PAREN -> {
                        pulseAndroidFallbackImeKey(0xF3, 0x29)
                        return true
                    }
                    KeyEvent.KEYCODE_EISU, KeyEvent.KEYCODE_NUMPAD_COMMA -> {
                        pulseAndroidFallbackImeKey(0xF0, 0x3A)
                        return true
                    }
                    KeyEvent.KEYCODE_KANA, KeyEvent.KEYCODE_KATAKANA_HIRAGANA, KeyEvent.KEYCODE_NUMPAD_RIGHT_PAREN -> {
                        pulseAndroidFallbackImeKey(0xF2, 0x70)
                        return true
                    }
                }
                val mapped = AndroidVkKeyMapper.mapAndroidKeyToVk(event.keyCode)
                if (mapped != null) {
                    val dSlot = (mapped.first and 0xFF) or (if (mapped.second) 0x100 else 0)
                    if (isDown) {
                        heldDispatchKeys[dSlot] = HeldDispatchKey(mapped.first, mapped.second)
                    } else if (isUp) {
                        heldDispatchKeys.remove(dSlot)
                    }
                    sendVkEvent(mapped.first, isDown, mapped.second)
                    val vk = mapped.first
                    val isModVk = vk == 0x10 || vk == 0x11 || vk == 0x12 || vk == 0x5B || vk == 0x5C ||
                        vk in 0xA0..0xA5
                    if (isUp && !isModVk) {
                        StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
                    }
                    return true
                }
                if (isDown && event.unicodeChar > 0) {
                    val ch = event.unicodeChar
                    if (ch <= 0xFFFF) {
                        enqueueKdi(Desk2XRProtocol.CMD_UNICODE_CHAR, ch.toShort(), 0f, 0f)
                    } else {
                        val chars = Character.toChars(ch)
                        for (c in chars) {
                            enqueueKdi(Desk2XRProtocol.CMD_UNICODE_CHAR, c.code.toShort(), 0f, 0f)
                        }
                    }
                    StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
                    return true
                }
            }
        }
        return false
    }

    fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
        if (touchInputEnabled && !isSettingsOverlayVisible() && GamepadRouter.handleGenericMotionEvent(hostActivity, event)) {
            return true
        }
        return false
    }

    private fun enqueueKdi(cmd: Short, btn: Short, nx: Float, ny: Float) {
        sendQueue.offer(Desk2XRProtocol.buildKdiPacket(cmd, btn, nx, ny))
    }

    private fun startStreamLoop() {
        netThread = Thread {
            try { Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_DISPLAY) } catch (_: Exception) {}
            var payloadBuf = ByteArray(524288)
            var consecutiveFailures = 0
            var consecutiveMissingCount = 0
            var hostAnnouncedShutdown = false
            while (!stopFlag.get() && surfaceReady) {
                val connAlive = AtomicBoolean(true)
                var sock: Socket? = null
                var localSendThread: Thread? = null
                var shouldCloseWindow = false
                var sessionDecodedFrames = 0
                try {
                    val s = Socket()
                    try { s.sendBufferSize = 32768 } catch (_: Exception) {}
                    val connectTimeoutMs = if (consecutiveFailures > 0 || hostAnnouncedShutdown) 1800 else 5000
                    s.connect(InetSocketAddress(hostIp, hostPort), connectTimeoutMs)
                    s.tcpNoDelay = true
                    s.soTimeout = 12000
                    sock = s
                    streamSocket = s

                    val encId = URLEncoder.encode(srcId, "UTF-8")
                    val encTok = URLEncoder.encode(token, "UTF-8")
                    val isUsbNow = currentIsUsb || hostIp == "127.0.0.1"
                    updateLowLatencyWifiLock(!isUsbNow)
                    val effectiveBitrate = if (!isUsbNow && reqBitrate > 80_000_000) 80_000_000 else reqBitrate
                    val reqMaxEdge = if (isUsbNow) 0 else if (reqBitrate >= 50_000_000) 4096 else 2560
                    val req = (
                        "GET /stream?type=$srcType&id=$encId&fps=$reqFps&bitrate=$effectiveBitrate&codec=$reqCodec&max_edge=$reqMaxEdge&token=$encTok HTTP/1.1\r\n" +
                            "Host: $hostIp:$hostPort\r\n" +
                            "X-Desk2XR-Input-Enc: aes256gcm\r\n" +
                            "X-Desk2XR-Proto: 2\r\n\r\n"
                        ).toByteArray(Charsets.US_ASCII)
                    val out: OutputStream = s.getOutputStream()
                    out.write(req)
                    out.flush()

                    val input = BufferedInputStream(s.getInputStream(), 65536)
                    val httpBuf = ByteArray(4096)
                    var httpLen = 0
                    var headerDone = false
                    while (!headerDone && httpLen < httpBuf.size) {
                        val b = input.read()
                        if (b < 0) break
                        httpBuf[httpLen++] = b.toByte()
                        if (httpLen >= 4 &&
                            httpBuf[httpLen - 4] == '\r'.code.toByte() &&
                            httpBuf[httpLen - 3] == '\n'.code.toByte() &&
                            httpBuf[httpLen - 2] == '\r'.code.toByte() &&
                            httpBuf[httpLen - 1] == '\n'.code.toByte()
                        ) {
                            headerDone = true
                        }
                    }
                    val httpResp = String(httpBuf, 0, httpLen, Charsets.US_ASCII)
                    if (!headerDone || !httpResp.contains("200 OK")) {
                        var errBody = ""
                        var errCode = ""
                        if (headerDone) {
                            val clMatch = Regex("(?im)^Content-Length:\\s*(\\d+)").find(httpResp)
                            val clLen = (clMatch?.groupValues?.getOrNull(1)?.toIntOrNull() ?: 0).coerceIn(0, 1024)
                            if (clLen > 0) {
                                val eb = ByteArray(clLen)
                                if (Desk2XRProtocol.readExact(input, eb, clLen)) {
                                    errBody = String(eb, Charsets.UTF_8).trim()
                                    errCode = try {
                                        JSONObject(errBody).optString("error", "")
                                    } catch (_: Exception) {
                                        ""
                                    }
                                }
                            }
                        }
                        val statusLine = httpResp.lineSequence().firstOrNull()?.trim().orEmpty().ifEmpty { "<eof>" }
                        android.util.Log.w("Desk2XR", "Stream HTTP failure [$hostName $hostIp $srcType:$srcId codec=$reqCodec]: status=$statusLine body=$errBody")
                        if (httpResp.contains("401") || httpResp.contains("403")) {
                            shouldCloseWindow = true
                        } else if (httpResp.contains("404")) {
                            consecutiveMissingCount++
                            val closeLimit = if (srcType == "monitor") 3 else 2
                            if (consecutiveMissingCount >= closeLimit) {
                                shouldCloseWindow = true
                            } else {
                                notifyStatsChanged(AppI18n.s(hostActivity).streamReconnecting)
                            }
                        } else if (errCode == "capture_start_failed") {
                            notifyStatsChanged(AppI18n.s(hostActivity).streamCaptureBlockedMsg)
                        } else if (reqCodec != "h264" && errCode != "d3d_init_failed") {
                            android.util.Log.i("Desk2XR", "Stream HTTP non-200 with codec=$reqCodec on $hostName ($srcType:$srcId); falling back to h264")
                            reqCodec = "h264"
                            pendingHandover = true
                            notifyStatsChanged(AppI18n.s(hostActivity).streamFallbackH264Msg)
                        } else {
                            val errMsg = if (errCode.isNotEmpty()) {
                                AppI18n.fmt(AppI18n.s(hostActivity).streamHostErrorFmt, errCode)
                            } else {
                                AppI18n.s(hostActivity).streamConnFailedRetry
                            }
                            notifyStatsChanged(errMsg)
                        }
                    } else {
                        consecutiveFailures = 0
                        consecutiveMissingCount = 0
                        hostAnnouncedShutdown = false
                        wasRestoredFromKill = false
                        needKeyframe = true

                        val tcpInputSupported = Regex("(?im)^X-Desk2XR-Tcp-Input:\\s*1\\b").containsMatchIn(httpResp)
                        val udpMatch = Regex("(?im)^X-Desk2XR-Udp-Input:\\s*(\\d+),([0-9a-fA-F]{1,16})").find(httpResp)
                        val udpInputPort = udpMatch?.groupValues?.getOrNull(1)?.toIntOrNull()?.takeIf { it in 1..65535 } ?: 0
                        val udpInputKey = try {
                            udpMatch?.groupValues?.getOrNull(2)?.let { java.lang.Long.parseUnsignedLong(it, 16) } ?: 0L
                        } catch (_: Exception) {
                            0L
                        }
                        val nonceMatch = Regex("(?im)^X-Desk2XR-Input-Nonce:\\s*([0-9a-fA-F]{32})").find(httpResp)
                        val inputNonceHex = nonceMatch?.groupValues?.getOrNull(1)?.lowercase().orEmpty()
                        val inputAesKey = if (inputNonceHex.length == 32) {
                            Desk2XRProtocol.deriveInputAesKey(token, inputNonceHex)
                        } else {
                            null
                        }
                        val negotiatedProtoV2 = inputNonceHex.length == 32 &&
                            Regex("(?im)^X-Desk2XR-Proto:\\s*2\\b").containsMatchIn(httpResp)
                        isHostProtoV2 = negotiatedProtoV2
                        val v2ChanKeys = if (negotiatedProtoV2) {
                            Desk2XRProtocol.deriveV2SessionChannelKeys(token, inputNonceHex, Desk2XRProtocol.DIR_C2H)
                        } else {
                            null
                        }
                        val v2H2cKeys = if (negotiatedProtoV2) {
                            Desk2XRProtocol.deriveV2SessionChannelKeys(token, inputNonceHex, Desk2XRProtocol.DIR_H2C)
                        } else {
                            null
                        }
                        val fbKey = v2ChanKeys?.getOrNull(Desk2XRProtocol.CHAN_FEEDBACK)
                        val deckKey = v2ChanKeys?.getOrNull(Desk2XRProtocol.CHAN_DECK)
                        val gamepadC2hKey = v2ChanKeys?.getOrNull(Desk2XRProtocol.CHAN_GAMEPAD)
                        val controlC2hKey = v2ChanKeys?.getOrNull(Desk2XRProtocol.CHAN_CONTROL)
                        val gamepadH2cKey = v2H2cKeys?.getOrNull(Desk2XRProtocol.CHAN_GAMEPAD)
                        val lastH2cSeqByChan = LongArray(Desk2XRProtocol.CHAN_COUNT) { 0L }
                        val pendingUdpFeedback = java.util.concurrent.atomic.AtomicReference<ByteArray?>(null)
                        val pendingTcpFeedback = java.util.concurrent.atomic.AtomicReference<ByteArray?>(null)
                        val v2UdpSeqByChan = IntArray(Desk2XRProtocol.CHAN_COUNT) { 1 }
                        val v2UdpGamepadSeq = AtomicInteger(1)
                        val v2TcpSeqByChan = LongArray(Desk2XRProtocol.CHAN_COUNT) { 1L }
                        val udpTargetAddr = if (!isUsbNow && udpInputPort > 0 && udpInputKey != 0L) {
                            try { InetAddress.getByName(hostIp) } catch (_: Exception) { null }
                        } else {
                            null
                        }
                        val udpCryptoSeq = AtomicInteger(1)
                        val udpVerified = AtomicBoolean(false)
                        if (udpTargetAddr != null && udpInputPort > 0 && udpInputKey != 0L) {
                            Thread({
                                var probeSock: DatagramSocket? = null
                                try {
                                    probeSock = DatagramSocket().apply { soTimeout = 250 }
                                    val pingKdi = Desk2XRProtocol.buildKdiPacket(0, 0, 0f, 0f)
                                    val recvBuf = ByteArray(16)
                                    for (attempt in 0 until 3) {
                                        if (stopFlag.get() || !connAlive.get() || s.isClosed) break
                                        val pingBytes = if (inputAesKey != null) {
                                            Desk2XRProtocol.buildKuePacket(
                                                inputAesKey,
                                                udpInputKey,
                                                udpCryptoSeq.getAndIncrement(),
                                                pingKdi,
                                            )
                                        } else {
                                            Desk2XRProtocol.buildKuiPacket(udpInputKey, 0, pingKdi)
                                        }
                                        probeSock.send(DatagramPacket(pingBytes, pingBytes.size, udpTargetAddr, udpInputPort))
                                        val ackPkt = DatagramPacket(recvBuf, recvBuf.size)
                                        try {
                                            probeSock.receive(ackPkt)
                                            if (ackPkt.length >= 6 &&
                                                String(ackPkt.data, 0, 6, Charsets.US_ASCII) == "KUI1OK"
                                            ) {
                                                udpVerified.set(true)
                                                android.util.Log.i("Desk2XR", "UDP input fast-path verified [$hostIp:$udpInputPort enc=${inputAesKey != null}]")
                                                break
                                            }
                                        } catch (_: SocketTimeoutException) {
                                        }
                                    }
                                } catch (_: Exception) {
                                } finally {
                                    try { probeSock?.close() } catch (_: Exception) {}
                                }
                            }, "kui-udp-probe").apply { isDaemon = true; start() }
                        }

                        localSendThread = Thread {
                            try { Process.setThreadPriority(Process.THREAD_PRIORITY_DISPLAY) } catch (_: Exception) {}
                            var udpSock: DatagramSocket? = null
                            if (udpTargetAddr != null && udpInputPort > 0 && udpInputKey != 0L) {
                                try { udpSock = DatagramSocket() } catch (_: Exception) {}
                            }
                            if (udpSock != null && udpTargetAddr != null && gamepadC2hKey != null) {
                                val fastSock = udpSock
                                fastUdpGamepadSender = fast@{ gpPayload ->
                                    if (!udpVerified.get() || stopFlag.get() || !connAlive.get()) return@fast false
                                    try {
                                        val seq = v2UdpGamepadSeq.getAndIncrement()
                                        val pkt2 = Desk2XRProtocol.buildKue2Packet(
                                            gamepadC2hKey,
                                            udpInputKey,
                                            Desk2XRProtocol.DIR_C2H,
                                            Desk2XRProtocol.CHAN_GAMEPAD,
                                            Desk2XRProtocol.TYPE_GAMEPAD_STATE,
                                            0,
                                            seq,
                                            gpPayload,
                                        )
                                        fastSock.send(DatagramPacket(pkt2, pkt2.size, udpTargetAddr, udpInputPort))
                                        true
                                    } catch (_: Exception) {
                                        false
                                    }
                                }
                            }
                            var auxInputSock: Socket? = null
                            var c2hOut: OutputStream = out
                            var c2hAesKey = inputAesKey
                            var c2hFbKey = fbKey
                            var c2hDeckKey = deckKey
                            var c2hGamepadKey = gamepadC2hKey
                            var c2hControlKey = controlC2hKey
                            if (isUsbNow && tcpInputSupported && udpInputKey != 0L) {
                                try {
                                    val aux = Socket()
                                    try { aux.sendBufferSize = 32768 } catch (_: Exception) {}
                                    aux.connect(InetSocketAddress(hostIp, hostPort), 800)
                                    aux.tcpNoDelay = true
                                    aux.soTimeout = 2000
                                    val keyHex = java.lang.Long.toUnsignedString(udpInputKey, 16).padStart(16, '0')
                                    val auxReq = (
                                        "GET /input?key=$keyHex&token=$encTok HTTP/1.1\r\n" +
                                            "Host: $hostIp:$hostPort\r\n" +
                                            "X-Desk2XR-Input-Enc: aes256gcm\r\n" +
                                            "X-Desk2XR-Proto: 2\r\n\r\n"
                                        ).toByteArray(Charsets.US_ASCII)
                                    val auxOs = aux.getOutputStream()
                                    auxOs.write(auxReq)
                                    auxOs.flush()
                                    val auxIn = aux.getInputStream()
                                    val auxHdrBuf = ByteArray(1024)
                                    var auxHdrLen = 0
                                    var auxDone = false
                                    while (!auxDone && auxHdrLen < auxHdrBuf.size) {
                                        val b = auxIn.read()
                                        if (b < 0) break
                                        auxHdrBuf[auxHdrLen++] = b.toByte()
                                        if (auxHdrLen >= 4 &&
                                            auxHdrBuf[auxHdrLen - 4] == '\r'.code.toByte() &&
                                            auxHdrBuf[auxHdrLen - 3] == '\n'.code.toByte() &&
                                            auxHdrBuf[auxHdrLen - 2] == '\r'.code.toByte() &&
                                            auxHdrBuf[auxHdrLen - 1] == '\n'.code.toByte()
                                        ) {
                                            auxDone = true
                                        }
                                    }
                                    val auxResp = String(auxHdrBuf, 0, auxHdrLen, Charsets.US_ASCII)
                                    val auxNonce = Regex("(?im)^X-Desk2XR-Input-Nonce:\\s*([0-9a-fA-F]{32})")
                                        .find(auxResp)?.groupValues?.getOrNull(1)?.lowercase().orEmpty()
                                    val auxProto2 = auxNonce.length == 32 &&
                                        Regex("(?im)^X-Desk2XR-Proto:\\s*2\\b").containsMatchIn(auxResp)
                                    val canAttachAux = auxDone && auxResp.contains("200 OK") &&
                                        ((inputAesKey == null && auxNonce.isEmpty()) ||
                                            (inputAesKey != null && auxNonce.length == 32 && (!negotiatedProtoV2 || auxProto2)))
                                    if (canAttachAux) {
                                        aux.soTimeout = 0
                                        auxInputSock = aux
                                        c2hOut = auxOs
                                        if (auxNonce.length == 32) {
                                            c2hAesKey = Desk2XRProtocol.deriveInputAesKey(token, auxNonce)
                                            if (auxProto2) {
                                                val auxV2Keys = Desk2XRProtocol.deriveV2SessionChannelKeys(
                                                    token,
                                                    auxNonce,
                                                    Desk2XRProtocol.DIR_C2H,
                                                )
                                                c2hFbKey = auxV2Keys.getOrNull(Desk2XRProtocol.CHAN_FEEDBACK)
                                                c2hDeckKey = auxV2Keys.getOrNull(Desk2XRProtocol.CHAN_DECK)
                                                c2hGamepadKey = auxV2Keys.getOrNull(Desk2XRProtocol.CHAN_GAMEPAD)
                                                c2hControlKey = auxV2Keys.getOrNull(Desk2XRProtocol.CHAN_CONTROL)
                                            }
                                        }
                                        android.util.Log.i("Desk2XR", "Dedicated USB TCP input lane attached [$hostIp:$hostPort]")
                                    } else {
                                        try { aux.close() } catch (_: Exception) {}
                                    }
                                } catch (_: Exception) {
                                }
                            }
                            var udpPlainSeq = 0
                            var tcpCryptoSeq = 1L
                            var lastReliableRelBtnMask = 0
                            val rawBatch = ArrayList<ByteArray>(128)
                            var pktSize = if (c2hAesKey != null) 40 else 16
                            val tcpBatchBuf = ByteArray(128 * 40)
                            val tcpEncTmp = ByteArray(40)
                            val udpRelScratch = ByteArray(16)
                            val kuiBuf = ByteArray(if (inputAesKey != null) 44 else 32)
                            fun writeC2h(buf: ByteArray, off: Int = 0, len: Int = buf.size, flushNow: Boolean = false) {
                                try {
                                    c2hOut.write(buf, off, len)
                                    if (flushNow) c2hOut.flush()
                                } catch (ioe: Exception) {
                                    val failedAux = auxInputSock
                                    if (failedAux != null && c2hOut !== out) {
                                        android.util.Log.w("Desk2XR", "Dedicated USB input lane failed (${ioe.message}); falling back to primary stream socket")
                                        auxInputSock = null
                                        try { failedAux.close() } catch (_: Exception) {}
                                        c2hOut = out
                                        c2hAesKey = inputAesKey
                                        c2hFbKey = fbKey
                                        c2hDeckKey = deckKey
                                        c2hGamepadKey = gamepadC2hKey
                                        c2hControlKey = controlC2hKey
                                        pktSize = if (c2hAesKey != null) 40 else 16
                                        tcpCryptoSeq = 1L
                                        v2TcpSeqByChan.fill(1L)
                                        if (isEffectiveWindowFocused) {
                                            enqueueKdi(Desk2XRProtocol.CMD_WINDOW_FOCUS, 1, 0f, 0f)
                                        }
                                        return
                                    }
                                    throw ioe
                                }
                            }
                            fun flushC2h() {
                                try {
                                    c2hOut.flush()
                                } catch (ioe: Exception) {
                                    val failedAux = auxInputSock
                                    if (failedAux != null && c2hOut !== out) {
                                        auxInputSock = null
                                        try { failedAux.close() } catch (_: Exception) {}
                                        c2hOut = out
                                        c2hAesKey = inputAesKey
                                        c2hFbKey = fbKey
                                        c2hDeckKey = deckKey
                                        c2hGamepadKey = gamepadC2hKey
                                        c2hControlKey = controlC2hKey
                                        pktSize = if (c2hAesKey != null) 40 else 16
                                        tcpCryptoSeq = 1L
                                        v2TcpSeqByChan.fill(1L)
                                        return
                                    }
                                    throw ioe
                                }
                            }
                            fun flushPendingGamepad() {
                                val gpTcpKey = c2hGamepadKey ?: return
                                var flushedTcp = false
                                for (gpSlot in 0 until 4) {
                                    val gpPayload = pendingGamepadBySlot[gpSlot].getAndSet(null) ?: continue
                                    if (gamepadC2hKey != null && udpVerified.get() && udpSock != null && udpTargetAddr != null) {
                                        try {
                                            val seq = v2UdpGamepadSeq.getAndIncrement()
                                            val pkt2 = Desk2XRProtocol.buildKue2Packet(
                                                gamepadC2hKey,
                                                udpInputKey,
                                                Desk2XRProtocol.DIR_C2H,
                                                Desk2XRProtocol.CHAN_GAMEPAD,
                                                Desk2XRProtocol.TYPE_GAMEPAD_STATE,
                                                0,
                                                seq,
                                                gpPayload,
                                            )
                                            udpSock.send(DatagramPacket(pkt2, pkt2.size, udpTargetAddr, udpInputPort))
                                            continue
                                        } catch (_: Exception) {
                                        }
                                    }
                                    val seq = v2TcpSeqByChan[Desk2XRProtocol.CHAN_GAMEPAD]++
                                    val pkt2 = Desk2XRProtocol.buildKde2Packet(
                                        gpTcpKey,
                                        Desk2XRProtocol.DIR_C2H,
                                        Desk2XRProtocol.CHAN_GAMEPAD,
                                        Desk2XRProtocol.TYPE_GAMEPAD_STATE,
                                        0,
                                        seq,
                                        gpPayload,
                                    )
                                    writeC2h(pkt2)
                                    flushedTcp = true
                                }
                                if (flushedTcp) flushC2h()
                            }
                            try {
                                while (!stopFlag.get() && connAlive.get() && !s.isClosed) {
                                    flushPendingGamepad()
                                    val fbUdp = pendingUdpFeedback.getAndSet(null)
                                    if (fbUdp != null && fbKey != null && udpVerified.get() && udpSock != null && udpTargetAddr != null) {
                                        try {
                                            val seq = v2UdpSeqByChan[Desk2XRProtocol.CHAN_FEEDBACK]++
                                            val pkt2 = Desk2XRProtocol.buildKue2Packet(
                                                fbKey,
                                                udpInputKey,
                                                Desk2XRProtocol.DIR_C2H,
                                                Desk2XRProtocol.CHAN_FEEDBACK,
                                                Desk2XRProtocol.TYPE_FEEDBACK_METRICS,
                                                0,
                                                seq,
                                                fbUdp,
                                            )
                                            udpSock.send(DatagramPacket(pkt2, pkt2.size, udpTargetAddr, udpInputPort))
                                        } catch (_: Exception) {
                                        }
                                    }
                                    val fbTcp = pendingTcpFeedback.getAndSet(null)
                                    val curFbKey = c2hFbKey
                                    if (fbTcp != null && curFbKey != null) {
                                        val seq = v2TcpSeqByChan[Desk2XRProtocol.CHAN_FEEDBACK]++
                                        val pkt2 = Desk2XRProtocol.buildKde2Packet(
                                            curFbKey,
                                            Desk2XRProtocol.DIR_C2H,
                                            Desk2XRProtocol.CHAN_FEEDBACK,
                                            Desk2XRProtocol.TYPE_FEEDBACK_METRICS,
                                            0,
                                            seq,
                                            fbTcp,
                                        )
                                        writeC2h(pkt2, flushNow = true)
                                    }
                                    var flushedDeck = false
                                    while (true) {
                                        val item = deckPacketQueue.poll() ?: break
                                        val curDeckKey = c2hDeckKey
                                        if (curDeckKey != null) {
                                            val seq = v2TcpSeqByChan[Desk2XRProtocol.CHAN_DECK]++
                                            val pkt2 = Desk2XRProtocol.buildKde2Packet(
                                                curDeckKey,
                                                Desk2XRProtocol.DIR_C2H,
                                                Desk2XRProtocol.CHAN_DECK,
                                                item.first,
                                                0,
                                                seq,
                                                item.second,
                                            )
                                            writeC2h(pkt2)
                                            flushedDeck = true
                                        }
                                    }
                                    if (flushedDeck) flushC2h()
                                    var flushedCtrl = false
                                    while (true) {
                                        val cItem = controlPacketQueue.poll() ?: break
                                        val curCtrlKey = c2hControlKey
                                        if (curCtrlKey != null) {
                                            val seq = v2TcpSeqByChan[Desk2XRProtocol.CHAN_CONTROL]++
                                            val pkt2 = Desk2XRProtocol.buildKde2Packet(
                                                curCtrlKey,
                                                Desk2XRProtocol.DIR_C2H,
                                                Desk2XRProtocol.CHAN_CONTROL,
                                                cItem.first,
                                                0,
                                                seq,
                                                cItem.second,
                                            )
                                            writeC2h(pkt2)
                                            flushedCtrl = true
                                        }
                                    }
                                    if (flushedCtrl) flushC2h()
                                    flushPendingGamepad()
                                    val first = sendQueue.poll(100, TimeUnit.MILLISECONDS) ?: continue
                                    flushPendingGamepad()
                                    rawBatch.clear()
                                    rawBatch.add(first)
                                    while (rawBatch.size < 128) {
                                        val more = sendQueue.poll() ?: break
                                        rawBatch.add(more)
                                    }
                                    var tcpLen = 0
                                    val count = rawBatch.size
                                    for (i in 0 until count) {
                                        val pkt = rawBatch[i]
                                        if (pkt.size < 16) continue
                                        val cmd = Desk2XRProtocol.peekKdiCmd(pkt)
                                        if (cmd == Desk2XRProtocol.CMD_MOUSE_MOVE &&
                                            i + 1 < count &&
                                            Desk2XRProtocol.peekKdiCmd(rawBatch[i + 1]) == Desk2XRProtocol.CMD_MOUSE_MOVE
                                        ) {
                                            continue
                                        }
                                        if (cmd == Desk2XRProtocol.CMD_MOUSE_REL &&
                                            i + 1 < count &&
                                            Desk2XRProtocol.peekKdiCmd(rawBatch[i + 1]) == Desk2XRProtocol.CMD_MOUSE_REL
                                        ) {
                                            val b0 = Desk2XRProtocol.peekKdiBtnOrDelta(pkt)
                                            val b1 = Desk2XRProtocol.peekKdiBtnOrDelta(rawBatch[i + 1])
                                            if (b0 == b1 && (b0 ushr 8) == 0) {
                                                StreamWireCodec.addKdiFloatsInPlace(rawBatch[i + 1], pkt)
                                                continue
                                            }
                                        }
                                        var allowUdpKdi = (cmd == Desk2XRProtocol.CMD_MOUSE_MOVE)
                                        if (cmd == Desk2XRProtocol.CMD_MOUSE_REL) {
                                            val bd = Desk2XRProtocol.peekKdiBtnOrDelta(pkt)
                                            val hasBtn = (bd and Desk2XRProtocol.REL_MOUSE_HAS_BTN_MASK) != 0
                                            val btnMask = bd and Desk2XRProtocol.REL_MOUSE_BTN_MASK
                                            val hasWheel = (bd ushr 8) != 0
                                            val btnChanged = hasBtn && (btnMask != lastReliableRelBtnMask)
                                            if (btnChanged) {
                                                lastReliableRelBtnMask = btnMask
                                            }
                                            allowUdpKdi = !btnChanged && !hasWheel
                                        }
                                        if (allowUdpKdi && udpVerified.get() && udpSock != null && udpTargetAddr != null) {
                                            try {
                                                val udpPkt = if (cmd == Desk2XRProtocol.CMD_MOUSE_REL) {
                                                    System.arraycopy(pkt, 0, udpRelScratch, 0, 16)
                                                    val cleanBd = Desk2XRProtocol.peekKdiBtnOrDelta(udpRelScratch) and
                                                        (Desk2XRProtocol.REL_MOUSE_HAS_BTN_MASK or Desk2XRProtocol.REL_MOUSE_BTN_MASK).inv()
                                                    udpRelScratch[6] = (cleanBd and 0xFF).toByte()
                                                    udpRelScratch[7] = ((cleanBd ushr 8) and 0xFF).toByte()
                                                    udpRelScratch
                                                } else {
                                                    pkt
                                                }
                                                val udpBytes = if (inputAesKey != null) {
                                                    Desk2XRProtocol.buildKuePacket(
                                                        inputAesKey,
                                                        udpInputKey,
                                                        udpCryptoSeq.getAndIncrement(),
                                                        udpPkt,
                                                        kuiBuf,
                                                    )
                                                } else {
                                                    udpPlainSeq++
                                                    Desk2XRProtocol.buildKuiPacket(udpInputKey, udpPlainSeq, udpPkt, kuiBuf)
                                                }
                                                udpSock.send(DatagramPacket(udpBytes, udpBytes.size, udpTargetAddr, udpInputPort))
                                                continue
                                            } catch (_: Exception) {
                                            }
                                        }
                                        if (tcpLen + pktSize > tcpBatchBuf.size) {
                                            writeC2h(tcpBatchBuf, 0, tcpLen)
                                            tcpLen = 0
                                        }
                                        val curAes = c2hAesKey
                                        if (curAes != null) {
                                            Desk2XRProtocol.buildKdePacket(curAes, tcpCryptoSeq++, pkt, tcpEncTmp)
                                            System.arraycopy(tcpEncTmp, 0, tcpBatchBuf, tcpLen, 40)
                                        } else {
                                            System.arraycopy(pkt, 0, tcpBatchBuf, tcpLen, 16)
                                        }
                                        tcpLen += pktSize
                                    }
                                    if (tcpLen > 0) {
                                        writeC2h(tcpBatchBuf, 0, tcpLen, flushNow = true)
                                    }
                                }
                            } catch (_: Exception) {
                            } finally {
                                fastUdpGamepadSender = null
                                try { auxInputSock?.close() } catch (_: Exception) {}
                                try { udpSock?.close() } catch (_: Exception) {}
                                if (!stopFlag.get() && connAlive.get() && !s.isClosed) {
                                    try { s.close() } catch (_: Exception) {}
                                }
                            }
                        }.apply { isDaemon = true; start() }
                        sendThread = localSendThread

                        enqueueKdi(Desk2XRProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
                        pushWindowFocusState()
                        if (negotiatedProtoV2) {
                            enqueueWinHInterceptControl(AuraVoiceTypingController.isInterceptWinHEnabled(hostActivity))
                        }

                        android.util.Log.i("Desk2XR", "Stream HTTP 200 OK [$hostName $hostIp $srcType:$srcId codec=$reqCodec]")
                        var sessionDecoderReady = false
                        var sessionPackets = 0
                        val sessionStartMs = System.currentTimeMillis()
                        val magicBytes = ByteArray(4)
                        val hdrBytesV1 = ByteArray(20)
                        val hdrBytesV2 = ByteArray(32)
                        var statBytes = 0L
                        var statLastMs = System.currentTimeMillis()
                        var lastAbrTier = if (isUsbNow) Desk2XRProtocol.ABR_TIER_USB else Desk2XRProtocol.ABR_TIER_LAN
                        var fbAccumBytes = 0
                        var fbAccumFrames = 0
                        var fbHighestFrameId = 0
                        var fbLastSentMs = System.currentTimeMillis()
                        val owdRingT = DoubleArray(32)
                        val owdRingY = DoubleArray(32)
                        var owdRingCount = 0
                        var owdRingHead = 0
                        var owdT0Us = 0L
                        var owdBaselineUs = 0L
                        var hasOwdBase = false
                        var encAccumUs = 0L
                        var encSampleCount = 0

                        val hdrBytesKde2 = ByteArray(16)
                        while (!stopFlag.get() && surfaceReady) {
                            if (!Desk2XRProtocol.readExact(input, magicBytes, 4)) break
                            val magic = ByteBuffer.wrap(magicBytes).order(ByteOrder.LITTLE_ENDIAN).getInt()
                            if (magic == Desk2XRProtocol.KDE2_MAGIC && negotiatedProtoV2) {
                                if (!Desk2XRProtocol.readExact(input, hdrBytesKde2, 16)) break
                                val bb2 = ByteBuffer.wrap(hdrBytesKde2).order(ByteOrder.LITTLE_ENDIAN)
                                val ver = bb2.get().toInt() and 0xFF
                                val chan = bb2.get().toInt() and 0xFF
                                val msgType = bb2.getShort().toInt() and 0xFFFF
                                val k2Len = bb2.getShort().toInt() and 0xFFFF
                                bb2.getShort() // flags
                                val k2Seq = bb2.getLong()
                                if (ver != Desk2XRProtocol.PROTO_VER_2 || k2Len > 256) break
                                val ctTag = ByteArray(k2Len + 16)
                                if (!Desk2XRProtocol.readExact(input, ctTag, ctTag.size)) break
                                val chKey = if (chan in 0 until Desk2XRProtocol.CHAN_COUNT) v2H2cKeys?.getOrNull(chan) else null
                                if (chKey != null && k2Seq > lastH2cSeqByChan[chan]) {
                                    val plain = Desk2XRProtocol.decryptKde2Packet(
                                        chKey,
                                        Desk2XRProtocol.DIR_H2C,
                                        chan,
                                        hdrBytesKde2,
                                        k2Seq,
                                        ctTag,
                                    )
                                    if (plain != null) {
                                        lastH2cSeqByChan[chan] = k2Seq
                                        if (chan == Desk2XRProtocol.CHAN_GAMEPAD &&
                                            msgType == Desk2XRProtocol.TYPE_GAMEPAD_FEEDBACK &&
                                            plain.size == 8
                                        ) {
                                            GamepadRouter.onHostFeedback(applicationContext, hostKeyForRegistry(), plain)
                                        } else if (chan == Desk2XRProtocol.CHAN_CONTROL &&
                                            msgType == Desk2XRProtocol.TYPE_CTRL_OPEN_AURA_VOICE
                                        ) {
                                            mainHandler.post {
                                                if (!stopFlag.get() && !isFinishing && !isDestroyed) {
                                                    AuraVoiceTypingController.launch(
                                                        context = hostActivity,
                                                        hostIp = hostIp,
                                                        hostPort = hostPort,
                                                        hostToken = token,
                                                        hostKey = hostKeyForRegistry(),
                                                    )
                                                }
                                            }
                                        }
                                    }
                                }
                                continue
                            }
                            val flags: Int
                            val w: Int
                            val h: Int
                            val ptsUs: Long
                            val payloadLen: Int
                            var frameId = 0
                            var hostSendTsUs = 0L
                            if (magic == Desk2XRProtocol.KDV2_MAGIC && negotiatedProtoV2) {
                                if (!Desk2XRProtocol.readExact(input, hdrBytesV2, 32)) break
                                val bb = ByteBuffer.wrap(hdrBytesV2).order(ByteOrder.LITTLE_ENDIAN)
                                flags = bb.getShort().toInt() and 0xFFFF
                                w = bb.getShort().toInt() and 0xFFFF
                                h = bb.getShort().toInt() and 0xFFFF
                                bb.get() // codec_id
                                lastAbrTier = bb.get().toInt() and 0xFF
                                frameId = bb.getInt()
                                ptsUs = bb.getLong()
                                hostSendTsUs = bb.getLong()
                                payloadLen = bb.getInt()
                            } else if (magic == Desk2XRProtocol.KDV1_MAGIC) {
                                if (!Desk2XRProtocol.readExact(input, hdrBytesV1, 20)) break
                                val bb = ByteBuffer.wrap(hdrBytesV1).order(ByteOrder.LITTLE_ENDIAN)
                                flags = bb.getShort().toInt() and 0xFFFF
                                w = bb.getShort().toInt() and 0xFFFF
                                h = bb.getShort().toInt() and 0xFFFF
                                bb.getShort() // reserved
                                ptsUs = bb.getLong()
                                payloadLen = bb.getInt()
                            } else {
                                break
                            }
                            if ((flags and Desk2XRProtocol.FLAG_HOST_SHUTDOWN) != 0 && payloadLen == 0) {
                                hostAnnouncedShutdown = true
                                android.util.Log.i("Desk2XR", "Host announced shutdown [$hostName $srcType:$srcId]")
                                continue
                            }
                            if ((flags and Desk2XRProtocol.FLAG_HOST_SHUTDOWN_CANCELLED) != 0 && payloadLen == 0) {
                                hostAnnouncedShutdown = false
                                android.util.Log.i("Desk2XR", "Host cancelled shutdown [$hostName $srcType:$srcId]")
                                continue
                            }
                            if (payloadLen <= 0 || payloadLen > 16 * 1024 * 1024) break

                            if (payloadLen > payloadBuf.size) {
                                var nextSz = payloadBuf.size
                                while (nextSz < payloadLen) nextSz *= 2
                                payloadBuf = ByteArray(nextSz)
                            }
                            if (!Desk2XRProtocol.readExact(input, payloadBuf, payloadLen)) break

                            if (sessionPackets == 0) {
                                try { s.soTimeout = 4000 } catch (_: Exception) {}
                                android.util.Log.i("Desk2XR", "Stream first KDV1 [$hostName $srcType:$srcId]: ${w}x${h} len=$payloadLen flags=0x${flags.toString(16)}")
                            }
                            sessionPackets++

                            val cursorLockedNow = (flags and Desk2XRProtocol.FLAG_CURSOR_LOCKED) != 0
                            if (cursorLockedNow != isHostCursorLocked) {
                                isHostCursorLocked = cursorLockedNow
                                PcKeyboardBridge.refreshRemoteStreamFocusState()
                                mainHandler.post {
                                    refreshSurfacePointerIcon()
                                    syncLocalPointerCaptureState()
                                }
                            }
                            val isKey = (flags and Desk2XRProtocol.FLAG_KEYFRAME) != 0
                            val resChanged = (flags and Desk2XRProtocol.FLAG_RES_CHANGED) != 0
                            val isHevc = (flags and Desk2XRProtocol.FLAG_HEVC) != 0
                            val is10Bit = (flags and Desk2XRProtocol.FLAG_10BIT) != 0
                            val isAv1 = (flags and Desk2XRProtocol.FLAG_AV1) != 0
                            val deliveredCodec = when {
                                isAv1 -> "av1"
                                isHevc && is10Bit -> "hevc10"
                                isHevc -> "hevc"
                                else -> "h264"
                            }
                            if (isKey && deliveredCodec != reqCodec) {
                                android.util.Log.i("Desk2XR", "Host delivered fallback codec=$deliveredCodec (requested=$reqCodec) [$hostName $srcType:$srcId]")
                                persistHostCodecFallback(deliveredCodec)
                            }
                            if ((codec == null || resChanged || w != codecWidth || h != codecHeight || isAv1 != codecIsAv1 || isHevc != codecIsHevc || is10Bit != codecIs10Bit) && isKey) {
                                if (isAv1) {
                                    configureAv1Codec(w, h)
                                } else if (isHevc) {
                                    val csd0 = Desk2XRProtocol.extractHevcCsd0(payloadBuf, payloadLen)
                                    if (csd0 != null) {
                                        configureHevcCodec(w, h, csd0, is10Bit)
                                    }
                                } else {
                                    val (sps, pps) = Desk2XRProtocol.extractSpsPps(payloadBuf, payloadLen)
                                    if (sps != null && pps != null) {
                                        configureAvcCodec(w, h, sps, pps)
                                    }
                                }
                            }
                            if (codec != null && codecIsAv1 == isAv1 && codecIsHevc == isHevc && codecIs10Bit == is10Bit) {
                                sessionDecoderReady = true
                            }

                            feedDecoder(payloadBuf, payloadLen, ptsUs, isKey)

                            statBytes += payloadLen
                            val nowMs = System.currentTimeMillis()
                            if (negotiatedProtoV2 && fbKey != null && frameId != 0) {
                                fbHighestFrameId = frameId
                                fbAccumBytes += payloadLen
                                fbAccumFrames++
                                if (hostSendTsUs >= ptsUs && (hostSendTsUs - ptsUs) < 500_000L) {
                                    encAccumUs += (hostSendTsUs - ptsUs)
                                    encSampleCount++
                                }
                                val arrUs = SystemClock.elapsedRealtimeNanos() / 1000L
                                val rawDiffUs = arrUs - hostSendTsUs
                                if (!hasOwdBase) {
                                    owdT0Us = arrUs
                                    owdBaselineUs = rawDiffUs
                                    hasOwdBase = true
                                } else if (rawDiffUs < owdBaselineUs) {
                                    owdBaselineUs = rawDiffUs
                                }
                                owdRingT[owdRingHead] = (arrUs - owdT0Us) / 1_000_000.0
                                owdRingY[owdRingHead] = (rawDiffUs - owdBaselineUs).toDouble()
                                owdRingHead = (owdRingHead + 1) and 31
                                if (owdRingCount < 32) owdRingCount++

                                val fbDtMs = nowMs - fbLastSentMs
                                if (fbDtMs >= 120L) {
                                    var slopeUsPerS = 0
                                    if (owdRingCount >= 6) {
                                        var sumT = 0.0
                                        var sumY = 0.0
                                        for (k in 0 until owdRingCount) {
                                            sumT += owdRingT[k]
                                            sumY += owdRingY[k]
                                        }
                                        val meanT = sumT / owdRingCount
                                        val meanY = sumY / owdRingCount
                                        var num = 0.0
                                        var den = 0.0
                                        for (k in 0 until owdRingCount) {
                                            val dt = owdRingT[k] - meanT
                                            num += dt * (owdRingY[k] - meanY)
                                            den += dt * dt
                                        }
                                        if (den > 1e-4) {
                                            slopeUsPerS = (num / den).toInt().coerceIn(-500_000, 500_000)
                                        }
                                    }
                                    val decUsAvg = synchronized(decTimeLock) {
                                        if (decCount > 0) (decAccumNs / 1000L) / decCount else 0L
                                    }
                                    val qDepth = inFlightDecFrames.get().coerceAtLeast(0)
                                    val cFlags = if (qDepth >= 4) 2 else 0
                                    val fbBytes = Desk2XRProtocol.buildFeedbackPayload(
                                        highestFrameId = fbHighestFrameId,
                                        rxBytesDelta = fbAccumBytes,
                                        rxFramesDelta = fbAccumFrames,
                                        decodeAvgUsDiv10 = (decUsAvg / 10L).toInt().coerceIn(0, 65535),
                                        owdSlopeUsPerS = slopeUsPerS,
                                        decodeQueueDepth = qDepth,
                                        clientFlags = cFlags,
                                        intervalMs = fbDtMs.toInt().coerceAtLeast(1),
                                    )
                                    if (udpVerified.get() && udpTargetAddr != null) {
                                        pendingUdpFeedback.set(fbBytes)
                                    } else {
                                        pendingTcpFeedback.set(fbBytes)
                                    }
                                    if (sendQueue.isEmpty()) {
                                        sendQueue.offer(ByteArray(0))
                                    }
                                    fbAccumBytes = 0
                                    fbAccumFrames = 0
                                    fbLastSentMs = nowMs
                                }
                            }
                            if (nowMs - statLastMs >= 1000) {
                                val elapsedMs = (nowMs - statLastMs).coerceAtLeast(1L)
                                val rendered = renderedFrames.getAndSet(0)
                                sessionDecodedFrames += rendered
                                val fpsVal = rendered * 1000.0 / elapsedMs
                                val mbpsVal = (statBytes * 8.0) / (elapsedMs * 1000.0)
                                val avgDecMs: Double
                                synchronized(decTimeLock) {
                                    avgDecMs = if (decCount > 0) (decAccumNs / 1_000_000.0) / decCount else 0.0
                                    decAccumNs = 0L
                                    decCount = 0
                                }
                                val avgEncMs = if (encSampleCount > 0) (encAccumUs / 1000.0) / encSampleCount else 0.0
                                encAccumUs = 0L
                                encSampleCount = 0
                                val codecTag = when {
                                    codecIsAv1 -> "AV1"
                                    codecIsHevc && codecIs10Bit -> "HEVC10"
                                    codecIsHevc -> "HEVC"
                                    else -> "H264"
                                }
                                val linkTag = when {
                                    currentIsUsb || hostIp == "127.0.0.1" -> "USB"
                                    negotiatedProtoV2 && lastAbrTier == Desk2XRProtocol.ABR_TIER_WAN_RELAY -> "Relay"
                                    (negotiatedProtoV2 && lastAbrTier == Desk2XRProtocol.ABR_TIER_TAILSCALE_DIRECT) ||
                                        HostDiscovery.isTailscaleOrCgnatAddress(hostIp) -> "Tailscale"
                                    else -> "Wi-Fi"
                                }
                                val msg = if (negotiatedProtoV2 && avgEncMs > 0.05) {
                                    String.format("[%s] %s %dx%d | %.0f fps | %.1f Mbps | enc %.1fms dec %.1fms", linkTag, codecTag, codecWidth, codecHeight, fpsVal, mbpsVal, avgEncMs, avgDecMs)
                                } else {
                                    String.format("[%s] %s %dx%d | %.0f fps | %.1f Mbps | dec %.1fms", linkTag, codecTag, codecWidth, codecHeight, fpsVal, mbpsVal, avgDecMs)
                                }
                                android.util.Log.i("Desk2XR", "STATS [$srcType:$srcId] $msg")
                                notifyStatsChanged(msg)
                                statBytes = 0
                                statLastMs = nowMs

                                if (sessionPackets > 0 && !sessionDecoderReady && reqCodec != "h264" && (nowMs - sessionStartMs) >= 2200L) {
                                    val nextFallback = if (reqCodec == "av1") "hevc" else "h264"
                                    android.util.Log.w("Desk2XR", "Stream received $sessionPackets packets over ${nowMs - sessionStartMs}ms on $hostName ($srcType:$srcId) without configuring $reqCodec decoder; falling back to $nextFallback")
                                    persistHostCodecFallback(nextFallback)
                                    pendingHandover = true
                                    notifyStatsChanged(AppI18n.s(hostActivity).streamFallbackH264Msg)
                                    break
                                }

                                statsTickCount++
                                if (!(currentIsUsb || hostIp == "127.0.0.1") &&
                                    hostId.isNotEmpty() && !hostId.startsWith("ip:") &&
                                    (statsTickCount % 4 == 0) &&
                                    !pendingHandover &&
                                    usbUpgradeProbing.compareAndSet(false, true)
                                ) {
                                    Thread({
                                        try {
                                            val usbHost = Desk2XRProtocol.fetchHostInfo("127.0.0.1", Desk2XRProtocol.DEFAULT_TCP_PORT, 200, "usb")
                                            if (usbHost != null && usbHost.hostId == hostId && !stopFlag.get() && !(currentIsUsb || hostIp == "127.0.0.1")) {
                                                val prefs = getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                                                val usbTok = HostStore.findToken(prefs, usbHost) ?: token
                                                android.util.Log.i("Desk2XR", "USB bridge matched hostId=$hostId while streaming on Wi-Fi, upgrading to 127.0.0.1")
                                                AudioBridge.notifyTransportSwitched("127.0.0.1", usbTok, applicationContext, usbHost.hostId)
                                                PcKeyboardBridge.notifyTransportSwitched("127.0.0.1", usbTok, applicationContext, usbHost.hostId)
                                                onTransportUpdated("127.0.0.1", usbTok, true)
                                            }
                                        } catch (_: Exception) {
                                        } finally {
                                            usbUpgradeProbing.set(false)
                                        }
                                    }, "usb-upgrade-probe").apply { isDaemon = true }.start()
                                }
                            }
                        }
                        if (!stopFlag.get() && surfaceReady && !shouldCloseWindow && !pendingHandover &&
                            sessionPackets > 0 && sessionDecodedFrames == 0 && !sessionDecoderReady && reqCodec != "h264"
                        ) {
                            val nextFallback = if (reqCodec == "av1") "hevc" else "h264"
                            android.util.Log.w("Desk2XR", "Stream ended with 0 rendered frames (packets=$sessionPackets) using codec=$reqCodec on $hostName ($srcType:$srcId); falling back to $nextFallback")
                            persistHostCodecFallback(nextFallback)
                            pendingHandover = true
                            notifyStatsChanged(AppI18n.s(hostActivity).streamFallbackH264Msg)
                        } else if (!stopFlag.get() && surfaceReady && !shouldCloseWindow) {
                            val s = AppI18n.s(hostActivity)
                            notifyStatsChanged(if (pendingHandover) s.streamSwitchingRoute else s.streamDisconnectedRetry)
                        }
                    }
                } catch (e: Exception) {
                    if (!stopFlag.get() && !pendingHandover) {
                        android.util.Log.w("Desk2XR", "Stream socket exception [$hostName $hostIp $srcType:$srcId codec=$reqCodec]: ${e.javaClass.simpleName}: ${e.message}")
                    }
                    if (!stopFlag.get()) {
                        if (sessionDecodedFrames == 0 && reqCodec != "h264" && e is SocketTimeoutException) {
                            persistHostCodecFallback("h264")
                            pendingHandover = true
                            notifyStatsChanged(AppI18n.s(hostActivity).streamFallbackH264Msg)
                        } else {
                            notifyStatsChanged(AppI18n.s(hostActivity).streamReconnecting)
                        }
                    }
                } finally {
                    connAlive.set(false)
                    fastUdpGamepadSender = null
                    if (isHostCursorLocked) {
                        isHostCursorLocked = false
                        PcKeyboardBridge.refreshRemoteStreamFocusState()
                        mainHandler.post {
                            refreshSurfacePointerIcon()
                            syncLocalPointerCaptureState()
                        }
                    }
                    try { sock?.close() } catch (_: Exception) {}
                    if (streamSocket === sock) {
                        streamSocket = null
                    }
                    try { localSendThread?.join(300) } catch (_: Exception) {}
                }

                if (stopFlag.get() || !surfaceReady) break
                if (shouldCloseWindow) {
                    StreamWindowRegistry.notifySourceInvalidated(hostKey)
                    mainHandler.post { closeSelfWindow() }
                    break
                }
                if (hostAnnouncedShutdown && !pendingHandover) {
                    val stillUp = Desk2XRProtocol.fetchHostInfo(hostIp, hostPort, 450) != null
                    if (!stillUp) {
                        android.util.Log.i("Desk2XR", "Host shutdown confirmed by signal loss [$hostName $srcType:$srcId]; closing immediately")
                        StreamWindowRegistry.notifySourceInvalidated(hostKey)
                        mainHandler.post { closeSelfWindow() }
                        break
                    }
                }
                if (!pendingHandover) {
                    streamDisconnectedOverlay.set(true)
                    notifyStatsChanged(AppI18n.s(hostActivity).streamReconnecting)
                }

                var sourceMissing = false
                var hostReachable = false
                val wasHandover = pendingHandover
                pendingHandover = false
                if (token.isNotEmpty() && hostIp.isNotEmpty() && !wasHandover) {
                    try {
                        val src = Desk2XRProtocol.fetchSources(hostIp, hostPort, token)
                        hostReachable = true
                        val stillPresent = if (srcType == "monitor") {
                            src.monitors.any { it.id == srcId || it.device == srcId }
                        } else {
                            src.windows.any { it.id == srcId }
                        }
                        if (!stillPresent) {
                            sourceMissing = true
                        } else {
                            consecutiveMissingCount = 0
                        }
                    } catch (_: Exception) {
                        if (hostId.isNotEmpty()) {
                            val prefs = getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                            val saved = HostStore.loadAll(prefs).firstOrNull { it.hostId == hostId }
                            val probeList = (listOf("127.0.0.1") + (saved?.addresses ?: emptyList()))
                                .filter { it.isNotEmpty() }
                                .distinct()
                            val matches = java.util.Collections.synchronizedList(ArrayList<DiscoveredHost>())
                            val probeThreads = probeList.map { candIp ->
                                Thread {
                                    val tmo = if (candIp == "127.0.0.1") 280 else 900
                                    val info = Desk2XRProtocol.fetchHostInfo(candIp, hostPort, tmo)
                                    val matchesHost = if (hostId.startsWith("ip:")) {
                                        candIp == hostId.removePrefix("ip:")
                                    } else {
                                        info?.hostId == hostId
                                    }
                                    if (info != null && matchesHost) {
                                        matches.add(info)
                                    }
                                }.apply { isDaemon = true; start() }
                            }
                            for (t in probeThreads) {
                                try { t.join(1050) } catch (_: InterruptedException) {}
                            }
                            val best = synchronized(matches) {
                                matches.minByOrNull { HostDiscovery.transportRank(it) }
                            }
                            if (best != null) {
                                val oldIp = hostIp
                                val newTok = HostStore.findTokenByIdOrIp(prefs, hostId, best.ip, saved?.addresses ?: emptyList()) ?: token
                                hostIp = best.ip
                                currentIsUsb = best.isUsbWired || best.ip == "127.0.0.1"
                                token = newTok
                                if (best.ip != oldIp) {
                                    AudioBridge.notifyTransportSwitched(best.ip, newTok, applicationContext, hostId)
                                }
                                try {
                                    val src2 = Desk2XRProtocol.fetchSources(hostIp, hostPort, token)
                                    hostReachable = true
                                    val stillPresent = if (srcType == "monitor") {
                                        src2.monitors.any { it.id == srcId || it.device == srcId }
                                    } else {
                                        src2.windows.any { it.id == srcId }
                                    }
                                    if (!stillPresent) {
                                        sourceMissing = true
                                    } else {
                                        consecutiveMissingCount = 0
                                    }
                                } catch (_: Exception) {}
                            }
                        }
                    }
                }

                if (sourceMissing) {
                    consecutiveMissingCount++
                    val closeLimit = if (srcType == "monitor") 3 else 2
                    if (consecutiveMissingCount >= closeLimit) {
                        StreamWindowRegistry.notifySourceInvalidated(hostKey)
                        mainHandler.post { closeSelfWindow() }
                        break
                    }
                }

                if (wasHandover) {
                    hostReachable = true
                }
                if (!hostReachable && !wasHandover) {
                    consecutiveFailures++
                    if (hostAnnouncedShutdown || (wasRestoredFromKill && consecutiveFailures >= 2) || consecutiveFailures >= 5) {
                        StreamWindowRegistry.notifySourceInvalidated(hostKey)
                        mainHandler.post { closeSelfWindow() }
                        break
                    }
                    if (consecutiveFailures >= 2) {
                        notifyStatsChanged(AppI18n.fmt(AppI18n.s(hostActivity).streamHostUnresponsiveFmt, consecutiveFailures))
                    }
                } else {
                    consecutiveFailures = 0
                }

                try {
                    Thread.sleep(if (wasHandover) 25L else if (hostReachable) 350L else 800L)
                } catch (_: InterruptedException) {
                    break
                }
            }
            netThread = null
        }.apply { isDaemon = true; start() }
    }

    private fun requestXrSpatialPixelSize(rawW: Int, rawH: Int) {
        if (rawW <= 0 || rawH <= 0) return
        if (isEmbeddedInFullSpacePanel) {
            FullSpaceSessionController.onEmbeddedStreamSizeOrAspectChanged(
                streamUriStr, rawW, rawH, aspectRatioLocked, snapSize = true
            )
            return
        }
        val (effW, effH) = effectiveWindowDims(rawW, rawH)
        var targetW = effW
        var targetH = effH
        val minEdge = 480
        if (targetW < minEdge || targetH < minEdge) {
            val up = maxOf(minEdge.toFloat() / targetW.toFloat(), minEdge.toFloat() / targetH.toFloat())
            targetW = (targetW * up).toInt().coerceAtLeast(minEdge)
            targetH = (targetH * up).toInt().coerceAtLeast(minEdge)
        }
        val maxW = if (targetW >= targetH * 2) 4096 else 3408
        val maxH = 2396
        if (targetW > maxW || targetH > maxH) {
            val scale = minOf(maxW.toFloat() / targetW.toFloat(), maxH.toFloat() / targetH.toFloat())
            targetW = (targetW * scale).toInt().coerceAtLeast(minEdge)
            targetH = (targetH * scale).toInt().coerceAtLeast(minEdge)
        }
        try {
            val extClass = try {
                Class.forName("android.extensions.xr.XrExtensions")
            } catch (_: Throwable) {
                Class.forName("com.android.extensions.xr.XrExtensions")
            }
            val ext = extClass.getDeclaredConstructor().newInstance()
            val setMethod = extClass.methods.firstOrNull {
                it.name == "setMainWindowSize" && it.parameterTypes.size == 5
            } ?: return
            val consumerIface = setMethod.parameterTypes[4]
            val consumerProxy = java.lang.reflect.Proxy.newProxyInstance(
                consumerIface.classLoader,
                arrayOf(consumerIface)
            ) { _, method, args ->
                if (method.name == "accept") {
                    android.util.Log.i("Desk2XR", "XrExtensions.setMainWindowSize($targetW x $targetH) -> ${args?.firstOrNull()}")
                }
                null
            }
            ownerHomeActivity?.let { setMethod.invoke(ext, it, targetW, targetH, mainExecutor, consumerProxy) }
        } catch (t: Throwable) {
            android.util.Log.w("Desk2XR", "XrExtensions.setMainWindowSize unavailable: ${t.message}")
        }
    }

    private fun computeHsmTargetBounds(rawW: Int, rawH: Int): Pair<Int, Int> {
        var w = rawW.coerceAtLeast(1)
        var h = rawH.coerceAtLeast(1)
        val minW = 513
        val minH = 480
        val maxW = 3408
        val maxH = 2396
        if (w < minW || h < minH) {
            val up = maxOf(minW.toFloat() / w.toFloat(), minH.toFloat() / h.toFloat())
            w = (w * up).toInt().coerceAtLeast(minW)
            h = (h * up).toInt().coerceAtLeast(minH)
        }
        if (w > maxW || h > maxH) {
            val down = minOf(maxW.toFloat() / w.toFloat(), maxH.toFloat() / h.toFloat())
            w = (w * down).toInt().coerceAtLeast(minW)
            h = (h * down).toInt().coerceAtLeast(minH)
        }
        return w.coerceIn(minW, maxW) to h.coerceIn(minH, maxH)
    }

    private fun isXrExtensionResultError(resObj: Any?): Boolean {
        if (resObj == null) return false
        try {
            val resMethod = resObj.javaClass.methods.firstOrNull {
                (it.name == "getResult" || it.name == "getValue") && it.parameterTypes.isEmpty()
            }
            val code = resMethod?.invoke(resObj) as? Int
            if (code != null) return code >= 3
        } catch (_: Throwable) {
        }
        val str = resObj.toString().uppercase()
        return str.contains("ERROR") || str.contains("FAIL")
    }

    private fun isXrExtensionResultNotVisible(resObj: Any?): Boolean {
        if (resObj == null) return false
        try {
            val resMethod = resObj.javaClass.methods.firstOrNull {
                (it.name == "getResult" || it.name == "getValue") && it.parameterTypes.isEmpty()
            }
            val code = resMethod?.invoke(resObj) as? Int
            if (code != null) return code == 1
        } catch (_: Throwable) {
        }
        return resObj.toString().uppercase().contains("NOT_VISIBLE")
    }

    private fun sendXrHsmAspectConfig(
        ratioOrZero: Float,
        useExtendedWidthRange: Boolean = true,
        pinnedWidthPx: Int = 0,
        onComplete: ((Any?) -> Unit)? = null,
    ) {
        if (isEmbeddedInFullSpacePanel) {
            onComplete?.invoke(null)
            return
        }
        val clamped = if (ratioOrZero > 0f) ratioOrZero.coerceIn(0.1f, 10f) else 0f
        val pinWidth = (pinnedWidthPx in 513..3408)
        try {
            val extClass = try {
                Class.forName("android.extensions.xr.XrExtensions")
            } catch (_: Throwable) {
                Class.forName("com.android.extensions.xr.XrExtensions")
            }
            val ext = extClass.getDeclaredConstructor().newInstance()

            val hsmMethod = extClass.methods.firstOrNull {
                it.name == "setPreferredAspectRatioConfigInHsm" && it.parameterTypes.size == 4
            }
            if (hsmMethod != null) {
                val cfgClass = hsmMethod.parameterTypes[1]
                val cfgObj = if (clamped <= 0f) {
                    cfgClass.getField("CLEARED").get(null)
                } else {
                    val bldrClass = Class.forName("${cfgClass.name}\$Builder")
                    val bldr = bldrClass.getDeclaredConstructor().newInstance()
                    bldrClass.getMethod("setAspectRatio", Float::class.javaPrimitiveType).invoke(bldr, clamped)
                    if (pinWidth) {
                        val maintainWidth = try {
                            cfgClass.getField("ADJUSTMENT_MODE_PREFER_MAINTAIN_WIDTH").getInt(null)
                        } catch (_: Throwable) {
                            2
                        }
                        bldrClass.getMethod("setAdjustmentMode", Int::class.javaPrimitiveType).invoke(bldr, maintainWidth)
                        try {
                            bldrClass.getMethod(
                                "setPreferredWidthRange",
                                Int::class.javaPrimitiveType,
                                Int::class.javaPrimitiveType,
                            ).invoke(bldr, pinnedWidthPx, pinnedWidthPx)
                        } catch (_: Throwable) {
                        }
                    } else {
                        val maintainArea = try {
                            cfgClass.getField("ADJUSTMENT_MODE_PREFER_MAINTAIN_AREA").getInt(null)
                        } catch (_: Throwable) {
                            3
                        }
                        bldrClass.getMethod("setAdjustmentMode", Int::class.javaPrimitiveType).invoke(bldr, maintainArea)
                        if (useExtendedWidthRange && clamped >= 2.0f) {
                            try {
                                bldrClass.getMethod(
                                    "setPreferredWidthRange",
                                    Int::class.javaPrimitiveType,
                                    Int::class.javaPrimitiveType,
                                ).invoke(bldr, 513, 4096)
                            } catch (_: Throwable) {
                            }
                        }
                    }
                    bldrClass.getMethod("build").invoke(bldr)
                }
                val consumerIface = hsmMethod.parameterTypes[3]
                val consumerProxy = java.lang.reflect.Proxy.newProxyInstance(
                    consumerIface.classLoader,
                    arrayOf(consumerIface)
                ) { _, method, args ->
                    if (method.name == "accept") {
                        val resObj = args?.firstOrNull()
                        android.util.Log.i(
                            "Desk2XR",
                            "XrExtensions.setPreferredAspectRatioConfigInHsm($clamped, pinW=$pinnedWidthPx, extWidth=${!pinWidth && useExtendedWidthRange && clamped >= 2.0f}) -> $resObj",
                        )
                        if (!pinWidth && useExtendedWidthRange && clamped >= 2.0f && isXrExtensionResultError(resObj)) {
                            android.util.Log.w(
                                "Desk2XR",
                                "Retrying setPreferredAspectRatioConfigInHsm($clamped) without setPreferredWidthRange after $resObj",
                            )
                            sendXrHsmAspectConfig(ratioOrZero, useExtendedWidthRange = false, pinnedWidthPx = 0, onComplete = onComplete)
                        } else {
                            onComplete?.invoke(resObj)
                        }
                    }
                    null
                }
                ownerHomeActivity?.let { hsmMethod.invoke(ext, it, cfgObj, mainExecutor, consumerProxy) }
                return
            }

            val setMethod = extClass.methods.firstOrNull {
                it.name == "setPreferredAspectRatio" && it.parameterTypes.size == 4
            } ?: return
            val consumerIface = setMethod.parameterTypes[3]
            val consumerProxy = java.lang.reflect.Proxy.newProxyInstance(
                consumerIface.classLoader,
                arrayOf(consumerIface)
            ) { _, method, args ->
                if (method.name == "accept") {
                    val resObj = args?.firstOrNull()
                    android.util.Log.i("Desk2XR", "XrExtensions.setPreferredAspectRatio($clamped) -> $resObj")
                    onComplete?.invoke(resObj)
                }
                null
            }
            ownerHomeActivity?.let { setMethod.invoke(ext, it, clamped, mainExecutor, consumerProxy) }
        } catch (t: Throwable) {
            android.util.Log.w("Desk2XR", "XrExtensions aspect config unavailable: ${t.message}")
            onComplete?.invoke(null)
        }
    }

    private fun applyXrPreferredAspectRatio(
        rawW: Int,
        rawH: Int,
        locked: Boolean,
        snapNowIfUnlocked: Boolean = false,
        snapHsmSize: Boolean = false,
        overridePinnedWidthPx: Int = 0,
        onApplied: (() -> Unit)? = null,
    ) {
        if (isEmbeddedInFullSpacePanel) {
            FullSpaceSessionController.onEmbeddedStreamSizeOrAspectChanged(
                streamUriStr, rawW, rawH, locked, snapSize = snapHsmSize
            )
            onApplied?.invoke()
            return
        }
        val gen = ++aspectSnapGeneration
        val (effW, effH) = effectiveWindowDims(rawW, rawH, overridePinnedWidthPx)
        val validRatio = if (effW > 0 && effH > 0) {
            (effW.toFloat() / effH.toFloat()).coerceIn(0.1f, 10f)
        } else {
            0f
        }
        if (snapHsmSize && validRatio > 0f && effW > 0 && effH > 0) {
            val hsmW = if (overridePinnedWidthPx in 513..3408) {
                overridePinnedWidthPx
            } else {
                computeHsmTargetBounds(effW, effH).first
            }
            mainHandler.removeCallbacks(aspectAdaptRunnable)
            suppressAspectAdaptUntilMs = maxOf(suppressAspectAdaptUntilMs, SystemClock.uptimeMillis() + 2800L)
            sendXrHsmAspectConfig(validRatio, pinnedWidthPx = hsmW) { resObj ->
                onApplied?.invoke()
                if (isXrExtensionResultNotVisible(resObj)) {
                    pendingDeferredHsmResizeW = rawW
                    pendingDeferredHsmResizeH = rawH
                } else {
                    pendingDeferredHsmResizeW = 0
                    pendingDeferredHsmResizeH = 0
                    mainHandler.postDelayed({
                        if (!stopFlag.get() && !isFinishing && !isDestroyed && aspectSnapGeneration == gen) {
                            suppressAspectAdaptUntilMs = maxOf(suppressAspectAdaptUntilMs, SystemClock.uptimeMillis() + 1200L)
                            if (aspectRatioLocked) {
                                sendXrHsmAspectConfig(validRatio, pinnedWidthPx = 0)
                            } else {
                                sendXrHsmAspectConfig(0f)
                            }
                        }
                    }, 280L)
                }
            }
        } else if (locked && validRatio > 0f) {
            sendXrHsmAspectConfig(validRatio) { _ ->
                onApplied?.invoke()
            }
        } else if (!locked && snapNowIfUnlocked && validRatio > 0f) {
            mainHandler.removeCallbacks(aspectAdaptRunnable)
            suppressAspectAdaptUntilMs = maxOf(suppressAspectAdaptUntilMs, SystemClock.uptimeMillis() + 2800L)
            sendXrHsmAspectConfig(validRatio) { _ ->
                onApplied?.invoke()
                mainHandler.postDelayed({
                    if (!stopFlag.get() && !isFinishing && !isDestroyed && !aspectRatioLocked && aspectSnapGeneration == gen) {
                        suppressAspectAdaptUntilMs = maxOf(suppressAspectAdaptUntilMs, SystemClock.uptimeMillis() + 1200L)
                        sendXrHsmAspectConfig(0f)
                    }
                }, 320L)
            }
        } else {
            sendXrHsmAspectConfig(0f) { _ ->
                onApplied?.invoke()
            }
        }
    }

    private fun selectLowLatencyDecoder(mime: String): Pair<MediaCodec, String> {
        val list = MediaCodecList(MediaCodecList.ALL_CODECS).codecInfos
        var bestInfo: MediaCodecInfo? = null
        var bestScore = -1
        for (info in list) {
            if (info.isEncoder) continue
            if (!info.supportedTypes.any { it.equals(mime, ignoreCase = true) }) continue
            val isHw = if (Build.VERSION.SDK_INT >= 29) info.isHardwareAccelerated else !info.name.startsWith("OMX.google.", true) && !info.name.startsWith("c2.android.", true)
            if (!isHw) continue
            var score = 10
            val caps = try { info.getCapabilitiesForType(mime) } catch (_: Exception) { null }
            val hasLowLat = caps?.isFeatureSupported(MediaCodecInfo.CodecCapabilities.FEATURE_LowLatency) == true
            if (hasLowLat) score += 100
            if (info.name.startsWith("c2.qti.", true)) score += 40
            if (info.name.contains("low_latency", true)) score += 20
            if (score > bestScore) {
                bestScore = score
                bestInfo = info
            }
        }
        if (bestInfo != null) {
            val mc = MediaCodec.createByCodecName(bestInfo.name)
            android.util.Log.i("Desk2XR", "Selected decoder: ${bestInfo.name} ($mime)")
            return mc to bestInfo.name
        }
        val mc = MediaCodec.createDecoderByType(mime)
        android.util.Log.i("Desk2XR", "Selected decoder: ${mc.name} ($mime)")
        return mc to mc.name
    }

    private fun applyLowLatencyFormat(fmt: MediaFormat, decoderName: String) {
        fmt.setInteger(MediaFormat.KEY_LOW_LATENCY, 1)
        fmt.setInteger(MediaFormat.KEY_PRIORITY, 0)
        fmt.setInteger(MediaFormat.KEY_FRAME_RATE, reqFps.coerceIn(30, 120))
        fmt.setInteger(MediaFormat.KEY_OPERATING_RATE, Short.MAX_VALUE.toInt())
        fmt.setInteger(MediaFormat.KEY_COLOR_STANDARD, MediaFormat.COLOR_STANDARD_BT709)
        fmt.setInteger(MediaFormat.KEY_COLOR_RANGE, MediaFormat.COLOR_RANGE_LIMITED)
        fmt.setInteger(MediaFormat.KEY_COLOR_TRANSFER, MediaFormat.COLOR_TRANSFER_SDR_VIDEO)
        if (decoderName.contains("qti", ignoreCase = true) || decoderName.contains("qcom", ignoreCase = true)) {
            fmt.setInteger("vendor.qti-ext-dec-low-latency.enable", 1)
            fmt.setInteger("vendor.qti-ext-dec-picture-order.enable", if (decoderName.startsWith("c2.", ignoreCase = true)) 1 else 0)
            fmt.setInteger("vendor.qti-ext-dec-frame-drop.enable", 1)
            fmt.setInteger("vendor.qti-ext-output-sw-fence-enable.value", 1)
            fmt.setInteger("vendor.qti-ext-output-fence.enable", 1)
            fmt.setInteger("vendor.qti-ext-output-fence.fence_type", 1)
        }
    }

    private fun configureAv1Codec(w: Int, h: Int) {
        val surf = currentSurface ?: return
        releaseCodec()
        try {
            val (mc, decName) = selectLowLatencyDecoder("video/av01")
            val fmt = MediaFormat.createVideoFormat("video/av01", w, h).apply {
                applyLowLatencyFormat(this, decName)
            }
            mc.configure(fmt, surf, null, 0)
            mc.start()
            try {
                mc.setParameters(Bundle().apply {
                    putInt(MediaCodec.PARAMETER_KEY_LOW_LATENCY, 1)
                    putInt("priority", 0)
                })
            } catch (_: Exception) {}
            synchronized(codecLock) {
                codec = mc
                codecWidth = w
                codecHeight = h
                codecIsAv1 = true
                codecIsHevc = false
                codecIs10Bit = false
                needKeyframe = true
                startDrainThreadLocked(mc)
            }
            onCodecConfigured(w, h)
        } catch (e: Exception) {
            android.util.Log.e("Desk2XR", "AV1 configure failed: ${e.message}")
            releaseCodec()
            if (reqCodec == "av1") {
                persistHostCodecFallback("hevc")
                pendingHandover = true
                Thread { try { streamSocket?.close() } catch (_: Exception) {} }.start()
            }
        }
    }

    private fun configureHevcCodec(w: Int, h: Int, csd0: ByteArray, is10Bit: Boolean) {
        val surf = currentSurface ?: return
        releaseCodec()
        try {
            val (mc, decName) = selectLowLatencyDecoder("video/hevc")
            val fmt = MediaFormat.createVideoFormat("video/hevc", w, h).apply {
                setByteBuffer("csd-0", ByteBuffer.wrap(csd0))
                applyLowLatencyFormat(this, decName)
            }
            mc.configure(fmt, surf, null, 0)
            mc.start()
            try {
                mc.setParameters(Bundle().apply {
                    putInt(MediaCodec.PARAMETER_KEY_LOW_LATENCY, 1)
                    putInt("priority", 0)
                })
            } catch (_: Exception) {}
            synchronized(codecLock) {
                codec = mc
                codecWidth = w
                codecHeight = h
                codecIsAv1 = false
                codecIsHevc = true
                codecIs10Bit = is10Bit
                needKeyframe = true
                startDrainThreadLocked(mc)
            }
            onCodecConfigured(w, h)
        } catch (e: Exception) {
            android.util.Log.e("Desk2XR", "HEVC configure failed (10bit=$is10Bit): ${e.message}")
            releaseCodec()
            if (is10Bit && reqCodec == "hevc10") {
                persistHostCodecFallback("hevc")
                pendingHandover = true
                Thread { try { streamSocket?.close() } catch (_: Exception) {} }.start()
            }
        }
    }

    private fun configureAvcCodec(w: Int, h: Int, sps: ByteArray, pps: ByteArray) {
        val surf = currentSurface ?: return
        releaseCodec()
        try {
            val (mc, decName) = selectLowLatencyDecoder("video/avc")
            val fmt = MediaFormat.createVideoFormat("video/avc", w, h).apply {
                setByteBuffer("csd-0", ByteBuffer.wrap(sps))
                setByteBuffer("csd-1", ByteBuffer.wrap(pps))
                applyLowLatencyFormat(this, decName)
            }
            mc.configure(fmt, surf, null, 0)
            mc.start()
            try {
                mc.setParameters(Bundle().apply {
                    putInt(MediaCodec.PARAMETER_KEY_LOW_LATENCY, 1)
                    putInt("priority", 0)
                })
            } catch (_: Exception) {}
            synchronized(codecLock) {
                codec = mc
                codecWidth = w
                codecHeight = h
                codecIsAv1 = false
                codecIsHevc = false
                codecIs10Bit = false
                needKeyframe = true
                startDrainThreadLocked(mc)
            }
            onCodecConfigured(w, h)
        } catch (e: Exception) {
            android.util.Log.e("Desk2XR", "AVC configure failed: ${e.message}")
            releaseCodec()
        }
    }

    private fun scheduleAspectAdaptIfNeeded(nw: Int, nh: Int) {
        if (srcType != "monitor" || !srcId.startsWith("VIRTUAL") || aspectRatioLocked) return
        if (nw < 320 || nh < 320 || codecWidth <= 0 || codecHeight <= 0) return
        if (SystemClock.uptimeMillis() < suppressAspectAdaptUntilMs) return
        val deckH = deckBarHeightForWidth(nw)
        val vidH = (nh - deckH).coerceAtLeast(160)
        val winRatio = nw.toFloat() / vidH.toFloat()
        val vidRatio = codecWidth.toFloat() / codecHeight.toFloat()
        if (abs(ln((winRatio / vidRatio).toDouble())) < 0.075) return
        lastUserDragW = nw
        lastUserDragH = nh
        mainHandler.removeCallbacks(aspectAdaptRunnable)
        mainHandler.postDelayed(aspectAdaptRunnable, 480L)
    }

    private fun performDebouncedAspectAdapt() {
        if (stopFlag.get() || srcType != "monitor" || !srcId.startsWith("VIRTUAL") || aspectRatioLocked) return
        val nw = rootFrame.width
        val nh = rootFrame.height
        if (nw < 320 || nh < 320 || codecWidth <= 0 || codecHeight <= 0) return
        val deckH = deckBarHeightForWidth(nw)
        val vidH = (nh - deckH).coerceAtLeast(160)
        val winRatio = nw.toFloat() / vidH.toFloat()
        val vidRatio = codecWidth.toFloat() / codecHeight.toFloat()
        if (abs(ln((winRatio / vidRatio).toDouble())) < 0.075) return
        if (hostIp.isEmpty() || token.isEmpty()) return
        if (!aspectAdaptInFlight.compareAndSet(false, true)) return

        lastUserDragW = nw
        lastUserDragH = nh
        val savedArea = MonitorControlPrefs.getPreferredPixelArea(hostActivity, srcId, hostKey)
        val fallbackArea = maxOf(codecWidth.toLong() * codecHeight.toLong(), initSrcW.toLong() * initSrcH.toLong())
        val anchorArea = if (savedArea > 0L) savedArea else fallbackArea
        suppressAspectAdaptUntilMs = SystemClock.uptimeMillis() + 2600L
        pendingSnapToUserArea = true

        Thread {
            try {
                val res = Desk2XRProtocol.adaptMonitorAspect(hostIp, hostPort, token, srcId, winRatio, anchorArea)
                if (res.changed) {
                    try {
                        val s2 = Desk2XRProtocol.fetchSources(hostIp, hostPort, token)
                        val d2 = Desk2XRProtocol.fetchDisplayState(hostIp, hostPort, token)
                        HostDisplayProfileStore.saveFromLiveState(applicationContext, hostKey, d2.arOnlyMode, s2.monitors)
                    } catch (_: Exception) {
                    }
                    StreamWindowRegistry.notifySourceInvalidated(hostKey)
                    mainHandler.postDelayed({
                        if (!stopFlag.get()) {
                            StreamWindowRegistry.notifySourceInvalidated(hostKey)
                        }
                    }, 900L)
                }
                if (!res.changed || (res.appliedWidth == codecWidth && res.appliedHeight == codecHeight)) {
                    mainHandler.post { pendingSnapToUserArea = false }
                }
            } catch (_: Exception) {
                mainHandler.post { pendingSnapToUserArea = false }
            } finally {
                aspectAdaptInFlight.set(false)
            }
        }.start()
    }

    private fun onCodecConfigured(w: Int, h: Int) {
        mainHandler.post {
            applyTargetSurfaceFrameRate(currentSurface)
            surfaceView?.holder?.setFixedSize(w, h)
            textureView?.surfaceTexture?.setDefaultBufferSize(w, h)
            updateSurfaceAspectRatio()
            if (pendingQualitySwitchToast) {
                pendingQualitySwitchToast = false
                val codecLabel = when {
                    codecIsAv1 -> "AV1 8bit"
                    codecIsHevc && codecIs10Bit -> "HEVC 10bit"
                    codecIsHevc -> "HEVC 8bit"
                    else -> "H264"
                }
                Toast.makeText(
                    hostActivity,
                    AppI18n.fmt(AppI18n.s(hostActivity).streamSwitchedToastFmt, codecLabel, w, h),
                    Toast.LENGTH_SHORT
                ).show()
            }
            if (w != lastAppliedXrW || h != lastAppliedXrH) {
                val hadPrevSize = (lastAppliedXrW > 0 && lastAppliedXrH > 0)
                lastAppliedXrW = w
                lastAppliedXrH = h
                if (hadPrevSize) {
                    StreamWindowRegistry.notifySourceInvalidated(hostKey)
                }
                mainHandler.removeCallbacks(aspectAdaptRunnable)
                suppressAspectAdaptUntilMs = maxOf(suppressAspectAdaptUntilMs, SystemClock.uptimeMillis() + 2600L)
                val wasUserAreaDrag = pendingSnapToUserArea && lastUserDragW > 0 && lastUserDragH > 0
                val (reqW, reqH) = if (wasUserAreaDrag) {
                    pendingSnapToUserArea = false
                    val dragVidH = (lastUserDragH - deckBarHeightForWidth(lastUserDragW)).coerceAtLeast(160)
                    val userArea = lastUserDragW.toDouble() * dragVidH.toDouble()
                    val newRatio = w.toDouble() / h.toDouble()
                    val snapH = sqrt(userArea / newRatio).toInt().coerceAtLeast(480)
                    val snapW = (snapH * newRatio).toInt().coerceAtLeast(480)
                    snapW to snapH
                } else {
                    w to h
                }
                applyXrPreferredAspectRatio(
                    w,
                    h,
                    aspectRatioLocked,
                    snapNowIfUnlocked = true,
                    snapHsmSize = (hadPrevSize && !wasUserAreaDrag),
                ) {
                    if (reqW > 3408 && aspectRatioLocked && !stopFlag.get() && !isFinishing && !isDestroyed) {
                        requestXrSpatialPixelSize(reqW, reqH)
                    }
                }
                requestXrSpatialPixelSize(reqW, reqH)
            }
        }
    }

    private fun startDrainThreadLocked(mc: MediaCodec) {
        codecRunning.set(true)
        drainThread = Thread {
            try { Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_DISPLAY) } catch (_: Exception) {}
            val info = MediaCodec.BufferInfo()
            val nextInfo = MediaCodec.BufferInfo()
            while (codecRunning.get() && !stopFlag.get()) {
                try {
                    var outIdx = mc.dequeueOutputBuffer(info, 16_000)
                    if (outIdx >= 0) {
                        var nextIdx = mc.dequeueOutputBuffer(nextInfo, 0)
                        while (nextIdx >= 0) {
                            val staleNow = System.nanoTime()
                            val stalePts = info.presentationTimeUs
                            synchronized(decTimeLock) {
                                for (k in 0 until 64) {
                                    if (submitPtsUs[k] == stalePts && submitNano[k] > 0L) {
                                        decAccumNs += (staleNow - submitNano[k]).coerceAtLeast(0L)
                                        decCount++
                                        submitNano[k] = 0L
                                        break
                                    }
                                }
                            }
                            mc.releaseOutputBuffer(outIdx, false)
                            inFlightDecFrames.updateAndGet { v -> if (v > 0) v - 1 else 0 }
                            info.set(nextInfo.offset, nextInfo.size, nextInfo.presentationTimeUs, nextInfo.flags)
                            outIdx = nextIdx
                            nextIdx = mc.dequeueOutputBuffer(nextInfo, 0)
                        }
                        val outNow = System.nanoTime()
                        val outPts = info.presentationTimeUs
                        synchronized(decTimeLock) {
                            for (k in 0 until 64) {
                                if (submitPtsUs[k] == outPts && submitNano[k] > 0L) {
                                    decAccumNs += (outNow - submitNano[k]).coerceAtLeast(0L)
                                    decCount++
                                    submitNano[k] = 0L
                                    break
                                }
                            }
                        }
                        mc.releaseOutputBuffer(outIdx, true)
                        inFlightDecFrames.updateAndGet { v -> if (v > 0) v - 1 else 0 }
                        renderedFrames.incrementAndGet()
                        val firstNow = hasRenderedFirstFrame.compareAndSet(false, true)
                        val reconnectedNow = streamDisconnectedOverlay.compareAndSet(true, false)
                        if (firstNow || reconnectedNow) {
                            mainHandler.post {
                                streamWaitBanner?.visibility = View.GONE
                                if (::videoView.isInitialized) {
                                    videoView.alpha = if (groupPlacementVisualActive) 0.58f else 1.0f
                                }
                                refreshSurfacePointerIcon()
                            }
                        }
                    }
                } catch (_: IllegalStateException) {
                    break
                } catch (_: Exception) {
                    if (!codecRunning.get() || stopFlag.get()) break
                }
            }
        }.apply {
            name = "Desk2XRCodecDrain"
            isDaemon = true
            start()
        }
    }

    private fun feedDecoder(payload: ByteArray, length: Int, ptsUs: Long, isKey: Boolean) {
        val mc = synchronized(codecLock) { codec } ?: return
        if (needKeyframe) {
            if (!isKey) return
            needKeyframe = false
        }
        try {
            var inIdx = -1
            var tries = 0
            while (tries < 20 && !stopFlag.get() && codecRunning.get()) {
                inIdx = mc.dequeueInputBuffer(10_000)
                if (inIdx >= 0) break
                tries++
            }
            if (inIdx >= 0) {
                val buf = mc.getInputBuffer(inIdx)
                buf?.clear()
                buf?.put(payload, 0, length)
                synchronized(decTimeLock) {
                    val slot = (submitIdx++) and 63
                    submitPtsUs[slot] = ptsUs
                    submitNano[slot] = System.nanoTime()
                }
                val flags = if (isKey) MediaCodec.BUFFER_FLAG_KEY_FRAME else 0
                inFlightDecFrames.incrementAndGet()
                mc.queueInputBuffer(inIdx, 0, length, ptsUs, flags)
            } else {
                needKeyframe = true
                enqueueKdi(Desk2XRProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
            }
        } catch (_: Exception) {
            needKeyframe = true
            enqueueKdi(Desk2XRProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
        }
    }

    private fun releaseCodec() {
        codecRunning.set(false)
        val dt = drainThread
        drainThread = null
        if (dt != null && dt !== Thread.currentThread()) {
            try { dt.join(200) } catch (_: Exception) {}
        }
        synchronized(codecLock) {
            try { codec?.stop() } catch (_: Exception) {}
            try { codec?.release() } catch (_: Exception) {}
            codec = null
            needKeyframe = true
            inFlightDecFrames.set(0)
        }
    }
}
