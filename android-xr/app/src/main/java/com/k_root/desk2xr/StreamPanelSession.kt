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

class StreamPanelSession(
    val hostActivity: AppCompatActivity,
    val isFullSpacePanel: Boolean,
    internal val params: StreamLaunchParams,
    val ownerHomeActivity: StreamWindowActivity? = null,
    val isEmbeddedDockSession: Boolean = false,
) : SurfaceHolder.Callback {

    val isEmbeddedInFullSpacePanel: Boolean get() = isFullSpacePanel

    internal val appContext: Context get() = hostActivity.applicationContext
    internal val applicationContext: Context get() = hostActivity.applicationContext
    internal val resources get() = hostActivity.resources
    internal val mainExecutor get() = hostActivity.mainExecutor
    internal val isFinishing: Boolean get() = isDisposed || hostActivity.isFinishing
    internal val isDestroyed: Boolean get() = isDisposed || hostActivity.isDestroyed
    internal val isChangingConfigurations: Boolean get() = ownerHomeActivity?.isChangingConfigurations == true
    val taskId: Int get() = ownerHomeActivity?.taskId ?: -1

    @Volatile
    var isDisposed: Boolean = false
        internal set

    internal val disposedOnce = AtomicBoolean(false)

    val isAlive: Boolean
        get() = !isDisposed && !hostActivity.isFinishing && !hostActivity.isDestroyed

    data class ShellViewportUpdate(
        val monW: Int,
        val monH: Int,
        val systrayL: Int,
        val systrayT: Int,
        val systrayR: Int,
        val systrayB: Int,
        val flyoutL: Int,
        val flyoutT: Int,
        val flyoutR: Int,
        val flyoutB: Int,
    )

    var onShellFlyoutOpenChanged: ((Boolean) -> Unit)? = null
    var onShellViewportChanged: ((ShellViewportUpdate) -> Unit)? = null
    var onSecureDesktopActiveChanged: ((Boolean) -> Unit)? = null
    var onDecodedSizeChanged: ((Int, Int) -> Unit)? = null
    var onStereo3dHintChanged: ((mode: Int, confidence: Int, flags: Int) -> Unit)? = null
    var onStreamReconnected: (() -> Unit)? = null
    var customViewToNormMapper: ((Float, Float, Int, Int) -> Pair<Float, Float>?)? = null
    var onCustomVoidTapWhileFlyoutOpen: (() -> Unit)? = null

    fun videoTextureView(): TextureView? = textureView

    fun sendEscapeTap() {
        if (!isAlive) return
        sendVkEvent(0x1B, true, false)
        sendVkEvent(0x1B, false, false)
    }

    internal fun runOnMain(block: () -> Unit) {
        if (Looper.myLooper() == Looper.getMainLooper()) {
            block()
        } else {
            mainHandler.post(block)
        }
    }

    internal fun runOnUiThread(block: () -> Unit) = runOnMain(block)

    internal fun hasWindowFocus(): Boolean =
        when {
            isEmbeddedDockSession -> ::rootFrame.isInitialized && StreamWindowRegistry.isEmbeddedShellKeyboardActive && !isDisposed
            isFullSpacePanel -> ::rootFrame.isInitialized && rootFrame.hasWindowFocus()
            else -> ownerHomeActivity?.hasWindowFocus() == true
        }

    internal fun getSharedPreferences(name: String, mode: Int) =
        hostActivity.getSharedPreferences(name, mode)

    internal fun getSystemService(name: String) =
        hostActivity.getSystemService(name)

    internal fun checkSelfPermission(permission: String) =
        hostActivity.checkSelfPermission(permission)

    val rootView: FrameLayout
        get() = rootFrame

    fun closeSelfWindow() {
        suppressRemoteCloseOnFinish = true
        if (isEmbeddedDockSession) {
            dispose()
        } else if (isFullSpacePanel) {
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
        internal val rawKeyPacerHandler: Handler by lazy {
            val ht = android.os.HandlerThread("Desk2XR-RawKeyPacer", Process.THREAD_PRIORITY_URGENT_DISPLAY)
            ht.isDaemon = true
            ht.start()
            Handler(ht.looper)
        }
    }

    internal lateinit var rootFrame: FrameLayout
    internal lateinit var videoView: View
    internal var surfaceView: SurfaceView? = null
    internal var textureView: TextureView? = null
    internal var ownedTextureSurface: Surface? = null
    internal lateinit var imeCatcher: EditText
    internal var composingPreviewView: TextView? = null
    internal var softKbDirectShowRunnable: Runnable? = null
    internal var softKbDirectRetryRunnable: Runnable? = null
    @Volatile
    internal var softKbAutoOpenedByPinch = false
    internal var pinchEditableCheckSeq = 0L
    internal var pinchEditableCheckRunnable: Runnable? = null
    internal var settingsPageCtrl: MonitorSettingsPageController? = null
    internal var settingsMonitorItem: MonitorItem? = null

    internal var streamWaitBanner: TextView? = null
    internal var placementOverlayView: View? = null
    internal var fullSpaceChromeMenuHost: FrameLayout? = null
    internal var quickDeckWrap: FrameLayout? = null
    internal var quickDeckRow: LinearLayout? = null
    internal val deckPills = ArrayList<TextView>()
    @Volatile
    internal var viGEmPromptShown = false
    @Volatile
    internal var pendingQualitySwitchToast = false
    internal var deckCtrlBtn: TextView? = null
    internal var deckShiftBtn: TextView? = null
    internal var deckAltBtn: TextView? = null
    internal var deckWinBtn: TextView? = null
    internal var deckRightClickBtn: TextView? = null
    internal var deckAltTabBtn: TextView? = null
    internal var deckVoiceBtn: TextView? = null
    internal var quickDeckEnabled = false
    internal val deckPacketQueue = LinkedBlockingQueue<Pair<Int, ByteArray>>()
    internal val controlPacketQueue = LinkedBlockingQueue<Pair<Int, ByteArray>>()
    internal val pendingGamepadBySlot = Array(4) { java.util.concurrent.atomic.AtomicReference<ByteArray?>(null) }
    @Volatile
    internal var isHostProtoV2 = false
    internal var placementOverlayActive = false
    internal var placementOverlayDismissing = false
    internal var overlayMonitorBoxes: List<OverlayMonitorBox> = emptyList()
    internal var hostTopologyJson: String? = null
    internal val hasRenderedFirstFrame = AtomicBoolean(false)
    internal val streamDisconnectedOverlay = AtomicBoolean(false)
    internal val secureDesktopBlockedOverlay = AtomicBoolean(false)
    internal val secureDesktopActiveState = AtomicBoolean(false)
    internal val sessionCreatedAtUptimeMs: Long = SystemClock.uptimeMillis()
    @Volatile
    internal var registeredOpenOrder: Long = 0L
    @Volatile
    internal var flyoutHasGainedFocus: Boolean = false
    internal var isEphemeralFlyoutStream = false
    internal var isEphemeralSecureStream = false
    @Volatile
    var ephemeralClosedRemotely: Boolean = false
    @Volatile
    var suppressRemoteCloseOnFinish: Boolean = false
    private val remoteCloseDispatched = AtomicBoolean(false)
    internal fun hasHostWindowFocusNow(): Boolean =
        !stopFlag.get() && !isFinishing && !isDestroyed && hasWindowFocus()
    internal fun closeSelfWindowFromRegistry() {
        mainHandler.post { closeSelfWindow() }
    }
    internal val shellFlyoutOpenState = AtomicBoolean(false)
    internal var shellFlyoutStateInitialized = false
    internal var cachedNullPointerIcon: PointerIcon? = null

    internal val mainHandler = Handler(Looper.getMainLooper())
    internal val stopFlag = AtomicBoolean(false)
    @Volatile
    internal var surfaceReady = false
    @Volatile
    internal var surfaceEverCreated = false
    @Volatile
    internal var currentSurface: Surface? = null
    @Volatile
    internal var externalVideoSurface: Surface? = null
    internal val pendingSurfaceSwitch = AtomicBoolean(false)

    internal fun resolveActiveDecodeSurface(): Surface? =
        externalVideoSurface?.takeIf { it.isValid }
            ?: ownedTextureSurface?.takeIf { it.isValid }
            ?: surfaceView?.holder?.surface?.takeIf { it.isValid }

    fun setExternalVideoSurface(surf: Surface?) {
        if (surf == null) {
            val hadExternal = (externalVideoSurface != null)
            externalVideoSurface = null
            currentSurface = resolveActiveDecodeSurface()
            pendingSurfaceSwitch.set(false)
            if (hadExternal) {
                // Release decoder synchronously so no MediaCodec producer remains bound before caller disposes SurfaceEntity.
                releaseCodec()
                runOnMain {
                    if (isVideoViewInitialized()) {
                        videoView.visibility = View.VISIBLE
                        videoView.alpha = if (groupPlacementVisualActive) 0.58f
                        else if (secureDesktopBlockedOverlay.get() || streamDisconnectedOverlay.get()) 0.45f
                        else 1.0f
                    }
                }
                enqueueKdi(Desk2XRProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
            }
            return
        }
        externalVideoSurface = surf
        currentSurface = surf
        pendingSurfaceSwitch.set(true)
        runOnMain {
            if (isVideoViewInitialized()) {
                videoView.visibility = View.INVISIBLE
            }
        }
        enqueueKdi(Desk2XRProtocol.CMD_REQUEST_IDR, 0, 0f, 0f)
    }
    @Volatile
    internal var dynamicHostFpsCap: Int = 0
    @Volatile
    internal var lastUserInputUptimeMs: Long = 0L

    fun setDynamicHostFpsCap(capFps: Int) {
        val norm = if (capFps <= 0) 0 else capFps.coerceIn(5, 120)
        if (dynamicHostFpsCap == norm) return
        dynamicHostFpsCap = norm
        enqueueStreamFpsCapControl(norm)
    }

    internal fun enqueueStreamFpsCapControl(capFps: Int) {
        if (!isHostProtoV2 || stopFlag.get()) return
        val v = if (capFps <= 0) 0 else capFps.coerceIn(5, 120)
        val payload = byteArrayOf((v and 0xFF).toByte(), ((v ushr 8) and 0xFF).toByte())
        controlPacketQueue.offer(Desk2XRProtocol.TYPE_CTRL_STREAM_FPS_CAP to payload)
        sendQueue.offer(ByteArray(0))
    }

    internal var streamSocket: Socket? = null
    internal val sendQueue = LinkedBlockingQueue<ByteArray>()
    internal var netThread: Thread? = null
    internal var sendThread: Thread? = null

    internal var codec: MediaCodec? = null
    internal val codecLock = Any()
    internal val codecRunning = AtomicBoolean(false)
    internal var drainThread: Thread? = null
    @Volatile
    internal var needKeyframe = true
    internal val renderedFrames = AtomicInteger(0)
    internal val inFlightDecFrames = AtomicInteger(0)
    internal var wifiLowLatencyLock: WifiManager.WifiLock? = null
    internal val wifiLockGuard = Any()
    internal val usbUpgradeProbing = AtomicBoolean(false)
    internal var statsTickCount = 0
    internal val submitPtsUs = LongArray(64)
    internal val submitNano = LongArray(64)
    internal var submitIdx = 0
    internal val decTimeLock = Any()
    internal var decAccumNs = 0L
    internal var decCount = 0
    internal var codecWidth = 0
    internal var codecHeight = 0
    internal var codecIsHevc = false
    internal var codecIs10Bit = false
    internal var codecIsAv1 = false
    internal var lastAppliedXrW = 0
    internal var lastAppliedXrH = 0
    internal var suppressAspectAdaptUntilMs = 0L
    internal var lastXrInitiatedWindowResizeMs = 0L
    internal var windowResizableHint = true
    internal var aspectSnapGeneration = 0
    internal var pendingDeferredHsmResizeW = 0
    internal var pendingDeferredHsmResizeH = 0
    internal var lastUserDragW = 0
    internal var lastUserDragH = 0
    internal var pendingSnapToUserArea = false
    internal var fullSpaceUserResizeInProgress = false
    internal var pendingFullSpaceResizeW = 0
    internal var pendingFullSpaceResizeH = 0
    internal var pendingUserResizeAfterFirstFrame = false
    internal val aspectAdaptInFlight = AtomicBoolean(false)
    internal val aspectAdaptRunnable = Runnable { performDebouncedAspectAdapt() }

    internal var touchInputEnabled = true
    internal var preferTouchMode = true
    internal var aspectRatioLocked = true
    internal var currentGestureIsTouch = true
    internal val touchSlotOwner = IntArray(10) { -1 }
    internal var rightClickArmed = false
    internal var activeTouchBtn: Short = 1
    internal var mouseDownSentBtn: Short = 0
    internal var twoFingerRightArmed = false
    internal data class HeldDispatchKey(val vk: Int, val isExt: Boolean)
    internal val heldDispatchKeys = HashMap<Int, HeldDispatchKey>()
    internal var isResettingIme = false
    internal var softKbRequested = false
    @Volatile
    internal var softKbPinnedOpen = false
    @Volatile
    internal var softKbDismissedForCurrentFocus = false
    internal var remappedWinKeyHeld = false
    internal var remappedWinTabActive = false

    internal val pinchHoverStabilizer = PinchHoverStabilizer()
    internal var pinchHoldRingView: PinchHoldRingView? = null
    internal var pendingBareHandMouseTap = false
    internal var holdRightClickConsumed = false
    internal var pendingTapStartRawX = 0f
    internal var pendingTapStartRawY = 0f
    internal var pendingTapStabNx = 0f
    internal var pendingTapStabNy = 0f

    @Volatile
    internal var isHandRayHovering = false

    @Volatile
    internal var lastHandHoverUptimeMs = 0L

    internal val revealHoldRingRunnable = Runnable {
        if (pendingBareHandMouseTap && !stopFlag.get() && !isFinishing && !isDestroyed && ::videoView.isInitialized) {
            pinchHoldRingView?.startHoldProgress(
                videoView.left + pendingTapStartRawX,
                videoView.top + pendingTapStartRawY,
                380L,
            )
        }
    }

    internal val fireHoldRightClickRunnable = Runnable {
        if (!pendingBareHandMouseTap || stopFlag.get() || isFinishing || isDestroyed) return@Runnable
        val sx = pendingTapStabNx
        val sy = pendingTapStabNy
        pendingBareHandMouseTap = false
        holdRightClickConsumed = true
        twoFingerRightArmed = false
        if (::videoView.isInitialized) {
            pinchHoldRingView?.showInstantPulse(
                videoView.left + pendingTapStartRawX,
                videoView.top + pendingTapStartRawY,
            )
            runCatching { videoView.performHapticFeedback(android.view.HapticFeedbackConstants.LONG_PRESS) }
        } else {
            pinchHoldRingView?.cancelAndHide()
        }
        cancelCrossMonitorMouseDrag()
        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_DOWN, 2, sx, sy)
        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_UP, 2, sx, sy)
        StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
    }

    internal fun cancelPendingBareHandMouseHold() {
        mainHandler.removeCallbacks(revealHoldRingRunnable)
        mainHandler.removeCallbacks(fireHoldRightClickRunnable)
        pendingBareHandMouseTap = false
        pinchHoldRingView?.cancelAndHide()
    }

    internal fun fireStabilizedRightClickFromGesture(): Boolean {
        if (stopFlag.get() || isFinishing || isDestroyed || !touchInputEnabled ||
            isSettingsOverlayVisible() || isPlacementOverlayShowing() || groupPlacementVisualActive
        ) {
            return false
        }
        if (pendingBareHandMouseTap || holdRightClickConsumed || mouseDownSentBtn != 0.toShort() ||
            touchSlotOwner.any { it != -1 }
        ) {
            return false
        }
        val now = SystemClock.uptimeMillis()
        if (!isHandRayHovering || now - lastHandHoverUptimeMs > 450L) return false
        val (nx, ny) = pinchHoverStabilizer.stabilizedCoordForExternalGesture(now) ?: return false
        onExplicitUserPointerDown()
        StreamWindowRegistry.notifyHostStreamFocused(hostKeyForRegistry())
        markThisStreamInteracted(switchLauncherTab = false)
        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_MOVE, 0, nx, ny)
        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_DOWN, 2, nx, ny)
        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_UP, 2, nx, ny)
        StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
        if (::videoView.isInitialized && videoView.width > 0 && videoView.height > 0) {
            pinchHoldRingView?.showInstantPulse(
                videoView.left + nx * videoView.width,
                videoView.top + ny * videoView.height,
            )
            runCatching { videoView.performHapticFeedback(android.view.HapticFeedbackConstants.LONG_PRESS) }
        }
        return true
    }

    @Volatile
    var isEffectiveWindowFocused: Boolean = false
        internal set

    @Volatile
    var isHostCursorLocked: Boolean = false
        internal set

    @Volatile
    internal var fastUdpGamepadSender: ((ByteArray) -> Boolean)? = null

    @Volatile
    var isActivityStarted: Boolean = false
        internal set
    internal var groupPlacementVisualActive = false
    internal var groupPlacementBanner: LinearLayout? = null

    @Volatile
    var stoppedAtUptimeMs: Long = 0L
        internal set

    internal val evictionCheckRunnable = Runnable { checkAndAutoCloseIfEvicted() }

    internal val rawKeyPacerLock = Any()
    internal val lastModTapUptimeByBit = HashMap<Int, Long>()
    internal var deckScrollRepeatRunnable: Runnable? = null
    internal val deckAltTabTimeoutRunnable = Runnable {
        val hk = hostKeyForRegistry()
        val cur = StreamWindowRegistry.getHostDeckState(hk)
        if (cur.altTab) {
            StreamWindowRegistry.setHostDeckState(hk, cur.copy(altTab = false))
        }
    }
    internal val deckHeartbeatRunnable = object : Runnable {
        override fun run() {
            if (stopFlag.get() || isFinishing || isDestroyed) return
            val st = StreamWindowRegistry.getHostDeckState(hostKeyForRegistry())
            if (st.latched != 0 || st.altTab) {
                enqueueDeckStateToHost(Desk2XRProtocol.TYPE_DECK_STATE, st.latched, st.locked, 0)
                mainHandler.postDelayed(this, 900L)
            }
        }
    }
    internal val deckStateListener: (String, StreamWindowRegistry.HostDeckState) -> Unit = { hk, st ->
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
    internal val audioDeckListener: () -> Unit = {
        mainHandler.post {
            if (!isFinishing && !isDestroyed) {
                updateQuickDeckButtonsUi()
            }
        }
    }
    internal val lastSlotScheduledUptimeMs = LongArray(512)
    internal var minGlobalRawKeyUptimeMs = 0L
    @Volatile
    internal var lastAndroidFallbackImeTapMs = 0L
    @Volatile
    internal var isCrossStreamSelected = false
    @Volatile
    internal var lastFocusPacketSentUptimeMs = 0L

    internal val crossDragLock = Any()
    @Volatile
    internal var isCrossMonitorMouseDrag = false
    @Volatile
    internal var cpmExtrapolatesOutOfBounds = false
    internal var dragVirtualNx = 0f
    internal var dragVirtualNy = 0f
    internal var prevMotionNx = 0f
    internal var prevMotionNy = 0f
    @Volatile
    internal var dragDetachedByEdgeClamp = false
    internal var lastUnclampedMotionMs = 0L
    internal var cachedHasExternalMouse = false
    internal var lastExtMouseCheckMs = 0L
    internal var cachedHasDirectPhysMouse = false
    internal var lastDirectPhysMouseCheckMs = 0L
    internal var isLocalPointerCaptured = false
    internal var localCapturedBtnMask = 0
    internal var localCapturedFracX = 0f
    internal var localCapturedFracY = 0f
    internal var localCapturedWheelAccumV = 0f
    internal var localCapturedWheelAccumH = 0f
    internal val kbBridgeCursorListener: () -> Unit = {
        mainHandler.post {
            refreshSurfacePointerIcon()
            syncLocalPointerCaptureState()
        }
    }

    @Volatile
    var onStateChanged: (() -> Unit)? = null

    @Volatile
    var latestStatsLine: String = AppI18n.s().streamConnecting
        internal set

    internal var streamUriStr = ""
    @Volatile
    internal var hostIp = ""
    internal var hostId = ""
    internal var hostKey = ""
    internal var hostName = ""
    internal var hostPort = Desk2XRProtocol.DEFAULT_TCP_PORT
    @Volatile
    internal var token = ""
    @Volatile
    internal var pendingHandover = false
    @Volatile
    internal var currentIsUsb = false
    internal var srcType = "monitor"
    internal var srcId = "0"
    internal var srcLabel = "Desk2XR"
    internal var isPrimaryMonitorHint = false
    internal var reqFps = 72
    internal var reqBitrate = 50_000_000
    @Volatile
    internal var reqCodec = "h264"
    internal var initSrcW = 1920
    internal var initSrcH = 1080
    internal var wasRestoredFromKill = false
    internal var launchSeq = 0L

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
        isEphemeralFlyoutStream = (srcType == "shell" && srcId == "flyout")
        isEphemeralSecureStream = (srcType == "secure")
        isPrimaryMonitorHint = params.isPrimary
        windowResizableHint = params.isResizable
        reqFps = params.fps
        reqBitrate = params.bitrate
        reqCodec = params.codec
        initSrcW = params.srcWidth
        initSrcH = params.srcHeight
        currentIsUsb = params.isUsbWired || hostIp == "127.0.0.1"
        touchInputEnabled = if (isEmbeddedDockSession) true else MonitorControlPrefs.isTouchEnabled(hostActivity, srcType, srcId, hostKey)
        preferTouchMode = if (isEmbeddedDockSession) true else MonitorControlPrefs.isPreferTouchMode(hostActivity, srcType, srcId, hostKey)
        aspectRatioLocked = MonitorControlPrefs.isAspectLocked(hostActivity, srcType, srcId, hostKey)
        quickDeckEnabled = if (isEmbeddedDockSession || isEphemeralFlyoutStream) false else MonitorControlPrefs.isQuickDeckEnabled(hostActivity, srcType, srcId, hostKey)
        streamUriStr = params.uriStr.ifEmpty { StreamWindowRegistry.buildUri(hostKey, srcType, srcId).toString() }
        if (hostIp.isEmpty() || token.isEmpty()) {
            closeSelfWindow()
            return false
        }
        hostTopologyJson = params.hostTopologyJson ?: params.overlayMonitorsJson
        val wantPlacementOverlay = !wasRestoredFromKill &&
            !isEmbeddedDockSession &&
            srcType == "monitor" &&
            params.showPlacementOverlay
        if (wantPlacementOverlay) {
            overlayMonitorBoxes = parseOverlayMonitorsJson(params.overlayMonitorsJson)
            placementOverlayActive = overlayMonitorBoxes.size >= 2 && overlayMonitorBoxes.any { it.id == srcId }
        }
        if (isEmbeddedDockSession) {
            isActivityStarted = true
            stoppedAtUptimeMs = 0L
        } else if (!isFullSpacePanel) {
            ownerHomeActivity?.title = if (hostName.isNotEmpty()) "[$hostName] $srcLabel" else srcLabel
            FullSpaceSessionController.clearHostHiddenOnNewWindow(hostKeyForRegistry())
            val savedOpacity = MonitorControlPrefs.getHostPanelOpacity(hostActivity, hostKeyForRegistry())
            if (savedOpacity < 0.995f) {
                applyHomeWindowOpacity(savedOpacity)
            }
        } else {
            isActivityStarted = true
            stoppedAtUptimeMs = 0L
        }

        if (!isEmbeddedDockSession) {
            StreamWindowRegistry.register(streamUriStr, this, launchSeq)
            StreamWindowRegistry.addListener(multiPcBorderListener)
            StreamWindowRegistry.addDeckListener(deckStateListener)
            AudioBridge.addListener(audioDeckListener)
            PcKeyboardBridge.addListener(kbBridgeCursorListener)
            ClipboardSyncCoordinator.init(hostActivity)
            PcKeyboardBridge.init(hostActivity)
            PcKeyboardBridge.ensureRestoredIfInactive(hostActivity)
        } else {
            StreamWindowRegistry.setEmbeddedShellSession(this)
            PcKeyboardBridge.addListener(kbBridgeCursorListener)
        }
        buildUi()
        if (!isEmbeddedDockSession) {
            updateMultiPcBorderUi()
        }
        if (isEmbeddedDockSession) {
            suppressAspectAdaptUntilMs = SystemClock.uptimeMillis() + 1800L
        } else if (!isFullSpacePanel) {
            applyXrPreferredAspectRatio(initSrcW, initSrcH, aspectRatioLocked, snapNowIfUnlocked = true) {
                if (initSrcW > 3408 && aspectRatioLocked && !stopFlag.get() && !isFinishing && !isDestroyed) {
                    requestXrSpatialPixelSize(initSrcW, initSrcH)
                }
            }
            requestXrSpatialPixelSize(initSrcW, initSrcH)
            suppressAspectAdaptUntilMs = SystemClock.uptimeMillis() + 1800L
            mainHandler.postDelayed({ StreamWindowRegistry.purgeZombieTasks(hostActivity) }, 1200)
        } else {
            suppressAspectAdaptUntilMs = SystemClock.uptimeMillis() + 600L
            setGroupPlacementVisualMode(FullSpaceSessionController.isGroupPlacementActiveForUri(streamUriStr))
        }
        if ((isEphemeralFlyoutStream || isEphemeralSecureStream) && netThread == null && !stopFlag.get()) {
            // Connect TCP + start host H.264 IDR generation in parallel with Home Space surface creation.
            startStreamLoop()
        }
        return true
    }

    fun hostKeyForRegistry(): String = hostKey.ifEmpty { hostIp }

    private var lastAppliedHomeOpacity: Float = 1.0f
    private var isHomeWindowHidden: Boolean = false

    fun applyHomeWindowOpacity(alpha: Float) {
        if (isFullSpacePanel || isHomeWindowHidden) return
        val clamped = alpha.coerceIn(0.05f, 1.0f)
        if (kotlin.math.abs(clamped - lastAppliedHomeOpacity) < 0.005f) return
        val win = ownerHomeActivity?.window ?: return
        lastAppliedHomeOpacity = clamped
        val lp = win.attributes
        lp.alpha = clamped
        win.attributes = lp
    }

    fun applyHomeWindowHidden(hidden: Boolean, showAlpha: Float) {
        if (isFullSpacePanel) return
        isHomeWindowHidden = hidden
        val win = ownerHomeActivity?.window ?: return
        val lp = win.attributes
        if (hidden) {
            lp.alpha = 0f
            lp.flags = lp.flags or android.view.WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE or
                android.view.WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
            win.attributes = lp
            lastAppliedHomeOpacity = 0f
            setDynamicHostFpsCap(5)
        } else {
            val clamped = showAlpha.coerceIn(0.05f, 1.0f)
            lp.alpha = clamped
            lp.flags = lp.flags and (
                android.view.WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE or
                    android.view.WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                ).inv()
            win.attributes = lp
            lastAppliedHomeOpacity = clamped
            setDynamicHostFpsCap(0)
        }
    }

    fun sourceIdForRegistry(): String = srcId

    fun sourceTypeForRegistry(): String = srcType

    fun isWindowResizable(): Boolean = windowResizableHint

    fun isPrimaryMonitor(): Boolean = (srcType == "monitor" && isPrimaryMonitorHint)

    fun isMonitorStream(): Boolean = (srcType == "monitor")

    internal fun isPlacementOverlayShowing(): Boolean =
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

    internal fun updatePlacementOverlayLayoutSize(pw: Int, ph: Int) {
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

    internal fun dismissPlacementOverlay() {
        if (!placementOverlayActive || placementOverlayDismissing) return
        placementOverlayDismissing = true
        placementOverlayActive = false
        val view = placementOverlayView ?: return
        view.isClickable = false
        view.animate()
            .alpha(0f)
            .setDuration(160L)
            .withEndAction {
                view.visibility = View.GONE
            }
            .start()
    }

    private var fullSpaceCornerRadiusScale: Float = 1.0f

    internal fun setFullSpaceCornerRadiusScale(scale: Float) {
        val clamped = scale.coerceIn(0.40f, 2.0f)
        if (kotlin.math.abs(clamped - fullSpaceCornerRadiusScale) < 0.01f) return
        fullSpaceCornerRadiusScale = clamped
        runOnUiThread { updateMultiPcBorderUi() }
    }

    internal val multiPcBorderListener: () -> Unit = {
        runOnUiThread { updateMultiPcBorderUi() }
    }

    internal fun computeMultiPcBorderPx(): Int {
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

    internal fun updateMultiPcBorderUi() {
        if (isEmbeddedDockSession) return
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
        val focusedRim = isEffectiveWindowFocused &&
            !(isEmbeddedInFullSpacePanel && (
                FullSpaceSessionController.isVrFocusedForControlCenter() ||
                    FullSpaceSessionController.isFocusFrameAnimatingTo(streamUriStr)
                ))
        val density = resources.displayMetrics.density
        val existing = rootFrame.foreground as? MultiPcBorderDrawable
        if (existing != null && existing.accentColor == accent && existing.isColored == showBorder && existing.drawXrSystemRim == fullSpaceRim) {
            existing.padPx = pad
            existing.isFocused = focusedRim
            existing.cornerRadiusScale = fullSpaceCornerRadiusScale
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
                isFocused = focusedRim,
                cornerRadiusScale = fullSpaceCornerRadiusScale,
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

    fun toDiscoveredHostSnapshot(): DiscoveredHost? {
        val ip = hostIp
        val key = hostKeyForRegistry()
        if (ip.isEmpty() || key.isEmpty()) return null
        return DiscoveredHost(
            hostId = hostId.ifEmpty { key },
            ip = ip,
            name = hostName.ifEmpty { ip },
            port = hostPort,
            addresses = listOf(ip),
            via = if (currentIsUsb || ip == "127.0.0.1") "USB" else "LAN",
            isUsbWired = currentIsUsb || ip == "127.0.0.1",
        )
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

    internal fun persistHostCodecFallback(fallbackCodec: String) {
        if (isEphemeralFlyoutStream || isEphemeralSecureStream) {
            reqCodec = fallbackCodec
            return
        }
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

    internal fun cancelCrossMonitorMouseDrag() {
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

    internal fun checkAndAutoCloseIfEvicted() {
        if (isFullSpacePanel || isActivityStarted || isFinishing || isDestroyed || isChangingConfigurations) return
        if (StreamWindowRegistry.shouldAutoCloseStoppedStream(this)) {
            suppressRemoteCloseOnFinish = true
            android.util.Log.i("Desk2XR", "Auto-closing evicted/minimized XR stream window: $streamUriStr")
            if (!StreamWindowRegistry.close(applicationContext, android.net.Uri.parse(streamUriStr))) {
                closeSelfWindow()
            }
        }
    }

    internal fun maybeTerminateRemoteAppOnUserCaptionClose() {
        if (isFullSpacePanel || isEmbeddedDockSession) return
        if (srcType != "window") return
        if (suppressRemoteCloseOnFinish || ephemeralClosedRemotely) return
        val owner = ownerHomeActivity ?: return
        if (owner.isChangingConfigurations) return
        // In Android XR Home Space:
        // - Caption Minimize ('-') sends TO_BACK (onStop with isFinishing == false, task stays alive for 450ms until checkAndAutoCloseIfEvicted sets suppressRemoteCloseOnFinish = true).
        // - Caption Close ('x') sends WindowContainerTransaction.removeTask (t=CLOSE), immediately finishing/destroying the Activity while visible or within <420ms of stop.
        val stoppedAgoMs = if (stoppedAtUptimeMs > 0L) (SystemClock.uptimeMillis() - stoppedAtUptimeMs) else 0L
        val isExplicitUserClose = owner.isFinishing || stoppedAtUptimeMs == 0L || stoppedAgoMs < 420L
        if (!isExplicitUserClose) return
        if (!remoteCloseDispatched.compareAndSet(false, true)) return
        android.util.Log.i("Desk2XR", "Home Space caption close ('x') on app window [$hostName $srcId] -> closing PC window")
        StreamWindowRegistry.requestTerminateRemoteAppWindow(
            hostKey = hostKeyForRegistry(),
            ip = hostIp,
            port = hostPort,
            token = token,
            windowId = srcId,
        )
    }

    fun dispose() {
        if (!disposedOnce.compareAndSet(false, true)) return
        maybeTerminateRemoteAppOnUserCaptionClose()
        if (isEphemeralFlyoutStream && !ephemeralClosedRemotely) {
            StreamWindowRegistry.armFlyoutAutoOpenSuppression(1200L)
            StreamWindowRegistry.requestHostShellFlyoutDismiss(hostIp, hostPort, token)
        }
        isDisposed = true
        stopFlag.set(true)
        isActivityStarted = false
        mainHandler.removeCallbacks(evictionCheckRunnable)
        mainHandler.removeCallbacks(deckHeartbeatRunnable)
        mainHandler.removeCallbacks(deckAltTabTimeoutRunnable)
        softKbDirectShowRunnable?.let { mainHandler.removeCallbacks(it) }
        softKbDirectShowRunnable = null
        softKbDirectRetryRunnable?.let { mainHandler.removeCallbacks(it) }
        softKbDirectRetryRunnable = null
        cancelPendingPinchEditableFocusCheck()
        composingPreviewView?.visibility = View.GONE
        stopDeckScrollRepeat()
        cancelPendingBareHandMouseHold()
        holdRightClickConsumed = false
        isHandRayHovering = false
        if (isFullSpacePanel) {
            FullSpaceSessionController.notifyStreamPanelHandHoverExited(this)
        }
        cancelCrossMonitorMouseDrag()
        isCrossStreamSelected = false
        isEffectiveWindowFocused = false
        isHostCursorLocked = false
        fastUdpGamepadSender = null
        syncLocalPointerCaptureState()
        PcKeyboardBridge.refreshRemoteStreamFocusState()
        BtKeyboardGrabBridge.updateStreamFocus(
            context = hostActivity,
            hostKey = hostKeyForRegistry(),
            hostIp = hostIp,
            hostPort = hostPort,
            token = token,
            focused = false,
        )
        mainHandler.removeCallbacks(aspectAdaptRunnable)
        rawKeyPacerHandler.removeCallbacksAndMessages(this)
        onStateChanged = null
        onShellFlyoutOpenChanged = null
        onShellViewportChanged = null
        onSecureDesktopActiveChanged = null
        onDecodedSizeChanged = null
        customViewToNormMapper = null
        onCustomVoidTapWhileFlyoutOpen = null
        if (isEmbeddedDockSession) {
            StreamWindowRegistry.setEmbeddedShellSession(null)
            PcKeyboardBridge.removeListener(kbBridgeCursorListener)
        } else {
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
        }
        try { streamSocket?.close() } catch (_: Exception) {}
        externalVideoSurface = null
        pendingSurfaceSwitch.set(false)
        releaseCodec()
        try { ownedTextureSurface?.release() } catch (_: Throwable) {}
        ownedTextureSurface = null
        surfaceReady = false
        currentSurface = null
        updateLowLatencyWifiLock(false)
    }

    internal fun updateLowLatencyWifiLock(activeWifiStream: Boolean) {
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
        StreamWindowRegistry.notifyHostStreamFocused(hostKeyForRegistry())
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
                if (srcType == "window") {
                    val liveWin = res.windows.firstOrNull { it.id == srcId }
                    if (liveWin != null) {
                        windowResizableHint = liveWin.resizable
                        val winItem = MonitorItem(
                            id = liveWin.id,
                            name = liveWin.title,
                            device = liveWin.process,
                            x = 0,
                            y = 0,
                            width = liveWin.width,
                            height = liveWin.height,
                            refreshHz = reqFps.coerceAtLeast(30),
                            dpiPercent = 100,
                            isPrimary = false,
                            isVirtual = false,
                        )
                        mainHandler.post {
                            if (isSettingsOverlayVisible()) {
                                settingsMonitorItem = winItem
                                settingsPageCtrl?.bind(winItem, this, resetScroll = false)
                            }
                        }
                    }
                } else {
                    val live = res.monitors.firstOrNull { it.id == srcId || it.device == srcId }
                    if (live != null) {
                        refreshSettingsOverlayIfOpen(res.monitors)
                    }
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

    internal fun refreshOpenOverlayButtons() {
        if (!isSettingsOverlayVisible()) return
        val cur = buildHostSessionSnapshot().monitors.firstOrNull { it.id == srcId || it.device == srcId }
            ?: settingsMonitorItem
            ?: return
        settingsMonitorItem = cur
        settingsPageCtrl?.bind(cur, this, resetScroll = false)
    }

    internal fun notifyStateChanged() {
        val cb = onStateChanged
        mainHandler.post {
            updateQuickDeckButtonsUi()
            refreshOpenOverlayButtons()
            cb?.invoke()
        }
    }

    internal fun notifyStatsChanged(line: String) {
        latestStatsLine = line
        val cb = onStateChanged
        mainHandler.post {
            if (!isEmbeddedDockSession && (!hasRenderedFirstFrame.get() || streamDisconnectedOverlay.get() || secureDesktopBlockedOverlay.get())) {
                streamWaitBanner?.let {
                    it.text = if (hostName.isNotEmpty()) "[$hostName] $line" else line
                    if (it.visibility != View.VISIBLE) it.visibility = View.VISIBLE
                }
                if (::videoView.isInitialized) {
                    videoView.alpha = if (groupPlacementVisualActive) 0.58f else if (streamDisconnectedOverlay.get() || secureDesktopBlockedOverlay.get()) 0.45f else 1.0f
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
            updateMultiPcBorderUi()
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
            quickDeckWrap?.visibility = if (enabled) View.VISIBLE else View.GONE
            updateSurfaceAspectRatio()
            updateQuickDeckButtonsUi()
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
            notifyStateChanged()
        }
    }

    fun dispatchExternalHardwareKey(event: KeyEvent): Boolean {
        if (isEphemeralFlyoutStream) {
            flyoutHasGainedFocus = true
        }
        if (!touchInputEnabled || isSettingsOverlayVisible()) return false
        return dispatchKeyEvent(event)
    }

    internal fun enqueueDeckStateToHost(type: Int, latched: Int, locked: Int, actionId: Int) {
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

    internal fun dispatchV1FallbackDeckAction(actionId: Int) {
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

    internal fun triggerVoiceTypingFromDeck() {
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

    internal fun handleModifierPillTap(bit: Int) {
        val hk = hostKeyForRegistry()
        StreamWindowRegistry.notifyHostStreamFocused(hk)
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

    internal fun handleModifierPillLongPress(bit: Int) {
        val hk = hostKeyForRegistry()
        StreamWindowRegistry.notifyHostStreamFocused(hk)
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

    internal fun triggerDeckAction(actionId: Int) {
        val hk = hostKeyForRegistry()
        StreamWindowRegistry.notifyHostStreamFocused(hk)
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

    internal fun stopDeckScrollRepeat() {
        deckScrollRepeatRunnable?.let { mainHandler.removeCallbacks(it) }
        deckScrollRepeatRunnable = null
    }

    internal fun startDeckScrollRepeat(delta: Int) {
        StreamWindowRegistry.notifyHostStreamFocused(hostKeyForRegistry())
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

    internal fun styleDeckPill(btn: TextView?, baseLabel: String, active: Boolean, locked: Boolean = false) {
        btn ?: return
        btn.text = if (locked) "● $baseLabel" else baseLabel
        btn.background = GradientDrawable().apply {
            setColor(Color.parseColor(if (active) "#FFE2E8F0" else "#FF333B4D"))
            cornerRadius = dp(8).toFloat()
            setStroke(dp(1), Color.parseColor(if (active) "#FFFFFFFF" else "#FF64748B"))
        }
        btn.setTextColor(Color.parseColor(if (active) "#FF0B0E14" else "#FFF8FAFC"))
    }

    internal fun updateQuickDeckButtonsUi() {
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
            if (isEmbeddedInFullSpacePanel) {
                FullSpaceSessionController.onEmbeddedStreamSizeOrAspectChanged(
                    streamUriStr, w, h, aspectRatioLocked, snapSize = true, resetToNative1To1 = true
                )
                return@post
            }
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

    fun isSecureSoftKeyboardContext(): Boolean =
        isEphemeralSecureStream || srcType == "secure" || secureDesktopActiveState.get()

    fun handleProxySoftKeyboardText(text: String) {
        if (text.isEmpty() || !touchInputEnabled || isSettingsOverlayVisible()) return
        val isPureAscii = text.all { it == '\n' || it == '\t' || it.code in 0x20..0x7E }
        val preferKeystream = isSecureSoftKeyboardContext() && isPureAscii
        if (!preferKeystream && (text.length >= 2 || text.any { it.code > 0x7F })) {
            sendAtomicTextToHost(text)
        } else {
            for (i in text.indices) {
                val ch = text[i]
                when (ch) {
                    '\n' -> {
                        sendVkEvent(0x0D, true, false)
                        sendVkEvent(0x0D, false, false)
                    }
                    '\t' -> {
                        sendVkEvent(0x09, true, false)
                        sendVkEvent(0x09, false, false)
                    }
                    else -> enqueueKdi(Desk2XRProtocol.CMD_UNICODE_CHAR, ch.code.toShort(), 0f, 0f)
                }
            }
        }
    }

    fun handleProxySoftKeyboardBackspace() {
        if (isEphemeralFlyoutStream) {
            flyoutHasGainedFocus = true
        }
        if (!touchInputEnabled || isSettingsOverlayVisible()) return
        sendVkEvent(0x08, true, false)
        sendVkEvent(0x08, false, false)
    }

    fun handleProxySoftKeyboardEnter() {
        if (isEphemeralFlyoutStream) {
            flyoutHasGainedFocus = true
        }
        if (!touchInputEnabled || isSettingsOverlayVisible()) return
        sendVkEvent(0x0D, true, false)
        sendVkEvent(0x0D, false, false)
    }

    internal fun hasExternalPhysicalAlphabeticKeyboard(): Boolean {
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

    internal fun shouldAutoSummonNativeSoftKb(): Boolean {
        if (!MonitorControlPrefs.isAutoNativeSoftKbFollowEnabled(hostActivity)) return false
        if (isEmbeddedDockSession || isSettingsOverlayVisible() || isChromeMenuOverlayVisible()) return false
        if (hasExternalPhysicalAlphabeticKeyboard()) return false
        if (PcKeyboardBridge.isRunning && !PcKeyboardBridge.clipboardOnly) return false
        return true
    }

    internal fun cancelPendingPinchEditableFocusCheck() {
        pinchEditableCheckSeq++
        pinchEditableCheckRunnable?.let { mainHandler.removeCallbacks(it) }
        pinchEditableCheckRunnable = null
    }

    internal fun schedulePinchEditableFocusCheck() {
        if (!shouldAutoSummonNativeSoftKb() || hostIp.isEmpty() || token.isEmpty()) return
        val seq = ++pinchEditableCheckSeq
        pinchEditableCheckRunnable?.let { mainHandler.removeCallbacks(it) }
        val r = Runnable {
            pinchEditableCheckRunnable = null
            if (seq != pinchEditableCheckSeq || stopFlag.get() || isFinishing || isDestroyed) return@Runnable
            val ip = hostIp
            val port = hostPort
            val tok = token
            Thread {
                val editable = Desk2XRProtocol.queryHostEditableFocus(ip, port, tok)
                mainHandler.post {
                    if (seq != pinchEditableCheckSeq || stopFlag.get() || isFinishing || isDestroyed) return@post
                    when (editable) {
                        true -> {
                            softKbAutoOpenedByPinch = true
                            openSoftKeyboardFromControl(forceOpen = true, fromPinchAuto = true)
                        }
                        false -> {
                            if (softKbPinnedOpen && softKbAutoOpenedByPinch) {
                                dismissSoftKeyboardFromControl(markUserDismissed = false)
                            }
                        }
                        null -> {
                            // Old host or timeout: leave keyboard state unchanged.
                        }
                    }
                }
            }.apply {
                name = "Desk2XR-EditableCheck"
                isDaemon = true
                start()
            }
        }
        pinchEditableCheckRunnable = r
        mainHandler.postDelayed(r, 70L)
    }

    internal fun updateComposingPreview(text: String) {
        val tv = composingPreviewView ?: return
        if (text.isBlank()) {
            tv.text = ""
            if (tv.visibility != View.GONE) tv.visibility = View.GONE
        } else {
            tv.text = text
            if (tv.visibility != View.VISIBLE) {
                tv.visibility = View.VISIBLE
                tv.bringToFront()
            }
        }
    }

    fun dismissSoftKeyboardFromControl(markUserDismissed: Boolean) {
        mainHandler.post {
            softKbPinnedOpen = false
            softKbRequested = false
            softKbAutoOpenedByPinch = false
            cancelPendingPinchEditableFocusCheck()
            softKbDirectShowRunnable?.let { mainHandler.removeCallbacks(it) }
            softKbDirectShowRunnable = null
            softKbDirectRetryRunnable?.let { mainHandler.removeCallbacks(it) }
            softKbDirectRetryRunnable = null
            updateComposingPreview("")
            if (markUserDismissed) {
                softKbDismissedForCurrentFocus = true
            }
            if (isFullSpacePanel) {
                FullSpaceSessionController.hideImeAnchorPanel()
            }
            if (::imeCatcher.isInitialized) {
                val imm = getSystemService(AppCompatActivity.INPUT_METHOD_SERVICE) as? InputMethodManager
                imm?.hideSoftInputFromWindow(imeCatcher.windowToken, 0)
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    imeCatcher.windowInsetsController?.hide(android.view.WindowInsets.Type.ime())
                }
                imeCatcher.clearFocus()
            }
            if (::videoView.isInitialized) {
                videoView.requestFocus()
            }
        }
    }

    fun openSoftKeyboardFromControl(forceOpen: Boolean = false, fromPinchAuto: Boolean = false) {
        mainHandler.post {
            if (!fromPinchAuto) {
                softKbAutoOpenedByPinch = false
            }
            if (isFullSpacePanel) {
                if (!forceOpen && softKbPinnedOpen && FullSpaceSessionController.isImeAnchorOpenFor(streamUriStr)) {
                    dismissSoftKeyboardFromControl(markUserDismissed = true)
                    return@post
                }
                softKbPinnedOpen = true
                softKbRequested = true
                softKbDismissedForCurrentFocus = false
                if (!FullSpaceSessionController.summonSoftKeyboardForStream(this)) {
                    (hostActivity as? LauncherActivity)?.openProxySoftKeyboardForStream(this)
                }
                return@post
            }
            val alreadyOpen = softKbPinnedOpen && ::imeCatcher.isInitialized && imeCatcher.hasFocus()
            if (!forceOpen && alreadyOpen) {
                dismissSoftKeyboardFromControl(markUserDismissed = true)
                return@post
            }
            softKbPinnedOpen = true
            softKbRequested = true
            softKbDismissedForCurrentFocus = false
            softKbDirectShowRunnable?.let { mainHandler.removeCallbacks(it) }
            softKbDirectRetryRunnable?.let { mainHandler.removeCallbacks(it) }

            if (!::imeCatcher.isInitialized) return@post

            val switchRes = PcKeyboardBridge.ensureNativeVisualImeSelectedWithInfo(hostActivity)
            applySoftKeyboardInputType(
                editText = imeCatcher,
                isSecureContext = isSecureSoftKeyboardContext(),
                setResetting = { isResettingIme = it },
            )
            imeCatcher.requestFocus()
            val delayMs = if (switchRes.switchedNow) 220L else 60L

            val showRun = Runnable {
                if (!softKbPinnedOpen || stopFlag.get() || isFinishing || isDestroyed) return@Runnable
                val imm = getSystemService(AppCompatActivity.INPUT_METHOD_SERVICE) as? InputMethodManager
                val latestRes = if (switchRes.ready) switchRes else PcKeyboardBridge.ensureNativeVisualImeSelectedWithInfo(hostActivity)
                if (!latestRes.ready) {
                    if (!forceOpen) {
                        imm?.showInputMethodPicker()
                    }
                    return@Runnable
                }
                imeCatcher.requestFocus()
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    imeCatcher.windowInsetsController?.show(android.view.WindowInsets.Type.ime())
                }
                @Suppress("DEPRECATION")
                imm?.showSoftInput(imeCatcher, InputMethodManager.SHOW_FORCED)

                val retryRun = Runnable {
                    if (!softKbPinnedOpen || stopFlag.get() || isFinishing || isDestroyed) return@Runnable
                    val immNow = getSystemService(AppCompatActivity.INPUT_METHOD_SERVICE) as? InputMethodManager
                    if (immNow?.isActive(imeCatcher) != true) {
                        imeCatcher.requestFocus()
                        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                            imeCatcher.windowInsetsController?.show(android.view.WindowInsets.Type.ime())
                        }
                        @Suppress("DEPRECATION")
                        immNow?.showSoftInput(imeCatcher, InputMethodManager.SHOW_FORCED)
                    }
                }
                softKbDirectRetryRunnable = retryRun
                mainHandler.postDelayed(retryRun, 180L)
            }
            softKbDirectShowRunnable = showRun
            mainHandler.postDelayed(showRun, delayMs)
        }
    }

    fun isEligibleForKeyboardInput(): Boolean =
        touchInputEnabled && !isFinishing && !isDestroyed && !isSettingsOverlayVisible() &&
            (isEffectiveWindowFocused || isCrossStreamSelected)

    fun pushWindowFocusState(forceUnfocused: Boolean = false, skipHostUnfocusPacket: Boolean = false) {
        if (forceUnfocused) {
            isCrossStreamSelected = false
        }
        val effectiveFocus = !forceUnfocused && !isFinishing && !isDestroyed &&
            (hasWindowFocus() || isCrossStreamSelected) && !isSettingsOverlayVisible()
        isEffectiveWindowFocused = effectiveFocus && touchInputEnabled
        lastFocusPacketSentUptimeMs = SystemClock.uptimeMillis()
        if (isEffectiveWindowFocused || !skipHostUnfocusPacket) {
            enqueueKdi(Desk2XRProtocol.CMD_WINDOW_FOCUS, if (isEffectiveWindowFocused) 1 else 0, 0f, 0f)
        }
        PcKeyboardBridge.refreshRemoteStreamFocusState()
        val hostKey = hostKeyForRegistry()
        if (isEffectiveWindowFocused || !StreamWindowRegistry.hasFocusedStreamForHost(hostKey)) {
            BtKeyboardGrabBridge.updateStreamFocus(
                context = hostActivity,
                hostKey = hostKey,
                hostIp = hostIp,
                hostPort = hostPort,
                token = token,
                focused = isEffectiveWindowFocused,
            )
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            syncLocalPointerCaptureState()
            updateMultiPcBorderUi()
        } else {
            mainHandler.post {
                syncLocalPointerCaptureState()
                updateMultiPcBorderUi()
            }
        }
    }

    internal fun adoptRemoteForegroundFocus() {
        if (isFinishing || isDestroyed || !touchInputEnabled || isSettingsOverlayVisible()) return
        isCrossStreamSelected = true
        isEffectiveWindowFocused = true
        lastFocusPacketSentUptimeMs = SystemClock.uptimeMillis()
        // Send focus=1 to the Windows Host BEFORE notifying sibling streams so
        // anyVideoStreamFocused swaps atomically without dipping to false.
        enqueueKdi(Desk2XRProtocol.CMD_WINDOW_FOCUS, 1, 0f, 0f)
        StreamWindowRegistry.notifyStreamWindowInteracted(this, streamUriStr, fromRemoteOs = true)
        StreamWindowRegistry.notifyHostStreamFocused(hostKeyForRegistry())
        PcKeyboardBridge.refreshRemoteStreamFocusState()
        BtKeyboardGrabBridge.updateStreamFocus(
            context = hostActivity,
            hostKey = hostKeyForRegistry(),
            hostIp = hostIp,
            hostPort = hostPort,
            token = token,
            focused = true,
        )
        if (Looper.myLooper() == Looper.getMainLooper()) {
            syncLocalPointerCaptureState()
            updateMultiPcBorderUi()
        } else {
            mainHandler.post {
                syncLocalPointerCaptureState()
                updateMultiPcBorderUi()
            }
        }
    }

    internal fun markThisStreamInteracted(switchLauncherTab: Boolean = true) {
        if (isFinishing || isDestroyed) return
        if (isEmbeddedDockSession) {
            if (!touchInputEnabled) return
            val alreadyActive = isCrossStreamSelected && isEffectiveWindowFocused && StreamWindowRegistry.isEmbeddedShellKeyboardActive
            isCrossStreamSelected = true
            StreamWindowRegistry.setEmbeddedShellKeyboardFocused(this, true)
            if (!alreadyActive) {
                pushWindowFocusState(forceUnfocused = false)
            } else {
                PcKeyboardBridge.refreshRemoteStreamFocusState()
            }
            return
        }
        if (switchLauncherTab) {
            StreamWindowRegistry.notifyHostStreamFocused(hostKeyForRegistry())
        }
        if (isEphemeralFlyoutStream) {
            flyoutHasGainedFocus = true
        }
        if (!touchInputEnabled || isSettingsOverlayVisible()) return
        val alreadyActive = isCrossStreamSelected && isEffectiveWindowFocused
        isCrossStreamSelected = true
        StreamWindowRegistry.notifyStreamWindowInteracted(this, streamUriStr)
        val nowUptime = SystemClock.uptimeMillis()
        val shouldReassertOnHost = (srcType == "window" && (nowUptime - lastFocusPacketSentUptimeMs) >= 250L)
        if (!alreadyActive || shouldReassertOnHost) {
            pushWindowFocusState(forceUnfocused = false)
        } else {
            PcKeyboardBridge.refreshRemoteStreamFocusState()
        }
    }

    fun onHostTopResumed() {
        if (isFullSpacePanel || isFinishing || isDestroyed) return
        markThisStreamInteracted(switchLauncherTab = true)
    }

    internal fun onExplicitUserPointerDown() {
        if (!isEphemeralFlyoutStream && !isEmbeddedDockSession) {
            StreamWindowRegistry.dismissOpenShellFlyoutsOnUserInteraction(
                context = hostActivity,
                exceptUriStr = streamUriStr,
                respectTaskbarTriggerGrace = false,
            )
        }
    }

    fun onHostWindowFocusChanged(hasFocus: Boolean) {
        if (hasFocus) {
            if (isEphemeralFlyoutStream) {
                flyoutHasGainedFocus = true
            }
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
            softKbDismissedForCurrentFocus = false
            releaseLocalWindowHeldInputs(cancelTouchAndMouse = false)
            pushWindowFocusState(forceUnfocused = true)
        }
    }

    internal fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics
    ).toInt()

    internal fun resolveNullPointerIcon(): PointerIcon {
        var ic = cachedNullPointerIcon
        if (ic == null) {
            ic = PointerIcon.getSystemIcon(hostActivity, PointerIcon.TYPE_NULL)
            cachedNullPointerIcon = ic
        }
        return ic
    }

    internal fun shouldHideXrCursor(ev: MotionEvent? = null): Boolean {
        if (!touchInputEnabled || isSettingsOverlayVisible() || isChromeMenuOverlayVisible() || !hasRenderedFirstFrame.get()) return false
        if (isHostCursorLocked && isEffectiveWindowFocused) return true
        if (!preferTouchMode) return true
        if (ev != null) return isHardwareMouseEvent(ev)
        return PcKeyboardBridge.isRunning && PcKeyboardBridge.mouseActive && !PcKeyboardBridge.clipboardOnly
    }

    internal fun refreshSurfacePointerIcon(ev: MotionEvent? = null) {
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
    internal fun buildUi() {
        if (!isFullSpacePanel && !isEmbeddedDockSession && Build.VERSION.SDK_INT >= 26) {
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
            } else if (isEmbeddedDockSession) {
                setBackgroundColor(Color.TRANSPARENT)
            } else {
                setBackgroundColor(Color.BLACK)
            }
            if (Build.VERSION.SDK_INT >= 26) {
                defaultFocusHighlightEnabled = false
            }
        }

        if (isFullSpacePanel || isEmbeddedDockSession) {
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
                        currentSurface = resolveActiveDecodeSurface()
                        if (externalVideoSurface == null) {
                            applyTargetSurfaceFrameRate(surf)
                        }
                        surfaceReady = true
                        surfaceEverCreated = true
                        if (netThread == null && !stopFlag.get()) {
                            startStreamLoop()
                        }
                    }

                    override fun onSurfaceTextureSizeChanged(st: SurfaceTexture, width: Int, height: Int) {
                        currentSurface?.let { applyTargetSurfaceFrameRate(it) }
                    }

                    override fun onSurfaceTextureDestroyed(st: SurfaceTexture): Boolean {
                        surfaceReady = false
                        if (externalVideoSurface == null) {
                            currentSurface = null
                            releaseCodec()
                        } else {
                            currentSurface = resolveActiveDecodeSurface()
                        }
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
        val holdRing = PinchHoldRingView(hostActivity).apply {
            layoutParams = FrameLayout.LayoutParams(dp(44), dp(44), Gravity.TOP or Gravity.START)
        }
        pinchHoldRingView = holdRing
        rootFrame.addView(holdRing)

        val waitBanner = TextView(hostActivity).apply {
            text = "${if (hostName.isNotEmpty()) "[$hostName] " else ""}${AppI18n.s(hostActivity).streamConnecting}"
            textSize = if (isEmbeddedDockSession) 11.5f else 13.5f
            setTextColor(Color.parseColor("#E2E8F0"))
            gravity = Gravity.CENTER
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#D914161C"))
                cornerRadius = dp(12).toFloat()
                setStroke(dp(1), Color.parseColor("#334155"))
            }
            setPadding(dp(if (isEmbeddedDockSession) 10 else 18), dp(if (isEmbeddedDockSession) 4 else 10), dp(if (isEmbeddedDockSession) 10 else 18), dp(if (isEmbeddedDockSession) 4 else 10))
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
            visibility = if (isEmbeddedDockSession || isEphemeralFlyoutStream || srcType == "window") View.GONE else View.VISIBLE
        }
        streamWaitBanner = waitBanner
        rootFrame.addView(waitBanner)
        if (isEphemeralFlyoutStream || srcType == "window") {
            val bannerDelayMs = if (isEphemeralFlyoutStream) 420L else AutoPopFilterPolicy.STREAM_WAIT_BANNER_DELAY_MS
            mainHandler.postDelayed({
                if (!stopFlag.get() && !isFinishing && !isDestroyed && !hasRenderedFirstFrame.get()) {
                    streamWaitBanner?.visibility = View.VISIBLE
                }
            }, bannerDelayMs)
        }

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
            layoutParams = FrameLayout.LayoutParams(dp(200), dp(36), Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL)
            alpha = 0.01f
            setBackgroundColor(Color.TRANSPARENT)
            setTextColor(Color.TRANSPARENT)
            isCursorVisible = false
            highlightColor = Color.TRANSPARENT
            isClickable = false
            isLongClickable = false
            if (Build.VERSION.SDK_INT >= 26) {
                importantForAutofill = View.IMPORTANT_FOR_AUTOFILL_NO
                defaultFocusHighlightEnabled = false
            }
            inputType = InputType.TYPE_CLASS_TEXT
            imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI or EditorInfo.IME_ACTION_NONE
            isFocusable = true
            isFocusableInTouchMode = true
            isResettingIme = true
            setText(" ")
            setSelection(1)
            isResettingIme = false
            setOnKeyListener { _, keyCode, event ->
                if (event.action == KeyEvent.ACTION_DOWN && keyCode == KeyEvent.KEYCODE_ENTER) {
                    updateComposingPreview("")
                    sendVkEvent(0x0D, true, false)
                    sendVkEvent(0x0D, false, false)
                    return@setOnKeyListener true
                }
                false
            }
            setOnEditorActionListener { _, actionId, event ->
                val isSubmitAction = actionId == EditorInfo.IME_ACTION_DONE ||
                    actionId == EditorInfo.IME_ACTION_GO ||
                    actionId == EditorInfo.IME_ACTION_SEND ||
                    actionId == EditorInfo.IME_ACTION_NEXT ||
                    actionId == EditorInfo.IME_ACTION_UNSPECIFIED
                if (!isSubmitAction) return@setOnEditorActionListener false
                if (event == null || event.action == KeyEvent.ACTION_DOWN) {
                    updateComposingPreview("")
                    sendVkEvent(0x0D, true, false)
                    sendVkEvent(0x0D, false, false)
                }
                true
            }
            addTextChangedListener(object : TextWatcher {
                override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
                override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {}
                override fun afterTextChanged(s: Editable?) {
                    if (isResettingIme || s == null) return
                    processSentinelImeEditable(
                        s = s,
                        editText = this@apply,
                        setResetting = { isResettingIme = it },
                        onBackspace = {
                            sendVkEvent(0x08, true, false)
                            sendVkEvent(0x08, false, false)
                        },
                        onCommitText = { committed ->
                            handleProxySoftKeyboardText(committed)
                        },
                        onComposingChanged = { comp ->
                            updateComposingPreview(if (isSecureSoftKeyboardContext()) "" else comp)
                        },
                    )
                }
            })
        }
        rootFrame.addView(imeCatcher)

        val compPreview = TextView(hostActivity).apply {
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL
            ).apply {
                bottomMargin = dp(18)
                leftMargin = dp(24)
                rightMargin = dp(24)
            }
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#E6141923"))
                cornerRadius = dp(18).toFloat()
                setStroke(dp(1), Color.parseColor("#6638BDF8"))
            }
            setPadding(dp(16), dp(8), dp(16), dp(8))
            setTextColor(Color.parseColor("#FFF8FAFC"))
            textSize = 16f
            maxLines = 2
            isClickable = false
            isFocusable = false
            isFocusableInTouchMode = false
            visibility = View.GONE
        }
        composingPreviewView = compPreview
        rootFrame.addView(compPreview)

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
            visibility = if (quickDeckEnabled) View.VISIBLE else View.GONE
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
            makeDeckPill(sUi.quickDeckLockBtn) { triggerRemoteLockFromControl() },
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

    internal fun deckBarHeightForWidth(winW: Int): Int {
        if (!quickDeckEnabled) return 0
        val refW = if (winW > 0) winW else dp(960)
        return (refW * 0.085f).toInt().coerceIn(dp(64), dp(144))
    }

    internal fun effectiveWindowDims(videoW: Int, videoH: Int, refWinW: Int = 0): Pair<Int, Int> {
        if (videoW <= 0 || videoH <= 0) return videoW to videoH
        if (!quickDeckEnabled) return videoW to videoH
        val wRef = when {
            refWinW > 0 -> refWinW
            ::rootFrame.isInitialized && rootFrame.width > 0 -> rootFrame.width
            else -> computeHsmTargetBounds(videoW, videoH).first
        }
        val deckH = deckBarHeightForWidth(wRef)
        val extraUnits = (deckH.toFloat() * videoW.toFloat() / wRef.toFloat()).toInt().coerceAtLeast(1)
        return videoW to (videoH + extraUnits)
    }

    internal fun applyQuickDeckSizing(winW: Int, deckH: Int, targetW: Int, targetH: Int) {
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

    internal fun updateSurfaceAspectRatio() {
        if (isEmbeddedDockSession) {
            val lp = videoView.layoutParams as FrameLayout.LayoutParams
            if (lp.width != FrameLayout.LayoutParams.MATCH_PARENT ||
                lp.height != FrameLayout.LayoutParams.MATCH_PARENT ||
                lp.gravity != Gravity.FILL) {
                lp.width = FrameLayout.LayoutParams.MATCH_PARENT
                lp.height = FrameLayout.LayoutParams.MATCH_PARENT
                lp.gravity = Gravity.FILL
                lp.topMargin = 0
                videoView.layoutParams = lp
            }
            return
        }
        val pw = rootFrame.width
        val ph = rootFrame.height
        if (pw <= 0 || ph <= 0 || codecWidth <= 0 || codecHeight <= 0) return
        val innerW = (pw - rootFrame.paddingLeft - rootFrame.paddingRight).coerceAtLeast(1)
        val innerH = (ph - rootFrame.paddingTop - rootFrame.paddingBottom).coerceAtLeast(1)
        val deckH = if (quickDeckEnabled) deckBarHeightForWidth(pw) else 0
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

    internal fun applyTargetSurfaceFrameRate(surf: Surface?) {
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
        surfaceEverCreated = true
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

    internal fun requestXrSpatialPixelSize(rawW: Int, rawH: Int) {
        if (rawW <= 0 || rawH <= 0) return
        if (isEmbeddedDockSession) return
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

    internal fun computeHsmTargetBounds(rawW: Int, rawH: Int): Pair<Int, Int> {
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

    internal fun isXrExtensionResultError(resObj: Any?): Boolean {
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

    internal fun isXrExtensionResultNotVisible(resObj: Any?): Boolean {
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

    internal fun sendXrHsmAspectConfig(
        ratioOrZero: Float,
        useExtendedWidthRange: Boolean = true,
        pinnedWidthPx: Int = 0,
        onComplete: ((Any?) -> Unit)? = null,
    ) {
        if (isEmbeddedInFullSpacePanel || isEmbeddedDockSession) {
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

    internal fun applyXrPreferredAspectRatio(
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

    internal fun computeProportionalAppWindowRequest(viewW: Int, videoAreaH: Int): Pair<Int, Int> {
        val maxW = 2560.0
        val maxH = maxOf(1600, initSrcH, codecHeight).coerceAtMost(2160).toDouble()
        var w = viewW.coerceAtLeast(160).toDouble()
        var h = videoAreaH.coerceAtLeast(160).toDouble()
        if (w > maxW || h > maxH) {
            val down = minOf(maxW / w, maxH / h)
            w *= down
            h *= down
        }
        val minW = 360.0
        val minH = 240.0
        if (w < minW || h < minH) {
            val up = maxOf(minW / w, minH / h)
            if (w * up <= maxW && h * up <= maxH) {
                w *= up
                h *= up
            }
        }
        val reqW = (Math.round(w).toInt().coerceIn(320, 3840) + 1) and 1.inv()
        val reqH = (Math.round(h).toInt().coerceIn(240, 2160) + 1) and 1.inv()
        return reqW to reqH
    }

    internal fun onFullSpaceUserResizeStart() {
        fullSpaceUserResizeInProgress = true
        pendingFullSpaceResizeW = 0
        pendingFullSpaceResizeH = 0
        suppressAspectAdaptUntilMs = 0L
        mainHandler.removeCallbacks(aspectAdaptRunnable)
    }

    internal fun onFullSpaceUserResizeEnd(targetPxW: Int, targetPxH: Int, aspectLockedNow: Boolean) {
        fullSpaceUserResizeInProgress = false
        suppressAspectAdaptUntilMs = 0L
        if (aspectLockedNow || aspectRatioLocked) return
        if (targetPxW >= 320 && targetPxH >= 240) {
            pendingFullSpaceResizeW = targetPxW
            pendingFullSpaceResizeH = targetPxH
        }
        val isVirtMon = (srcType == "monitor" && srcId.startsWith("VIRTUAL"))
        val isAppWin = (srcType == "window" && windowResizableHint)
        if (!isVirtMon && !isAppWin) return
        if (codecWidth <= 0 || codecHeight <= 0) {
            pendingUserResizeAfterFirstFrame = true
            return
        }
        mainHandler.removeCallbacks(aspectAdaptRunnable)
        mainHandler.postDelayed(aspectAdaptRunnable, if (isAppWin) 90L else 180L)
    }

    internal fun scheduleAspectAdaptIfNeeded(nw: Int, nh: Int) {
        if (aspectRatioLocked) return
        if (fullSpaceUserResizeInProgress) return
        val isVirtMon = (srcType == "monitor" && srcId.startsWith("VIRTUAL"))
        val isAppWin = (srcType == "window" && windowResizableHint)
        if (!isVirtMon && !isAppWin) return
        if (nw < 320 || nh < 240 || codecWidth <= 0 || codecHeight <= 0) return
        if (SystemClock.uptimeMillis() < suppressAspectAdaptUntilMs) return
        val deckH = deckBarHeightForWidth(nw)
        val vidH = (nh - deckH).coerceAtLeast(160)
        if (isAppWin) {
            val (reqWinW, reqWinH) = computeProportionalAppWindowRequest(nw, vidH)
            val winRatio = nw.toDouble() / vidH.toDouble()
            val vidRatio = codecWidth.toDouble() / codecHeight.toDouble()
            val ratioChanged = abs(ln(winRatio / vidRatio)) >= 0.02
            val sizeChanged = abs(reqWinW - codecWidth) >= 24 || abs(reqWinH - codecHeight) >= 24
            if (!ratioChanged && !sizeChanged) return
            lastUserDragW = nw
            lastUserDragH = nh
            mainHandler.removeCallbacks(aspectAdaptRunnable)
            mainHandler.postDelayed(aspectAdaptRunnable, 260L)
            return
        }
        val winRatio = nw.toFloat() / vidH.toFloat()
        val vidRatio = codecWidth.toFloat() / codecHeight.toFloat()
        if (abs(ln((winRatio / vidRatio).toDouble())) < 0.075) return
        lastUserDragW = nw
        lastUserDragH = nh
        mainHandler.removeCallbacks(aspectAdaptRunnable)
        mainHandler.postDelayed(aspectAdaptRunnable, 480L)
    }

    internal fun performDebouncedAspectAdapt() {
        if (stopFlag.get() || aspectRatioLocked) return
        if (fullSpaceUserResizeInProgress) return
        val isVirtMon = (srcType == "monitor" && srcId.startsWith("VIRTUAL"))
        val isAppWin = (srcType == "window" && windowResizableHint)
        if (!isVirtMon && !isAppWin) return
        val fallbackW = pendingFullSpaceResizeW
        val fallbackH = pendingFullSpaceResizeH
        pendingFullSpaceResizeW = 0
        pendingFullSpaceResizeH = 0
        val nw = if (rootFrame.width >= 320) rootFrame.width else fallbackW
        val nh = if (rootFrame.height >= 240) rootFrame.height else fallbackH
        if (nw < 320 || nh < 240 || codecWidth <= 0 || codecHeight <= 0) return
        val deckH = deckBarHeightForWidth(nw)
        val vidH = (nh - deckH).coerceAtLeast(160)
        if (hostIp.isEmpty() || token.isEmpty()) return

        if (isAppWin) {
            val (reqWinW, reqWinH) = computeProportionalAppWindowRequest(nw, vidH)
            val winRatio = nw.toDouble() / vidH.toDouble()
            val vidRatio = codecWidth.toDouble() / codecHeight.toDouble()
            val ratioChanged = abs(ln(winRatio / vidRatio)) >= 0.02
            val sizeChanged = abs(reqWinW - codecWidth) >= 24 || abs(reqWinH - codecHeight) >= 24
            if (!ratioChanged && !sizeChanged) return
            if (!aspectAdaptInFlight.compareAndSet(false, true)) {
                mainHandler.removeCallbacks(aspectAdaptRunnable)
                mainHandler.postDelayed(aspectAdaptRunnable, 160L)
                return
            }
            lastUserDragW = nw
            lastUserDragH = nh
            lastXrInitiatedWindowResizeMs = SystemClock.uptimeMillis()
            pendingSnapToUserArea = false

            android.util.Log.i("Desk2XR", "[AppResize] send [$srcId] panel=${nw}x${nh} vid=${nw}x${vidH} codec=${codecWidth}x${codecHeight} req=${reqWinW}x${reqWinH}")
            Thread {
                try {
                    val res = Desk2XRProtocol.resizeAppWindow(hostIp, hostPort, token, srcId, reqWinW, reqWinH)
                    android.util.Log.i("Desk2XR", "[AppResize] resp [$srcId] applied=${res.appliedWidth}x${res.appliedHeight} changed=${res.changed} resizable=${res.resizable}")
                    mainHandler.post {
                        if (stopFlag.get()) return@post
                        lastXrInitiatedWindowResizeMs = SystemClock.uptimeMillis()
                        if (!res.resizable) {
                            windowResizableHint = false
                            if (isEmbeddedInFullSpacePanel) {
                                FullSpaceSessionController.onEmbeddedStreamSizeOrAspectChanged(
                                    streamUriStr, res.appliedWidth, res.appliedHeight, true, snapSize = true
                                )
                            }
                            return@post
                        }
                        if (fullSpaceUserResizeInProgress) return@post
                        val curNw = rootFrame.width
                        val curNh = rootFrame.height
                        if (curNw >= 320 && curNh >= 240) {
                            val curVidH = (curNh - deckBarHeightForWidth(curNw)).coerceAtLeast(160)
                            val (latestReqW, latestReqH) = computeProportionalAppWindowRequest(curNw, curVidH)
                            if (abs(latestReqW - reqWinW) >= 16 || abs(latestReqH - reqWinH) >= 16) {
                                mainHandler.removeCallbacks(aspectAdaptRunnable)
                                mainHandler.postDelayed(aspectAdaptRunnable, 120L)
                                return@post
                            }
                        }
                        if (res.appliedWidth > 0 && res.appliedHeight > 0) {
                            val reqRatio = reqWinW.toDouble() / reqWinH.toDouble()
                            val appRatio = res.appliedWidth.toDouble() / res.appliedHeight.toDouble()
                            if (abs(ln(reqRatio / appRatio)) > 0.02) {
                                suppressAspectAdaptUntilMs = SystemClock.uptimeMillis() + 1400L
                                if (isEmbeddedInFullSpacePanel) {
                                    FullSpaceSessionController.onEmbeddedStreamSizeOrAspectChanged(
                                        streamUriStr, res.appliedWidth, res.appliedHeight, aspectRatioLocked, snapSize = true
                                    )
                                } else {
                                    applyXrPreferredAspectRatio(res.appliedWidth, res.appliedHeight, aspectRatioLocked, snapNowIfUnlocked = true, snapHsmSize = true)
                                }
                            }
                        }
                    }
                } catch (e: Exception) {
                    android.util.Log.w("Desk2XR", "[AppResize] failed [$srcId]: ${e.message}")
                } finally {
                    aspectAdaptInFlight.set(false)
                }
            }.start()
            return
        }

        val winRatio = nw.toFloat() / vidH.toFloat()
        val vidRatio = codecWidth.toFloat() / codecHeight.toFloat()
        if (abs(ln((winRatio / vidRatio).toDouble())) < 0.075) return
        if (!aspectAdaptInFlight.compareAndSet(false, true)) {
            mainHandler.removeCallbacks(aspectAdaptRunnable)
            mainHandler.postDelayed(aspectAdaptRunnable, 220L)
            return
        }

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


    // Backing-field checks exposed to split extension files
    internal fun isImeCatcherInitialized(): Boolean = ::imeCatcher.isInitialized
    internal fun isRootFrameInitialized(): Boolean = ::rootFrame.isInitialized
    internal fun isVideoViewInitialized(): Boolean = ::videoView.isInitialized
}
