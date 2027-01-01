package com.k_root.desk2xr

import android.app.ActivityManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.media.AudioTrack
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import android.view.Gravity
import android.view.InputDevice
import android.view.MotionEvent
import android.view.PointerIcon
import android.view.View
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import androidx.core.app.ActivityCompat
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import androidx.lifecycle.lifecycleScope
import androidx.xr.arcore.ArDevice
import androidx.xr.arcore.Hand
import androidx.xr.arcore.HandSide
import androidx.xr.arcore.TrackingState
import androidx.xr.runtime.DeviceTrackingMode
import androidx.xr.runtime.HandTrackingMode
import androidx.xr.runtime.Session
import androidx.xr.runtime.SessionConfigureSuccess
import androidx.xr.runtime.SessionCreateSuccess
import androidx.xr.runtime.math.FloatSize2d
import androidx.xr.runtime.math.FloatSize3d
import androidx.xr.runtime.math.IntSize2d
import androidx.xr.runtime.math.Pose
import androidx.xr.runtime.math.Quaternion
import androidx.xr.runtime.math.Ray
import androidx.xr.runtime.math.Vector3
import androidx.xr.scenecore.ActivityPanelEntity
import androidx.xr.scenecore.Entity
import androidx.xr.scenecore.EntityMoveListener
import androidx.xr.scenecore.InputEvent
import androidx.xr.scenecore.InteractableComponent
import androidx.xr.scenecore.MovableComponent
import androidx.xr.scenecore.PanelClippingConfig
import androidx.xr.scenecore.PanelEntity
import androidx.xr.scenecore.PointSourceParams
import androidx.xr.scenecore.ResizableComponent
import androidx.xr.scenecore.ResizeEvent
import androidx.xr.scenecore.Space
import androidx.xr.scenecore.SpatialAudioTrackBuilder
import androidx.xr.scenecore.SpatialCapability
import androidx.xr.scenecore.scene
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import org.json.JSONArray
import org.json.JSONObject
import java.lang.ref.WeakReference
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CopyOnWriteArraySet
import java.util.function.Consumer
import kotlin.math.abs
import kotlin.math.acos
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

data class FullSpaceStreamSpec(
    val uriStr: String,
    val hostKey: String,
    val ip: String,
    val hostId: String,
    val hostName: String,
    val isUsbWired: Boolean,
    val port: Int,
    val token: String,
    val type: String,
    val id: String,
    val label: String,
    val fps: Int,
    val bitrate: Int,
    val codec: String,
    val srcWidth: Int,
    val srcHeight: Int,
    val isPrimary: Boolean,
    val showPlacementOverlay: Boolean = false,
    val overlayMonitorsJson: String? = null,
    val homeWindowWidthPx: Int = 0,
    val homeWindowHeightPx: Int = 0,
    val isResizable: Boolean = true,
)

data class LauncherRecycleSnapshot(
    val currentHost: DiscoveredHost?,
    val lastConnectedIp: String,
    val lastMonitors: List<MonitorItem>,
    val lastSources: SourcesResult?,
    val lastDisplayState: DisplayState?,
    val knownMonitorsByHost: Map<String, List<MonitorItem>>,
)

/**
 * Coordinates Desk2XR's Full Space mode using Jetpack XR SceneCore ActivityPanelEntity windows
 * while keeping Home Space completely untouched (zero Session / attachSpatialScene in Home Space).
 */
object FullSpaceSessionController {
    private const val TAG = "Desk2XR-FullSpace"
    private const val PREF_SPATIAL_AUDIO = "full_space_spatial_audio_enabled"
    private const val PREF_FULL_SPACE_MIDDLE_PINCH_RC = "full_space_middle_pinch_rc_enabled"
    private const val PREF_HAND_PERM_PROMPTED = "hand_tracking_perm_prompted_v1"
    private const val PERM_HEAD_TRACKING = "android.permission.HEAD_TRACKING"
    private const val PERM_HAND_TRACKING = "android.permission.HAND_TRACKING"
    const val REQ_HEAD_TRACKING_FOLLOW = 4409
    const val REQ_HAND_TRACKING_GESTURE = 4410
    const val REQ_PALM_GESTURE_PERMS = 4411
    const val LAUNCHER_TARGET_KEY_PUBLIC = "__launcher__"
    private const val LAUNCHER_TARGET_KEY = LAUNCHER_TARGET_KEY_PUBLIC
    private const val PIXELS_PER_METER = 2550f
    internal const val DEFAULT_FULL_SPACE_SCALE = 2.35f
    internal const val CANONICAL_PANEL_SCALE = 1.85f
    internal const val DEFAULT_VIEW_DISTANCE_M = 1.75f
    internal const val ARC_FRONT_RADIUS_M = 1.85f
    internal const val MONITOR_GAP_M = 0.085f
    internal const val HOST_GROUP_GAP_M = 0.24f
    private const val LAUNCHER_DESK_RADIUS_M = 1.50f
    private const val LAUNCHER_SUMMON_DIST_M = 1.38f
    internal const val BASE_ARC_RADIUS_UNIT = 0.88f
    internal const val MAX_COMFORT_RADIUS_UNIT = 1.65f
    internal const val MONITOR_GAP_UNIT = 0.055f
    internal const val HOST_GROUP_GAP_UNIT = 0.14f
    internal const val MAX_HALF_ARC_RAD = 0.98f // ~56 deg each side (112 deg total forward FOV)
    private const val MIN_PANEL_M_W = 0.28f
    private const val MIN_PANEL_M_H = 0.18f
    private const val MAX_PANEL_M_W = 1.60f
    private const val MAX_PANEL_M_H = 0.938f
    private const val MIN_LOCKED_PANEL_SCALE = 0.45f
    private const val MAX_LOCKED_PANEL_SCALE = 5.50f
    internal const val MIN_PIXEL_DIM = 480
    internal const val MAX_PIXEL_W = 4096
    internal const val MAX_PIXEL_H = 2396
    private const val FOLLOW_TICK_MS = 33L
    private const val FOLLOW_LERP_ALPHA = 0.18f
    private const val HALO_OUTER_M = 0.052f
    private const val GROUP_PLACEMENT_ALPHA = 0.56f
    private const val MOTION_DIM_ALPHA = 0.75f
    private const val HEAD_TURN_MIN_ALPHA = 0.875f
    private const val MOTION_ALPHA_TICK_MS = 25L
    private const val HEAD_TURN_START_DEG_PER_SEC = 55f
    private const val HEAD_TURN_CONTINUE_DEG_PER_SEC = 32f
    private const val HEAD_TURN_OMEGA_TAU_MS = 85f
    private const val HEAD_TURN_ONSET_DELAY_MS = 140L
    private const val HEAD_TURN_MIN_START_ANGLE_DEG = 10f
    private const val HEAD_TURN_FADE_IN_MS = 550L
    private const val HEAD_TURN_FADE_OUT_MS = 950L
    private const val HEAD_TURN_STOP_CONFIRM_MS = 1000L
    private const val STREAM_RESIZE_THROTTLE_MS = 45L
    private const val MAIN_RESIZE_THROTTLE_MS = 90L
    private const val GROUP_TAP_SLOP_M = 0.022f
    private const val GROUP_TAP_MAX_MS = 550L
    private const val ENTRY_WATCHDOG_MS = 4500L
    private const val POSE_WAIT_FALLBACK_MS = 220L
    private const val EXIT_WATCHDOG_MS = 1200L
    private const val RECYCLE_POLL_MS = 35L
    private const val RECYCLE_MAX_POLLS = 18
    private const val RECYCLE_SETTLE_MS = 55L
    private const val HOME_RESTORE_DELAY_MS = 220L
    private const val TOPOLOGY_FETCH_TIMEOUT_MS = 450L

    private class FullSpaceSessionLifecycleOwner(
        private val activity: LauncherActivity,
        private val onResumedAfterPause: (() -> Unit)? = null,
    ) : LifecycleOwner {
        private val registry = LifecycleRegistry(this)
        private var destroyed = false
        private var hasEnteredResumed = false
        private var pausedSinceLastResumed = false
        private val activityObserver = LifecycleEventObserver { _, _ ->
            syncFromActivity()
        }

        override val lifecycle: Lifecycle
            get() = registry

        init {
            syncFromActivity()
            activity.lifecycle.addObserver(activityObserver)
        }

        private fun syncFromActivity() {
            if (destroyed) return
            val target = activity.lifecycle.currentState
            if (target == Lifecycle.State.DESTROYED) {
                destroySession()
                return
            }
            if (hasEnteredResumed && !target.isAtLeast(Lifecycle.State.RESUMED)) {
                pausedSinceLastResumed = true
            }
            if (registry.currentState != target) {
                try {
                    registry.currentState = target
                } catch (_: Throwable) {
                }
            }
            if (target == Lifecycle.State.RESUMED) {
                if (pausedSinceLastResumed) {
                    pausedSinceLastResumed = false
                    onResumedAfterPause?.invoke()
                }
                hasEnteredResumed = true
            }
        }

        fun destroySession() {
            if (destroyed) return
            destroyed = true
            try {
                activity.lifecycle.removeObserver(activityObserver)
            } catch (_: Throwable) {
            }
            try {
                if (registry.currentState.isAtLeast(Lifecycle.State.CREATED)) {
                    registry.currentState = Lifecycle.State.DESTROYED
                }
            } catch (_: Throwable) {
            }
        }
    }

    private data class PanelEntry(
        val spec: FullSpaceStreamSpec,
        val entity: PanelEntity,
        val streamSession: StreamPanelSession,
        val movable: MovableComponent,
        val moveListener: EntityMoveListener,
        val resizable: ResizableComponent,
        val chrome: FullSpaceWindowChrome,
        var currentTopology: List<MonitorItem>,
        var autoArcPose: Pose = Pose.Identity,
        var panelScale: Float = DEFAULT_FULL_SPACE_SCALE,
        var hasCustomPose: Boolean = false,
        var presetRestoredSizeAtUptimeMs: Long = 0L,
        var offViewSinceMs: Long = 0L,
        var lastFpsCapSent: Int = 0,
        val stereoState: WindowStereoState = WindowStereoState(),
    )

    private data class SavedPanelLayout(
        val relPoseNormalized: Pose,
        val sizeMeters: FloatSize2d,
        val scaleFactor: Float = DEFAULT_FULL_SPACE_SCALE,
    )

    private data class FollowState(
        val localOffsetFromHeadYaw: Pose,
    )

    // Moved to FullSpaceGeometry.kt

    private data class GroupPlacementState(
        val hostKey: String,
        var pivotPose: Pose,
        val localOffsets: ConcurrentHashMap<String, Pose> = ConcurrentHashMap(),
        val shieldsByUri: ConcurrentHashMap<String, Pair<PanelEntity, InteractableComponent>> = ConcurrentHashMap(),
    )

    private data class GroupShieldGesture(
        val hostKey: String,
        val uriStr: String,
        val downUptimeMs: Long,
        val downOrigin: Vector3,
        val downDir: Vector3,
        val downAnchorWorld: Vector3,
        val downPivot: Pose,
        val grabDistM: Float,
        var exceededSlop: Boolean = false,
    )

    private data class GroupSurfaceGesture(
        val hostKey: String,
        val uriStr: String,
        val downUptimeMs: Long,
        val downX: Float,
        val downY: Float,
        var exceededSlop: Boolean = false,
    )

    private val mainHandler = Handler(Looper.getMainLooper())
    private val listeners = CopyOnWriteArraySet<(Boolean) -> Unit>()
    private val panels = ConcurrentHashMap<String, PanelEntry>()
    private val followedTargets = ConcurrentHashMap<String, FollowState>()
    private val savedCustomLayouts = ConcurrentHashMap<String, SavedPanelLayout>()
    private val savedTabFullSpaceWorkspaces = ConcurrentHashMap<String, FullSpaceTabWorkspaceSnapshot>()

    data class FullSpaceTabPanelSnapshot(
        val type: String,
        val id: String,
        val pose: Pose,
        val sizeMeters: FloatSize2d,
        val scale: Float,
    )

    data class FullSpaceTabWorkspaceSnapshot(
        val panels: List<FullSpaceTabPanelSnapshot>,
    )
    private val savedHomeBoundsByUri = ConcurrentHashMap<String, Pair<Int, Int>>()
    private val groupPlacements = ConcurrentHashMap<String, GroupPlacementState>()
    private val activeConfigIdByHost = ConcurrentHashMap<String, String>()

    @Volatile
    private var activeGroupShieldGesture: GroupShieldGesture? = null

    @Volatile
    private var activeGroupSurfaceGesture: GroupSurfaceGesture? = null

    @Volatile
    private var suppressAutoWindowFocusUntilUptimeMs: Long = 0L

    @Volatile
    var suppressAutoOpenAfterFullSpaceExit: Boolean = false

    @Volatile
    private var panelDepthTestDisabled: Boolean = false

    @Volatile
    private var lastGroupMoveDiag: String = "none"

    @Volatile
    private var focusNoMoveDiag: String = "none"

    @Volatile
    private var overlapAlphaDiag: String = "none"

    @Volatile
    private var viewerRelPresetDiag: String = "none"

    private val activeManipulationTokens = HashSet<String>()

    @Volatile
    private var lastManipulationHeartbeatUptimeMs: Long = 0L

    @Volatile
    private var activePanelManipulationCount: Int = 0

    private val headTurnAlphaTracker = HeadTurnMotionAlphaTracker(
        startDegPerSec = HEAD_TURN_START_DEG_PER_SEC,
        continueDegPerSec = HEAD_TURN_CONTINUE_DEG_PER_SEC,
        minAlpha = HEAD_TURN_MIN_ALPHA,
        omegaSmoothTauMs = HEAD_TURN_OMEGA_TAU_MS,
        onsetDelayMs = HEAD_TURN_ONSET_DELAY_MS,
        minStartAngleDeg = HEAD_TURN_MIN_START_ANGLE_DEG,
        fadeInDurationMs = HEAD_TURN_FADE_IN_MS,
        fadeOutDurationMs = HEAD_TURN_FADE_OUT_MS,
        stopConfirmMs = HEAD_TURN_STOP_CONFIRM_MS,
    )

    @Volatile
    private var headTurnAlphaDiag: String = "none"

    @Volatile
    private var currentSceneMotionAlpha: Float = 1.0f

    private val lastAppliedEntityAlpha = ConcurrentHashMap<String, Float>()

    @Volatile
    private var appContextRef: Context? = null

    @Volatile
    private var spatialAudioEnabledCache: Boolean? = null

    private val soundFeedback = FullSpaceSoundFeedback()

    internal fun playWindowGrabSound(entity: Entity?) {
        if (!isFullSpaceActive) return
        soundFeedback.playGrab(xrSession, entity)
    }

    internal fun playWindowReleaseSound(entity: Entity?) {
        if (!isFullSpaceActive) return
        soundFeedback.playRelease(xrSession, entity)
    }

    private val focusOrderKeys = ArrayList<String>()

    @Volatile
    private var lastPointerOriginAct: Vector3? = null

    @Volatile
    private var lastPointerOriginUptimeMs: Long = 0L

    @Volatile
    private var lastPointerDirAct: Vector3? = null

    @Volatile
    private var lastPointerDirUptimeMs: Long = 0L

    @Volatile
    private var isForwardingSpatialInput: Boolean = false

    @Volatile
    private var proxyFocusSuppressKey: String? = null

    @Volatile
    private var proxyFocusSuppressUntilMs: Long = 0L

    @Volatile
    private var lastHaloProxyDiag: String = "none"

    @Volatile
    private var headPoseWaitRetries: Int = 0

    private var headPoseWaitScheduledRunnable: Runnable? = null

    @Volatile
    private var savedLauncherCustomPoseNormalized: Pose? = null

    @Volatile
    private var savedLauncherCustomScale: Float? = null

    @Volatile
    private var launcherRef: WeakReference<LauncherActivity>? = null

    @Volatile
    private var xrSession: Session? = null

    private var sessionLifecycleOwner: FullSpaceSessionLifecycleOwner? = null

    @Volatile
    private var arDevice: ArDevice? = null
    @Volatile
    private var cachedDeviceOptics: VrDeviceOptics? = null
    private var pcvrPromptEntity: PanelEntity? = null
    private var perfMonitorPanelEntity: PanelEntity? = null
    private var reopenPerfMonitorOnHomeExit: Boolean = false
    private var pcvrHomePromptDialog: AlertDialog? = null
    private var pcvrPromptHostKey: String = ""
    private var pcvrPromptOnDismissed: ((String) -> Unit)? = null
    private val hostOpacityByKey = ConcurrentHashMap<String, Float>()
    private val hiddenHostKeys = ConcurrentHashMap.newKeySet<String>()
    private val zeroedOpacityHostKeys = ConcurrentHashMap.newKeySet<String>()
    @Volatile
    private var vrOpacityZeroedBySlider: Boolean = false
    @Volatile
    private var pcvrPendingStartRunnable: Runnable? = null
    private var pcvrFocusLoopRunnable: Runnable? = null
    private var pcvrLast2dActiveUptimeMs: Long = 0L
    private var pcvrLastVrFocusedState: Boolean = true
    private var pcvrVrTextMode: Boolean = false
    private var vrTextInputPanelEntity: PanelEntity? = null
    @Volatile
    private var vrTextInputActiveFocus: Boolean = false
    private var vrTextInputEditRef: WeakReference<android.widget.EditText>? = null
    private var vrTextInputStatusRef: WeakReference<TextView>? = null
    @Volatile
    private var vrTextHudActive: Boolean = false
    private val vrTextHudBuffer = VrTextHudBuffer(maxChars = 512)
    private var vrTextHudController: FullSpaceVrTextHudController? = null
    private var vrTextHudTickRunnable: Runnable? = null
    private val vrTextSendExecutor = java.util.concurrent.Executors.newSingleThreadExecutor { r ->
        Thread(r, "Desk2XR-VrTextSend").apply { isDaemon = true }
    }
    private var pcvrVrHostKey: String = ""

    internal fun isVrTextModeOverlayOpen(): Boolean = (vrTextInputPanelEntity != null || vrTextHudActive)
    internal fun isVrTextHudActive(): Boolean =
        (FullSpaceVrSurfaceController.isActive() && pcvrVrTextMode && vrTextHudActive)
    internal fun isVrTextInputFocused(): Boolean =
        (vrTextInputPanelEntity != null && vrTextInputActiveFocus && (vrTextInputEditRef?.get()?.hasFocus() == true))
    private var pcvrAutoEnabledHostMicKey: String = ""
    private var pcvrAppAudioMutedEndpoint: ControlCenterHostItem? = null

    private fun pushVrAppAudioMutedAsync(ip: String, port: Int, token: String, muted: Boolean) {
        if (ip.isEmpty() || port <= 0 || token.isEmpty()) return
        Thread({
            runCatching {
                Desk2XRProtocol.setHostVrConfig(
                    ip = ip,
                    port = port,
                    token = token,
                    appAudioMuted = muted,
                )
            }
        }, "Desk2XR-VrAppMute").apply {
            isDaemon = true
            start()
        }
    }
    private var pcvrVrHostIp: String = ""
    private var pcvrVrHostPort: Int = 0
    private var pcvrVrAuthToken: String = ""
    private var pcvrVrHostName: String = ""
    @Volatile
    private var pcvrSurfaceHovered: Boolean = false
    @Volatile
    private var last2dPanelHoverUptimeMs: Long = 0L
    private val pcvrHiddenPanelUris = LinkedHashSet<String>()
    private var pcvrHidLauncherPanel = false
    private var pcvrPanelsVisibleInVr = true
    private val stashedMonitorUris = LinkedHashSet<String>()
    private val batchStashedHostKeys = LinkedHashSet<String>()
    private var stashedLauncherWasVisible = false
    private var monitorsStashed = false

    @Volatile
    private var latestLeftHandState: androidx.xr.arcore.Hand.State? = null

    @Volatile
    private var latestRightHandState: androidx.xr.arcore.Hand.State? = null

    @Volatile
    private var headTrackingConfigured = false

    @Volatile
    private var headConfigureInFlight = false

    @Volatile
    private var handTrackingConfigured = false

    @Volatile
    private var handConfigureInFlight = false

    @Volatile
    private var lastAnyHandTrackingSampleUptimeMs: Long = 0L

    @Volatile
    private var handTrackerReconfigureCount: Int = 0

    @Volatile
    private var lastHandTrackerReconfigureUptimeMs: Long = 0L

    @Volatile
    private var handTrackerReconfigureReason: String = "none"

    private var resumeReconfigureRunnable: Runnable? = null

    private var leftHandJob: Job? = null
    private var rightHandJob: Job? = null
    private val leftHandDetector = FullSpaceHandGestureDetector()
    private val rightHandDetector = FullSpaceHandGestureDetector()
    private val palmGestureDetector = FullSpacePalmGestureDetector()
    private var palmHudController: FullSpacePalmHudController? = null
    private var vrStickGuideController: FullSpaceVrStickGuideController? = null
    private var vrStatusToastController: FullSpaceVrStatusToastController? = null
    private var vrStatusToastTickRunnable: Runnable? = null
    private var focusFrameController: FullSpaceFocusFrameController? = null
    @Volatile
    private var focusFrameAnimatingTargetUri: String = ""
    private val panelUserFocusUptimeMs = ConcurrentHashMap<String, Long>()

    @Volatile
    private var activeHandHoveredSession: WeakReference<StreamPanelSession>? = null

    @Volatile
    private var middlePinchRcEnabledCached = true

    @Volatile
    private var palmGestureEnabledCached = true

    @Volatile
    private var palmHandModeCached = MonitorControlPrefs.PALM_HAND_AUTO

    @Volatile
    private var palmBarLayoutCached: PalmBarLayout = PalmBarLayout.DEFAULT

    @Volatile
    private var pendingEnableMiddlePinchOnPermResult = false

    @Volatile
    private var pendingEnablePalmGestureOnPermResult = false

    @Volatile
    private var loggedPalmNormalSanity = false

    private var lastPalmStateLogged = FullSpacePalmGestureDetector.PalmState.IDLE

    @Volatile
    private var pendingFollowTargetKey: String? = null

    @Volatile
    private var spatialCapsListener: Consumer<Set<SpatialCapability>>? = null

    @Volatile
    var isFullSpaceActive: Boolean = false
        private set

    @Volatile
    private var pendingFullSpaceEntryRequest = false

    @Volatile
    private var pendingFullSpaceInitialBatch = false

    @Volatile
    private var launcherInitialPlacementDone = false

    @Volatile
    private var pendingMoveToFullSpaceSpecs: List<FullSpaceStreamSpec> = emptyList()

    @Volatile
    private var pendingMoveToFullSpaceTopology: Map<String, List<MonitorItem>> = emptyMap()

    @Volatile
    private var pendingReturnToHomeSpecs: List<FullSpaceStreamSpec> = emptyList()

    @Volatile
    private var recyclingToHomeSpace = false

    @Volatile
    private var recycledLauncherSnapshot: LauncherRecycleSnapshot? = null

    @Volatile
    private var pendingHomeRestoreAfterRecycle: List<FullSpaceStreamSpec> = emptyList()

    private var launcherMovable: MovableComponent? = null
    private var launcherMoveListener: EntityMoveListener? = null
    private var launcherResizable: ResizableComponent? = null
    private var launcherChrome: FullSpaceWindowChrome? = null
    private var launcherChromeAttached = false
    private var userRequestedHomeSpace = false

    @Volatile
    private var lastRecommendedPose: Pose? = null

    @Volatile
    private var lastRecommendedScale: Float? = null

    @Volatile
    private var workspaceAnchorPose: Pose? = null

    @Volatile
    private var workspaceViewerRefPose: Pose? = null

    @Volatile
    private var workspaceScale: Float = DEFAULT_FULL_SPACE_SCALE

    @Volatile
    private var sessionInitInFlight = false

    private val xrExtensionsPresent: Boolean by lazy {
        runCatching { Class.forName("com.android.extensions.xr.XrExtensions") }.isSuccess
    }

    private val entryWatchdogRunnable = Runnable {
        if (!isFullSpaceActive && pendingFullSpaceEntryRequest) {
            Log.w(TAG, "Full Space entry timed out after ${ENTRY_WATCHDOG_MS}ms; restoring Home Space")
            pendingFullSpaceEntryRequest = false
            pendingFullSpaceInitialBatch = false
            val hadPendingVr = (pcvrPendingStartRunnable != null)
            pcvrPendingStartRunnable?.let { mainHandler.removeCallbacks(it) }
            pcvrPendingStartRunnable = null
            val toRestore = pendingMoveToFullSpaceSpecs
            pendingMoveToFullSpaceSpecs = emptyList()
            pendingMoveToFullSpaceTopology = emptyMap()
            teardownSessionOnly()
            restoreHomeSpaceStreamsIfAny(toRestore)
            notifySpaceListeners(false)
            if (hadPendingVr) {
                launcherRef?.get()?.let { act ->
                    val ja = AppI18n.resolvedCode(act).startsWith("ja")
                    Toast.makeText(
                        act,
                        if (ja) "Full Space への切り替えがタイムアウトしました。もう一度お試しください。" else "Full Space switch timed out. Please try again.",
                        Toast.LENGTH_SHORT,
                    ).show()
                }
            }
        }
    }

    private val poseWaitFallbackRunnable = Runnable {
        val session = xrSession ?: return@Runnable
        if (!isFullSpaceActive) return@Runnable
        Log.i(TAG, "Pose wait fallback fired; completing Full Space layout (scale=$workspaceScale)")
        completePendingFullSpaceSpawnAndLayout(session)
    }

    private val exitWatchdogRunnable = Runnable {
        if (xrSession != null && userRequestedHomeSpace) {
            Log.w(TAG, "Home Space transition watchdog fired; finalizing clean task recycle (all monitors closed)")
            pendingReturnToHomeSpecs = emptyList()
            suppressAutoOpenAfterFullSpaceExit = true
            val shouldReopenPerf = (perfMonitorPanelEntity != null) || reopenPerfMonitorOnHomeExit
            finalizeExitToCleanHomeSpace(emptyList())
            if (shouldReopenPerf) {
                reopenPerfMonitorOnHomeExit = false
                appContextRef?.let { ctx ->
                    mainHandler.postDelayed({ AuraPerfWindowManager.openInHomeSpace(ctx) }, 450L)
                }
            }
        }
    }

    private val followTickRunnable = object : Runnable {
        override fun run() {
            if (!isFullSpaceActive || followedTargets.isEmpty()) return
            val session = xrSession ?: return
            val headPose = queryHeadYawPitchPoseInActivitySpace(session)
            if (headPose != null) {
                for ((key, state) in followedTargets.entries) {
                    val entity: PanelEntity = if (key == LAUNCHER_TARGET_KEY) {
                        activeLauncherPanelEntity(session)
                    } else {
                        panels[key]?.entity ?: continue
                    }
                    try {
                        if (!entity.isEnabled()) continue
                        val targetPose = headPose.compose(state.localOffsetFromHeadYaw)
                        val curPose = entity.getPose(Space.ACTIVITY)
                        val nextPos = lerpVec(curPose.translation, targetPose.translation, FOLLOW_LERP_ALPHA)
                        val nextRot = slerpQuat(curPose.rotation, targetPose.rotation, FOLLOW_LERP_ALPHA)
                        entity.setPose(Pose(nextPos, nextRot), Space.ACTIVITY)
                    } catch (_: Throwable) {
                    }
                }
            }
            mainHandler.postDelayed(this, FOLLOW_TICK_MS)
        }
    }

    private val motionAlphaTickRunnable = object : Runnable {
        override fun run() {
            if (!isFullSpaceActive) return
            val session = xrSession ?: return
            val nowMs = SystemClock.uptimeMillis()
            val act = launcherRef?.get()
            val headRot = if (act != null &&
                ContextCompat.checkSelfPermission(act, PERM_HEAD_TRACKING) == PackageManager.PERMISSION_GRANTED
            ) {
                queryLiveHeadPoseInActivitySpace(session)?.rotation
            } else {
                null
            }
            val headAlpha = if (headRot != null) {
                headTurnAlphaTracker.onHeadRotationSample(headRot, nowMs)
            } else {
                headTurnAlphaTracker.stepNoHeadSample(nowMs)
            }
            if (activeManipulationTokens.isNotEmpty() && nowMs - lastManipulationHeartbeatUptimeMs > 12_000L) {
                activeManipulationTokens.clear()
                activePanelManipulationCount = 0
            }
            currentSceneMotionAlpha = if (activePanelManipulationCount > 0) MOTION_DIM_ALPHA else headAlpha
            applySceneAlphaIfNeeded(session)
            mainHandler.postDelayed(this, MOTION_ALPHA_TICK_MS)
        }
    }

    private val offViewFpsTickRunnable = object : Runnable {
        override fun run() {
            if (!isFullSpaceActive) return
            val session = xrSession ?: return
            val act = launcherRef?.get()
            val throttleOn = act != null && MonitorControlPrefs.isFullSpaceOffViewFpsThrottleEnabled(act)
            val hasHeadPerm = act != null &&
                ContextCompat.checkSelfPermission(act, PERM_HEAD_TRACKING) == PackageManager.PERMISSION_GRANTED
            val headPose = if (throttleOn && hasHeadPerm) queryLiveHeadPoseInActivitySpace(session) else null
            val headFwd = headPose?.let { normalizeVec(it.rotation * Vector3(0f, 0f, -1f)) }
            val nowMs = SystemClock.uptimeMillis()

            for ((_, entry) in panels.entries) {
                val isHidden = !runCatching { entry.entity.isEnabled() }.getOrDefault(true)
                if (isHidden) {
                    entry.offViewSinceMs = nowMs
                    if (entry.lastFpsCapSent != 5) {
                        entry.lastFpsCapSent = 5
                        entry.streamSession.setDynamicHostFpsCap(5)
                    }
                    continue
                }
                if (!throttleOn || headPose == null || headFwd == null || activePanelManipulationCount > 0) {
                    entry.offViewSinceMs = 0L
                    if (entry.lastFpsCapSent != 0) {
                        entry.lastFpsCapSent = 0
                        entry.streamSession.setDynamicHostFpsCap(0)
                    }
                    continue
                }
                val isFocusedOrRecent = entry.streamSession.isEffectiveWindowFocused ||
                    (nowMs - entry.streamSession.lastUserInputUptimeMs) < 1500L
                if (isFocusedOrRecent) {
                    entry.offViewSinceMs = 0L
                    if (entry.lastFpsCapSent != 0) {
                        entry.lastFpsCapSent = 0
                        entry.streamSession.setDynamicHostFpsCap(0)
                    }
                    continue
                }
                val panelPose = runCatching { entry.entity.getPose(Space.ACTIVITY) }.getOrNull() ?: continue
                val panelSz = runCatching { entry.entity.size }.getOrNull() ?: continue
                val panelSc = runCatching { entry.entity.getScale(Space.ACTIVITY).coerceAtLeast(0.35f) }.getOrDefault(entry.panelScale)
                val deg = FullSpaceGeometry.computePanelNearestEdgeAngleDeg(
                    headPos = headPose.translation,
                    headFwd = headFwd,
                    panelPose = panelPose,
                    widthM = panelSz.width,
                    heightM = panelSz.height,
                    scale = panelSc,
                )
                val wantCap = when {
                    deg <= 32f -> {
                        entry.offViewSinceMs = 0L
                        0
                    }
                    deg <= 55f -> {
                        if (entry.offViewSinceMs == 0L) entry.offViewSinceMs = nowMs
                        if (nowMs - entry.offViewSinceMs >= 1500L) 24 else 0
                    }
                    else -> {
                        if (entry.offViewSinceMs == 0L) entry.offViewSinceMs = nowMs
                        val dur = nowMs - entry.offViewSinceMs
                        when {
                            dur >= 2500L -> 10
                            dur >= 1500L -> 24
                            else -> 0
                        }
                    }
                }
                if (wantCap != entry.lastFpsCapSent) {
                    entry.lastFpsCapSent = wantCap
                    entry.streamSession.setDynamicHostFpsCap(wantCap)
                }
            }
            mainHandler.postDelayed(this, 250L)
        }
    }

    private fun startMotionAlphaLoop() {
        mainHandler.removeCallbacks(motionAlphaTickRunnable)
        mainHandler.postDelayed(motionAlphaTickRunnable, MOTION_ALPHA_TICK_MS)
        mainHandler.removeCallbacks(offViewFpsTickRunnable)
        mainHandler.postDelayed(offViewFpsTickRunnable, 250L)
    }

    private fun stopMotionAlphaLoop() {
        mainHandler.removeCallbacks(motionAlphaTickRunnable)
        mainHandler.removeCallbacks(offViewFpsTickRunnable)
        for ((_, entry) in panels.entries) {
            entry.offViewSinceMs = 0L
            if (entry.lastFpsCapSent != 0) {
                entry.lastFpsCapSent = 0
                entry.streamSession.setDynamicHostFpsCap(0)
            }
        }
        activeManipulationTokens.clear()
        lastManipulationHeartbeatUptimeMs = 0L
        activePanelManipulationCount = 0
        headTurnAlphaTracker.reset()
        currentSceneMotionAlpha = 1.0f
        lastAppliedEntityAlpha.clear()
    }

    private fun setManipulationToken(token: String, active: Boolean) {
        val run = {
            if (active) {
                activeManipulationTokens.add(token)
                lastManipulationHeartbeatUptimeMs = SystemClock.uptimeMillis()
            } else {
                activeManipulationTokens.remove(token)
            }
            activePanelManipulationCount = activeManipulationTokens.size
            if (isFullSpaceActive) {
                if (activePanelManipulationCount > 0) {
                    currentSceneMotionAlpha = MOTION_DIM_ALPHA
                }
                xrSession?.let { applySceneAlphaIfNeeded(it) }
                startMotionAlphaLoop()
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) run() else mainHandler.post(run)
    }

    private fun clearManipulationTokensForTarget(targetKey: String) {
        setManipulationToken("move:$targetKey", false)
        setManipulationToken("resize:$targetKey", false)
        setManipulationToken("chrome:$targetKey", false)
    }

    fun encodeMonitorsTopologyJson(monitors: List<MonitorItem>): String = FullSpaceGeometry.encodeMonitorsTopologyJson(monitors)

    fun decodeMonitorsTopologyJson(raw: String?): List<MonitorItem> = FullSpaceGeometry.decodeMonitorsTopologyJson(raw)

    fun onHostMonitorTopologyUpdated(hostKey: String, monitors: List<MonitorItem>) {
        if (hostKey.isEmpty() || monitors.isEmpty()) return
        for (entry in panels.values) {
            if (entry.spec.hostKey == hostKey) {
                entry.currentTopology = monitors
            }
        }
    }

    private fun resolveRuntimePixelsPerMeter(session: Session): Float {
        return try {
            val mp = activeLauncherPanelEntity(session)
            val pxW = mp.sizeInPixels.width
            val mW = mp.size.width
            if (pxW > 100 && mW > 0.05f) {
                (pxW.toFloat() / mW).coerceIn(1200f, 5000f)
            } else {
                PIXELS_PER_METER
            }
        } catch (_: Throwable) {
            PIXELS_PER_METER
        }
    }

    fun addSpaceListener(listener: (Boolean) -> Unit) {
        listeners.add(listener)
    }

    fun removeSpaceListener(listener: (Boolean) -> Unit) {
        listeners.remove(listener)
    }

    private fun notifySpaceListeners(active: Boolean) {
        mainHandler.post {
            for (l in listeners) {
                try {
                    l(active)
                } catch (_: Throwable) {
                }
            }
        }
    }

    fun currentLauncher(): LauncherActivity? =
        launcherRef?.get()?.takeUnless { it.isFinishing || it.isDestroyed }

    private fun activeLauncherPanelEntity(session: Session): PanelEntity =
        session.scene.mainPanelEntity

    fun isAvailable(): Boolean = xrSession != null || xrExtensionsPresent

    fun hasPanel(uriStr: String): Boolean = uriStr.isNotEmpty() && panels.containsKey(uriStr)

    fun getSavedHomeBoundsForUri(uriStr: String): Pair<Int, Int>? =
        if (uriStr.isEmpty()) null else savedHomeBoundsByUri[uriStr]

    fun consumeRecycledLauncherSnapshot(): LauncherRecycleSnapshot? {
        val snap = recycledLauncherSnapshot
        recycledLauncherSnapshot = null
        return snap
    }

    fun onLauncherResumed(activity: LauncherActivity) {
        launcherRef = WeakReference(activity)
        if (isFullSpaceActive && xrSession != null && (middlePinchRcEnabledCached || palmGestureEnabledCached)) {
            if (SystemClock.uptimeMillis() - lastAnyHandTrackingSampleUptimeMs >= 1500L) {
                scheduleTrackingReconfigureAfterResume("launcher_resume", delayMs = 240L)
            }
        }
        if (pendingHomeRestoreAfterRecycle.isNotEmpty() || recyclingToHomeSpace) {
            val toRestore = pendingHomeRestoreAfterRecycle
            pendingHomeRestoreAfterRecycle = emptyList()
            recyclingToHomeSpace = false
            if (toRestore.isNotEmpty()) {
                val capped = capForHomeSpace(activity, toRestore)
                mainHandler.postDelayed({
                    if (!activity.isFinishing && !activity.isDestroyed) {
                        activity.reopenStreamsInHomeSpace(capped)
                    }
                }, HOME_RESTORE_DELAY_MS)
            }
        }
    }

    private fun resolveSpatialContext(context: Context?): Context? =
        context ?: launcherRef?.get() ?: appContextRef

    fun isSpatialAudioEnabled(context: Context? = null): Boolean =
        SpatialAudioPrefs.isGlobalMasterEnabled(resolveSpatialContext(context))

    fun setSpatialAudioEnabled(enabled: Boolean) {
        SpatialAudioPrefs.setGlobalMasterEnabled(resolveSpatialContext(null), enabled)
        notifySpatialAudioChanged(forceRebindAll = true)
    }

    fun isHostSpatialAudioEnabled(hostKey: String, context: Context? = null): Boolean =
        SpatialAudioPrefs.isHostSpatialAudioEnabled(resolveSpatialContext(context), hostKey)

    fun setHostSpatialAudioEnabled(hostKey: String, enabled: Boolean, context: Context? = null) {
        SpatialAudioPrefs.setHostSpatialAudioEnabled(resolveSpatialContext(context), hostKey, enabled)
        notifySpatialAudioChanged(forceRebindAll = false)
    }

    fun isAppSpatialAudioEnabled(hostKey: String, appKey: String, context: Context? = null): Boolean =
        SpatialAudioPrefs.isAppSpatialAudioEnabled(resolveSpatialContext(context), hostKey, appKey)

    fun setAppSpatialAudioEnabled(
        hostKey: String,
        appKey: String,
        enabled: Boolean,
        context: Context? = null,
    ) {
        SpatialAudioPrefs.setAppSpatialAudioEnabled(resolveSpatialContext(context), hostKey, appKey, enabled)
        notifySpatialAudioChanged(forceRebindAll = false)
    }

    fun isAppWindowSpatialAudioEnabled(
        hostKey: String,
        windowId: String,
        context: Context? = null,
    ): Boolean =
        SpatialAudioPrefs.isSpatialAudioEnabledForRoute(resolveSpatialContext(context), hostKey, windowId)

    fun setAppWindowSpatialAudioEnabled(
        hostKey: String,
        windowId: String,
        enabled: Boolean,
        context: Context? = null,
    ) {
        val ctx = resolveSpatialContext(context)
        val appKey = SpatialAudioPrefs.resolveAppKeyForWindowId(hostKey, windowId)
        if (appKey.isNotEmpty()) {
            SpatialAudioPrefs.setAppSpatialAudioEnabled(ctx, hostKey, appKey, enabled)
        } else {
            SpatialAudioPrefs.setHostSpatialAudioEnabled(ctx, hostKey, enabled)
        }
        notifySpatialAudioChanged(forceRebindAll = false)
    }

    fun isSpatialAudioEnabledForRoute(
        hostKey: String,
        targetWindowId: String = "",
        context: Context? = null,
    ): Boolean =
        SpatialAudioPrefs.isSpatialAudioEnabledForRoute(resolveSpatialContext(context), hostKey, targetWindowId)

    private fun notifySpatialAudioChanged(forceRebindAll: Boolean = false) {
        if (forceRebindAll) {
            AudioBridge.requestRebindAllTracks()
        }
        AudioBridge.onFullSpaceRoutingChanged()
        launcherChrome?.refreshDynamicStates()
        for (entry in panels.values) {
            entry.chrome.refreshDynamicStates()
        }
        currentLauncher()?.let { ui ->
            ui.runOnUiThread { ui.onSpatialAudioPrefsChanged() }
        }
    }

    fun currentSpatialAudioBindingSignature(
        hostKey: String,
        primaryMonitorId: String,
        targetWindowId: String = "",
        preferLauncherWhenNoMonitor: Boolean = false,
    ): String {
        if (!isFullSpaceActive) return "home"
        if (!isSpatialAudioEnabledForRoute(hostKey, targetWindowId)) return "full:off"
        val session = xrSession ?: return "full:on:none"
        val target = resolveSpatialAudioTargetEntity(
            session,
            hostKey,
            primaryMonitorId,
            targetWindowId,
            preferLauncherWhenNoMonitor
        ) ?: return "full:on:none"
        return "full:on:${System.identityHashCode(target)}"
    }

    private fun resolveSpatialAudioTargetEntity(
        session: Session,
        hostKey: String,
        primaryMonitorId: String,
        targetWindowId: String,
        preferLauncherWhenNoMonitor: Boolean,
    ): PanelEntity? {
        val hostPanels = panels.values.filter { it.spec.hostKey == hostKey }
        if (targetWindowId.isNotEmpty()) {
            hostPanels.firstOrNull { it.spec.type == "window" && it.spec.id == targetWindowId }
                ?.let { return it.entity }
        }
        val monitors = hostPanels.filter { it.spec.type == "monitor" }
        if (monitors.isNotEmpty()) {
            if (primaryMonitorId.isNotEmpty()) {
                monitors.firstOrNull { it.spec.id == primaryMonitorId }?.let { return it.entity }
            }
            monitors.firstOrNull { it.spec.isPrimary }?.let { return it.entity }
            return monitors.first().entity
        }
        if (preferLauncherWhenNoMonitor) {
            return runCatching { activeLauncherPanelEntity(session) }.getOrNull()
        }
        return hostPanels.maxByOrNull { it.streamSession.registeredOpenOrder }?.entity
            ?: hostPanels.firstOrNull()?.entity
    }

    /**
     * Only records the launcher reference. Session creation is strictly lazy on [switchToFullSpace]
     * so Home Space runs 100% natively (spControl=false) without attaching a SpatialScene.
     */
    fun attachLauncher(activity: LauncherActivity) {
        launcherRef = WeakReference(activity)
        appContextRef = activity.applicationContext
    }

    fun detachLauncher(activity: LauncherActivity) {
        val current = launcherRef?.get()
        if (current != null && current !== activity) return
        launcherRef = null
        if (recyclingToHomeSpace) {
            return
        }
        mainHandler.removeCallbacks(entryWatchdogRunnable)
        mainHandler.removeCallbacks(poseWaitFallbackRunnable)
        mainHandler.removeCallbacks(exitWatchdogRunnable)
        headPoseWaitScheduledRunnable?.let { mainHandler.removeCallbacks(it) }
        headPoseWaitScheduledRunnable = null
        pendingFullSpaceEntryRequest = false
        pendingFullSpaceInitialBatch = false
        userRequestedHomeSpace = false
        pendingFollowTargetKey = null
        stopFollowLoop()
        stopHandGestureTracking(disableInSession = false)
        stopMotionAlphaLoop()
        followedTargets.clear()
        groupPlacements.clear()
        activeGroupSurfaceGesture = null
        cleanupAllPanels()
        detachLauncherChrome()
        teardownSessionOnly()
        isFullSpaceActive = false
    }

    internal fun isPerfMonitorPanelOpen(): Boolean = perfMonitorPanelEntity != null

    /**
     * Pops out the AURA Performance Monitor as a movable/resizable floating 3D PanelEntity
     * inside Full Space. Deliberately does NOT attach InteractableComponent so it adds zero
     * CPM$InputEvent Binder JNI local-ref leak.
     */
    internal fun openPerfMonitorPanel(act: LauncherActivity): Boolean {
        val session = xrSession ?: return false
        if (!isFullSpaceActive) return false
        if (perfMonitorPanelEntity != null) return true
        AuraPerfWindowManager.closeHomeActivityIfOpen()
        val mpu = activitySpaceMetersPerUnit(session)
        val mainPose = runCatching { activeLauncherPanelEntity(session).getPose(Space.ACTIVITY) }.getOrNull()
        val basePose = mainPose ?: queryHeadYawPoseInActivitySpace(session)
        val pose = if (basePose != null) {
            val rightOffset = (if (mainPose != null) 0.56f else 0.44f) / mpu
            val fwdOffset = (if (mainPose != null) 0.02f else -1.05f) / mpu
            Pose(
                basePose.translation + (basePose.rotation * Vector3(rightOffset, 0.0f, fwdOffset)),
                basePose.rotation,
            )
        } else {
            Pose(Vector3(0.44f / mpu, 0f, -1.05f / mpu), Quaternion.Identity)
        }
        val view = AuraPerfWindowView(
            context = act,
            onClose = { closePerfMonitorPanel() },
        )
        return try {
            val initW = 0.56f / mpu
            val initH = 0.373f / mpu
            val ent = PanelEntity.create(
                session = session,
                view = view,
                pixelDimensions = IntSize2d(720, 480),
                name = "desk2xr_perf_monitor",
                pose = pose,
                parent = session.scene.activitySpace,
            )
            ent.size = FloatSize2d(initW, initH)
            runCatching {
                val movable = MovableComponent.createSystemMovable(session, scaleInZ = false)
                ent.addComponent(movable)
            }
            runCatching {
                val resizable = ResizableComponent.create(
                    session = session,
                    minimumSize = FloatSize3d(0.36f / mpu, 0.24f / mpu, 0.01f),
                    maximumSize = FloatSize3d(1.20f / mpu, 0.80f / mpu, 0.01f),
                    executor = act.mainExecutor,
                    resizeEventListener = Consumer { ev ->
                        if (ev.resizeState == ResizeEvent.ResizeState.END) {
                            val nw = ev.newSize.width.coerceIn(0.36f / mpu, 1.20f / mpu)
                            val nh = ev.newSize.height.coerceIn(0.24f / mpu, 0.80f / mpu)
                            runCatching { ent.size = FloatSize2d(nw, nh) }
                        }
                    },
                )
                ent.addComponent(resizable)
            }
            perfMonitorPanelEntity = ent
            AuraPerfWindowManager.notifyStateChanged()
            true
        } catch (t: Throwable) {
            Log.w(TAG, "openPerfMonitorPanel failed: ${t.message}")
            false
        }
    }

    internal fun closePerfMonitorPanel() {
        val ent = perfMonitorPanelEntity
        perfMonitorPanelEntity = null
        if (ent != null) {
            runCatching { ent.dispose() }
            AuraPerfWindowManager.notifyStateChanged()
        }
    }

    private fun teardownSessionOnly() {
        reopenPerfMonitorOnHomeExit = (perfMonitorPanelEntity != null)
        closePerfMonitorPanel()
        dismissPcvrImmersionPrompt(notifyDismiss = false)
        stopPcvrFocusLoop()
        pcvrPendingStartRunnable?.let { mainHandler.removeCallbacks(it) }
        pcvrPendingStartRunnable = null
        pcvrVrTextMode = false
        dismissVrTextModeInputBar(resumeVrFocus = false)
        pcvrVrHostPort = 0
        pcvrVrAuthToken = ""
        pcvrVrHostName = ""
        hiddenHostKeys.clear()
        zeroedOpacityHostKeys.clear()
        batchStashedHostKeys.clear()
        vrOpacityZeroedBySlider = false
        PcKeyboardBridge.setVrKeyboardFocus(false)
        restorePcvrHiddenDesktopPanels(xrSession)
        FullSpaceVrSurfaceController.stop()
        vrStickGuideController?.dispose()
        vrStickGuideController = null
        disposeVrStatusToast()
        disposeVrTextHud()
        focusFrameAnimatingTargetUri = ""
        focusFrameController?.dispose()
        focusFrameController = null
        mainHandler.removeCallbacks(entryWatchdogRunnable)
        mainHandler.removeCallbacks(poseWaitFallbackRunnable)
        mainHandler.removeCallbacks(exitWatchdogRunnable)
        headPoseWaitScheduledRunnable?.let { mainHandler.removeCallbacks(it) }
        headPoseWaitScheduledRunnable = null
        val session = xrSession
        val listener = spatialCapsListener
        spatialCapsListener = null
        if (session != null) {
            try {
                session.scene.clearSpaceChangedListener()
            } catch (_: Throwable) {
            }
            if (listener != null) {
                try {
                    session.scene.removeSpatialCapabilitiesChangedListener(listener)
                } catch (_: Throwable) {
                }
            }
        }
        disposeAllGroupShields()
        hideImeAnchorPanel()
        stopHandGestureTracking(disableInSession = false)
        stopMotionAlphaLoop()
        soundFeedback.release()
        val owner = sessionLifecycleOwner
        sessionLifecycleOwner = null
        xrSession = null
        arDevice = null
        headTrackingConfigured = false
        headConfigureInFlight = false
        handConfigureInFlight = false
        resumeReconfigureRunnable?.let { mainHandler.removeCallbacks(it) }
        resumeReconfigureRunnable = null
        lastAnyHandTrackingSampleUptimeMs = 0L
        handTrackerReconfigureCount = 0
        lastHandTrackerReconfigureUptimeMs = 0L
        handTrackerReconfigureReason = "none"
        savedCustomLayouts.clear()
        savedTabFullSpaceWorkspaces.clear()
        savedLauncherCustomPoseNormalized = null
        savedLauncherCustomScale = null
        synchronized(focusOrderKeys) { focusOrderKeys.clear() }
        groupPlacements.clear()
        activeGroupShieldGesture = null
        activeGroupSurfaceGesture = null
        headPoseWaitRetries = 0
        proxyFocusSuppressKey = null
        proxyFocusSuppressUntilMs = 0L
        lastRecommendedPose = null
        lastRecommendedScale = null
        workspaceAnchorPose = null
        workspaceViewerRefPose = null
        workspaceScale = DEFAULT_FULL_SPACE_SCALE
        launcherInitialPlacementDone = false
        pendingFullSpaceInitialBatch = false
        owner?.destroySession()
        Log.i(TAG, "Jetpack XR Session torn down -> pure Home Space")
    }

    private fun isFinitePose(pose: Pose): Boolean = FullSpaceGeometry.isFinitePose(pose)

    private fun activitySpaceMetersPerUnit(session: Session): Float =
        runCatching {
            @Suppress("DEPRECATION")
            session.scene.activitySpace.getScale(Space.REAL_WORLD)
        }.getOrDefault(1f).takeIf { it.isFinite() && it in 0.15f..3.0f } ?: 1f

    private fun defaultStreamPanelScale(hostKey: String = ""): Float {
        return lastRecommendedScale?.takeIf { it.isFinite() && it in 0.75f..3.5f }
            ?: CANONICAL_PANEL_SCALE
    }

    private fun resolveLauncherScale(session: Session): Float {
        savedLauncherCustomScale?.takeIf { it.isFinite() && it in 0.35f..5.5f }?.let { return it }
        val mainScale = runCatching { activeLauncherPanelEntity(session).getScale(Space.ACTIVITY) }
            .getOrNull()?.takeIf { it.isFinite() && it in 0.50f..4.5f }
        if (mainScale != null) return mainScale
        return lastRecommendedScale?.takeIf { it.isFinite() && it in 0.50f..4.5f }
            ?: workspaceScale.coerceIn(0.50f, 4.5f)
    }

    private fun computeAnchorFromViewerRef(viewerRef: Pose, mpu: Float): Pose {
        val yaw = extractHorizontalYaw(viewerRef.rotation)
        val dist = DEFAULT_VIEW_DISTANCE_M / mpu.coerceIn(0.15f, 3.0f)
        return Pose(viewerRef.translation + (yaw * Vector3(0f, 0f, -dist)), yaw)
    }

    private fun resolveInitialWorkspaceScale(session: Session): Float {
        lastRecommendedScale?.takeIf { it.isFinite() && it in 0.35f..5.0f }?.let { return it }
        val mainScale = try {
            activeLauncherPanelEntity(session).getScale(Space.ACTIVITY)
        } catch (_: Throwable) {
            1f
        }
        if (mainScale.isFinite() && mainScale in 1.15f..4.5f) {
            return mainScale
        }
        val actRealScale = try {
            @Suppress("DEPRECATION")
            session.scene.activitySpace.getScale(Space.REAL_WORLD)
        } catch (_: Throwable) {
            0f
        }
        if (actRealScale.isFinite() && actRealScale > 0.05f) {
            val inv = 1f / actRealScale
            if (inv in 1.15f..4.5f) {
                return inv
            }
        }
        return DEFAULT_FULL_SPACE_SCALE
    }

    private suspend fun configureInitialSessionTracking(act: LauncherActivity, session: Session) {
        val wantHead = ContextCompat.checkSelfPermission(act, PERM_HEAD_TRACKING) ==
            PackageManager.PERMISSION_GRANTED
        middlePinchRcEnabledCached = isMiddlePinchRightClickPrefEnabled(act)
        refreshPalmGesturePrefs(act)
        val wantHand = (middlePinchRcEnabledCached || palmGestureEnabledCached) && hasHandTrackingPermission(act)
        if (wantHead || wantHand) {
            val configured = withContext(Dispatchers.Default) {
                try {
                    val nextCfg = session.config.copy(
                        deviceTracking = if (wantHead) DeviceTrackingMode.SPATIAL else session.config.deviceTracking,
                        handTracking = if (wantHand) HandTrackingMode.BOTH else session.config.handTracking,
                    )
                    session.configure(nextCfg)
                } catch (t: Throwable) {
                    Log.i(TAG, "Initial Session.configure skipped: ${t.message}")
                    null
                }
            }
            if (configured is SessionConfigureSuccess) {
                if (wantHead) headTrackingConfigured = true
                if (wantHand) handTrackingConfigured = true
                Log.i(TAG, "Configured initial XR tracking (head=$headTrackingConfigured, hand=$handTrackingConfigured)")
            } else if (wantHead && !wantHand) {
                Log.i(TAG, "Initial head tracking configure result: $configured")
            } else if (wantHead && wantHand) {
                Log.i(TAG, "Combined XR tracking configure result: $configured; retrying head tracking only")
                val headOnly = withContext(Dispatchers.Default) {
                    runCatching {
                        session.configure(session.config.copy(deviceTracking = DeviceTrackingMode.SPATIAL))
                    }.getOrNull()
                }
                if (headOnly is SessionConfigureSuccess) {
                    headTrackingConfigured = true
                } else {
                    Log.i(TAG, "Head-only configure fallback result: $headOnly")
                }
            } else {
                Log.i(TAG, "Initial hand tracking configure result: $configured")
            }
        }
        if (headTrackingConfigured && arDevice == null) {
            arDevice = runCatching { ArDevice.getInstance(session) }.getOrNull()
        }
        if (arDevice != null && cachedDeviceOptics == null) {
            refreshDeviceOptics(act, session)
        }
    }

    private fun ensureHeadTrackingConfiguredIfPermitted(act: LauncherActivity, session: Session): Boolean {
        val granted = ContextCompat.checkSelfPermission(act, PERM_HEAD_TRACKING) ==
            PackageManager.PERMISSION_GRANTED
        if (!granted) return false
        if (headTrackingConfigured) {
            if (arDevice == null) {
                arDevice = runCatching { ArDevice.getInstance(session) }.getOrNull()
            }
            return arDevice != null
        }
        if (!headConfigureInFlight) {
            val owner = sessionLifecycleOwner ?: return false
            headConfigureInFlight = true
            owner.lifecycleScope.launch(Dispatchers.Default) {
                val res = try {
                    session.configure(session.config.copy(deviceTracking = DeviceTrackingMode.SPATIAL))
                } catch (t: Throwable) {
                    Log.i(TAG, "DeviceTracking SPATIAL configure skipped: ${t.message}")
                    null
                }
                withContext(Dispatchers.Main.immediate) {
                    headConfigureInFlight = false
                    if (res is SessionConfigureSuccess && xrSession === session) {
                        headTrackingConfigured = true
                        if (arDevice == null) {
                            arDevice = runCatching { ArDevice.getInstance(session) }.getOrNull()
                        }
                    } else if (res != null) {
                        Log.i(TAG, "Async head tracking configure result: $res")
                    }
                }
            }
        }
        return false
    }

    fun onHeadTrackingPermissionResult(granted: Boolean) {
        val target = pendingFollowTargetKey
        pendingFollowTargetKey = null
        val act = launcherRef?.get()
        if (!granted) {
            if (act != null) {
                Toast.makeText(act, "Follow Mode requires Head Tracking permission", Toast.LENGTH_SHORT).show()
            }
            return
        }
        val session = xrSession ?: return
        val owner = sessionLifecycleOwner ?: return
        if (act != null && !headTrackingConfigured) {
            headConfigureInFlight = true
            owner.lifecycleScope.launch(Dispatchers.Default) {
                val res = try {
                    session.configure(session.config.copy(deviceTracking = DeviceTrackingMode.SPATIAL))
                } catch (t: Throwable) {
                    Log.i(TAG, "DeviceTracking SPATIAL configure skipped: ${t.message}")
                    null
                }
                withContext(Dispatchers.Main.immediate) {
                    headConfigureInFlight = false
                    if (res is SessionConfigureSuccess && xrSession === session) {
                        headTrackingConfigured = true
                        if (arDevice == null) {
                            arDevice = runCatching { ArDevice.getInstance(session) }.getOrNull()
                        }
                    }
                    if (target != null && isFullSpaceActive && xrSession === session) {
                        toggleFollowMode(target)
                    }
                }
            }
            return
        }
        if (act != null) {
            ensureHeadTrackingConfiguredIfPermitted(act, session)
        }
        if (target != null && isFullSpaceActive) {
            toggleFollowMode(target)
        }
    }

    fun hasHandTrackingPermission(context: Context): Boolean =
        ContextCompat.checkSelfPermission(context, PERM_HAND_TRACKING) == PackageManager.PERMISSION_GRANTED

    fun hasHeadTrackingPermission(context: Context): Boolean =
        ContextCompat.checkSelfPermission(context, PERM_HEAD_TRACKING) == PackageManager.PERMISSION_GRANTED

    fun refreshPalmGesturePrefs(context: Context) {
        palmGestureEnabledCached = MonitorControlPrefs.isFullSpacePalmGestureEnabled(context)
        palmHandModeCached = MonitorControlPrefs.getFullSpacePalmHandMode(context)
        palmBarLayoutCached = MonitorControlPrefs.getFullSpacePalmBarLayout(context)
    }

    fun isPalmGesturePrefEnabled(context: Context): Boolean {
        val v = MonitorControlPrefs.isFullSpacePalmGestureEnabled(context)
        palmGestureEnabledCached = v
        palmHandModeCached = MonitorControlPrefs.getFullSpacePalmHandMode(context)
        palmBarLayoutCached = MonitorControlPrefs.getFullSpacePalmBarLayout(context)
        return v
    }

    fun isPalmGestureActiveReady(context: Context): Boolean =
        isPalmGesturePrefEnabled(context) && hasHandTrackingPermission(context) && hasHeadTrackingPermission(context)

    fun resolveSecondaryPalmHandSide(context: Context): HandSide =
        when (palmHandModeCached) {
            MonitorControlPrefs.PALM_HAND_LEFT -> HandSide.LEFT
            MonitorControlPrefs.PALM_HAND_RIGHT -> HandSide.RIGHT
            else -> {
                val primary = runCatching { Hand.getPrimaryHandSide(context.contentResolver) }
                    .getOrDefault(HandSide.RIGHT)
                if (primary == HandSide.LEFT) HandSide.RIGHT else HandSide.LEFT
            }
        }

    fun shouldSuppressBareHandPanelClickForPalmGesture(nowUptimeMs: Long): Boolean =
        isFullSpaceActive && palmGestureEnabledCached && palmGestureDetector.isActiveOrRecent(nowUptimeMs, graceMs = 260L)

    fun setPalmGestureEnabledFromUi(act: LauncherActivity, enabled: Boolean) {
        if (enabled) {
            val missing = ArrayList<String>(2)
            if (!hasHandTrackingPermission(act)) missing.add(PERM_HAND_TRACKING)
            if (!hasHeadTrackingPermission(act)) missing.add(PERM_HEAD_TRACKING)
            if (missing.isNotEmpty()) {
                pendingEnablePalmGestureOnPermResult = true
                ActivityCompat.requestPermissions(act, missing.toTypedArray(), REQ_PALM_GESTURE_PERMS)
                return
            }
        }
        MonitorControlPrefs.setFullSpacePalmGestureEnabled(act, enabled)
        refreshPalmGesturePrefs(act)
        if (enabled) {
            val session = xrSession
            if (isFullSpaceActive && session != null) {
                ensureHeadTrackingConfiguredIfPermitted(act, session)
                requestAsyncHandTrackingConfigure(act, session)
            }
        } else {
            palmGestureDetector.reset()
            palmHudController?.hide()
            if (!middlePinchRcEnabledCached) {
                stopHandGestureTracking(disableInSession = true)
            }
        }
    }

    fun onPalmGesturePermissionsResult(act: LauncherActivity) {
        val fromToggle = pendingEnablePalmGestureOnPermResult
        pendingEnablePalmGestureOnPermResult = false
        if (!hasHandTrackingPermission(act) || !hasHeadTrackingPermission(act)) {
            if (fromToggle) {
                Toast.makeText(
                    act,
                    AppI18n.handGestureSettings(act).palmGesturePermDeniedToast,
                    Toast.LENGTH_SHORT
                ).show()
            }
            return
        }
        MonitorControlPrefs.setFullSpacePalmGestureEnabled(act, true)
        refreshPalmGesturePrefs(act)
        val session = xrSession
        if (session != null && isFullSpaceActive) {
            ensureHeadTrackingConfiguredIfPermitted(act, session)
            requestAsyncHandTrackingConfigure(act, session)
        }
    }

    fun isMiddlePinchRightClickPrefEnabled(context: Context): Boolean {
        val v = context.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
            .getBoolean(PREF_FULL_SPACE_MIDDLE_PINCH_RC, true)
        middlePinchRcEnabledCached = v
        return v
    }

    fun isMiddlePinchRightClickActiveReady(context: Context): Boolean =
        isMiddlePinchRightClickPrefEnabled(context) && hasHandTrackingPermission(context)

    fun setMiddlePinchRightClickEnabledFromUi(act: LauncherActivity, enabled: Boolean) {
        if (enabled && !hasHandTrackingPermission(act)) {
            pendingEnableMiddlePinchOnPermResult = true
            act.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                .edit()
                .putBoolean(PREF_HAND_PERM_PROMPTED, true)
                .apply()
            ActivityCompat.requestPermissions(act, arrayOf(PERM_HAND_TRACKING), REQ_HAND_TRACKING_GESTURE)
            return
        }
        act.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
            .edit()
            .putBoolean(PREF_FULL_SPACE_MIDDLE_PINCH_RC, enabled)
            .apply()
        middlePinchRcEnabledCached = enabled
        if (enabled) {
            if (isFullSpaceActive) {
                xrSession?.let { requestAsyncHandTrackingConfigure(act, it) }
            }
        } else if (!palmGestureEnabledCached) {
            stopHandGestureTracking(disableInSession = true)
        }
    }

    fun onHandTrackingPermissionResult(granted: Boolean) {
        val act = launcherRef?.get()
        val fromExplicitToggle = pendingEnableMiddlePinchOnPermResult
        pendingEnableMiddlePinchOnPermResult = false
        if (!granted) {
            if (fromExplicitToggle && act != null) {
                Toast.makeText(
                    act,
                    AppI18n.handGestureSettings(act).handTrackingPermDeniedToast,
                    Toast.LENGTH_SHORT
                ).show()
            }
            return
        }
        if (act != null) {
            act.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                .edit()
                .putBoolean(PREF_FULL_SPACE_MIDDLE_PINCH_RC, true)
                .apply()
            middlePinchRcEnabledCached = true
            val session = xrSession
            if (session != null && isFullSpaceActive) {
                requestAsyncHandTrackingConfigure(act, session)
            }
        }
    }

    fun notifyStreamPanelHandHovered(session: StreamPanelSession) {
        val now = SystemClock.uptimeMillis()
        last2dPanelHoverUptimeMs = now
        if (isFullSpaceActive && middlePinchRcEnabledCached) {
            activeHandHoveredSession = WeakReference(session)
        }
        if (isFullSpaceActive && handTrackingConfigured && (middlePinchRcEnabledCached || palmGestureEnabledCached)) {
            if ((now - lastAnyHandTrackingSampleUptimeMs) >= 3500L &&
                (now - lastHandTrackerReconfigureUptimeMs) >= 5000L
            ) {
                scheduleTrackingReconfigureAfterResume("hand_hover_stale", delayMs = 50L)
            }
        }
    }

    fun notifyStreamPanelHandHoverExited(session: StreamPanelSession) {
        if (activeHandHoveredSession?.get() === session) {
            activeHandHoveredSession = null
            leftHandDetector.reset()
            rightHandDetector.reset()
        }
    }

    private fun startHandGestureCollectorsIfReady(session: Session) {
        if (!isFullSpaceActive || (!middlePinchRcEnabledCached && !palmGestureEnabledCached) || !handTrackingConfigured) return
        val owner = sessionLifecycleOwner ?: return
        if (leftHandJob?.isActive != true) {
            leftHandJob = owner.lifecycleScope.launch(Dispatchers.Main.immediate) {
                runCatching {
                    Hand.left(session).state.collect { state ->
                        latestLeftHandState = state
                        handleHandGestureSample(HandSide.LEFT, leftHandDetector, state)
                    }
                }.onFailure { t ->
                    Log.i(TAG, "Left hand tracking collector ended: ${t.message}")
                }
            }
        }
        if (rightHandJob?.isActive != true) {
            rightHandJob = owner.lifecycleScope.launch(Dispatchers.Main.immediate) {
                runCatching {
                    Hand.right(session).state.collect { state ->
                        latestRightHandState = state
                        handleHandGestureSample(HandSide.RIGHT, rightHandDetector, state)
                    }
                }.onFailure { t ->
                    Log.i(TAG, "Right hand tracking collector ended: ${t.message}")
                }
            }
        }
    }

    private fun requestAsyncHandTrackingConfigure(act: LauncherActivity, session: Session) {
        middlePinchRcEnabledCached = isMiddlePinchRightClickPrefEnabled(act)
        refreshPalmGesturePrefs(act)
        if ((!middlePinchRcEnabledCached && !palmGestureEnabledCached) || !hasHandTrackingPermission(act)) return
        if (handTrackingConfigured) {
            startHandGestureCollectorsIfReady(session)
            return
        }
        if (handConfigureInFlight) return
        val owner = sessionLifecycleOwner ?: return
        handConfigureInFlight = true
        owner.lifecycleScope.launch(Dispatchers.Default) {
            val res = try {
                session.configure(session.config.copy(handTracking = HandTrackingMode.BOTH))
            } catch (t: Throwable) {
                Log.i(TAG, "HandTracking BOTH configure skipped: ${t.message}")
                null
            }
            withContext(Dispatchers.Main.immediate) {
                handConfigureInFlight = false
                if (res is SessionConfigureSuccess && xrSession === session) {
                    handTrackingConfigured = true
                    Log.i(TAG, "Async hand tracking configure succeeded")
                    startHandGestureCollectorsIfReady(session)
                } else if (res != null) {
                    Log.i(TAG, "Async hand tracking configure result: $res")
                }
            }
        }
    }

    private fun isLauncherCurrentlyInFrontOfHead(session: Session): Boolean {
        val mainPanel = try { activeLauncherPanelEntity(session) } catch (_: Throwable) { return false }
        val enabled = try { mainPanel.isEnabled() } catch (_: Throwable) { false }
        if (!enabled) return false
        val headAct = queryLiveHeadPoseInActivitySpace(session) ?: return true
        val mpPose = runCatching { mainPanel.getPose(Space.ACTIVITY) }.getOrNull() ?: return false
        val headFwd = normalizeVec(headAct.rotation * Vector3(0f, 0f, -1f)) ?: return true
        val diff = mpPose.translation - headAct.translation
        val dist = diff.length
        val toMp = normalizeVec(diff) ?: return true
        val dot = (headFwd.x * toMp.x + headFwd.y * toMp.y + headFwd.z * toMp.z).coerceIn(-1f, 1f)
        val angleDeg = Math.toDegrees(acos(dot.toDouble())).toFloat()
        val mpu = activitySpaceMetersPerUnit(session)
        return angleDeg <= 32f && dist <= (2.30f / mpu)
    }

    fun toggleSummonLauncherInFront(forceShow: Boolean = false) {
        val session = xrSession ?: return
        if (!isFullSpaceActive) return
        if (monitorsStashed) {
            restoreStashedMonitors(session, restoreLauncher = false)
        } else if (!forceShow && isLauncherCurrentlyInFrontOfHead(session) && panels.isNotEmpty()) {
            hideLauncherPanel()
            return
        }
        if (forceShow && isLauncherCurrentlyInFrontOfHead(session)) {
            onLauncherFocused()
            updateSpatialOverlapAlpha(session)
            return
        }
        try {
            activeManipulationTokens.clear()
            lastManipulationHeartbeatUptimeMs = 0L
            activePanelManipulationCount = 0
            currentSceneMotionAlpha = 1.0f
            runCatching { launcherChrome?.closeMenu() }
            for (entry in panels.values) {
                runCatching { entry.chrome.closeMenu() }
            }
            val headAct = queryLiveHeadPoseInActivitySpace(session)
            if (headAct == null) {
                showAndRecenterLauncherPanel()
                return
            }
            val mainPanel = activeLauncherPanelEntity(session)
            mainPanel.setEnabled(true)
            savedLauncherCustomPoseNormalized = null
            savedLauncherCustomScale = null
            val mpu = activitySpaceMetersPerUnit(session)
            val sc = resolveLauncherScale(session)
            val mpSize = try { mainPanel.size } catch (_: Throwable) { FloatSize2d(0.55f, 0.38f) }
            val rawFwd = normalizeVec(headAct.rotation * Vector3(0f, 0f, -1f)) ?: Vector3(0f, 0f, -1f)
            val gazeDir = normalizeVec(Vector3(rawFwd.x, rawFwd.y.coerceIn(-0.37f, 0.31f), rawFwd.z))
                ?: Vector3(0f, 0f, -1f)
            val baseDist = LAUNCHER_SUMMON_DIST_M / mpu
            var nearestMonDist = Float.POSITIVE_INFINITY
            for (entry in panels.values) {
                val en = runCatching { entry.entity.isEnabled() }.getOrDefault(false)
                if (!en) continue
                val pPose = runCatching { entry.entity.getPose(Space.ACTIVITY) }.getOrNull() ?: continue
                val diff = pPose.translation - headAct.translation
                val d = diff.length
                val dir = normalizeVec(diff) ?: continue
                val dot = (rawFwd.x * dir.x + rawFwd.y * dir.y + rawFwd.z * dir.z).coerceIn(-1f, 1f)
                if (dot >= 0.766f && d < nearestMonDist) {
                    nearestMonDist = d
                }
            }
            val dist = if (nearestMonDist.isFinite()) {
                minOf(baseDist, nearestMonDist - (0.25f / mpu)).coerceAtLeast(0.85f / mpu)
            } else {
                baseDist
            }
            val targetPos = headAct.translation + Vector3(gazeDir.x * dist, gazeDir.y * dist, gazeDir.z * dist)
            val targetRot = yawFacingPoint(targetPos, headAct.translation, extractHorizontalYaw(headAct.rotation))
            val targetPose = Pose(targetPos, targetRot)
            mainPanel.setScale(sc, Space.ACTIVITY)
            mainPanel.setPose(targetPose, Space.ACTIVITY)
            syncReformBounds(launcherMovable, launcherResizable, mpSize.width, mpSize.height)
            launcherChrome?.updateForParentSize(mpSize.width, mpSize.height)
            if (followedTargets.containsKey(LAUNCHER_TARGET_KEY)) {
                val headYawPitch = queryHeadYawPitchPoseInActivitySpace(session)
                if (headYawPitch != null) {
                    followedTargets[LAUNCHER_TARGET_KEY] = FollowState(headYawPitch.inverse.compose(targetPose))
                }
            }
            onLauncherFocused()
            updateSpatialOverlapAlpha(session)
        } catch (_: Throwable) {
        }
    }

    private fun toggleSoftKeyboardFromPalmGesture() {
        if (isAnyImeAnchorOpen()) {
            val activeUri = imeAnchorTargetUri
            if (activeUri != null) {
                panels[activeUri]?.streamSession?.dismissSoftKeyboardFromControl(markUserDismissed = true)
            } else {
                hideImeAnchorPanel()
            }
            for (entry in panels.values) {
                if (entry.streamSession.softKbPinnedOpen) {
                    entry.streamSession.dismissSoftKeyboardFromControl(markUserDismissed = true)
                }
            }
            return
        }
        val hovered = activeHandHoveredSession?.get()?.takeIf { it.isAlive }
        val lastInteracted = StreamWindowRegistry.currentLastInteractedUri().let { panels[it]?.streamSession }
        val target = hovered
            ?: lastInteracted
            ?: panels.values.firstOrNull { it.streamSession.isEffectiveWindowFocused }?.streamSession
            ?: panels.values.firstOrNull { it.spec.type != "shell" }?.streamSession
        target?.openSoftKeyboardFromControl()
    }

    private fun triggerStartMenuFromPalmGesture() {
        val act = currentLauncher() ?: launcherRef?.get()
        val lastUri = StreamWindowRegistry.currentLastInteractedUri()
        val targetEntry = panels[lastUri]
            ?: panels.values.firstOrNull { it.streamSession.isEffectiveWindowFocused }
            ?: panels.values.firstOrNull { it.spec.type != "shell" }
            ?: panels.values.firstOrNull()
        val ip = targetEntry?.spec?.ip?.takeIf { it.isNotEmpty() }
            ?: act?.currentHost?.ip?.takeIf { it.isNotEmpty() }
            ?: act?.lastConnectedIp.orEmpty()
        val port = targetEntry?.spec?.port ?: act?.currentHost?.port ?: Desk2XRProtocol.DEFAULT_TCP_PORT
        val token = targetEntry?.spec?.token?.takeIf { it.isNotEmpty() } ?: act?.currentToken().orEmpty()
        val hostKey = targetEntry?.spec?.hostKey?.takeIf { it.isNotEmpty() } ?: act?.currentHostKey().orEmpty()
        val hostArch = act?.currentHost?.updateStatus?.hostArch?.lowercase().orEmpty()

        val sendOsLauncherKey = {
            val s = targetEntry?.streamSession
            if (s != null && s.isAlive) {
                val isLinux = hostArch.contains("linux")
                if (isLinux) {
                    s.sendVkEvent(0x5B, true, true)
                    mainHandler.postDelayed({ s.sendVkEvent(0x5B, false, true) }, 45L)
                } else {
                    // macOS Spotlight (Cmd+Space)
                    s.sendVkEvent(0x5B, true, true)
                    mainHandler.postDelayed({
                        s.sendVkEvent(0x20, true, false)
                        mainHandler.postDelayed({
                            s.sendVkEvent(0x20, false, false)
                            s.sendVkEvent(0x5B, false, true)
                        }, 45L)
                    }, 30L)
                }
            }
        }

        if (ip.isEmpty() || token.isEmpty()) {
            sendOsLauncherKey()
            return
        }
        val owner = sessionLifecycleOwner
        if (owner == null) {
            sendOsLauncherKey()
            return
        }
        owner.lifecycleScope.launch(Dispatchers.IO) {
            val ok = runCatching {
                Desk2XRProtocol.triggerShellTaskbarAction(
                    ip = ip,
                    port = port,
                    token = token,
                    kind = "start",
                    appId = "start",
                    cx = 0,
                    cy = 0,
                    button = "left",
                )
            }.getOrDefault(false)
            withContext(Dispatchers.Main.immediate) {
                if (ok) {
                    StreamWindowRegistry.markShellFlyoutTriggerInteraction()
                    if (act != null && act.currentHostKey() == hostKey) {
                        mainHandler.postDelayed({
                            if (act.currentHostKey() == hostKey) act.syncSourcesQuietly()
                        }, 250L)
                        mainHandler.postDelayed({
                            if (act.currentHostKey() == hostKey) act.syncSourcesQuietly()
                        }, 700L)
                    }
                } else {
                    sendOsLauncherKey()
                }
            }
        }
    }

    fun getHostOpacity(hostKey: String, context: Context? = launcherRef?.get()): Float {
        if (hostKey.isEmpty()) return 1.0f
        hostOpacityByKey[hostKey]?.let { return it }
        val loaded = if (context != null) {
            MonitorControlPrefs.getHostPanelOpacity(context, hostKey)
        } else {
            1.0f
        }
        hostOpacityByKey[hostKey] = loaded
        return loaded
    }

    fun setHostOpacity(hostKey: String, alpha: Float, context: Context? = launcherRef?.get()) {
        if (hostKey.isEmpty()) return
        val clamped = alpha.coerceIn(0.05f, 1.0f)
        hostOpacityByKey[hostKey] = clamped
        if (context != null) {
            MonitorControlPrefs.setHostPanelOpacity(context, hostKey, clamped)
        }
        xrSession?.let { applySceneAlphaIfNeeded(it) }
        StreamWindowRegistry.applyHostOpacity(hostKey, clamped)
    }

    fun clearHostHiddenOnNewWindow(hostKey: String) {
        if (hostKey.isEmpty()) return
        hiddenHostKeys.remove(hostKey)
        zeroedOpacityHostKeys.remove(hostKey)
        batchStashedHostKeys.remove(hostKey)
    }

    fun openStreamHostKeys(): Set<String> {
        val out = LinkedHashSet<String>()
        for (entry in panels.values) {
            val hk = entry.spec.hostKey
            if (hk.isNotEmpty()) out.add(hk)
        }
        out.addAll(StreamWindowRegistry.activeHostKeys())
        return out
    }

    fun findPrimaryOpenMonitorUriForHost(hostKey: String): String? {
        if (hostKey.isEmpty()) return null
        return panels.entries.firstOrNull {
            it.value.spec.hostKey == hostKey && it.value.spec.type == "monitor" && it.value.spec.isPrimary
        }?.key ?: panels.entries.firstOrNull {
            it.value.spec.hostKey == hostKey && it.value.spec.type == "monitor"
        }?.key
    }

    fun bringPanelInFrontOfUser(uriStr: String): Boolean {
        val entry = panels[uriStr] ?: return false
        val session = xrSession ?: return false
        if (!isFullSpaceActive) return false
        if (isHostHidden(entry.spec.hostKey)) {
            setHostHidden(
                hostKey = entry.spec.hostKey,
                hidden = false,
                context = launcherRef?.get(),
                zeroedBySlider = false,
                restoreOpacityIfZeroed = true,
            )
        }
        runCatching { entry.entity.setEnabled(true) }
        FullSpaceWindowStereoHelper.syncVisibility(entry.stereoState, true)
        entry.offViewSinceMs = 0L
        if (entry.lastFpsCapSent != 0) {
            entry.lastFpsCapSent = 0
            entry.streamSession.setDynamicHostFpsCap(0)
        }
        val headAct = queryLiveHeadPoseInActivitySpace(session)
        if (headAct != null) {
            val mpu = activitySpaceMetersPerUnit(session)
            val rawFwd = normalizeVec(headAct.rotation * Vector3(0f, 0f, -1f)) ?: Vector3(0f, 0f, -1f)
            val gazeDir = normalizeVec(Vector3(rawFwd.x, rawFwd.y.coerceIn(-0.37f, 0.31f), rawFwd.z))
                ?: Vector3(0f, 0f, -1f)
            val launcherEnt = runCatching { activeLauncherPanelEntity(session) }.getOrNull()
            val targetDist = if (launcherEnt != null && runCatching { launcherEnt.isEnabled() }.getOrDefault(false)) {
                val launcherPose = runCatching { launcherEnt.getPose(Space.ACTIVITY) }.getOrNull()
                if (launcherPose != null) {
                    val launcherDist = (launcherPose.translation - headAct.translation).length
                    minOf(1.26f / mpu, (launcherDist - 0.14f / mpu).coerceAtLeast(0.84f / mpu))
                } else {
                    1.38f / mpu
                }
            } else {
                1.42f / mpu
            }
            val targetPos = headAct.translation + Vector3(gazeDir.x * targetDist, gazeDir.y * targetDist, gazeDir.z * targetDist)
            val targetRot = yawFacingPoint(targetPos, headAct.translation, extractHorizontalYaw(headAct.rotation))
            val targetPose = Pose(targetPos, targetRot)
            runCatching { entry.entity.setPose(targetPose, Space.ACTIVITY) }
            if (followedTargets.containsKey(uriStr)) {
                queryHeadYawPitchPoseInActivitySpace(session)?.let { headYawPitch ->
                    followedTargets[uriStr] = FollowState(headYawPitch.inverse.compose(targetPose))
                }
            }
            runCatching {
                val sz = entry.entity.size
                entry.chrome.updateForParentSize(sz.width, sz.height)
            }
        }
        onPanelFocused(uriStr)
        updateSpatialOverlapAlpha(session)
        return true
    }

    fun hasOpen2dStreamsForHost(hostKey: String): Boolean =
        hostKey.isNotEmpty() && openStreamHostKeys().contains(hostKey)

    fun hasAnyOpen2dStreams(): Boolean = openStreamHostKeys().isNotEmpty()

    fun hasAnyVisible2dHost(): Boolean = openStreamHostKeys().any { !isHostHidden(it) }

    fun isHostHidden(hostKey: String): Boolean {
        if (hostKey.isEmpty()) return false
        if (hiddenHostKeys.contains(hostKey)) return true
        if (isFullSpaceActive && monitorsStashed) {
            val hostPanels = panels.values.filter { it.spec.hostKey == hostKey }
            if (hostPanels.isNotEmpty() && hostPanels.none { runCatching { it.entity.isEnabled() }.getOrDefault(false) }) {
                return true
            }
        }
        return false
    }

    fun setHostHidden(
        hostKey: String,
        hidden: Boolean,
        context: Context? = launcherRef?.get(),
        zeroedBySlider: Boolean = false,
        restoreOpacityIfZeroed: Boolean = true,
    ) {
        if (hostKey.isEmpty()) return
        if (hidden) {
            hiddenHostKeys.add(hostKey)
            if (zeroedBySlider) {
                zeroedOpacityHostKeys.add(hostKey)
            }
            if (isFullSpaceActive) {
                for (entry in panels.values) {
                    if (entry.spec.hostKey != hostKey) continue
                    runCatching { entry.chrome.closeMenu() }
                    runCatching { entry.entity.setEnabled(false) }
                    FullSpaceWindowStereoHelper.syncVisibility(entry.stereoState, false)
                    entry.offViewSinceMs = SystemClock.uptimeMillis()
                    if (entry.lastFpsCapSent != 5) {
                        entry.lastFpsCapSent = 5
                        entry.streamSession.setDynamicHostFpsCap(5)
                    }
                }
                xrSession?.let { applySceneAlphaIfNeeded(it) }
            }
            StreamWindowRegistry.setHostHidden(hostKey, true, getHostOpacity(hostKey, context))
            refreshControlCenterUi()
        } else {
            hiddenHostKeys.remove(hostKey)
            batchStashedHostKeys.remove(hostKey)
            val wasZeroed = zeroedOpacityHostKeys.remove(hostKey)
            if (wasZeroed && restoreOpacityIfZeroed) {
                setHostOpacity(hostKey, 1.0f, context)
            }
            val showAlpha = getHostOpacity(hostKey, context)
            if (isFullSpaceActive) {
                for ((uri, entry) in panels.entries) {
                    if (entry.spec.hostKey != hostKey) continue
                    stashedMonitorUris.remove(uri)
                    runCatching { entry.entity.setEnabled(true) }
                    FullSpaceWindowStereoHelper.syncVisibility(entry.stereoState, true)
                    entry.offViewSinceMs = 0L
                    if (entry.lastFpsCapSent != 0) {
                        entry.lastFpsCapSent = 0
                        entry.streamSession.setDynamicHostFpsCap(0)
                    }
                }
                if (monitorsStashed && batchStashedHostKeys.isEmpty() && stashedMonitorUris.isEmpty() && !stashedLauncherWasVisible) {
                    monitorsStashed = false
                }
                if (panels.values.any { it.spec.hostKey == hostKey }) {
                    pcvrPanelsVisibleInVr = true
                    FullSpaceVrSurfaceController.setPanelsVisibleInVr(true)
                }
                xrSession?.let { applySceneAlphaIfNeeded(it) }
            } else if (monitorsStashed && batchStashedHostKeys.isEmpty() && !stashedLauncherWasVisible) {
                monitorsStashed = false
            }
            StreamWindowRegistry.setHostHidden(hostKey, false, showAlpha)
            refreshControlCenterUi()
        }
    }

    fun isControlCenterVisible(): Boolean = launcherRef?.get()?.isControlCenterMode == true

    internal fun activePanelHostsForControlCenter(): List<ControlCenterHostItem> {
        val out = ArrayList<ControlCenterHostItem>()
        for (entry in panels.values) {
            val sp = entry.spec
            if (sp.hostKey.isEmpty()) continue
            out.add(
                ControlCenterHostItem(
                    hostKey = sp.hostKey,
                    hostName = sp.hostName.ifBlank { sp.ip },
                    ip = sp.ip,
                    port = sp.port,
                    token = sp.token,
                    isVrHost = false,
                    isUsbWired = sp.isUsbWired,
                )
            )
        }
        return out
    }

    internal fun hasDetectedOrActiveVrSpace(): Boolean =
        isPcvrSessionActive() || (launcherRef?.get()?.detectedVrHostsByKey?.isNotEmpty() == true)

    internal fun getVrHostEndpointForControlCenter(): ControlCenterHostItem? {
        if (pcvrVrHostIp.isNotEmpty() && pcvrVrHostPort <= 0) return null
        if (pcvrVrHostIp.isNotEmpty() && pcvrVrHostPort > 0) {
            val act = launcherRef?.get()
            val matchHost = act?.discoveredHosts?.firstOrNull {
                (pcvrVrHostKey.isNotEmpty() && it.hostId == pcvrVrHostKey) || it.ip == pcvrVrHostIp
            } ?: act?.currentHost?.takeIf {
                (pcvrVrHostKey.isNotEmpty() && it.hostId == pcvrVrHostKey) || it.ip == pcvrVrHostIp
            }
            return ControlCenterHostItem(
                hostKey = pcvrVrHostKey.ifEmpty { pcvrVrHostIp },
                hostName = pcvrVrHostName.ifBlank { pcvrVrHostIp },
                ip = pcvrVrHostIp,
                port = pcvrVrHostPort,
                token = pcvrVrAuthToken,
                isVrHost = true,
                isUsbWired = matchHost?.isUsbWired == true,
            )
        }
        val detected = launcherRef?.get()?.primaryDetectedVrHost() ?: return null
        return ControlCenterHostItem(
            hostKey = detected.hostKey,
            hostName = detected.hostName,
            ip = detected.ip,
            port = detected.port,
            token = detected.token,
            isVrHost = true,
            isUsbWired = detected.isUsbWired,
        )
    }

    internal fun isVrFocusedForControlCenter(): Boolean = pcvrLastVrFocusedState

    internal fun isVrVisualHiddenForControlCenter(): Boolean = FullSpaceVrSurfaceController.isVrVisualHidden()

    internal fun setVrVisualHiddenFromControlCenter(
        hidden: Boolean,
        zeroedBySlider: Boolean = false,
        restoreLuminanceIfZeroed: Boolean = true,
    ): Boolean {
        if (!FullSpaceVrSurfaceController.isActive()) return false
        val act = launcherRef?.get()
        if (hidden) {
            if (zeroedBySlider) {
                vrOpacityZeroedBySlider = true
            }
            FullSpaceVrSurfaceController.setVrVisualHidden(true)
            if (pcvrLastVrFocusedState) {
                releaseVrKeyboardFocus(act)
            }
            refreshControlCenterUi()
            return false
        } else {
            val wasZeroed = vrOpacityZeroedBySlider
            vrOpacityZeroedBySlider = false
            var restoredFull = false
            if (wasZeroed && restoreLuminanceIfZeroed && act != null) {
                MonitorControlPrefs.setPcvrLuminance(act, 1.0f)
                FullSpaceVrSurfaceController.updateRuntimeConfig(
                    qualityTier = MonitorControlPrefs.getPcvrQualityTier(act),
                    vrLuminance = 1.0f,
                    cutoutMode = MonitorControlPrefs.getPcvrCutoutMode(act),
                    testPattern = false,
                )
                restoredFull = true
            }
            FullSpaceVrSurfaceController.setVrVisualHidden(false)
            refreshControlCenterUi()
            return restoredFull
        }
    }

    internal fun isVrTextModeForControlCenter(): Boolean = pcvrVrTextMode

    internal fun isAll2dShownForControlCenter(): Boolean = hasAnyVisible2dHost()

    internal fun toggleVrFocusFromUi() {
        val act = launcherRef?.get()
        if (pcvrLastVrFocusedState) {
            releaseVrKeyboardFocus(act)
        } else {
            focusVrForKeyboard(act)
        }
    }

    internal fun toggleStashMonitorsFromControlCenter() {
        if (!hasAnyOpen2dStreams()) return
        val session = xrSession
        if (hasAnyVisible2dHost()) {
            stashAllMonitors(session, includeLauncher = false)
        } else {
            restoreStashedMonitors(session, restoreLauncher = true, restoreAllHosts = true)
        }
    }

    internal fun resolveFocused2dTargetForControlCenter(): Pair<String, String>? {
        val lastUri = StreamWindowRegistry.currentLastInteractedUri()
        panels[lastUri]?.spec?.let { sp ->
            if (sp.hostKey.isNotEmpty()) return sp.hostKey to sp.hostName.ifBlank { sp.ip }
        }
        panels.values.firstOrNull { it.streamSession.isEffectiveWindowFocused }?.spec?.let { sp ->
            if (sp.hostKey.isNotEmpty()) return sp.hostKey to sp.hostName.ifBlank { sp.ip }
        }
        return null
    }

    internal fun togglePcKbFromControlCenter(act: LauncherActivity, host: ControlCenterHostItem) {
        if (PcKeyboardBridge.isRunning && !PcKeyboardBridge.clipboardOnly && PcKeyboardBridge.currentHostId == host.hostKey) {
            HostDisplayProfileStore.setSavedKbShareEnabled(act, host.hostKey, false)
            PcKeyboardBridge.stop(restoreKeyboard = true)
            refreshControlCenterUi()
            return
        }
        if (host.ip.isEmpty() || host.port <= 0 || host.token.isEmpty()) return
        if (!XrDeveloperModeHelper.isAnyDebuggingEnabled(act)) return
        val isUsb = host.isUsbWired || host.ip == "127.0.0.1"
        act.scope.launch(Dispatchers.Main) {
            val adbPort = if (!isUsb && XrDeveloperModeHelper.isWirelessDebuggingEnabled(act)) {
                withContext(Dispatchers.IO) {
                    XrDeveloperModeHelper.discoverLocalAdbPort(act, "_adb-tls-connect._tcp.", 700L)
                }
            } else {
                0
            }
            if (act.isFinishing || act.isDestroyed) return@launch
            PcKeyboardBridge.saveCurrentImeIfExternal(act)
            PcKeyboardBridge.start(
                host.ip,
                host.port,
                host.token,
                act,
                host.hostKey,
                clipOnly = false,
                hostName = host.hostName,
                adbPort = adbPort,
            )
            if (isUsb) {
                PcKeyboardBridge.trySelectImeSilently(act)
            }
            refreshControlCenterUi()
        }
    }

    private fun refreshControlCenterUi() {
        launcherRef?.get()?.let { act ->
            mainHandler.post { act.refreshControlCenterUi() }
        }
    }

    private fun stashAllMonitors(session: Session?, includeLauncher: Boolean = true) {
        val openKeys = openStreamHostKeys()
        val visibleKeys = openKeys.filter { !isHostHidden(it) }
        val mp = if (isFullSpaceActive && session != null) {
            runCatching { activeLauncherPanelEntity(session) }.getOrNull()
        } else {
            null
        }
        val shouldHideLauncher = includeLauncher && mp != null && runCatching { mp.isEnabled() }.getOrDefault(false)
        if (!monitorsStashed) {
            batchStashedHostKeys.clear()
            stashedMonitorUris.clear()
            stashedLauncherWasVisible = shouldHideLauncher
        } else if (shouldHideLauncher) {
            stashedLauncherWasVisible = true
        }
        batchStashedHostKeys.addAll(visibleKeys)
        if (isFullSpaceActive) {
            for ((uri, entry) in panels.entries) {
                if (runCatching { entry.entity.isEnabled() }.getOrDefault(false)) {
                    stashedMonitorUris.add(uri)
                }
            }
        }
        if (batchStashedHostKeys.isEmpty() && !stashedLauncherWasVisible) {
            return
        }
        activeManipulationTokens.clear()
        lastManipulationHeartbeatUptimeMs = 0L
        activePanelManipulationCount = 0
        runCatching { launcherChrome?.closeMenu() }
        for (entry in panels.values) {
            runCatching { entry.chrome.closeMenu() }
        }
        val ctx = launcherRef?.get()
        for (hk in visibleKeys) {
            setHostHidden(
                hostKey = hk,
                hidden = true,
                context = ctx,
                zeroedBySlider = false,
                restoreOpacityIfZeroed = false,
            )
        }
        if (includeLauncher && stashedLauncherWasVisible && isFullSpaceActive && session != null) {
            runCatching { activeLauncherPanelEntity(session).setEnabled(false) }
        }
        monitorsStashed = true
        pcvrPanelsVisibleInVr = false
        FullSpaceVrSurfaceController.setPanelsVisibleInVr(false)
        refreshControlCenterUi()
        if (isFullSpaceActive && FullSpaceVrSurfaceController.isActive()) {
            focusVrForKeyboard(currentLauncher())
        }
        if (isFullSpaceActive && session != null) {
            updateSpatialOverlapAlpha(session)
        }
    }

    private fun restoreStashedMonitors(
        session: Session?,
        restoreLauncher: Boolean = true,
        restoreAllHosts: Boolean = false,
    ) {
        val targets = LinkedHashSet<String>(batchStashedHostKeys)
        if (restoreAllHosts) {
            targets.addAll(openStreamHostKeys().filter { isHostHidden(it) })
        }
        val hadLauncherHidden = stashedLauncherWasVisible
        batchStashedHostKeys.clear()
        stashedMonitorUris.clear()
        stashedLauncherWasVisible = false
        monitorsStashed = false
        pcvrHiddenPanelUris.clear()
        pcvrHidLauncherPanel = false
        pcvrPanelsVisibleInVr = true
        FullSpaceVrSurfaceController.setPanelsVisibleInVr(true)
        val ctx = launcherRef?.get()
        for (hk in targets) {
            setHostHidden(
                hostKey = hk,
                hidden = false,
                context = ctx,
                zeroedBySlider = false,
                restoreOpacityIfZeroed = true,
            )
        }
        if (restoreLauncher && hadLauncherHidden && isFullSpaceActive && session != null) {
            runCatching { activeLauncherPanelEntity(session).setEnabled(true) }
        }
        refreshControlCenterUi()
        if (isFullSpaceActive && session != null) {
            updateSpatialOverlapAlpha(session)
        }
    }

    private fun toggleStashAllMonitorsFromPalmGesture() {
        val session = xrSession ?: return
        if (!isFullSpaceActive) return
        val allHidden = monitorsStashed || (hasAnyOpen2dStreams() && !hasAnyVisible2dHost())
        if (allHidden) {
            restoreStashedMonitors(session, restoreLauncher = true, restoreAllHosts = batchStashedHostKeys.isEmpty())
        } else {
            stashAllMonitors(session, includeLauncher = true)
        }
    }

    private fun resolveEffectivePalmBarLayout(base: PalmBarLayout): PalmBarLayout {
        if (!hasDetectedOrActiveVrSpace() ||
            PalmBarAction.VR_TOGGLE in base.slots ||
            base.rightCount >= PalmBarLayout.MAX_WING
        ) {
            return base
        }
        val next = ArrayList(base.slots)
        val stashIdx = next.indexOf(PalmBarAction.STASH_ALL_MONITORS)
        val muteIdx = next.indexOf(PalmBarAction.SPEAKER_MUTE)
        val insertIdx = when {
            stashIdx >= 0 && muteIdx == stashIdx + 1 -> muteIdx
            muteIdx > base.centerIndex -> muteIdx
            else -> (base.centerIndex + 1).coerceAtMost(next.size)
        }
        next.add(insertIdx, PalmBarAction.VR_TOGGLE)
        val nextCenter = if (insertIdx <= base.centerIndex) base.centerIndex + 1 else base.centerIndex
        return PalmBarLayout.sanitize(next, nextCenter)
    }

    internal fun startDetectedPcvrSession(): Boolean {
        if (isPcvrSessionActive()) {
            if (FullSpaceVrSurfaceController.isVrVisualHidden()) {
                setVrVisualHiddenFromControlCenter(hidden = false, restoreLuminanceIfZeroed = true)
            }
            return true
        }
        val act = launcherRef?.get() ?: return false
        val detected = act.primaryDetectedVrHost() ?: return false
        if (vrOpacityZeroedBySlider || MonitorControlPrefs.getPcvrLuminance(act) < 0.05f) {
            MonitorControlPrefs.setPcvrLuminance(act, 1.0f)
            vrOpacityZeroedBySlider = false
        }
        return startPcvrSession(
            act = act,
            hostIp = detected.ip,
            hostPort = detected.port,
            authToken = detected.token,
            isUsbWired = detected.isUsbWired,
            testPattern = false,
            hostKey = detected.hostKey,
        )
    }

    internal fun toggleVrSessionFromQuickActionOrUi() {
        if (isPcvrSessionActive()) {
            stopPcvrSession(zeroedBySlider = false)
        } else {
            startDetectedPcvrSession()
        }
    }

    private fun executePalmBarAction(action: PalmBarAction) {
        when (action) {
            PalmBarAction.LAUNCHER_TOGGLE -> toggleSummonLauncherInFront(forceShow = false)
            PalmBarAction.PRESETS -> {
                toggleSummonLauncherInFront(forceShow = true)
                mainHandler.post {
                    currentLauncher()?.showLayoutPresetsDialog()
                }
            }
            PalmBarAction.START_MENU -> triggerStartMenuFromPalmGesture()
            PalmBarAction.STASH_ALL_MONITORS -> toggleStashAllMonitorsFromPalmGesture()
            PalmBarAction.SPEAKER_MUTE -> mainHandler.post {
                val act = currentLauncher()
                val prefs = act?.prefs ?: appContextRef?.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
                AudioBridge.toggleMasterAudioMute(prefs)
                act?.refreshControlCenterUi()
            }
            PalmBarAction.VR_TOGGLE -> mainHandler.post {
                toggleVrSessionFromQuickActionOrUi()
            }
            PalmBarAction.MIC_MUTE -> mainHandler.post { currentLauncher()?.onMicButtonClicked() }
            PalmBarAction.FOLLOW_TOGGLE -> {
                if (followedTargets.isNotEmpty()) {
                    for (k in followedTargets.keys.toList()) {
                        toggleFollowMode(k)
                    }
                } else {
                    val lastUri = StreamWindowRegistry.currentLastInteractedUri()
                    val targetKey = when {
                        panels.containsKey(lastUri) -> lastUri
                        else -> panels.entries.firstOrNull { it.value.streamSession.isEffectiveWindowFocused }?.key
                            ?: LAUNCHER_TARGET_KEY
                    }
                    toggleFollowMode(targetKey)
                }
            }
            PalmBarAction.HOME_SPACE -> switchToHomeSpace()
            PalmBarAction.SOFT_KB -> toggleSoftKeyboardFromPalmGesture()
            PalmBarAction.CONTROL_CENTER -> {
                val session = xrSession ?: return
                val act = launcherRef?.get() ?: return
                mainHandler.post {
                    if (isLauncherCurrentlyInFrontOfHead(session) && act.isControlCenterMode) {
                        toggleSummonLauncherInFront(forceShow = false)
                    } else {
                        act.setControlCenterMode(true)
                        toggleSummonLauncherInFront(forceShow = true)
                    }
                }
            }
        }
    }

    private fun scheduleTrackingReconfigureAfterResume(reason: String, delayMs: Long = 180L) {
        resumeReconfigureRunnable?.let { mainHandler.removeCallbacks(it) }
        val r = Runnable {
            resumeReconfigureRunnable = null
            if (!isFullSpaceActive) return@Runnable
            val session = xrSession ?: return@Runnable
            val owner = sessionLifecycleOwner ?: return@Runnable
            val act = launcherRef?.get() ?: return@Runnable
            if (handConfigureInFlight || headConfigureInFlight) return@Runnable
            val now = SystemClock.uptimeMillis()
            if (reason != "lifecycle_resume" &&
                reason != "lifecycle_resume_retry" &&
                (now - lastHandTrackerReconfigureUptimeMs) < 2000L
            ) {
                return@Runnable
            }
            middlePinchRcEnabledCached = isMiddlePinchRightClickPrefEnabled(act)
            refreshPalmGesturePrefs(act)
            val wantHead = hasHeadTrackingPermission(act)
            val wantHand = (middlePinchRcEnabledCached || palmGestureEnabledCached) && hasHandTrackingPermission(act)
            if (!wantHead && !wantHand) return@Runnable
            handConfigureInFlight = true
            lastHandTrackerReconfigureUptimeMs = now
            owner.lifecycleScope.launch(Dispatchers.Default) {
                val nextCfg = session.config.copy(
                    deviceTracking = if (wantHead) DeviceTrackingMode.SPATIAL else session.config.deviceTracking,
                    handTracking = if (wantHand) HandTrackingMode.BOTH else session.config.handTracking,
                )
                val res = runCatching {
                    session.configure(nextCfg)
                }.onFailure { t ->
                    Log.w(TAG, "Resume Session.configure($reason) failed: ${t.message}")
                }.getOrNull()
                withContext(Dispatchers.Main.immediate) {
                    handConfigureInFlight = false
                    if (xrSession !== session) return@withContext
                    if (res is SessionConfigureSuccess) {
                        if (wantHead) {
                            headTrackingConfigured = true
                            if (arDevice == null) {
                                arDevice = runCatching { ArDevice.getInstance(session) }.getOrNull()
                            }
                        }
                        if (wantHand) {
                            handTrackingConfigured = true
                        }
                        handTrackerReconfigureCount++
                        handTrackerReconfigureReason = reason
                        leftHandDetector.reset()
                        rightHandDetector.reset()
                        palmGestureDetector.reset()
                        startHandGestureCollectorsIfReady(session)
                        Log.i(
                            TAG,
                            "Re-configured XR tracking after $reason (count=$handTrackerReconfigureCount, head=$headTrackingConfigured, hand=$handTrackingConfigured)"
                        )
                    } else {
                        Log.i(TAG, "Resume Session.configure($reason) result: $res")
                        if (reason == "lifecycle_resume") {
                            scheduleTrackingReconfigureAfterResume("lifecycle_resume_retry", delayMs = 600L)
                        }
                    }
                }
            }
        }
        resumeReconfigureRunnable = r
        mainHandler.postDelayed(r, delayMs)
    }

    private fun handleHandGestureSample(
        handSide: HandSide,
        detector: FullSpaceHandGestureDetector,
        state: Hand.State,
    ) {
        if (!isFullSpaceActive) return
        val now = SystemClock.uptimeMillis()
        if (state.trackingState == TrackingState.TRACKING) {
            lastAnyHandTrackingSampleUptimeMs = now
        }
        val act = launcherRef?.get()
        val session = xrSession
        if (palmGestureEnabledCached && act != null && session != null && handSide == resolveSecondaryPalmHandSide(act)) {
            if (hasHeadTrackingPermission(act)) {
                ensureHeadTrackingConfiguredIfPermitted(act, session)
                val headPosePerc = runCatching { arDevice?.state?.value?.devicePose }.getOrNull()
                val layout = resolveEffectivePalmBarLayout(palmBarLayoutCached)
                val prevState = lastPalmStateLogged
                val palmAction = palmGestureDetector.onHandState(
                    handState = state,
                    headPosePerc = headPosePerc,
                    handSide = handSide,
                    layout = layout,
                    nowUptimeMs = now,
                )
                val curState = palmGestureDetector.state
                if (curState != prevState) {
                    lastPalmStateLogged = curState
                    if (curState == FullSpacePalmGestureDetector.PalmState.ARMED && !loggedPalmNormalSanity) {
                        loggedPalmNormalSanity = true
                        Log.i(
                            TAG,
                            "Palm gesture armed (side=$handSide, palmDot=${palmGestureDetector.lastPalmDot}, " +
                                "fovDot=${palmGestureDetector.lastFovDot}, dist=${palmGestureDetector.lastHeadPalmDist}, " +
                                "quatAgreement=${palmGestureDetector.lastQuatAgreement})"
                        )
                    } else if (curState == FullSpacePalmGestureDetector.PalmState.ARMED ||
                        curState == FullSpacePalmGestureDetector.PalmState.PINCHING
                    ) {
                        Log.i(
                            TAG,
                            "Palm gesture state $prevState -> $curState (k=${palmGestureDetector.selectedOffsetK}, " +
                                "expanded=${palmGestureDetector.barExpanded}, u=${palmGestureDetector.lastU}, v=${palmGestureDetector.lastV})"
                        )
                    }
                }
                if (palmAction != null) {
                    Log.i(TAG, "Palm gesture fired: $palmAction (side=$handSide)")
                    val hud = palmHudController ?: FullSpacePalmHudController(act).also { palmHudController = it }
                    hud.notifyFired(palmAction, now)
                    executePalmBarAction(palmAction)
                }
                val launcherInFront = isLauncherCurrentlyInFrontOfHead(session)
                val hud = palmHudController
                val leftStickGuideActive = FullSpaceVrSurfaceController.getStickGuideState(0)?.active == true
                if (leftStickGuideActive && palmGestureDetector.state == FullSpacePalmGestureDetector.PalmState.ARMED) {
                    hud?.hide()
                } else if (palmGestureDetector.state != FullSpacePalmGestureDetector.PalmState.IDLE || hud != null) {
                    val activeHud = hud ?: FullSpacePalmHudController(act).also { palmHudController = it }
                    val curHostKey = act.currentHostKey()
                    val dyn = PalmHudDynamicState(
                        launcherVisibleInFront = launcherInFront,
                        speakerOn = AudioBridge.isMasterAudioAnyActive,
                        micOn = AudioBridge.isMicOn(curHostKey),
                        monitorsStashed = monitorsStashed || (hasAnyOpen2dStreams() && !hasAnyVisible2dHost()),
                        followActive = followedTargets.isNotEmpty(),
                        controlCenterOpen = launcherInFront && act.isControlCenterMode,
                        vrActive = isPcvrSessionActive(),
                    )
                    activeHud.update(
                        session = session,
                        detector = palmGestureDetector,
                        headPosePerc = headPosePerc,
                        layout = layout,
                        dyn = dyn,
                        nowUptimeMs = now,
                    )
                }
                val palmPinchingOrRecent =
                    (palmGestureDetector.state == FullSpacePalmGestureDetector.PalmState.PINCHING) ||
                        (palmGestureDetector.lastFiredUptimeMs > 0L && (now - palmGestureDetector.lastFiredUptimeMs) in 0L..260L)
                val palmArmedOnly =
                    (palmGestureDetector.state == FullSpacePalmGestureDetector.PalmState.ARMED) && !palmPinchingOrRecent
                if (FullSpaceVrSurfaceController.isActive()) {
                    val secSideInt = if (handSide == HandSide.LEFT) 0 else 1
                    FullSpaceVrSurfaceController.setPalmSuppressHandSide(
                        if (palmPinchingOrRecent || palmArmedOnly) secSideInt else -1,
                        indexOnly = palmArmedOnly,
                    )
                }
                if (palmGestureDetector.isActiveOrRecent(now, graceMs = 150L)) {
                    detector.reset()
                    return
                }
            }
        } else if (!palmGestureEnabledCached && FullSpaceVrSurfaceController.isActive()) {
            FullSpaceVrSurfaceController.setPalmSuppressHandSide(-1)
        }
        if (FullSpaceVrSurfaceController.isActive() && !isDesk2xrGestureModeActiveInPcvr(now)) {
            detector.reset()
            return
        }
        if (!middlePinchRcEnabledCached) return
        val hovered = activeHandHoveredSession?.get()
        val hoveredFresh = hovered != null && hovered.isHandRayHovering && (now - hovered.lastHandHoverUptimeMs <= 450L)
        when (detector.onHandStateAction(state, now)) {
            FullSpaceHandGestureDetector.GestureAction.MIDDLE_PINCH_RIGHT_CLICK -> {
                if (hoveredFresh) {
                    hovered?.fireStabilizedRightClickFromGesture()
                }
            }
            FullSpaceHandGestureDetector.GestureAction.RING_PINCH_SOFT_KB -> {
                val target = (if (hoveredFresh) hovered else null)
                    ?: panels.values.firstOrNull { it.streamSession.isEffectiveWindowFocused }?.streamSession
                    ?: panels.values.firstOrNull { it.spec.type != "shell" }?.streamSession
                target?.openSoftKeyboardFromControl()
            }
            FullSpaceHandGestureDetector.GestureAction.NONE -> {}
        }
    }

    private fun stopHandGestureTracking(disableInSession: Boolean) {
        leftHandJob?.cancel()
        leftHandJob = null
        rightHandJob?.cancel()
        rightHandJob = null
        leftHandDetector.reset()
        rightHandDetector.reset()
        palmGestureDetector.reset()
        lastPalmStateLogged = FullSpacePalmGestureDetector.PalmState.IDLE
        palmHudController?.dispose()
        palmHudController = null
        vrStickGuideController?.hideAll()
        focusFrameAnimatingTargetUri = ""
        focusFrameController?.hide()
        activeHandHoveredSession = null
        FullSpaceVrSurfaceController.setPalmSuppressHandSide(-1)
        resumeReconfigureRunnable?.let { mainHandler.removeCallbacks(it) }
        resumeReconfigureRunnable = null
        handConfigureInFlight = false
        if (disableInSession && handTrackingConfigured) {
            val s = xrSession
            val owner = sessionLifecycleOwner
            handTrackingConfigured = false
            if (s != null && owner != null) {
                owner.lifecycleScope.launch(Dispatchers.Default) {
                    runCatching {
                        s.configure(s.config.copy(handTracking = HandTrackingMode.DISABLED))
                    }.onFailure { t ->
                        Log.i(TAG, "Async hand tracking disable skipped: ${t.message}")
                    }
                }
            }
        } else {
            handTrackingConfigured = false
        }
    }

    private fun onSpatialCapabilitiesChanged(session: Session, caps: Set<SpatialCapability>) {
        val nowFull = caps.contains(SpatialCapability.SPATIAL_UI)
        val wasFull = isFullSpaceActive
        isFullSpaceActive = nowFull

        if (nowFull && !wasFull) {
            workspaceScale = resolveInitialWorkspaceScale(session)
            Log.i(TAG, "Entered Full Space mode (initialScale=$workspaceScale, lastRecScale=$lastRecommendedScale)")
            mainHandler.removeCallbacks(entryWatchdogRunnable)
            mainHandler.removeCallbacks(exitWatchdogRunnable)
            pendingFullSpaceEntryRequest = false
            userRequestedHomeSpace = false
            setupLauncherInFullSpace(session)
            launcherRef?.get()?.let { requestAsyncHandTrackingConfigure(it, session) }
            startMotionAlphaLoop()
            AudioBridge.onFullSpaceRoutingChanged()

            val hasScaleOrPose = lastRecommendedScale != null || lastRecommendedPose != null
            if (hasScaleOrPose) {
                completePendingFullSpaceSpawnAndLayout(session)
            } else {
                mainHandler.removeCallbacks(poseWaitFallbackRunnable)
                mainHandler.postDelayed(poseWaitFallbackRunnable, POSE_WAIT_FALLBACK_MS)
            }
            notifySpaceListeners(true)
            if (AuraPerfWindowManager.isHomeActivityOpen()) {
                val la = launcherRef?.get()
                if (la != null && !la.isDestroyed) {
                    mainHandler.post { openPerfMonitorPanel(la) }
                }
            }
            pcvrPendingStartRunnable?.let { pending ->
                mainHandler.removeCallbacks(pending)
                mainHandler.post(pending)
            }
        } else if (!nowFull && wasFull) {
            Log.i(TAG, "Exited Full Space mode -> scheduling clean Home Space task recycle (all monitors closed)")
            mainHandler.removeCallbacks(entryWatchdogRunnable)
            mainHandler.removeCallbacks(poseWaitFallbackRunnable)
            mainHandler.removeCallbacks(exitWatchdogRunnable)
            stopMotionAlphaLoop()
            AudioBridge.onFullSpaceRoutingChanged()
            pendingReturnToHomeSpecs = emptyList()
            suppressAutoOpenAfterFullSpaceExit = true
            val shouldReopenPerf = (perfMonitorPanelEntity != null) || reopenPerfMonitorOnHomeExit
            finalizeExitToCleanHomeSpace(emptyList())
            if (shouldReopenPerf) {
                reopenPerfMonitorOnHomeExit = false
                appContextRef?.let { ctx ->
                    mainHandler.postDelayed({ AuraPerfWindowManager.openInHomeSpace(ctx) }, 450L)
                }
            }
        } else if (nowFull != wasFull) {
            AudioBridge.onFullSpaceRoutingChanged()
            notifySpaceListeners(nowFull)
        }
    }

    private fun finalizeExitToCleanHomeSpace(toRestore: List<FullSpaceStreamSpec>) {
        if (recyclingToHomeSpace) return
        recyclingToHomeSpace = true
        isFullSpaceActive = false
        userRequestedHomeSpace = false
        pendingFullSpaceEntryRequest = false
        pendingFullSpaceInitialBatch = false
        stopFollowLoop()
        stopHandGestureTracking(disableInSession = false)
        stopMotionAlphaLoop()
        followedTargets.clear()
        disposeAllGroupShields()
        groupPlacements.clear()
        activeGroupShieldGesture = null
        activeGroupSurfaceGesture = null
        val act = launcherRef?.get()
        val snapSource = currentLauncher() ?: act
        if (act != null && !act.isDestroyed) {
            recycledLauncherSnapshot = snapSource?.captureRecycleSnapshot()
        }
        suppressAutoOpenAfterFullSpaceExit = true
        pendingHomeRestoreAfterRecycle = emptyList()
        cleanupAllPanels()
        detachLauncherChrome()
        try {
            xrSession?.scene?.mainPanelEntity?.setEnabled(true)
            xrSession?.scene?.mainPanelEntity?.setScale(1f, Space.ACTIVITY)
        } catch (_: Throwable) {
        }
        teardownSessionOnly()
        notifySpaceListeners(false)

        if (act == null || act.isDestroyed) {
            recyclingToHomeSpace = false
            return
        }
        val appCtx = act.applicationContext
        val taintedTaskId = act.taskId
        launcherRef = null

        try {
            StreamWindowRegistry.closeAll(appCtx)
        } catch (_: Throwable) {
        }
        try {
            act.finishAndRemoveTask()
        } catch (_: Throwable) {
            try { act.finish() } catch (_: Throwable) {}
        }
        val am = appCtx.getSystemService(ActivityManager::class.java)
        if (am != null) {
            for (t in am.appTasks) {
                try {
                    t.finishAndRemoveTask()
                } catch (_: Throwable) {
                }
            }
        }

        pollUntilCleanTaskAndRelaunch(appCtx, taintedTaskId, attempt = 0)
    }

    private fun pollUntilCleanTaskAndRelaunch(appCtx: Context, taintedTaskId: Int, attempt: Int) {
        val am = appCtx.getSystemService(ActivityManager::class.java)
        val remaining = if (am != null) {
            am.appTasks.count { t ->
                val info = try { t.taskInfo } catch (_: Throwable) { null }
                info != null && (info.taskId == taintedTaskId || info.baseIntent?.component?.className == LauncherActivity::class.java.name)
            }
        } else {
            0
        }
        if (remaining > 0 && attempt < RECYCLE_MAX_POLLS) {
            if (am != null && attempt % 3 == 0) {
                for (t in am.appTasks) {
                    try { t.finishAndRemoveTask() } catch (_: Throwable) {}
                }
            }
            mainHandler.postDelayed(
                { pollUntilCleanTaskAndRelaunch(appCtx, taintedTaskId, attempt + 1) },
                RECYCLE_POLL_MS
            )
            return
        }
        Log.i(TAG, "Tainted task #$taintedTaskId cleared (remaining=$remaining, attempts=$attempt); launching clean Home Space task")
        mainHandler.postDelayed({
            try {
                val launchIntent = Intent(appCtx, LauncherActivity::class.java).apply {
                    addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TOP)
                }
                appCtx.startActivity(launchIntent)
            } catch (t: Throwable) {
                Log.e(TAG, "Clean Home Space relaunch failed: ${t.message}")
                recyclingToHomeSpace = false
            }
        }, RECYCLE_SETTLE_MS)
    }

    private fun capForHomeSpace(act: LauncherActivity, toRestore: List<FullSpaceStreamSpec>): List<FullSpaceStreamSpec> =
        if (toRestore.size > 4) {
            Toast.makeText(
                act,
                "Home Space shows up to 4 monitor windows alongside the control panel",
                Toast.LENGTH_SHORT
            ).show()
            toRestore.take(4)
        } else {
            toRestore
        }

    private fun restoreHomeSpaceStreamsIfAny(toRestore: List<FullSpaceStreamSpec>) {
        if (toRestore.isEmpty()) return
        val act = launcherRef?.get() ?: return
        if (act.isFinishing || act.isDestroyed) return
        val capped = capForHomeSpace(act, toRestore)
        mainHandler.postDelayed({
            act.reopenStreamsInHomeSpace(capped)
        }, 280L)
    }

    private fun completePendingFullSpaceSpawnAndLayout(session: Session) {
        mainHandler.removeCallbacks(poseWaitFallbackRunnable)
        headPoseWaitScheduledRunnable?.let { mainHandler.removeCallbacks(it) }
        headPoseWaitScheduledRunnable = null
        if (!pendingFullSpaceInitialBatch) return
        val act = launcherRef?.get()
        if (headPoseWaitRetries < 12 &&
            act != null &&
            ContextCompat.checkSelfPermission(act, PERM_HEAD_TRACKING) == PackageManager.PERMISSION_GRANTED &&
            queryHeadYawPoseInActivitySpace(session) == null
        ) {
            headPoseWaitRetries++
            val retry = Runnable {
                headPoseWaitScheduledRunnable = null
                if (xrSession === session && isFullSpaceActive && pendingFullSpaceInitialBatch) {
                    completePendingFullSpaceSpawnAndLayout(session)
                }
            }
            headPoseWaitScheduledRunnable = retry
            mainHandler.postDelayed(retry, 50L)
            return
        }
        val mpu = activitySpaceMetersPerUnit(session)
        val viewerRef = resolveWorkspaceViewerRefPose(session, forceRefresh = true)
        pendingFullSpaceInitialBatch = false
        val specsToSpawn = pendingMoveToFullSpaceSpecs
        val topoMap = pendingMoveToFullSpaceTopology
        pendingMoveToFullSpaceSpecs = emptyList()
        pendingMoveToFullSpaceTopology = emptyMap()

        if (specsToSpawn.isNotEmpty()) {
            for (spec in specsToSpawn) {
                val resolvedTopo = topoMap[spec.hostKey]?.takeIf { it.isNotEmpty() }
                    ?: specsToSpawn.asSequence()
                        .filter { it.hostKey == spec.hostKey }
                        .map { decodeMonitorsTopologyJson(it.overlayMonitorsJson) }
                        .firstOrNull { it.isNotEmpty() }
                        .orEmpty()
                openStreamPanel(
                    spec = spec,
                    hostTopology = resolvedTopo,
                    deferLayout = true,
                )
            }
            applyTidyWorkspaceLayout(session, respectSavedCustom = true)
            launcherInitialPlacementDone = true
            Log.i(TAG, "Spawned ${specsToSpawn.size} Full Space windows with topology-aware arc layout")
        } else {
            if (!launcherInitialPlacementDone) {
                val recPose = lastRecommendedPose?.takeIf { isFinitePose(it) }
                if (panels.isEmpty() && recPose != null) {
                    try {
                        val lp = activeLauncherPanelEntity(session)
                        val sc = resolveLauncherScale(session)
                        val mpSize = runCatching { lp.size }.getOrDefault(FloatSize2d(0.55f, 0.38f))
                        lp.setScale(sc, Space.ACTIVITY)
                        lp.setPose(recPose, Space.ACTIVITY)
                        syncReformBounds(launcherMovable, launcherResizable, mpSize.width, mpSize.height)
                        launcherChrome?.updateForParentSize(mpSize.width, mpSize.height)
                        workspaceAnchorPose = levelPose(recPose)
                    } catch (_: Throwable) {
                        workspaceAnchorPose = computeAnchorFromViewerRef(viewerRef, mpu)
                    }
                } else {
                    positionLauncherForMonitors(session, hasOpenMonitors = panels.isNotEmpty())
                }
                launcherInitialPlacementDone = true
            }
        }
        if (act != null && isMiddlePinchRightClickPrefEnabled(act) && !hasHandTrackingPermission(act)) {
            val prefs = act.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
            if (!prefs.getBoolean(PREF_HAND_PERM_PROMPTED, false)) {
                prefs.edit().putBoolean(PREF_HAND_PERM_PROMPTED, true).apply()
                mainHandler.postDelayed({
                    if (isFullSpaceActive && xrSession === session && !act.isFinishing && !act.isDestroyed &&
                        !hasHandTrackingPermission(act)
                    ) {
                        ActivityCompat.requestPermissions(act, arrayOf(PERM_HAND_TRACKING), REQ_HAND_TRACKING_GESTURE)
                    }
                }, 650L)
            }
        }
    }

    fun isPcvrSessionActive(): Boolean = FullSpaceVrSurfaceController.isActive()

    fun isPcvrStartPending(): Boolean = (pcvrPendingStartRunnable != null)

    fun isPcvrSessionActiveForHost(hostKey: String, hostIp: String): Boolean {
        if (!isPcvrSessionActive()) return false
        if (hostKey.isNotEmpty() && pcvrVrHostKey.isNotEmpty() && pcvrVrHostKey == hostKey) return true
        if (hostIp.isNotEmpty() && pcvrVrHostIp.isNotEmpty() && pcvrVrHostIp == hostIp) return true
        return false
    }

    fun isPcvrPromptShowing(): Boolean =
        pcvrPromptEntity != null || (pcvrHomePromptDialog?.isShowing == true)

    fun getPcvrSessionStatus(): String = FullSpaceVrSurfaceController.statusText()

    private fun setPcvrDesktopPanelsHidden(session: Session, hide: Boolean, clearRecords: Boolean = false) {
        if (hide) {
            stashAllMonitors(session)
        } else {
            restoreStashedMonitors(session, restoreLauncher = true)
            if (clearRecords) {
                pcvrHiddenPanelUris.clear()
                pcvrHidLauncherPanel = false
            }
        }
    }

    private fun restorePcvrHiddenDesktopPanels(session: Session? = xrSession) {
        if (session != null) {
            if (monitorsStashed || pcvrHiddenPanelUris.isNotEmpty() || pcvrHidLauncherPanel) {
                restoreStashedMonitors(session, restoreLauncher = true)
            }
        } else {
            batchStashedHostKeys.clear()
            stashedMonitorUris.clear()
            stashedLauncherWasVisible = false
            monitorsStashed = false
            pcvrHiddenPanelUris.clear()
            pcvrHidLauncherPanel = false
            pcvrPanelsVisibleInVr = false
            FullSpaceVrSurfaceController.setPanelsVisibleInVr(false)
        }
    }

    fun stopPcvrSession(zeroedBySlider: Boolean = false) {
        val prevKey = pcvrVrHostKey
        val autoMicKey = pcvrAutoEnabledHostMicKey
        pcvrAutoEnabledHostMicKey = ""
        val prevIp = pcvrVrHostIp
        val prevPort = pcvrVrHostPort
        val prevToken = pcvrVrAuthToken
        val prevName = pcvrVrHostName
        launcherRef?.get()?.let { act ->
            if (prevKey.isNotEmpty() && prevIp.isNotEmpty() && prevPort > 0 && prevToken.isNotEmpty() &&
                autoMicKey == prevKey && AudioBridge.isMicOn(prevKey)
            ) {
                AudioBridge.updateConfig(
                    ip = prevIp,
                    port = prevPort,
                    token = prevToken,
                    spk = AudioBridge.isSpeakerOn(prevKey),
                    mic = false,
                    mutePc = AudioBridge.mutePcOn,
                    context = act,
                    hostId = prevKey,
                    hostName = prevName,
                )
            }
        }
        if (prevIp.isNotEmpty() && prevPort > 0 && prevToken.isNotEmpty()) {
            pcvrAppAudioMutedEndpoint = ControlCenterHostItem(
                hostKey = prevKey,
                hostName = prevName,
                ip = prevIp,
                port = prevPort,
                token = prevToken,
                isVrHost = true,
            )
            pushVrAppAudioMutedAsync(prevIp, prevPort, prevToken, muted = true)
        }
        pcvrPendingStartRunnable?.let { mainHandler.removeCallbacks(it) }
        pcvrPendingStartRunnable = null
        stopPcvrFocusLoop()
        pcvrVrTextMode = false
        dismissVrTextModeInputBar(resumeVrFocus = false)
        vrOpacityZeroedBySlider = zeroedBySlider
        PcKeyboardBridge.setVrKeyboardFocus(false)
        pcvrSurfaceHovered = false
        pcvrVrHostKey = ""
        pcvrVrHostIp = ""
        pcvrVrHostPort = 0
        pcvrVrAuthToken = ""
        pcvrVrHostName = ""
        FullSpaceVrSurfaceController.setPalmSuppressHandSide(-1)
        FullSpaceVrSurfaceController.stop()
        vrStickGuideController?.dispose()
        vrStickGuideController = null
        disposeVrStatusToast()
        disposeVrTextHud()
        restorePcvrHiddenDesktopPanels(xrSession)
        refreshControlCenterUi()
        launcherRef?.get()?.let { act ->
            if (prevKey.isNotEmpty()) {
                act.markVrPromptDismissedForHost(prevKey)
            }
            mainHandler.post { act.refreshVrTileInAppGrid() }
        }
    }

    internal fun toggleVrTextModeFromInput() {
        if (!FullSpaceVrSurfaceController.isActive()) return
        val runToggle = {
            if (FullSpaceVrSurfaceController.isActive()) {
                val nextMode = !pcvrVrTextMode
                if (nextMode) {
                    pcvrVrTextMode = true
                    pcvrLastVrFocusedState = true
                    FullSpaceVrSurfaceController.setVrFocused(true, force = true)
                    FullSpaceVrSurfaceController.setVrTextMode(true, force = true)
                    StreamWindowRegistry.clearInteractedStreamFocus()
                    // Release raw VR key forwarding so PcKeyboardBridge routes Windows IME into our F2 input target.
                    PcKeyboardBridge.setVrKeyboardFocus(false)
                    val ja = (launcherRef?.get() ?: appContextRef)?.let { AppI18n.resolvedCode(it).startsWith("ja") } ?: false
                    if (PcKeyboardBridge.isRunning && !PcKeyboardBridge.clipboardOnly) {
                        dismissVrTextModeInputBarIfEntityOnly()
                        vrTextHudBuffer.reset()
                        vrTextHudActive = true
                        val session = xrSession
                        val ctx = currentLauncher() ?: appContextRef
                        if (session != null && ctx != null) {
                            val ctrl = vrTextHudController ?: FullSpaceVrTextHudController(ctx).also {
                                vrTextHudController = it
                            }
                            ctrl.show(isJa = ja)
                            ctrl.updatePose(session, queryLiveHeadPoseInActivitySpace(session))
                            startVrTextHudTicker()
                        }
                        FullSpaceVrSurfaceController.setSuppressHandClicks(isDesk2xrGestureModeActiveInPcvr())
                        PcKeyboardBridge.refreshRemoteStreamFocusState()
                        Log.i(TAG, "VR keyboard mode -> TYPE (zero-collision HUD open)")
                    } else {
                        launcherRef?.get()?.let { showVrTextModeInputBar(it) }
                        Log.i(TAG, "VR keyboard mode -> TYPE (fallback EditText bar open)")
                    }
                    refreshControlCenterUi()
                    showVrBriefStatusToast(
                        text = if (ja) "文字入力モード (F2)" else "Type Mode (F2)",
                        accentOn = true,
                    )
                } else {
                    dismissVrTextModeInputBar(resumeVrFocus = true, showMoveToast = true)
                    Log.i(TAG, "VR keyboard mode -> MOVE (VR text input closed)")
                }
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            runToggle()
        } else {
            mainHandler.post(runToggle)
        }
    }

    private fun syncVrTextHudContent(statusBadge: String? = null) {
        val ctrl = vrTextHudController ?: return
        ctrl.updateContent(
            committed = vrTextHudBuffer.committedText(),
            cursor = vrTextHudBuffer.cursor,
            composing = vrTextHudBuffer.composing,
            statusBadge = statusBadge,
        )
    }

    private fun sendVrTextUnicodeAsync(text: String) {
        val ipSnap = pcvrVrHostIp
        val portSnap = pcvrVrHostPort
        val tokSnap = pcvrVrAuthToken
        val ja = (launcherRef?.get() ?: appContextRef)?.let { AppI18n.resolvedCode(it).startsWith("ja") } ?: false
        syncVrTextHudContent(statusBadge = if (ja) "送信中..." else "Sending...")
        vrTextSendExecutor.execute {
            val ok = runCatching {
                Desk2XRProtocol.sendHostVrTypeText(
                    ip = ipSnap,
                    port = portSnap,
                    token = tokSnap,
                    text = text,
                    pressEnter = false,
                )
            }.getOrDefault(false)
            mainHandler.post {
                if (vrTextHudActive) {
                    val badge = if (ok) {
                        if (ja) "送信済み ✓" else "Sent ✓"
                    } else {
                        if (ja) "送信失敗" else "Send failed"
                    }
                    vrTextHudController?.flashStatus(badge)
                }
            }
        }
    }

    internal fun handleVrTextHudComposingFromPc(text: String): Boolean {
        if (!isVrTextHudActive()) return false
        vrTextHudBuffer.setComposing(text)
        syncVrTextHudContent()
        return true
    }

    internal fun handleVrTextHudCommitFromPc(text: String): Boolean {
        if (!isVrTextHudActive()) return false
        vrTextHudBuffer.commitText(text)
        syncVrTextHudContent()
        return true
    }

    internal fun handleVrTextHudKeyActionFromPc(arg1: Int, payload: String): Boolean {
        if (!isVrTextHudActive()) return false
        val act = arg1 and 0xFF
        val shift = (arg1 and PcKeyboardBridge.MOD_SHIFT) != 0
        val ctrl = (arg1 and PcKeyboardBridge.MOD_CTRL) != 0
        val alt = (arg1 and PcKeyboardBridge.MOD_ALT) != 0
        val action = vrTextHudBuffer.handleKeyAction(act, shift, ctrl, alt, payload)
        syncVrTextHudContent()
        when (action) {
            is VrTextHudAction.SendUnicodeText -> sendVrTextUnicodeAsync(action.text)
            is VrTextHudAction.ForwardVrKey -> {
                val badge = when (action.vk) {
                    0x08 -> "VR ⌫"
                    0x0D -> "VR ↵"
                    0x2E -> "VR ⌦"
                    0x25 -> "VR ◀"
                    0x27 -> "VR ▶"
                    else -> "VR"
                }
                sendVrTextControlKeyFromOverlay(action.vk, badge, action.isExt)
            }
            VrTextHudAction.ExitMode -> dismissVrTextModeInputBar(resumeVrFocus = true, showMoveToast = true)
            VrTextHudAction.None -> {}
        }
        return true
    }

    private fun disposeVrTextHud() {
        vrTextHudActive = false
        vrTextHudBuffer.reset()
        vrTextHudTickRunnable?.let { mainHandler.removeCallbacks(it) }
        vrTextHudTickRunnable = null
        vrTextHudController?.dispose()
        vrTextHudController = null
    }

    private fun startVrTextHudTicker() {
        vrTextHudTickRunnable?.let { mainHandler.removeCallbacks(it) }
        val r = object : Runnable {
            override fun run() {
                val ctrl = vrTextHudController ?: run {
                    vrTextHudTickRunnable = null
                    return
                }
                val session = xrSession
                if (!vrTextHudActive || !isFullSpaceActive || session == null) {
                    ctrl.hide()
                    vrTextHudTickRunnable = null
                    return
                }
                ctrl.updatePose(session, queryLiveHeadPoseInActivitySpace(session))
                mainHandler.postDelayed(this, 16L)
            }
        }
        vrTextHudTickRunnable = r
        mainHandler.postDelayed(r, 16L)
    }

    private fun sendVrTextControlKeyFromOverlay(vk: Int, statusLabel: String, isExt: Boolean = false) {
        if (!FullSpaceVrSurfaceController.isActive() || !pcvrVrTextMode) return
        FullSpaceVrSurfaceController.setVrFocused(true, force = true)
        FullSpaceVrSurfaceController.setVrTextMode(true, force = true)
        FullSpaceVrSurfaceController.sendVrKeyEvent(vk, true, isExt)
        mainHandler.postDelayed({
            FullSpaceVrSurfaceController.sendVrKeyEvent(vk, false, isExt)
        }, 16L)
        val updateStatus = {
            if (vrTextHudActive) {
                vrTextHudController?.flashStatus(statusLabel)
            }
            if (vrTextInputPanelEntity != null) {
                vrTextInputStatusRef?.get()?.text = statusLabel
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            updateStatus()
        } else {
            mainHandler.post(updateStatus)
        }
    }

    internal fun sendVrTextBackspaceFromOverlay() {
        sendVrTextControlKeyFromOverlay(0x08, "VR ⌫")
    }

    internal fun sendVrTextEnterFromOverlay() {
        sendVrTextControlKeyFromOverlay(0x0D, "VR ↵")
    }

    private fun reclaimInputFocusForVrTextBar(act: LauncherActivity, edit: android.widget.EditText) {
        if (vrTextInputPanelEntity == null) return
        val needReclaim = !vrTextInputActiveFocus || PcKeyboardBridge.vrKeyboardFocused || !edit.hasFocus()
        vrTextInputActiveFocus = true
        StreamWindowRegistry.clearInteractedStreamFocus()
        if (PcKeyboardBridge.vrKeyboardFocused) {
            PcKeyboardBridge.setVrKeyboardFocus(false)
        }
        if (FullSpaceVrSurfaceController.isActive()) {
            FullSpaceVrSurfaceController.setVrFocused(true, force = true)
            FullSpaceVrSurfaceController.setVrTextMode(true, force = true)
        }
        if (needReclaim) {
            edit.requestFocus()
            val imm = act.getSystemService(Context.INPUT_METHOD_SERVICE) as? android.view.inputmethod.InputMethodManager
            if (PcKeyboardBridge.isRunning && !PcKeyboardBridge.clipboardOnly) {
                runCatching { imm?.restartInput(edit) }
                PcKeyboardBridge.sendEditorState(true, externalWindowFocused = false)
            } else {
                runCatching {
                    imm?.showSoftInput(edit, android.view.inputmethod.InputMethodManager.SHOW_IMPLICIT)
                }
            }
        }
    }

    private fun dismissVrTextModeInputBar(resumeVrFocus: Boolean, showMoveToast: Boolean = false) {
        vrTextHudActive = false
        vrTextHudBuffer.reset()
        vrTextHudTickRunnable?.let { mainHandler.removeCallbacks(it) }
        vrTextHudTickRunnable = null
        vrTextHudController?.hide()
        vrTextInputActiveFocus = false
        vrTextInputEditRef = null
        vrTextInputStatusRef = null
        val ent = vrTextInputPanelEntity
        vrTextInputPanelEntity = null
        if (ent != null) {
            runCatching { ent.dispose() }
        }
        pcvrVrTextMode = false
        val vrActiveNow = FullSpaceVrSurfaceController.isActive()
        if (vrActiveNow) {
            FullSpaceVrSurfaceController.setVrTextMode(false, force = true)
            if (resumeVrFocus && pcvrLastVrFocusedState) {
                PcKeyboardBridge.setVrKeyboardFocus(true)
                FullSpaceVrSurfaceController.setVrFocused(true, force = true)
                FullSpaceVrSurfaceController.setSuppressHandClicks(isDesk2xrGestureModeActiveInPcvr())
            }
        }
        PcKeyboardBridge.refreshRemoteStreamFocusState()
        refreshControlCenterUi()
        if (showMoveToast && vrActiveNow) {
            val ja = (launcherRef?.get() ?: appContextRef)?.let { AppI18n.resolvedCode(it).startsWith("ja") } ?: false
            showVrBriefStatusToast(
                text = if (ja) "操作モード (F2)" else "Move Mode (F2)",
                accentOn = false,
            )
        }
    }

    private fun showVrTextModeInputBar(act: LauncherActivity) {
        dismissVrTextModeInputBarIfEntityOnly()
        val session = xrSession ?: return
        val mpu = activitySpaceMetersPerUnit(session)
        val isJa = AppI18n.resolvedCode(act).startsWith("ja")

        fun dp(v: Int): Int = act.dpPx(v)

        val card = LinearLayout(act).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(16), dp(12), dp(16), dp(12))
            background = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = dp(16).toFloat()
                setColor(Color.parseColor("#EA0E131D"))
                setStroke(dp(1), Color.parseColor("#6638BDF8"))
            }
        }

        val header = LinearLayout(act).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT,
            )
        }

        fun makePill(label: String, bgHex: String, fgHex: String): TextView = TextView(act).apply {
            text = label
            textSize = 11.5f
            setTextColor(Color.parseColor(fgHex))
            setPadding(dp(10), dp(5), dp(10), dp(5))
            background = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = dp(999).toFloat()
                setColor(Color.parseColor(bgHex))
                setStroke(dp(1), Color.parseColor("#33FFFFFF"))
            }
            isClickable = true
            isFocusable = false
        }

        val titleView = TextView(act).apply {
            text = if (isJa) "VR テキスト入力 (F2)" else "VR Text Input (F2)"
            textSize = 12.5f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor("#E2E8F0"))
        }
        val spacer = View(act).apply {
            layoutParams = LinearLayout.LayoutParams(0, 1, 1f)
        }
        val closeBtn = makePill("×", "#1E293B", "#E2E8F0")

        val hintText = TextView(act).apply {
            textSize = 10.5f
            setTextColor(Color.parseColor("#94A3B8"))
            text = if (isJa) "左端⌫: VR削除 / 空Enter: VR確定" else "Start ⌫: del VR / Empty Enter: VR Enter"
        }
        val statusText = TextView(act).apply {
            textSize = 11f
            setTextColor(Color.parseColor("#38BDF8"))
            text = ""
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                marginStart = dp(10)
            }
        }
        val edit = android.widget.EditText(act).apply {
            hint = if (isJa) {
                "多言語入力 → Enterで送信 / 左端BackspaceでVR側を削除"
            } else {
                "Type text → Enter to send / Backspace at start deletes in VR"
            }
            setTextColor(Color.parseColor("#F8FAFC"))
            setHintTextColor(Color.parseColor("#64748B"))
            textSize = 14f
            maxLines = 3
            minLines = 2
            gravity = Gravity.TOP or Gravity.START
            imeOptions = android.view.inputmethod.EditorInfo.IME_ACTION_SEND or
                android.view.inputmethod.EditorInfo.IME_FLAG_NO_EXTRACT_UI
            inputType = android.text.InputType.TYPE_CLASS_TEXT or
                android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE or
                android.text.InputType.TYPE_TEXT_FLAG_AUTO_CORRECT
            filters = arrayOf(android.text.InputFilter.LengthFilter(512))
            setPadding(dp(12), dp(8), dp(12), dp(8))
            background = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = dp(10).toFloat()
                setColor(Color.parseColor("#111827"))
                setStroke(dp(1), Color.parseColor("#334155"))
            }
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                0,
                1f,
            ).apply {
                topMargin = dp(8)
                bottomMargin = dp(8)
            }
        }
        val sendBtn = makePill(if (isJa) "送信" else "Send", "#38BDF8", "#081018")

        vrTextInputEditRef = WeakReference(edit)
        vrTextInputStatusRef = WeakReference(statusText)
        vrTextInputActiveFocus = true

        fun submitCurrentText() {
            val raw = edit.text?.toString().orEmpty()
            val trimmed = raw.trimEnd('\r', '\n')
            if (trimmed.isEmpty()) {
                sendVrTextEnterFromOverlay()
                return
            }
            val ipSnap = pcvrVrHostIp
            val portSnap = pcvrVrHostPort
            val tokSnap = pcvrVrAuthToken
            edit.setText("")
            statusText.text = if (isJa) "送信中..." else "Sending..."
            Thread({
                val ok = runCatching {
                    Desk2XRProtocol.sendHostVrTypeText(
                        ip = ipSnap,
                        port = portSnap,
                        token = tokSnap,
                        text = trimmed,
                        pressEnter = false,
                    )
                }.getOrDefault(false)
                mainHandler.post {
                    if (vrTextInputPanelEntity != null) {
                        statusText.text = if (ok) {
                            if (isJa) "送信済み ✓" else "Sent ✓"
                        } else {
                            if (isJa) "送信失敗" else "Send failed"
                        }
                    }
                }
            }, "Desk2XR-VrTextSend").apply {
                isDaemon = true
                start()
            }
        }

        card.setOnTouchListener { _, ev ->
            if (ev.actionMasked == android.view.MotionEvent.ACTION_DOWN) {
                reclaimInputFocusForVrTextBar(act, edit)
            }
            false
        }
        edit.setOnTouchListener { _, ev ->
            if (ev.actionMasked == android.view.MotionEvent.ACTION_DOWN) {
                reclaimInputFocusForVrTextBar(act, edit)
            }
            false
        }
        edit.setOnClickListener {
            reclaimInputFocusForVrTextBar(act, edit)
        }
        edit.setOnFocusChangeListener { _, hasFocus ->
            if (hasFocus) {
                reclaimInputFocusForVrTextBar(act, edit)
            } else if (vrTextInputEditRef?.get() === edit) {
                vrTextInputActiveFocus = false
            }
        }

        closeBtn.setOnClickListener {
            dismissVrTextModeInputBar(resumeVrFocus = true, showMoveToast = true)
        }
        sendBtn.setOnClickListener { submitCurrentText() }

        edit.setOnEditorActionListener { _, actionId, _ ->
            if (actionId == android.view.inputmethod.EditorInfo.IME_ACTION_SEND) {
                submitCurrentText()
                true
            } else {
                false
            }
        }
        edit.setOnKeyListener { _, keyCode, event ->
            if (event.action == android.view.KeyEvent.ACTION_DOWN) {
                if (keyCode == android.view.KeyEvent.KEYCODE_F2 && !event.isShiftPressed) {
                    dismissVrTextModeInputBar(resumeVrFocus = true, showMoveToast = true)
                    return@setOnKeyListener true
                }
                if (keyCode == android.view.KeyEvent.KEYCODE_ESCAPE) {
                    dismissVrTextModeInputBar(resumeVrFocus = true, showMoveToast = true)
                    return@setOnKeyListener true
                }
                if (keyCode == android.view.KeyEvent.KEYCODE_DEL && !event.isCtrlPressed && !event.isAltPressed) {
                    val composingStart = android.view.inputmethod.BaseInputConnection.getComposingSpanStart(edit.text)
                    if (composingStart < 0 && edit.selectionStart <= 0 && edit.selectionEnd <= 0) {
                        sendVrTextBackspaceFromOverlay()
                        return@setOnKeyListener true
                    }
                }
                if (keyCode == android.view.KeyEvent.KEYCODE_ENTER &&
                    !event.isShiftPressed && !event.isCtrlPressed && !event.isAltPressed
                ) {
                    submitCurrentText()
                    return@setOnKeyListener true
                }
            }
            false
        }

        header.addView(titleView)
        header.addView(spacer)
        header.addView(closeBtn)

        val footer = LinearLayout(act).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT,
            )
        }
        footer.addView(hintText)
        footer.addView(statusText)
        footer.addView(sendBtn)

        card.addView(header)
        card.addView(edit)
        card.addView(footer)

        val headYaw = queryHeadYawPoseInActivitySpace(session)
        val dist = 1.05f / mpu
        val drop = 0.10f / mpu
        val pose = if (headYaw != null) {
            Pose(headYaw.translation + (headYaw.rotation * Vector3(0f, -drop, -dist)), headYaw.rotation)
        } else {
            Pose(Vector3(0f, -drop, -dist), Quaternion.Identity)
        }
        try {
            val ent = PanelEntity.create(
                session = session,
                view = card,
                pixelDimensions = IntSize2d(660, 246),
                name = "desk2xr_vr_text_input",
                pose = pose,
                parent = session.scene.activitySpace,
            )
            ent.size = FloatSize2d(0.54f / mpu, 0.201f / mpu)
            runCatching {
                val tracker = InteractableComponent.create(
                    session = session,
                    executor = act.mainExecutor,
                    inputEventListener = { xrEv ->
                        last2dPanelHoverUptimeMs = SystemClock.uptimeMillis()
                        notifyPointerRay(xrEv.origin, xrEv.direction)
                        if (xrEv.action == InputEvent.Action.DOWN && vrTextInputPanelEntity != null) {
                            reclaimInputFocusForVrTextBar(act, edit)
                        }
                    },
                )
                ent.addComponent(tracker)
            }
            vrTextInputPanelEntity = ent
            mainHandler.post {
                reclaimInputFocusForVrTextBar(act, edit)
            }
        } catch (t: Throwable) {
            Log.w(TAG, "VR text input PanelEntity failed: ${t.message}")
        }
    }

    private fun dismissVrTextModeInputBarIfEntityOnly() {
        vrTextInputActiveFocus = false
        vrTextInputEditRef = null
        vrTextInputStatusRef = null
        val ent = vrTextInputPanelEntity
        vrTextInputPanelEntity = null
        if (ent != null) {
            runCatching { ent.dispose() }
        }
    }

    internal fun notifyStreamPanelExplicitInteraction(uriStr: String) {
        if (!FullSpaceVrSurfaceController.isActive()) return
        if (!pcvrLastVrFocusedState && !PcKeyboardBridge.vrKeyboardFocused) return
        val runRelease = {
            if (FullSpaceVrSurfaceController.isActive()) {
                releaseVrKeyboardFocus(launcherRef?.get())
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            runRelease()
        } else {
            mainHandler.post(runRelease)
        }
    }

    internal fun notifyLauncherPanelHovered() {
        last2dPanelHoverUptimeMs = SystemClock.uptimeMillis()
    }

    internal fun notifyLauncherExplicitInteraction() {
        val now = SystemClock.uptimeMillis()
        last2dPanelHoverUptimeMs = now
        if (!FullSpaceVrSurfaceController.isActive()) return
        if (!pcvrLastVrFocusedState && !PcKeyboardBridge.vrKeyboardFocused) return
        val runRelease = {
            if (FullSpaceVrSurfaceController.isActive()) {
                StreamWindowRegistry.clearInteractedStreamFocus()
                releaseVrKeyboardFocus(launcherRef?.get())
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            runRelease()
        } else {
            mainHandler.post(runRelease)
        }
    }

    internal fun focusVrForKeyboardFromInput() {
        if (!FullSpaceVrSurfaceController.isActive()) return
        val runFocus = {
            if (FullSpaceVrSurfaceController.isActive()) {
                focusVrForKeyboard(launcherRef?.get())
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            runFocus()
        } else {
            mainHandler.post(runFocus)
        }
    }

    internal fun isAny2dPanelRecentlyHovered(): Boolean {
        val now = SystemClock.uptimeMillis()
        return (now - last2dPanelHoverUptimeMs) <= 250L ||
            (activeHandHoveredSession?.get()?.isHandRayHovering == true)
    }

    private fun isDesk2xrGestureModeActiveInPcvr(nowUptimeMs: Long = SystemClock.uptimeMillis()): Boolean {
        if (!FullSpaceVrSurfaceController.isActive()) return true
        if (vrTextInputPanelEntity != null) return true
        val hovered2d = activeHandHoveredSession?.get()
        val fresh2dHandHover = hovered2d != null && hovered2d.isHandRayHovering &&
            (nowUptimeMs - hovered2d.lastHandHoverUptimeMs <= 450L)
        val pointerHovered2d = (nowUptimeMs - last2dPanelHoverUptimeMs) <= 220L || fresh2dHandHover
        return !pcvrLastVrFocusedState || pointerHovered2d
    }

    private fun summonHomeMonitorForVrEscape(session: Session) {
        if (!isFullSpaceActive || !FullSpaceVrSurfaceController.isActive()) return
        val anyStreamVisible = panels.values.any {
            runCatching { it.entity.isEnabled() }.getOrDefault(false)
        }
        val mainPanel = runCatching { activeLauncherPanelEntity(session) }.getOrNull() ?: return
        val launcherVisible = runCatching { mainPanel.isEnabled() }.getOrDefault(false)
        val allHidden = monitorsStashed || !pcvrPanelsVisibleInVr || (!anyStreamVisible && !launcherVisible)
        if (!allHidden || launcherVisible) return
        try {
            mainPanel.setEnabled(true)
            val mpu = activitySpaceMetersPerUnit(session)
            val sc = resolveLauncherScale(session)
            val mpSize = runCatching { mainPanel.size }.getOrDefault(FloatSize2d(0.55f, 0.38f))
            val headAct = queryLiveHeadPoseInActivitySpace(session)
            if (headAct != null) {
                val headYaw = extractHorizontalYaw(headAct.rotation)
                val forward = headYaw * Vector3(0f, 0f, -1.38f / mpu)
                val right = headYaw * Vector3(0.28f / mpu, 0f, 0f)
                val targetPos = headAct.translation + forward + right
                val targetRot = yawFacingPoint(targetPos, headAct.translation, headYaw)
                mainPanel.setScale(sc, Space.ACTIVITY)
                mainPanel.setPose(Pose(targetPos, targetRot), Space.ACTIVITY)
            } else {
                mainPanel.setScale(sc, Space.ACTIVITY)
            }
            syncReformBounds(launcherMovable, launcherResizable, mpSize.width, mpSize.height)
            launcherChrome?.updateForParentSize(mpSize.width, mpSize.height)
            updateSpatialOverlapAlpha(session)
            pcvrPanelsVisibleInVr = true
            FullSpaceVrSurfaceController.setPanelsVisibleInVr(true)
            Log.i(TAG, "Esc in VR with all 2D panels hidden -> restored Home monitor alongside Quick Menu")
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to summon Home monitor on VR Esc: ${t.message}")
        }
    }

    private fun focusVrForKeyboard(act: LauncherActivity?) {
        if (!FullSpaceVrSurfaceController.isActive()) return
        StreamWindowRegistry.clearInteractedStreamFocus()
        BtKeyboardGrabBridge.releaseIfActive(act)
        if (act != null && !PcKeyboardBridge.isRunning) {
            val nonVrPanel = panels.values.firstOrNull {
                it.spec.ip.isNotEmpty() && it.spec.token.isNotEmpty() &&
                    it.spec.ip != pcvrVrHostIp && it.spec.type != "shell"
            }
            if (nonVrPanel != null) {
                val sp = nonVrPanel.spec
                Log.i(TAG, "Auto-starting PcKeyboardBridge for VR WASD from host=${sp.hostName} (${sp.ip})")
                PcKeyboardBridge.start(
                    sp.ip, sp.port, sp.token, act, sp.hostKey,
                    clipOnly = false, hostName = sp.hostName, adbPort = 0,
                )
            }
        }
        pcvrLastVrFocusedState = true
        leftHandDetector.reset()
        rightHandDetector.reset()
        if (vrTextHudActive && pcvrVrTextMode) {
            // Keep zero-collision HUD active and Surface IME focus locked so clicking VRChat never drops Japanese input.
            PcKeyboardBridge.setVrKeyboardFocus(false)
            FullSpaceVrSurfaceController.setVrFocused(true, force = true)
            FullSpaceVrSurfaceController.setVrTextMode(true, force = true)
            FullSpaceVrSurfaceController.setSuppressHandClicks(isDesk2xrGestureModeActiveInPcvr())
            PcKeyboardBridge.refreshRemoteStreamFocusState()
            focusFrameAnimatingTargetUri = ""
            focusFrameController?.hide()
            refreshAllPanelFocusBorders()
            refreshControlCenterUi()
            Log.i(TAG, "VR click during F2 HUD -> kept IME focus on zero-collision HUD")
            return
        }
        if (vrTextInputPanelEntity != null) {
            vrTextInputActiveFocus = false
            vrTextInputEditRef?.get()?.clearFocus()
        }
        PcKeyboardBridge.setVrKeyboardFocus(true)
        FullSpaceVrSurfaceController.setVrFocused(true, force = true)
        FullSpaceVrSurfaceController.setSuppressHandClicks(isDesk2xrGestureModeActiveInPcvr())
        focusFrameAnimatingTargetUri = ""
        focusFrameController?.hide()
        refreshAllPanelFocusBorders()
        refreshControlCenterUi()
        Log.i(TAG, "VR keyboard focus -> VR (kbRunning=${PcKeyboardBridge.isRunning}, kbHost=${PcKeyboardBridge.currentHostName})")
    }

    private fun releaseVrKeyboardFocus(act: LauncherActivity? = launcherRef?.get()) {
        val now = SystemClock.uptimeMillis()
        last2dPanelHoverUptimeMs = now
        pcvrLast2dActiveUptimeMs = now
        pcvrLastVrFocusedState = false
        pcvrVrTextMode = false
        dismissVrTextModeInputBar(resumeVrFocus = false)
        vrOpacityZeroedBySlider = false
        PcKeyboardBridge.setVrKeyboardFocus(false)
        FullSpaceVrSurfaceController.setVrFocused(false, force = true)
        FullSpaceVrSurfaceController.setSuppressHandClicks(true)
        refreshAllPanelFocusBorders()
        refreshControlCenterUi()
        Log.i(TAG, "VR keyboard focus -> 2D")
    }

    private fun refreshAllPanelFocusBorders() {
        for (entry in panels.values) {
            mainHandler.post { entry.streamSession.updateMultiPcBorderUi() }
        }
    }

    fun releaseVrFocusForSecureDesktop(hostKey: String) {
        if (!FullSpaceVrSurfaceController.isActive() || !pcvrLastVrFocusedState) return
        if (Looper.myLooper() != Looper.getMainLooper()) {
            mainHandler.post { releaseVrFocusForSecureDesktop(hostKey) }
            return
        }
        Log.i(TAG, "Releasing VR keyboard focus for secure desktop (hostKey=$hostKey)")
        releaseVrKeyboardFocus(launcherRef?.get())
    }

    private fun disposeVrStatusToast() {
        vrStatusToastTickRunnable?.let { mainHandler.removeCallbacks(it) }
        vrStatusToastTickRunnable = null
        vrStatusToastController?.dispose()
        vrStatusToastController = null
    }

    private fun startVrStatusToastTicker() {
        vrStatusToastTickRunnable?.let { mainHandler.removeCallbacks(it) }
        val r = object : Runnable {
            override fun run() {
                val ctrl = vrStatusToastController ?: run {
                    vrStatusToastTickRunnable = null
                    return
                }
                val session = xrSession
                if (!isFullSpaceActive || session == null) {
                    ctrl.hide()
                    vrStatusToastTickRunnable = null
                    return
                }
                val stillActive = ctrl.update(session, queryLiveHeadPoseInActivitySpace(session))
                if (stillActive) {
                    mainHandler.postDelayed(this, 16L)
                } else {
                    vrStatusToastTickRunnable = null
                }
            }
        }
        vrStatusToastTickRunnable = r
        mainHandler.postDelayed(r, 16L)
    }

    fun showVrBriefStatusToast(
        text: String,
        accentOn: Boolean,
        durationMs: Long = FullSpaceVrStatusToastController.DEFAULT_DURATION_MS,
    ) {
        if (Looper.myLooper() != Looper.getMainLooper()) {
            mainHandler.post { showVrBriefStatusToast(text, accentOn, durationMs) }
            return
        }
        val session = xrSession
        val ctx = currentLauncher() ?: appContextRef
        if (!isFullSpaceActive || session == null || ctx == null) {
            ctx?.let { Toast.makeText(it, text, Toast.LENGTH_SHORT).show() }
            return
        }
        val ctrl = vrStatusToastController ?: FullSpaceVrStatusToastController(ctx).also {
            vrStatusToastController = it
        }
        ctrl.show(text, accentOn, durationMs)
        ctrl.update(session, queryLiveHeadPoseInActivitySpace(session))
        startVrStatusToastTicker()
    }

    private fun updateVrStickGuideOnVSync(act: LauncherActivity, session: Session) {
        if (!isFullSpaceActive || xrSession !== session || !FullSpaceVrSurfaceController.isActive()) {
            vrStickGuideController?.hideAll()
            vrStatusToastController?.takeIf { it.isActive() }?.update(session, queryLiveHeadPoseInActivitySpace(session))
            return
        }
        vrStatusToastController?.takeIf { it.isActive() }?.update(session, queryLiveHeadPoseInActivitySpace(session))
        vrTextHudController?.takeIf { it.isVisible() }?.updatePose(session, queryLiveHeadPoseInActivitySpace(session))
        val leftGuide = FullSpaceVrSurfaceController.getStickGuideState(0)
        val rightGuide = FullSpaceVrSurfaceController.getStickGuideState(1)
        if (leftGuide?.active != true && rightGuide?.active != true) {
            if (vrStickGuideController?.hasAnyVisible() == true) {
                vrStickGuideController?.hideAll()
            }
            return
        }
        val ctrl = vrStickGuideController ?: FullSpaceVrStickGuideController(act).also {
            vrStickGuideController = it
        }
        val headPosePerc = runCatching { arDevice?.state?.value?.devicePose }.getOrNull()
        ctrl.update(session, headPosePerc, leftGuide, rightGuide)
    }

    private fun stopPcvrFocusLoop() {
        val r = pcvrFocusLoopRunnable ?: return
        pcvrFocusLoopRunnable = null
        mainHandler.removeCallbacks(r)
        FullSpaceVrSurfaceController.setSuppressHandClicks(false)
        FullSpaceVrSurfaceController.setPalmSuppressHandSide(-1)
    }

    private fun isRayHittingPanelEntity(
        eye: Vector3,
        rayDir: Vector3,
        entity: PanelEntity,
        marginM: Float,
    ): Boolean {
        if (!runCatching { entity.isEnabled() }.getOrDefault(false)) return false
        val pose = runCatching { entity.getPose(Space.ACTIVITY) }.getOrNull() ?: return false
        val sz = runCatching { entity.size }.getOrNull() ?: return false
        val sc = runCatching { entity.getScale(Space.ACTIVITY).coerceAtLeast(0.1f) }.getOrDefault(1f)
        val halfW = sz.width * 0.5f * sc + marginM
        val halfH = sz.height * 0.5f * sc + marginM
        val normal = pose.rotation * Vector3(0f, 0f, 1f)
        val denom = rayDir.x * normal.x + rayDir.y * normal.y + rayDir.z * normal.z
        if (abs(denom) < 1e-4f) return false
        val toCenter = Vector3(
            pose.translation.x - eye.x,
            pose.translation.y - eye.y,
            pose.translation.z - eye.z,
        )
        val t = (toCenter.x * normal.x + toCenter.y * normal.y + toCenter.z * normal.z) / denom
        if (t < 0.25f || t > 5.5f) return false
        val hit = Vector3(
            eye.x + rayDir.x * t - pose.translation.x,
            eye.y + rayDir.y * t - pose.translation.y,
            eye.z + rayDir.z * t - pose.translation.z,
        )
        val right = pose.rotation * Vector3(1f, 0f, 0f)
        val up = pose.rotation * Vector3(0f, 1f, 0f)
        val localX = hit.x * right.x + hit.y * right.y + hit.z * right.z
        val localY = hit.x * up.x + hit.y * up.y + hit.z * up.z
        return abs(localX) <= halfW && abs(localY) <= halfH
    }

    private fun isHeadGazingAtAny2dPanel(session: Session): Boolean {
        val headAct = queryLiveHeadPoseInActivitySpace(session) ?: return false
        val gazeDir = normalizeVec(headAct.rotation * Vector3(0f, 0f, -1f)) ?: return false
        val mpu = activitySpaceMetersPerUnit(session)
        val marginUnits = 0.04f / mpu
        val eye = headAct.translation
        val mainPanel = runCatching { activeLauncherPanelEntity(session) }.getOrNull()
        if (mainPanel != null && isRayHittingPanelEntity(eye, gazeDir, mainPanel, marginUnits)) {
            return true
        }
        for (entry in panels.values) {
            if (isRayHittingPanelEntity(eye, gazeDir, entry.entity, marginUnits)) {
                return true
            }
        }
        return false
    }

    private fun startPcvrFocusLoop(act: LauncherActivity, session: Session) {
        stopPcvrFocusLoop()
        val loop = object : Runnable {
            override fun run() {
                if (!FullSpaceVrSurfaceController.isActive() || !isFullSpaceActive || xrSession !== session) {
                    pcvrFocusLoopRunnable = null
                    FullSpaceVrSurfaceController.setSuppressHandClicks(false)
                    return
                }
                val now = SystemClock.uptimeMillis()
                // Protect 2D panels from accidental VR trigger/grip when Desk2XR gesture mode is active.
                FullSpaceVrSurfaceController.setSuppressHandClicks(isDesk2xrGestureModeActiveInPcvr(now))
                mainHandler.postDelayed(this, 100L)
            }
        }
        pcvrFocusLoopRunnable = loop
        mainHandler.postDelayed(loop, 100L)
    }

    fun setPcvrDanceLock(locked: Boolean) {
        FullSpaceVrSurfaceController.setDanceLock(locked)
    }

    fun togglePcvrDanceLock(act: LauncherActivity? = currentLauncher()): Boolean {
        val ctx = act ?: appContextRef ?: return false
        val nextLocked = !MonitorControlPrefs.isPcvrDanceLockEnabled(ctx)
        MonitorControlPrefs.setPcvrDanceLockEnabled(ctx, nextLocked)
        FullSpaceVrSurfaceController.setDanceLock(nextLocked)
        if (nextLocked) {
            soundFeedback.playGrab(xrSession, null)
        } else {
            soundFeedback.playRelease(xrSession, null)
        }
        val label = PcvrI18n.s(ctx).danceLockTitle
        showVrBriefStatusToast("$label: ${if (nextLocked) "ON" else "OFF"}", accentOn = nextLocked, durationMs = 1400L)
        refreshControlCenterUi()
        return nextLocked
    }

    fun setPcvrMicMuted(muted: Boolean) {
        FullSpaceVrSurfaceController.setMicMuted(muted)
    }

    fun updatePcvrRuntimeConfig(
        qualityTier: Int,
        vrLuminance: Float,
        cutoutMode: Int,
        testPattern: Boolean,
    ) {
        FullSpaceVrSurfaceController.updateRuntimeConfig(
            qualityTier = qualityTier,
            vrLuminance = vrLuminance,
            cutoutMode = cutoutMode,
            testPattern = testPattern,
        )
    }

    internal fun refreshDeviceOptics(context: Context, session: Session? = xrSession): VrDeviceOptics? {
        if (session != null) {
            val live = VrOpticsCalibration.readFromSession(session)
            if (live != null && live.valid) {
                cachedDeviceOptics = live
                MonitorControlPrefs.saveCachedDeviceOptics(context, live)
                return live
            }
        }
        cachedDeviceOptics?.let { if (it.valid) return it }
        val saved = MonitorControlPrefs.getCachedDeviceOptics(context)
        if (saved != null && saved.valid) {
            cachedDeviceOptics = saved
            return saved
        }
        return null
    }

    internal fun getLatestDeviceOptics(context: Context): VrDeviceOptics? {
        cachedDeviceOptics?.let { if (it.valid) return it }
        val saved = MonitorControlPrefs.getCachedDeviceOptics(context)
        if (saved != null && saved.valid) {
            cachedDeviceOptics = saved
            return saved
        }
        return null
    }

    fun updatePcvrFovFitConfig(act: LauncherActivity, hostIp: String = "", hostPort: Int = 0, authToken: String = "") {
        val rawOptics = refreshDeviceOptics(act, xrSession) ?: VrOpticsCalibration.fallbackDefault()
        val plan = VrOpticsCalibration.resolveViewportPlan(
            rawOptics = rawOptics,
            fovFitMode = MonitorControlPrefs.getPcvrFovFitMode(act),
        )
        FullSpaceVrSurfaceController.updateOptics(plan)
        val ip = hostIp.ifEmpty { pcvrVrHostIp }
        val port = if (hostPort > 0) hostPort else pcvrVrHostPort
        val tok = authToken.ifEmpty { pcvrVrAuthToken }
        if (ip.isNotEmpty() && port > 0 && tok.isNotEmpty()) {
            Thread({
                runCatching {
                    Desk2XRProtocol.setHostVrConfig(
                        ip = ip,
                        port = port,
                        token = tok,
                        optics = plan.renderOptics.takeIf { it.valid },
                        fovZoom = plan.hudFitScale,
                    )
                }
            }, "Desk2XR-VrFovCfg").start()
        }
    }

    fun updatePcvrControllerInputConfig(act: LauncherActivity) {
        FullSpaceVrSurfaceController.updateControllerAndInputConfig(
            virtualCtrlMode = MonitorControlPrefs.getPcvrVirtualCtrlMode(act),
            inputProfile = MonitorControlPrefs.getPcvrInputProfile(act),
            rightTurnMode = MonitorControlPrefs.getPcvrRightTurnMode(act),
        )
    }

    fun notifyDetectedVrAppName(hostKey: String, appName: String) {
        if (isPcvrSessionActive() && hostKey == pcvrVrHostKey) {
            FullSpaceVrSurfaceController.setActiveVrAppName(appName)
        }
    }

    fun dismissPcvrImmersionPrompt(notifyDismiss: Boolean = false) {
        val prevKey = pcvrPromptHostKey
        val cb = pcvrPromptOnDismissed
        pcvrPromptHostKey = ""
        pcvrPromptOnDismissed = null
        val ent = pcvrPromptEntity
        pcvrPromptEntity = null
        if (ent != null) {
            runCatching { ent.parent = null }
        }
        val dlg = pcvrHomePromptDialog
        pcvrHomePromptDialog = null
        if (dlg != null) {
            runCatching { dlg.dismiss() }
        }
        if (notifyDismiss && prevKey.isNotEmpty() && cb != null) {
            cb(prevKey)
        }
    }

    fun showPcvrImmersionPrompt(
        act: LauncherActivity,
        hostKey: String,
        hostName: String,
        hostIp: String,
        hostPort: Int,
        authToken: String,
        isUsbWired: Boolean,
        appName: String,
        onDismissed: (String) -> Unit,
    ) {
        if (act.isFinishing || act.isDestroyed) return
        if (isPcvrSessionActive() || isPcvrStartPending()) return
        if (isPcvrPromptShowing() && pcvrPromptHostKey == hostKey) return
        dismissPcvrImmersionPrompt(notifyDismiss = false)

        val isJa = AppI18n.resolvedCode(act).startsWith("ja")
        val appLabel = appName.ifBlank { "SteamVR" }
        val titleText = if (isJa) "VR 映像を検知しました" else "VR stream detected"
        val bodyText = if (isJa) {
            "$hostName ($appLabel)\nFull Space の背景に VR 空間を表示しますか？\n（XR モニタやウィンドウは手前に残ります・マイク自動ON）"
        } else {
            "$hostName ($appLabel)\nShow VR space as your Full Space background?\n(Your XR monitors stay floating in front; mic starts ON)"
        }
        val acceptText = if (isJa) "VR 空間を表示" else "Show VR Space"
        val declineText = if (isJa) "今はしない" else "Not now"

        pcvrPromptHostKey = hostKey
        pcvrPromptOnDismissed = onDismissed

        val onAccept = {
            dismissPcvrImmersionPrompt(notifyDismiss = false)
            MonitorControlPrefs.setExperimentalPcvrEnabled(act, true)
            MonitorControlPrefs.setPcvrMicMuted(act, false)
            startPcvrSession(
                act = act,
                hostIp = hostIp,
                hostPort = hostPort,
                authToken = authToken,
                isUsbWired = isUsbWired,
                testPattern = false,
                hostKey = hostKey,
            )
        }
        val onDecline = {
            dismissPcvrImmersionPrompt(notifyDismiss = true)
        }

        val session = xrSession
        if (isFullSpaceActive && session != null) {
            val mpu = activitySpaceMetersPerUnit(session)
            val card = LinearLayout(act).apply {
                orientation = LinearLayout.VERTICAL
                gravity = Gravity.CENTER_HORIZONTAL
                setPadding(36, 28, 36, 28)
                background = GradientDrawable().apply {
                    setColor(Color.parseColor("#EC14171D"))
                    cornerRadius = 28f
                    setStroke(2, Color.parseColor("#55A8C7FA"))
                }
            }
            val titleView = TextView(act).apply {
                text = titleText
                setTextColor(Color.WHITE)
                textSize = 22f
                typeface = Typeface.DEFAULT_BOLD
                gravity = Gravity.CENTER
            }
            val bodyView = TextView(act).apply {
                text = bodyText
                setTextColor(Color.parseColor("#FFD6DAE3"))
                textSize = 15f
                gravity = Gravity.CENTER
                setPadding(0, 14, 0, 22)
            }
            val btnRow = LinearLayout(act).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER
            }
            fun makePromptBtn(label: String, bgHex: String, fgHex: String, onClick: () -> Unit): TextView {
                return TextView(act).apply {
                    text = label
                    setTextColor(Color.parseColor(fgHex))
                    textSize = 16f
                    typeface = Typeface.DEFAULT_BOLD
                    gravity = Gravity.CENTER
                    setPadding(34, 16, 34, 16)
                    background = GradientDrawable().apply {
                        setColor(Color.parseColor(bgHex))
                        cornerRadius = 18f
                    }
                    setOnClickListener { onClick() }
                }
            }
            val declineBtn = makePromptBtn(declineText, "#2C313A", "#FFE3E7EF") { onDecline() }
            val acceptBtn = makePromptBtn(acceptText, "#A8C7FA", "#FF0E131B") { onAccept() }
            btnRow.addView(declineBtn, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply {
                marginEnd = 20
            })
            btnRow.addView(acceptBtn, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT))
            card.addView(titleView)
            card.addView(bodyView)
            card.addView(btnRow)

            val headYaw = queryHeadYawPoseInActivitySpace(session)
            val dist = 1.15f / mpu
            val pose = if (headYaw != null) {
                Pose(headYaw.translation + (headYaw.rotation * Vector3(0f, 0f, -dist)), headYaw.rotation)
            } else {
                Pose(Vector3(0f, 0f, -dist), Quaternion.Identity)
            }
            try {
                val ent = PanelEntity.create(
                    session = session,
                    view = card,
                    pixelDimensions = IntSize2d(620, 290),
                    name = "desk2xr_pcvr_prompt",
                    pose = pose,
                    parent = session.scene.activitySpace,
                )
                ent.size = FloatSize2d(0.50f / mpu, 0.234f / mpu)
                runCatching {
                    val tracker = InteractableComponent.create(
                        session = session,
                        executor = act.mainExecutor,
                        inputEventListener = { xrEv ->
                            last2dPanelHoverUptimeMs = SystemClock.uptimeMillis()
                            notifyPointerRay(xrEv.origin, xrEv.direction)
                        },
                    )
                    ent.addComponent(tracker)
                }
                pcvrPromptEntity = ent
                return
            } catch (t: Throwable) {
                Log.w(TAG, "Full Space prompt PanelEntity failed, falling back to dialog: ${t.message}")
            }
        }

        val dlg = MaterialAlertDialogBuilder(act)
            .setTitle(titleText)
            .setMessage(bodyText)
            .setPositiveButton(acceptText) { _, _ -> onAccept() }
            .setNegativeButton(declineText) { _, _ -> onDecline() }
            .setOnCancelListener { onDecline() }
            .create()
        pcvrHomePromptDialog = dlg
        dlg.show()
    }

    fun startPcvrSession(
        act: LauncherActivity,
        hostIp: String,
        hostPort: Int,
        authToken: String,
        isUsbWired: Boolean,
        testPattern: Boolean,
        hostKey: String = "",
        onStatusChanged: ((String) -> Unit)? = null,
    ): Boolean {
        dismissPcvrImmersionPrompt(notifyDismiss = false)
        vrOpacityZeroedBySlider = false
        pcvrPendingStartRunnable?.let { mainHandler.removeCallbacks(it) }
        pcvrPendingStartRunnable = null

        val startWhenReady = object : Runnable {
            var waitedMs = 0L
            override fun run() {
                val session = xrSession
                if (session == null || !isFullSpaceActive) {
                    if (waitedMs < 4500L && !act.isFinishing && !act.isDestroyed) {
                        waitedMs += 120L
                        mainHandler.postDelayed(this, 120L)
                    } else {
                        pcvrPendingStartRunnable = null
                        onStatusChanged?.invoke("waiting_full_space")
                    }
                    return
                }
                pcvrPendingStartRunnable = null
                dismissPcvrImmersionPrompt(notifyDismiss = false)
                ensureHeadTrackingConfiguredIfPermitted(act, session)
                pcvrVrHostKey = hostKey
                pcvrVrHostIp = hostIp
                pcvrVrHostPort = hostPort
                pcvrVrAuthToken = authToken
                pcvrVrHostName = act.discoveredHosts
                    .firstOrNull { (hostKey.isNotEmpty() && it.hostId == hostKey) || it.ip == hostIp }
                    ?.name
                    ?.takeIf { it.isNotBlank() }
                    ?: act.currentHost?.takeIf { (hostKey.isNotEmpty() && it.hostId == hostKey) || it.ip == hostIp }?.name
                    ?: hostIp
                pcvrAutoEnabledHostMicKey = ""
                pcvrAppAudioMutedEndpoint = null
                if (!testPattern) {
                    pushVrAppAudioMutedAsync(hostIp, hostPort, authToken, muted = false)
                    if (hostKey.isNotEmpty() && hostIp.isNotEmpty()) {
                        act.detectedVrHostsByKey.putIfAbsent(
                            hostKey,
                            LauncherActivity.DetectedVrHostInfo(
                                hostKey = hostKey,
                                hostName = pcvrVrHostName,
                                ip = hostIp,
                                port = hostPort,
                                token = authToken,
                                isUsbWired = isUsbWired,
                                appName = "SteamVR",
                            ),
                        )
                    }
                    MonitorControlPrefs.setPcvrMicMuted(act, false)
                    if (hostKey.isNotEmpty() && hostIp.isNotEmpty() && hostPort > 0 && authToken.isNotEmpty()) {
                        val hasMicPerm = act.checkSelfPermission(android.Manifest.permission.RECORD_AUDIO) ==
                            android.content.pm.PackageManager.PERMISSION_GRANTED
                        val wasSpkOn = AudioBridge.isSpeakerOn(hostKey)
                        val wasMicOn = AudioBridge.isMicOn(hostKey)
                        if (AudioBridge.getVolumePercent(hostKey) == 0) {
                            AudioBridge.setVolumePercent(100, hostKey, notify = true)
                            act.prefs.edit().putInt("audio_volume_pct_$hostKey", 100).apply()
                        }
                        if (hasMicPerm && AudioBridge.getMicGainPercent(hostKey) == 0) {
                            AudioBridge.setMicGainPercent(100, hostKey, notify = true)
                            act.prefs.edit().putInt("audio_mic_gain_pct_$hostKey", 100).apply()
                        }
                        val wantMic = hasMicPerm || wasMicOn
                        if (!wasSpkOn) {
                            act.prefs.edit()
                                .putBoolean("speaker_on_$hostKey", true)
                                .putBoolean("speaker_on", true)
                                .apply()
                        }
                        if (!wasSpkOn || (wantMic && !wasMicOn)) {
                            AudioBridge.updateConfig(
                                ip = hostIp,
                                port = hostPort,
                                token = authToken,
                                spk = true,
                                mic = wantMic,
                                mutePc = AudioBridge.mutePcOn,
                                context = act,
                                hostId = hostKey,
                                hostName = pcvrVrHostName,
                            )
                            if (hasMicPerm && !wasMicOn) {
                                pcvrAutoEnabledHostMicKey = hostKey
                            }
                        }
                    }
                }
                val initVirtualCtrlMode = MonitorControlPrefs.getPcvrVirtualCtrlMode(act)
                val initInputProfile = MonitorControlPrefs.getPcvrInputProfile(act)
                val initRightTurnMode = MonitorControlPrefs.getPcvrRightTurnMode(act)
                val initVrAppName = act.detectedVrHostsByKey[hostKey]?.appName.orEmpty()
                val initRawOptics = refreshDeviceOptics(act, session) ?: VrOpticsCalibration.fallbackDefault()
                val initViewportPlan = VrOpticsCalibration.resolveViewportPlan(
                    rawOptics = initRawOptics,
                    fovFitMode = MonitorControlPrefs.getPcvrFovFitMode(act),
                )
                if (hostIp.isNotEmpty() && hostPort > 0 && authToken.isNotEmpty()) {
                    Thread({
                        runCatching {
                            Desk2XRProtocol.setHostVrConfig(
                                ip = hostIp,
                                port = hostPort,
                                token = authToken,
                                virtualCtrlMode = initVirtualCtrlMode,
                                inputProfile = initInputProfile,
                                rightTurnMode = initRightTurnMode,
                                optics = initViewportPlan.renderOptics.takeIf { it.valid },
                                fovZoom = initViewportPlan.hudFitScale,
                            )
                        }
                    }, "Desk2XR-VrCtrlCfgInit").start()
                }
                FullSpaceVrSurfaceController.start(
                    session = session,
                    arDeviceProvider = { arDevice },
                    headPoseInActivitySpaceProvider = { queryLiveHeadPoseInActivitySpace(session) },
                    perceptionToActivitySpaceProvider = { perc -> transformPerceptionPoseToActivitySpace(session, perc) },
                    activityToPerceptionSpaceProvider = { actPose -> transformActivityPoseToPerceptionSpace(session, actPose) },
                    metersPerUnitProvider = { activitySpaceMetersPerUnit(session) },
                    leftHandProvider = { latestLeftHandState },
                    rightHandProvider = { latestRightHandState },
                    hostIp = hostIp,
                    hostPort = hostPort,
                    authToken = authToken,
                    isUsbWired = isUsbWired,
                    qualityTier = MonitorControlPrefs.getPcvrQualityTier(act),
                    vrLuminance = MonitorControlPrefs.getPcvrLuminance(act),
                    cutoutMode = MonitorControlPrefs.getPcvrCutoutMode(act),
                    testPattern = testPattern,
                    danceLock = MonitorControlPrefs.isPcvrDanceLockEnabled(act),
                    micMuted = MonitorControlPrefs.isPcvrMicMuted(act),
                    seatedMode = MonitorControlPrefs.isPcvrSeatedMode(act),
                    handAimMode = MonitorControlPrefs.getPcvrHandAimMode(act),
                    virtualCtrlMode = initVirtualCtrlMode,
                    inputProfile = initInputProfile,
                    rightTurnMode = initRightTurnMode,
                    activeVrAppName = initVrAppName,
                    viewportPlan = initViewportPlan,
                    onVrBackgroundTapped = {
                        mainHandler.post { focusVrForKeyboard(act) }
                    },
                    onVrSurfaceHoverChanged = { hovered ->
                        pcvrSurfaceHovered = hovered
                        if (hovered) {
                            val h2d = activeHandHoveredSession?.get()
                            if (h2d != null && (SystemClock.uptimeMillis() - h2d.lastHandHoverUptimeMs) > 250L) {
                                activeHandHoveredSession = null
                            }
                        }
                    },
                    onVrEscapePressed = {
                        mainHandler.post {
                            xrSession?.let { summonHomeMonitorForVrEscape(it) }
                        }
                    },
                    onVrVSyncTick = {
                        updateVrStickGuideOnVSync(act, session)
                    },
                    onVrMicGestureTriggered = {
                        mainHandler.post { soundFeedback.playGrab(null, null) }
                    },
                    onVrDanceLockGestureTriggered = {
                        mainHandler.post { togglePcvrDanceLock(currentLauncher()) }
                    },
                    onStatusChanged = onStatusChanged,
                    onStopped = {
                        stopPcvrFocusLoop()
                        vrStickGuideController?.dispose()
                        vrStickGuideController = null
                        disposeVrStatusToast()
        disposeVrTextHud()
                        PcKeyboardBridge.setVrKeyboardFocus(false)
                        PcKeyboardBridge.setVrHostKey("")
                        pcvrSurfaceHovered = false
                        pcvrVrHostKey = ""
                        pcvrVrHostIp = ""
                        pcvrVrHostPort = 0
                        pcvrVrAuthToken = ""
                        pcvrVrHostName = ""
                        restorePcvrHiddenDesktopPanels(xrSession)
                        refreshControlCenterUi()
                        launcherRef?.get()?.let { a -> mainHandler.post { a.refreshVrTileInAppGrid() } }
                    },
                )
                if (FullSpaceVrSurfaceController.isActive()) {
                    if (hostKey.isNotEmpty()) {
                        act.markVrPromptDismissedForHost(hostKey)
                    }
                    pcvrHiddenPanelUris.clear()
                    pcvrHidLauncherPanel = false
                    pcvrPanelsVisibleInVr = true
                    FullSpaceVrSurfaceController.setPanelsVisibleInVr(true)
                    PcKeyboardBridge.setVrHostKey(hostKey)
                    mainHandler.post { act.setControlCenterMode(true) }
                    focusVrForKeyboard(act)
                    startPcvrFocusLoop(act, session)
                    mainHandler.post { act.refreshVrTileInAppGrid() }
                }
            }
        }
        if (!isFullSpaceActive || xrSession == null) {
            pcvrPendingStartRunnable = startWhenReady
            switchToFullSpace()
            mainHandler.postDelayed(startWhenReady, 180L)
        } else {
            startWhenReady.run()
        }
        return true
    }

    fun toggleSpaceMode() {
        if (isFullSpaceActive) {
            switchToHomeSpace()
        } else {
            switchToFullSpace()
        }
    }

    fun switchToFullSpace() {
        val act = launcherRef?.get() ?: return
        if (isFullSpaceActive || sessionInitInFlight || pendingFullSpaceEntryRequest || recyclingToHomeSpace) return

        val specs = StreamWindowRegistry.snapshotOpenStreamSpecs()
        for (spec in specs) {
            if (spec.homeWindowWidthPx >= 480 && spec.homeWindowHeightPx >= 270) {
                savedHomeBoundsByUri[spec.uriStr] = spec.homeWindowWidthPx to spec.homeWindowHeightPx
            }
        }

        val initialTopoMap = HashMap<String, List<MonitorItem>>(act.getKnownMonitorsByHost())
        for (spec in specs) {
            if (initialTopoMap[spec.hostKey].isNullOrEmpty()) {
                val decoded = decodeMonitorsTopologyJson(spec.overlayMonitorsJson)
                if (decoded.isNotEmpty()) {
                    initialTopoMap[spec.hostKey] = decoded
                }
            }
        }

        pendingMoveToFullSpaceSpecs = specs
        pendingMoveToFullSpaceTopology = initialTopoMap
        pendingFullSpaceInitialBatch = true
        launcherInitialPlacementDone = false
        val homeCloseUptimeMs = if (specs.isNotEmpty()) {
            StreamWindowRegistry.closeAll(act)
            SystemClock.uptimeMillis()
        } else {
            0L
        }

        savedCustomLayouts.clear()
        savedTabFullSpaceWorkspaces.clear()
        savedLauncherCustomPoseNormalized = null
        savedLauncherCustomScale = null
        synchronized(focusOrderKeys) { focusOrderKeys.clear() }
        disposeAllGroupShields()
        groupPlacements.clear()
        activeGroupShieldGesture = null
        activeGroupSurfaceGesture = null
        activeManipulationTokens.clear()
        lastManipulationHeartbeatUptimeMs = 0L
        activePanelManipulationCount = 0
        suppressAutoOpenAfterFullSpaceExit = false
        headPoseWaitRetries = 0
        proxyFocusSuppressKey = null
        proxyFocusSuppressUntilMs = 0L
        lastRecommendedPose = null
        lastRecommendedScale = null
        workspaceAnchorPose = null
        workspaceViewerRefPose = null
        workspaceScale = DEFAULT_FULL_SPACE_SCALE
        userRequestedHomeSpace = false
        pendingFullSpaceEntryRequest = true

        mainHandler.removeCallbacks(entryWatchdogRunnable)
        mainHandler.removeCallbacks(exitWatchdogRunnable)
        mainHandler.postDelayed(entryWatchdogRunnable, ENTRY_WATCHDOG_MS)

        val existingSession = xrSession
        if (existingSession != null) {
            val doRequest = {
                if (!isFullSpaceActive && pendingFullSpaceEntryRequest && xrSession === existingSession) {
                    try {
                        existingSession.scene.requestFullSpace()
                    } catch (t: Throwable) {
                        Log.w(TAG, "requestFullSpace failed on existing session: ${t.message}")
                        entryWatchdogRunnable.run()
                    }
                }
            }
            if (specs.isNotEmpty()) {
                mainHandler.postDelayed(doRequest, 250L)
            } else {
                doRequest()
            }
            return
        }

        sessionInitInFlight = true
        val owner = FullSpaceSessionLifecycleOwner(act) {
            if (sessionLifecycleOwner != null && isFullSpaceActive) {
                scheduleTrackingReconfigureAfterResume("lifecycle_resume", delayMs = 180L)
            }
        }
        sessionLifecycleOwner = owner
        act.lifecycleScope.launch {
            try {
                // Fetch missing host topologies quickly so every host has its DisplayCanvasView layout.
                val missingHosts = specs
                    .filter { initialTopoMap[it.hostKey].isNullOrEmpty() && it.ip.isNotEmpty() && it.token.isNotEmpty() }
                    .distinctBy { it.hostKey }
                if (missingHosts.isNotEmpty()) {
                    val merged = HashMap<String, List<MonitorItem>>(initialTopoMap)
                    for (ms in missingHosts) {
                        val fetched = withTimeoutOrNull(TOPOLOGY_FETCH_TIMEOUT_MS) {
                            withContext(Dispatchers.IO) {
                                runCatching { Desk2XRProtocol.fetchSources(ms.ip, ms.port, ms.token).monitors }
                                    .getOrNull()
                            }
                        }
                        if (!fetched.isNullOrEmpty()) {
                            merged[ms.hostKey] = fetched
                        }
                    }
                    pendingMoveToFullSpaceTopology = merged
                }

                if (homeCloseUptimeMs > 0L) {
                    val remainingMs = 250L - (SystemClock.uptimeMillis() - homeCloseUptimeMs)
                    if (remainingMs > 0L) {
                        kotlinx.coroutines.delay(remainingMs)
                    }
                }

                val result = Session.create(
                    context = act,
                    coroutineContext = Dispatchers.Default,
                    lifecycleOwner = owner,
                )
                if (launcherRef?.get() !== act || act.isFinishing || act.isDestroyed || sessionLifecycleOwner !== owner) {
                    owner.destroySession()
                    return@launch
                }
                if (result is SessionCreateSuccess) {
                    val session = result.session
                    xrSession = session
                    soundFeedback.prepare(act.applicationContext)
                    configureInitialSessionTracking(act, session)
                    try {
                        session.scene.setSpaceChangedListener(act.mainExecutor) { ev ->
                            val scaleCandidate = ev.recommendedScale.takeIf { it.isFinite() && it in 0.35f..5.0f }
                            val poseValid = isFinitePose(ev.recommendedPose)
                            if (poseValid) {
                                lastRecommendedPose = ev.recommendedPose
                            }
                            if (scaleCandidate != null) {
                                lastRecommendedScale = scaleCandidate
                                if (pendingFullSpaceInitialBatch) {
                                    workspaceScale = scaleCandidate
                                }
                            }
                            val appliedScale = workspaceScale
                            mainHandler.post {
                                if (xrSession !== session) return@post
                                if (isFullSpaceActive) {
                                    if (pendingFullSpaceInitialBatch) {
                                        completePendingFullSpaceSpawnAndLayout(session)
                                    } else {
                                        if (!launcherInitialPlacementDone) {
                                            try {
                                                val lp = activeLauncherPanelEntity(session)
                                                if (poseValid) {
                                                    lp.setPose(ev.recommendedPose, Space.ACTIVITY)
                                                }
                                                lp.setScale(appliedScale, Space.ACTIVITY)
                                                launcherInitialPlacementDone = true
                                            } catch (_: Throwable) {
                                            }
                                        }
                                        if ((middlePinchRcEnabledCached || palmGestureEnabledCached) &&
                                            (SystemClock.uptimeMillis() - lastAnyHandTrackingSampleUptimeMs) >= 1200L
                                        ) {
                                            scheduleTrackingReconfigureAfterResume("space_changed", delayMs = 200L)
                                        }
                                    }
                                }
                            }
                            Log.i(
                                TAG,
                                "SpaceChanged pose=${ev.recommendedPose.translation} recScale=${ev.recommendedScale} appliedScale=$appliedScale initialBatch=$pendingFullSpaceInitialBatch"
                            )
                        }
                    } catch (t: Throwable) {
                        Log.i(TAG, "setSpaceChangedListener unavailable: ${t.message}")
                    }
                    val listener = Consumer<Set<SpatialCapability>> { caps ->
                        mainHandler.post { onSpatialCapabilitiesChanged(session, caps) }
                    }
                    spatialCapsListener = listener
                    session.scene.addSpatialCapabilitiesChangedListener(act.mainExecutor, listener)
                    val initialCaps = session.scene.spatialCapabilities
                    onSpatialCapabilitiesChanged(session, initialCaps)
                    if (!isFullSpaceActive && pendingFullSpaceEntryRequest) {
                        try {
                            session.scene.requestFullSpace()
                        } catch (t: Throwable) {
                            Log.w(TAG, "requestFullSpace failed: ${t.message}")
                            mainHandler.removeCallbacks(entryWatchdogRunnable)
                            entryWatchdogRunnable.run()
                        }
                    }
                    Log.i(TAG, "Lazy Jetpack XR Session initialized (fullSpace=$isFullSpaceActive, scale=$workspaceScale)")
                } else {
                    Log.i(TAG, "Jetpack XR Session unavailable: $result")
                    Toast.makeText(act, "Full Space requires an Android XR runtime", Toast.LENGTH_SHORT).show()
                    owner.destroySession()
                    if (sessionLifecycleOwner === owner) sessionLifecycleOwner = null
                    mainHandler.removeCallbacks(entryWatchdogRunnable)
                    pendingFullSpaceEntryRequest = false
                    pendingFullSpaceInitialBatch = false
                    val toRestore = pendingMoveToFullSpaceSpecs
                    pendingMoveToFullSpaceSpecs = emptyList()
                    pendingMoveToFullSpaceTopology = emptyMap()
                    restoreHomeSpaceStreamsIfAny(toRestore)
                }
            } catch (t: Throwable) {
                Log.i(TAG, "Jetpack XR Session init skipped: ${t.message}")
                owner.destroySession()
                if (sessionLifecycleOwner === owner) sessionLifecycleOwner = null
                xrSession = null
                mainHandler.removeCallbacks(entryWatchdogRunnable)
                pendingFullSpaceEntryRequest = false
                pendingFullSpaceInitialBatch = false
                val toRestore = pendingMoveToFullSpaceSpecs
                pendingMoveToFullSpaceSpecs = emptyList()
                pendingMoveToFullSpaceTopology = emptyMap()
                restoreHomeSpaceStreamsIfAny(toRestore)
            } finally {
                sessionInitInFlight = false
            }
        }
    }

    private fun snapshotSpecsWithLiveBounds(): List<FullSpaceStreamSpec> {
        val raw = StreamWindowRegistry.snapshotOpenStreamSpecs()
        return raw.map { spec ->
            val entry = panels[spec.uriStr]
            if (entry != null) {
                val sz = try { entry.entity.size } catch (_: Throwable) { null }
                val topoJson = entry.currentTopology.takeIf { it.isNotEmpty() }
                    ?.let { encodeMonitorsTopologyJson(it) }
                    ?: spec.overlayMonitorsJson
                if (sz != null && sz.width > 0.05f && sz.height > 0.05f) {
                    val estW = (sz.width * PIXELS_PER_METER).roundToInt().coerceIn(MIN_PIXEL_DIM, MAX_PIXEL_W)
                    val estH = (sz.height * PIXELS_PER_METER).roundToInt().coerceIn(MIN_PIXEL_DIM, MAX_PIXEL_H)
                    savedHomeBoundsByUri[spec.uriStr] = estW to estH
                    spec.copy(
                        homeWindowWidthPx = estW,
                        homeWindowHeightPx = estH,
                        overlayMonitorsJson = topoJson,
                    )
                } else {
                    spec.copy(overlayMonitorsJson = topoJson)
                }
            } else {
                spec
            }
        }
    }

    private fun saveCurrentWorkspacePoses() {
        val anchor = workspaceAnchorPose ?: Pose.Identity
        val wsScale = workspaceScale.coerceAtLeast(0.35f)
        for ((uri, entry) in panels.entries) {
            try {
                val curPose = entry.entity.getPose(Space.ACTIVITY)
                val curScale = try {
                    entry.entity.getScale(Space.ACTIVITY).takeIf { it.isFinite() && it in 0.35f..5.5f }
                } catch (_: Throwable) {
                    null
                } ?: entry.panelScale
                val rel = anchor.inverse.compose(curPose)
                savedCustomLayouts[uri] = SavedPanelLayout(
                    relPoseNormalized = Pose(rel.translation, FullSpaceGeometry.normalizeQuat(rel.rotation)),
                    sizeMeters = entry.entity.size,
                    scaleFactor = curScale,
                )
            } catch (_: Throwable) {
            }
        }
        val mainPanel = try { xrSession?.let { activeLauncherPanelEntity(it) } } catch (_: Throwable) { null }
        if (mainPanel != null) {
            try {
                val curPose = mainPanel.getPose(Space.ACTIVITY)
                val curScale = try {
                    mainPanel.getScale(Space.ACTIVITY).takeIf { it.isFinite() && it in 0.35f..5.5f }
                } catch (_: Throwable) {
                    null
                } ?: wsScale
                val rel = anchor.inverse.compose(curPose)
                savedLauncherCustomPoseNormalized = Pose(rel.translation, FullSpaceGeometry.normalizeQuat(rel.rotation))
                savedLauncherCustomScale = curScale
            } catch (_: Throwable) {
            }
        }
    }

    private fun recordUserMovedPose(targetKey: String, newPose: Pose, newScale: Float? = null) {
        val anchor = workspaceAnchorPose ?: Pose.Identity
        val rel = anchor.inverse.compose(newPose)
        val normRel = Pose(rel.translation, FullSpaceGeometry.normalizeQuat(rel.rotation))
        if (targetKey == LAUNCHER_TARGET_KEY) {
            savedLauncherCustomPoseNormalized = normRel
            if (newScale != null && newScale.isFinite() && newScale in 0.35f..5.5f) {
                savedLauncherCustomScale = newScale
            }
        } else {
            val entry = panels[targetKey] ?: return
            entry.hasCustomPose = true
            val resolvedScale = newScale?.takeIf { it.isFinite() && it in 0.35f..5.5f }
                ?: try {
                    entry.entity.getScale(Space.ACTIVITY).takeIf { it.isFinite() && it in 0.35f..5.5f }
                } catch (_: Throwable) {
                    null
                }
                ?: entry.panelScale
            entry.panelScale = resolvedScale
            savedCustomLayouts[targetKey] = SavedPanelLayout(
                relPoseNormalized = normRel,
                sizeMeters = try { entry.entity.size } catch (_: Throwable) { FloatSize2d(0.75f, 0.42f) },
                scaleFactor = resolvedScale,
            )
        }
        val session = xrSession ?: return
        if (targetKey != LAUNCHER_TARGET_KEY) {
            panels[targetKey]?.let { entry ->
                if (!groupPlacements.containsKey(entry.spec.hostKey)) {
                    separateCoplanarOverlapIfNeeded(session, targetKey)
                    persistHostSpatialAutosave(entry.spec.hostKey)
                }
            }
        } else {
            separateCoplanarOverlapIfNeeded(session, LAUNCHER_TARGET_KEY)
        }
        applySceneAlphaIfNeeded(session)
        if (followedTargets.containsKey(targetKey)) {
            val headPose = queryHeadYawPitchPoseInActivitySpace(session)
            if (headPose != null) {
                followedTargets[targetKey] = FollowState(headPose.inverse.compose(newPose))
            } else {
                followedTargets.remove(targetKey)
            }
        }
    }

    fun switchToHomeSpace() {
        FullSpaceVrSurfaceController.stop()
        val session = xrSession
        if (!isFullSpaceActive) {
            if (session != null || sessionLifecycleOwner != null) {
                mainHandler.removeCallbacks(entryWatchdogRunnable)
                pendingFullSpaceEntryRequest = false
                pendingFullSpaceInitialBatch = false
                teardownSessionOnly()
                notifySpaceListeners(false)
            }
            return
        }
        if (session == null || userRequestedHomeSpace || recyclingToHomeSpace) return
        userRequestedHomeSpace = true
        mainHandler.removeCallbacks(poseWaitFallbackRunnable)
        headPoseWaitScheduledRunnable?.let { mainHandler.removeCallbacks(it) }
        headPoseWaitScheduledRunnable = null
        stopFollowLoop()
        stopHandGestureTracking(disableInSession = false)
        stopMotionAlphaLoop()
        followedTargets.clear()
        persistAllHostsSpatialAutosave()
        disposeAllGroupShields()
        groupPlacements.clear()
        activeGroupShieldGesture = null
        activeGroupSurfaceGesture = null
        savedCustomLayouts.clear()
        savedTabFullSpaceWorkspaces.clear()
        savedLauncherCustomPoseNormalized = null
        savedLauncherCustomScale = null
        synchronized(focusOrderKeys) { focusOrderKeys.clear() }
        pendingReturnToHomeSpecs = emptyList()
        suppressAutoOpenAfterFullSpaceExit = true
        (currentLauncher() ?: launcherRef?.get())?.let { act ->
            try { StreamWindowRegistry.closeAll(act) } catch (_: Throwable) {}
        }
        val snapBeforeExit = runCatching { (currentLauncher() ?: launcherRef?.get())?.captureRecycleSnapshot() }.getOrNull()
        if (snapBeforeExit != null) {
            recycledLauncherSnapshot = snapBeforeExit
        }
        cleanupAllPanels()
        detachLauncherChrome()
        try {
            session.scene.mainPanelEntity.setEnabled(true)
        } catch (_: Throwable) {
        }
        mainHandler.removeCallbacks(exitWatchdogRunnable)
        mainHandler.postDelayed(exitWatchdogRunnable, EXIT_WATCHDOG_MS)
        try {
            session.scene.requestHomeSpace()
        } catch (t: Throwable) {
            Log.w(TAG, "requestHomeSpace failed: ${t.message}")
            mainHandler.removeCallbacks(exitWatchdogRunnable)
            pendingReturnToHomeSpecs = emptyList()
            finalizeExitToCleanHomeSpace(emptyList())
        }
    }

    private fun syncPanelCornerRadius(
        panel: PanelEntity,
        density: Float,
        panelScale: Float = 0f,
        streamSession: StreamPanelSession? = null,
    ) {
        try {
            val pxW = try { panel.sizeInPixels.width } catch (_: Throwable) { 0 }
            val mW = try { panel.size.width } catch (_: Throwable) { 0f }
            val mpp = if (pxW > 0 && mW > 0.05f) (mW / pxW.toFloat()) else (1f / PIXELS_PER_METER)
            val refScale = workspaceScale.coerceAtLeast(0.5f)
            val effScale = if (panelScale > 0.05f) panelScale else runCatching { panel.getScale(Space.ACTIVITY) }.getOrDefault(refScale)
            val radiusComp = (refScale / effScale.coerceAtLeast(0.35f)).coerceIn(0.40f, 2.0f)
            panel.cornerRadius = 32f * density * mpp * radiusComp
            streamSession?.setFullSpaceCornerRadiusScale(radiusComp)
        } catch (_: Throwable) {
        }
    }

    private fun isEffectivelyAspectLocked(act: Context, spec: FullSpaceStreamSpec): Boolean {
        val isPhysicalMonitor = (spec.type == "monitor" && !spec.id.startsWith("VIRTUAL"))
        return isPhysicalMonitor ||
            ((spec.type == "window" || spec.type == "shell") && !spec.isResizable) ||
            MonitorControlPrefs.isAspectLocked(act, spec.type, spec.id, spec.hostKey)
    }

    private fun resolveLockedAspectRatio(streamSession: StreamPanelSession, spec: FullSpaceStreamSpec): Float {
        val rawW = streamSession.codecWidth.takeIf { it > 0 } ?: spec.srcWidth.coerceAtLeast(1)
        val rawH = streamSession.codecHeight.takeIf { it > 0 } ?: spec.srcHeight.coerceAtLeast(1)
        val (effW, effH) = streamSession.effectiveWindowDims(rawW, rawH)
        return (effW.toFloat() / effH.toFloat().coerceAtLeast(1f)).coerceIn(0.15f, 8.0f)
    }

    private fun computeAspectClampedResizeBounds(aspectRatio: Float): Pair<FloatSize3d, FloatSize3d> {
        val r = aspectRatio.coerceIn(0.15f, 8.0f)
        val fitMaxW = minOf(MAX_PANEL_M_W, MAX_PANEL_M_H * r).coerceIn(MIN_PANEL_M_W, MAX_PANEL_M_W)
        val fitMaxH = (fitMaxW / r).coerceIn(MIN_PANEL_M_H, MAX_PANEL_M_H)
        val fitMinW = maxOf(MIN_PANEL_M_W, MIN_PANEL_M_H * r).coerceIn(MIN_PANEL_M_W, fitMaxW)
        val fitMinH = (fitMinW / r).coerceIn(MIN_PANEL_M_H, fitMaxH)
        return FloatSize3d(fitMinW, fitMinH, 0.01f) to FloatSize3d(fitMaxW, fitMaxH, 0.01f)
    }

    private fun syncResizableAspectBounds(
        resizable: ResizableComponent?,
        locked: Boolean,
        aspectRatio: Float,
    ) {
        if (resizable == null) return
        val (minSz, maxSz) = if (locked && aspectRatio > 0f) {
            computeAspectClampedResizeBounds(aspectRatio)
        } else {
            FloatSize3d(MIN_PANEL_M_W, MIN_PANEL_M_H, 0.01f) to
                FloatSize3d(MAX_PANEL_M_W, MAX_PANEL_M_H, 0.01f)
        }
        runCatching { resizable.minimumEntitySize = minSz }
        runCatching { resizable.maximumEntitySize = maxSz }
    }

    private fun computeLockedScaleResizeBounds(
        baseW: Float,
        baseH: Float,
        currentScale: Float,
    ): Pair<FloatSize3d, FloatSize3d> {
        val sc = currentScale.coerceIn(MIN_LOCKED_PANEL_SCALE, MAX_LOCKED_PANEL_SCALE)
        val minDim = minOf(baseW, baseH).coerceAtLeast(0.05f)
        val minRel = maxOf(MIN_LOCKED_PANEL_SCALE / sc, 0.12f / minDim).coerceIn(0.10f, 1.0f)
        val maxRel = (MAX_LOCKED_PANEL_SCALE / sc).coerceIn(1.0f, 3.5f)
        val effMaxRel = maxOf(maxRel, minRel + 0.05f)
        return FloatSize3d(baseW * minRel, baseH * minRel, 0.01f) to
            FloatSize3d(baseW * effMaxRel, baseH * effMaxRel, 0.01f)
    }

    private fun syncResizableLockedScaleBounds(
        resizable: ResizableComponent?,
        baseW: Float,
        baseH: Float,
        currentScale: Float,
    ) {
        if (resizable == null) return
        val (minSz, maxSz) = computeLockedScaleResizeBounds(baseW, baseH, currentScale)
        runCatching { resizable.minimumEntitySize = minSz }
        runCatching { resizable.maximumEntitySize = maxSz }
    }

    private fun syncReformBounds(
        movable: MovableComponent?,
        resizable: ResizableComponent?,
        widthM: Float,
        heightM: Float,
    ) {
        val sz = FloatSize3d(widthM, heightM, 0.01f)
        try { movable?.size = sz } catch (_: Throwable) {}
        try { resizable?.affordanceSize = sz } catch (_: Throwable) {}
    }

    private fun createMoveListenerForTarget(targetKey: String, panelEntity: PanelEntity): EntityMoveListener {
        return object : EntityMoveListener {
            override fun onMoveStart(
                entity: Entity,
                inputRay: Ray,
                initialPose: Pose,
                initialScale: Float,
                initialParent: Entity,
            ) {
                setManipulationToken("move:$targetKey", true)
                playWindowGrabSound(panelEntity)
                notifyPointerRayOrigin(inputRay.origin)
                if (targetKey == LAUNCHER_TARGET_KEY) {
                    onLauncherFocused()
                } else {
                    onPanelFocused(targetKey, allowCoplanarTieBreak = false)
                }
            }

            override fun onMoveUpdate(
                entity: Entity,
                currentInputRay: Ray,
                currentPose: Pose,
                currentScale: Float,
            ) {
                lastManipulationHeartbeatUptimeMs = SystemClock.uptimeMillis()
                notifyPointerRayOrigin(currentInputRay.origin)
                val entry = panels[targetKey] ?: return
                if (imeAnchorTargetUri == targetKey) {
                    updateImeAnchorPoseFor(entry)
                }
                val state = groupPlacements[entry.spec.hostKey] ?: return
                val localOff = state.localOffsets[targetKey] ?: return
                val livePose = runCatching { panelEntity.getPose(Space.ACTIVITY) }.getOrDefault(currentPose)
                val rawPivot = livePose.compose(localOff.inverse)
                val leveled = Pose(rawPivot.translation, extractHorizontalYaw(rawPivot.rotation))
                moveGroupToNewPivot(entry.spec.hostKey, leveled, skipUri = targetKey)
            }

            override fun onMoveEnd(
                entity: Entity,
                initialInputRay: Ray,
                finalPose: Pose,
                finalScale: Float,
                updatedParent: Entity?,
            ) {
                setManipulationToken("move:$targetKey", false)
                playWindowReleaseSound(panelEntity)
                val livePose = runCatching { panelEntity.getPose(Space.ACTIVITY) }.getOrDefault(finalPose)
                val liveScale = runCatching { panelEntity.getScale(Space.ACTIVITY) }.getOrDefault(finalScale)
                recordUserMovedPose(targetKey, livePose, liveScale)
                if (targetKey == LAUNCHER_TARGET_KEY) {
                    onLauncherFocused()
                } else {
                    panels[targetKey]?.let { entry ->
                        if (imeAnchorTargetUri == targetKey) {
                            updateImeAnchorPoseFor(entry)
                        }
                    }
                    onPanelFocused(targetKey, allowCoplanarTieBreak = true)
                }
            }
        }
    }

    fun notifyPointerRay(origin: Vector3, direction: Vector3? = null) {
        val now = SystemClock.uptimeMillis()
        last2dPanelHoverUptimeMs = now
        if (origin.x.isFinite() && origin.y.isFinite() && origin.z.isFinite()) {
            lastPointerOriginAct = origin
            lastPointerOriginUptimeMs = now
        }
        if (direction != null) {
            normalizeVec(direction)?.let { norm ->
                lastPointerDirAct = norm
                lastPointerDirUptimeMs = now
            }
        }
    }

    fun notifyPointerRayOrigin(origin: Vector3) {
        notifyPointerRay(origin, null)
    }

    private fun resolveBestPointerRayOrigin(session: Session, ev: MotionEvent? = null): Vector3 {
        val isMouse = ev != null && (
            ev.isFromSource(InputDevice.SOURCE_MOUSE) ||
                (ev.pointerCount > 0 && ev.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE)
            )
        if (!isMouse) {
            val cached = lastPointerOriginAct
            val age = SystemClock.uptimeMillis() - lastPointerOriginUptimeMs
            if (cached != null && age in 0L..4000L) {
                return cached
            }
        }
        queryLiveHeadPoseInActivitySpace(session)?.let {
            return it.translation
        }
        return resolveViewerEyePositionInActivitySpace(session)
    }

    fun isFocusSuppressedForProxy(targetKey: String): Boolean {
        if (isForwardingSpatialInput) return true
        val sk = proxyFocusSuppressKey ?: return false
        return sk == targetKey && SystemClock.uptimeMillis() < proxyFocusSuppressUntilMs
    }

    fun shouldSuppressAutoWindowFocus(targetKey: String): Boolean =
        isFocusSuppressedForProxy(targetKey) || SystemClock.uptimeMillis() < suppressAutoWindowFocusUntilUptimeMs

    private fun ensureAllTargetsInFocusOrder(session: Session) {
        val activeKeys = LinkedHashSet<String>()
        if (runCatching { activeLauncherPanelEntity(session).isEnabled() }.getOrDefault(false)) {
            activeKeys.add(LAUNCHER_TARGET_KEY)
        }
        for ((uri, entry) in panels.entries) {
            if (runCatching { entry.entity.isEnabled() }.getOrDefault(false)) {
                activeKeys.add(uri)
            }
        }
        synchronized(focusOrderKeys) {
            focusOrderKeys.retainAll(activeKeys)
            for (k in activeKeys) {
                if (k !in focusOrderKeys) {
                    focusOrderKeys.add(k)
                }
            }
        }
    }

    private fun entityForTargetKey(session: Session, targetKey: String): PanelEntity? =
        if (targetKey == LAUNCHER_TARGET_KEY) activeLauncherPanelEntity(session) else panels[targetKey]?.entity

    private fun chromeForTargetKey(targetKey: String): FullSpaceWindowChrome? =
        if (targetKey == LAUNCHER_TARGET_KEY) launcherChrome else panels[targetKey]?.chrome

    private fun normalizeVec(v: Vector3): Vector3? = FullSpaceGeometry.normalizeVec(v)

    private fun yawFacingPoint(panelPos: Vector3, viewerPos: Vector3, fallback: Quaternion): Quaternion = FullSpaceGeometry.yawFacingPoint(panelPos, viewerPos, fallback)

    fun onLauncherFocused() {
        if (FullSpaceVrSurfaceController.isActive()) {
            notifyLauncherExplicitInteraction()
        }
        launcherRef?.get()?.let {
            StreamWindowRegistry.dismissOpenShellFlyoutsOnUserInteraction(it, respectTaskbarTriggerGrace = true)
        }
        val session = xrSession ?: return
        if (!isFullSpaceActive) return
        updateSpatialOverlapAlpha(session)
    }

    fun isSpaceTransitionInProgress(): Boolean =
        pendingFullSpaceEntryRequest || pendingFullSpaceInitialBatch || recyclingToHomeSpace

    fun wasPanelRecentlyFocusedInXr(uriStr: String, withinMs: Long = 1600L): Boolean {
        if (uriStr.isEmpty()) return false
        val at = panelUserFocusUptimeMs[uriStr] ?: return false
        val dt = SystemClock.uptimeMillis() - at
        return dt in 0L..withinMs
    }

    fun isFocusFrameAnimatingTo(uriStr: String): Boolean =
        uriStr.isNotEmpty() && focusFrameAnimatingTargetUri == uriStr

    private fun snapshotPanelFrame(
        entry: PanelEntry,
        density: Float,
    ): FullSpaceFocusFrameController.FrameSnap? {
        val pose = runCatching { entry.entity.getPose(Space.ACTIVITY) }.getOrNull() ?: return null
        val sc = runCatching { entry.entity.getScale(Space.ACTIVITY).coerceAtLeast(0.1f) }.getOrDefault(1f)
        val sz = runCatching { entry.entity.size }.getOrNull() ?: return null
        val actW = sz.width * sc
        val actH = sz.height * sc
        if (!actW.isFinite() || !actH.isFinite() || actW < 0.05f || actH < 0.05f) return null
        val viewW = entry.streamSession.rootView.width.takeIf { it > 0 }
            ?: runCatching { entry.entity.sizeInPixels.width }.getOrDefault(1).coerceAtLeast(1)
        val actPerPx = actW / viewW.toFloat()
        val cornerAct = runCatching { entry.entity.cornerRadius * sc }
            .getOrDefault(32f * density * actPerPx)
            .coerceIn(0f, minOf(actW, actH) * 0.45f)
        val borderAct = (entry.streamSession.computeMultiPcBorderPx().toFloat() * actPerPx)
            .coerceIn(0.003f, 0.028f)
        return FullSpaceFocusFrameController.FrameSnap(
            pos = pose.translation,
            rot = pose.rotation,
            widthAct = actW,
            heightAct = actH,
            cornerAct = cornerAct,
            borderAct = borderAct,
        )
    }

    fun cancelFocusFrameAnimation() {
        val prevAnimTarget = focusFrameAnimatingTargetUri
        if (prevAnimTarget.isEmpty() && focusFrameController?.isAnimating != true) return
        focusFrameAnimatingTargetUri = ""
        val action: () -> Unit = {
            focusFrameController?.hide()
            if (prevAnimTarget.isNotEmpty()) {
                panels[prevAnimTarget]?.streamSession?.updateMultiPcBorderUi()
            }
            refreshAllPanelFocusBorders()
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            action()
        } else {
            mainHandler.post(action)
        }
    }

    fun onStreamFocusChanged(prevUriStr: String, targetUriStr: String, animate: Boolean = true) {
        if (!animate) {
            cancelFocusFrameAnimation()
            return
        }
        if (!isFullSpaceActive || pcvrLastVrFocusedState) return
        if (prevUriStr.isEmpty() || targetUriStr.isEmpty() || prevUriStr == targetUriStr) return
        if (!panels.containsKey(targetUriStr)) return
        if (!panels.containsKey(prevUriStr) && focusFrameController?.isAnimating != true) return
        focusFrameAnimatingTargetUri = targetUriStr
        val startAction: () -> Unit = {
            val session = xrSession
            val act = currentLauncher() ?: launcherRef?.get()
            val targetEntry = panels[targetUriStr]
            if (!isFullSpaceActive || pcvrLastVrFocusedState || session == null || act == null ||
                targetEntry == null || !runCatching { targetEntry.entity.isEnabled() }.getOrDefault(false)
            ) {
                if (focusFrameAnimatingTargetUri == targetUriStr) {
                    focusFrameAnimatingTargetUri = ""
                }
                targetEntry?.streamSession?.updateMultiPcBorderUi()
                Unit
            } else {
                val density = act.resources.displayMetrics.density
                val prevEntry = panels[prevUriStr]
                val startSnap = if (focusFrameController?.isAnimating == true) {
                    null
                } else {
                    prevEntry?.takeIf { runCatching { it.entity.isEnabled() }.getOrDefault(false) }
                        ?.let { snapshotPanelFrame(it, density) }
                }
                if (startSnap == null && focusFrameController?.isAnimating != true) {
                    if (focusFrameAnimatingTargetUri == targetUriStr) {
                        focusFrameAnimatingTargetUri = ""
                    }
                    targetEntry.streamSession.updateMultiPcBorderUi()
                } else {
                    targetEntry.streamSession.updateMultiPcBorderUi()
                    prevEntry?.streamSession?.updateMultiPcBorderUi()
                    val ctrl = focusFrameController ?: FullSpaceFocusFrameController(act).also {
                        focusFrameController = it
                    }
                    ctrl.launch(
                        session = session,
                        startSnap = startSnap,
                        endSnapProvider = {
                            panels[targetUriStr]
                                ?.takeIf { runCatching { it.entity.isEnabled() }.getOrDefault(false) }
                                ?.let { snapshotPanelFrame(it, density) }
                        },
                        onArrived = {
                            if (focusFrameAnimatingTargetUri == targetUriStr) {
                                focusFrameAnimatingTargetUri = ""
                            }
                            panels[targetUriStr]?.streamSession?.updateMultiPcBorderUi()
                        },
                    )
                }
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            startAction()
        } else {
            mainHandler.post(startAction)
        }
    }

    fun focusPanelFromRemoteOs(hostKey: String, targetUriStr: String) {
        if (targetUriStr.isEmpty()) return
        if (Looper.myLooper() != Looper.getMainLooper()) {
            mainHandler.post { focusPanelFromRemoteOs(hostKey, targetUriStr) }
            return
        }
        if (!isFullSpaceActive || pcvrLastVrFocusedState) return
        val targetEntry = panels[targetUriStr] ?: return
        if (!runCatching { targetEntry.entity.isEnabled() }.getOrDefault(false)) return
        synchronized(focusOrderKeys) {
            focusOrderKeys.remove(targetUriStr)
            focusOrderKeys.add(targetUriStr)
        }
        if (imeAnchorEntity != null && imeAnchorTargetUri != targetUriStr) {
            imeAnchorTargetUri = targetUriStr
            FullSpaceImeAnchorActivity.setPendingTarget(targetEntry.streamSession)
            FullSpaceImeAnchorActivity.activeInstanceRef?.get()?.retargetAndShowIme(targetEntry.streamSession)
            updateImeAnchorPoseFor(targetEntry)
        } else if (imeAnchorTargetUri == targetUriStr) {
            updateImeAnchorPoseFor(targetEntry)
        }
        xrSession?.let { updateSpatialOverlapAlpha(it) }
        targetEntry.streamSession.adoptRemoteForegroundFocus()
    }

    fun onPanelFocused(targetKey: String, allowCoplanarTieBreak: Boolean = true, notifyLauncherTab: Boolean = true) {
        if (targetKey.isEmpty()) return
        if (Looper.myLooper() != Looper.getMainLooper()) {
            mainHandler.post { onPanelFocused(targetKey, allowCoplanarTieBreak, notifyLauncherTab) }
            return
        }
        panelUserFocusUptimeMs[targetKey] = SystemClock.uptimeMillis()
        if (FullSpaceVrSurfaceController.isActive()) {
            // Focusing a desktop work panel immediately releases VR keyboard focus and zeroes WASD inputs.
            releaseVrKeyboardFocus(launcherRef?.get())
        }
        if (targetKey != LAUNCHER_TARGET_KEY && !targetKey.endsWith("/shell/flyout")) {
            launcherRef?.get()?.let {
                StreamWindowRegistry.dismissOpenShellFlyoutsOnUserInteraction(
                    it,
                    exceptUriStr = targetKey,
                    respectTaskbarTriggerGrace = false,
                )
            }
        }
        if (notifyLauncherTab && targetKey != LAUNCHER_TARGET_KEY) {
            val hk = panels[targetKey]?.spec?.hostKey
                ?: StreamWindowRegistry.extractHostKey(runCatching { Uri.parse(targetKey) }.getOrNull())
            if (!hk.isNullOrEmpty()) {
                StreamWindowRegistry.notifyHostStreamFocused(hk)
            }
        }
        val session = xrSession ?: return
        if (!isFullSpaceActive) return
        if (targetKey != LAUNCHER_TARGET_KEY) {
            panels[targetKey]?.let { focusedEntry ->
                if (imeAnchorEntity != null && imeAnchorTargetUri != targetKey) {
                    imeAnchorTargetUri = targetKey
                    FullSpaceImeAnchorActivity.setPendingTarget(focusedEntry.streamSession)
                    FullSpaceImeAnchorActivity.activeInstanceRef?.get()?.retargetAndShowIme(focusedEntry.streamSession)
                    updateImeAnchorPoseFor(focusedEntry)
                } else if (imeAnchorTargetUri == targetKey) {
                    updateImeAnchorPoseFor(focusedEntry)
                }
            }
        }
        updateSpatialOverlapAlpha(session)
    }

    // Moved to FullSpaceGeometry.kt

    private fun panelsOverlapAngularly(viewerEye: Vector3, a: OverlapPanelSnap, b: OverlapPanelSnap): Boolean = FullSpaceGeometry.panelsOverlapAngularly(viewerEye, a, b)

    private fun rayDepthAtDir(viewerEye: Vector3, rayDir: Vector3, s: OverlapPanelSnap): Float = FullSpaceGeometry.rayDepthAtDir(viewerEye, rayDir, s)

    private fun collectOverlapPanelSnaps(session: Session, viewerEye: Vector3): List<OverlapPanelSnap> {
        val snaps = ArrayList<OverlapPanelSnap>(panels.size + 1)
        val launcherEnt = activeLauncherPanelEntity(session)
        if (runCatching { launcherEnt.isEnabled() }.getOrDefault(false)) {
            val pose = runCatching { launcherEnt.getPose(Space.ACTIVITY) }.getOrNull()
            val sc = runCatching { launcherEnt.getScale(Space.ACTIVITY).coerceAtLeast(0.35f) }.getOrDefault(workspaceScale)
            val sz = runCatching { launcherEnt.size }.getOrNull()
            if (pose != null && sz != null) {
                snaps.add(
                    OverlapPanelSnap(
                        LAUNCHER_TARGET_KEY,
                        launcherEnt,
                        pose,
                        sc,
                        sz.width * 0.5f * sc,
                        sz.height * 0.5f * sc,
                        (pose.translation - viewerEye).length,
                        false,
                    )
                )
            }
        }
        for ((k, entry) in panels.entries) {
            if (!runCatching { entry.entity.isEnabled() }.getOrDefault(false)) continue
            val pose = runCatching { entry.entity.getPose(Space.ACTIVITY) }.getOrNull() ?: continue
            val sc = runCatching { entry.entity.getScale(Space.ACTIVITY).coerceAtLeast(0.35f) }.getOrDefault(workspaceScale)
            val sz = runCatching { entry.entity.size }.getOrNull() ?: continue
            val inGroup = groupPlacements.containsKey(entry.spec.hostKey)
            snaps.add(
                OverlapPanelSnap(
                    k,
                    entry.entity,
                    pose,
                    sc,
                    sz.width * 0.5f * sc,
                    sz.height * 0.5f * sc,
                    (pose.translation - viewerEye).length,
                    inGroup,
                )
            )
        }
        return snaps
    }

    private fun separateCoplanarOverlapIfNeeded(session: Session, movedKey: String) {
        val viewerEye = resolveViewerEyePositionInActivitySpace(session)
        val snaps = collectOverlapPanelSnaps(session, viewerEye)
        val moved = snaps.firstOrNull { it.key == movedKey } ?: return
        if (moved.isGroupMember || snaps.size < 2) return
        val dirM = normalizeVec(moved.pose.translation - viewerEye) ?: return
        var nudgeM = 0f
        for (other in snaps) {
            if (other.key == movedKey || other.isGroupMember) continue
            if (!panelsOverlapAngularly(viewerEye, moved, other)) continue
            val midDir = normalizeVec(((moved.pose.translation - viewerEye) + (other.pose.translation - viewerEye))) ?: dirM
            val dMoved = rayDepthAtDir(viewerEye, midDir, moved)
            val dOther = rayDepthAtDir(viewerEye, midDir, other)
            if (abs(dMoved - dOther) < 0.007f) {
                nudgeM = maxOf(nudgeM, 0.009f)
            }
        }
        if (nudgeM > 0.001f) {
            val nextPos = moved.pose.translation - Vector3(dirM.x * nudgeM, dirM.y * nudgeM, dirM.z * nudgeM)
            runCatching { moved.entity.setPose(Pose(nextPos, moved.pose.rotation), Space.ACTIVITY) }
        }
    }

    internal fun shouldSkipEntityAlphaUpdate(prev: Float?, clamped: Float): Boolean {
        if (prev == null) return false
        val commitExactOpaque = (clamped == 1.0f && prev < 1.0f)
        return !commitExactOpaque && abs(prev - clamped) < 0.004f
    }

    private fun setEntityAlphaIfChanged(key: String, entity: PanelEntity, desired: Float) {
        val raw = desired.coerceIn(0f, 1f)
        val clamped = if (raw >= 0.999f) 1.0f else raw
        val prev = lastAppliedEntityAlpha[key]
        if (shouldSkipEntityAlphaUpdate(prev, clamped)) return
        lastAppliedEntityAlpha[key] = clamped
        runCatching { entity.setAlpha(clamped) }
    }

    private fun applySceneAlphaIfNeeded(session: Session) {
        val motionAlpha = currentSceneMotionAlpha.coerceIn(0.5f, 1.0f)
        val launcherEnt = activeLauncherPanelEntity(session)
        if (runCatching { launcherEnt.isEnabled() }.getOrDefault(false)) {
            setEntityAlphaIfChanged(LAUNCHER_TARGET_KEY, launcherEnt, motionAlpha)
        }
        val actRef = launcherRef?.get()
        for ((key, entry) in panels.entries) {
            if (!runCatching { entry.entity.isEnabled() }.getOrDefault(false)) continue
            val groupBase = if (groupPlacements.containsKey(entry.spec.hostKey)) GROUP_PLACEMENT_ALPHA else 1.0f
            val hostUserAlpha = getHostOpacity(entry.spec.hostKey, actRef).coerceIn(0.05f, 1.0f)
            val desired = (minOf(groupBase, motionAlpha) * hostUserAlpha).coerceIn(0.05f, 1.0f)
            setEntityAlphaIfChanged(key, entry.entity, desired)
        }
    }

    private fun updateSpatialOverlapAlpha(session: Session) {
        applySceneAlphaIfNeeded(session)
    }

    private fun updateFocusOverlapTranslucency(session: Session, allowCoplanarTieBreak: Boolean = false) {
        applySceneAlphaIfNeeded(session)
    }

    private fun dotVec(a: Vector3, b: Vector3): Float = FullSpaceGeometry.dotVec(a, b)

    private fun crossVec(a: Vector3, b: Vector3): Vector3 = FullSpaceGeometry.crossVec(a, b)

    // ---- Per-host Semi-Transparent Group Placement Mode ----

    fun isGroupPlacementActive(hostKey: String): Boolean =
        hostKey.isNotEmpty() && groupPlacements.containsKey(hostKey)

    fun isGroupPlacementActiveForUri(uriStr: String): Boolean {
        val entry = panels[uriStr] ?: return false
        return groupPlacements.containsKey(entry.spec.hostKey)
    }

    fun toggleGroupPlacementMode(hostKey: String): Boolean {
        if (hostKey.isEmpty() || !isFullSpaceActive) return false
        return if (groupPlacements.containsKey(hostKey)) {
            finishGroupPlacementMode(hostKey, showToast = true)
        } else {
            startGroupPlacementMode(hostKey)
        }
    }

    private fun computeHostGroupPivot(hostEntries: List<PanelEntry>): Pose {
        var sx = 0f
        var sy = 0f
        var sz = 0f
        var fx = 0f
        var fz = 0f
        var count = 0
        for (e in hostEntries) {
            val p = try { e.entity.getPose(Space.ACTIVITY) } catch (_: Throwable) { continue }
            sx += p.translation.x
            sy += p.translation.y
            sz += p.translation.z
            val fwd = extractHorizontalYaw(p.rotation) * Vector3(0f, 0f, -1f)
            fx += fwd.x
            fz += fwd.z
            count++
        }
        if (count == 0) return workspaceAnchorPose ?: Pose.Identity
        val meanPos = Vector3(sx / count, sy / count, sz / count)
        val yaw = if (fx * fx + fz * fz > 1e-5f) {
            Quaternion.fromEulerAngles(0f, Math.toDegrees(atan2(-fx.toDouble(), -fz.toDouble())).toFloat(), 0f)
        } else {
            Quaternion.Identity
        }
        return Pose(meanPos, yaw)
    }

    private fun disposeGroupShields(state: GroupPlacementState) {
        val entries = state.shieldsByUri.values.toList()
        state.shieldsByUri.clear()
        for ((shield, interactable) in entries) {
            runCatching { shield.removeComponent(interactable) }
            runCatching { shield.parent = null }
            @Suppress("DEPRECATION")
            runCatching { shield.dispose() }
        }
    }

    private var imeAnchorEntity: ActivityPanelEntity? = null
    private var imeAnchorTargetUri: String? = null
    private var imeAnchorLastTargetUri: String? = null
    private var imeAnchorCreatedAtUptimeMs: Long = 0L
    private var imeAnchorFocusLostCleanupRunnable: Runnable? = null

    private fun updateImeAnchorPoseFor(entry: PanelEntry) {
        val anchorEnt = imeAnchorEntity ?: return
        try {
            val p = entry.entity.getPose(Space.ACTIVITY)
            val sz = entry.entity.size
            val sc = entry.entity.getScale(Space.ACTIVITY).coerceAtLeast(0.35f)
            val scaleRatio = (workspaceScale / DEFAULT_FULL_SPACE_SCALE).coerceIn(0.75f, 1.6f)
            val pillW = 0.34f * scaleRatio
            val pillH = pillW * (52f / 360f)
            val yOff = -(sz.height * 0.5f * sc + pillH * 0.5f + 0.028f)
            val zOff = 0.045f * sc.coerceAtLeast(0.8f)
            anchorEnt.size = FloatSize2d(pillW, pillH)
            anchorEnt.setPose(Pose(p.translation + (p.rotation * Vector3(0f, yOff, zOff)), p.rotation), Space.ACTIVITY)
        } catch (_: Throwable) {
        }
    }

    fun isImeAnchorOpenFor(uriStr: String): Boolean =
        imeAnchorEntity != null &&
            imeAnchorTargetUri == uriStr &&
            (FullSpaceImeAnchorActivity.activeInstanceRef?.get()?.hasWindowFocus() == true ||
                (SystemClock.uptimeMillis() - imeAnchorCreatedAtUptimeMs) < 600L)

    fun isAnyImeAnchorOpen(): Boolean =
        imeAnchorEntity != null || panels.values.any { it.streamSession.softKbPinnedOpen }

    fun hideImeAnchorPanel() {
        val run = {
            imeAnchorFocusLostCleanupRunnable?.let { mainHandler.removeCallbacks(it) }
            imeAnchorFocusLostCleanupRunnable = null
            imeAnchorTargetUri = null
            runCatching {
                FullSpaceImeAnchorActivity.activeInstanceRef?.get()?.let {
                    it.hideImeOnly()
                    it.finish()
                }
            }
            val ent = imeAnchorEntity
            imeAnchorEntity = null
            if (ent != null) {
                runCatching {
                    ent.setEnabled(false)
                    ent.parent = null
                }
                @Suppress("DEPRECATION")
                runCatching { ent.dispose() }
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) run() else mainHandler.post(run)
    }

    fun onImeAnchorWindowFocusLost(act: FullSpaceImeAnchorActivity) {
        val run = {
            if (FullSpaceImeAnchorActivity.activeInstanceRef?.get() === act) {
                imeAnchorTargetUri?.let { uri ->
                    panels[uri]?.streamSession?.let { s ->
                        s.softKbPinnedOpen = false
                        s.softKbAutoOpenedByPinch = false
                    }
                }
                imeAnchorFocusLostCleanupRunnable?.let { mainHandler.removeCallbacks(it) }
                val cleanup = Runnable {
                    imeAnchorFocusLostCleanupRunnable = null
                    if (!act.hasWindowFocus() && FullSpaceImeAnchorActivity.activeInstanceRef?.get() === act) {
                        hideImeAnchorPanel()
                    }
                }
                imeAnchorFocusLostCleanupRunnable = cleanup
                mainHandler.postDelayed(cleanup, 180L)
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) run() else mainHandler.post(run)
    }

    fun onLauncherWindowFocusRegained(): Boolean {
        if (!isFullSpaceActive) return false
        val act = launcherRef?.get()
        if (act != null && act.currentFocus is android.widget.EditText && act.currentFocus !== act.proxySoftKbEditText) {
            return false
        }
        val target = panels[StreamWindowRegistry.currentLastInteractedUri()]?.streamSession
            ?: imeAnchorLastTargetUri?.let { panels[it]?.streamSession }
            ?: panels.values.firstOrNull {
                it.streamSession.isEffectiveWindowFocused || it.streamSession.isCrossStreamSelected
            }?.streamSession
        if (target != null && target.isAlive && target.isTouchEnabled()) {
            target.isCrossStreamSelected = true
            if (!target.isEffectiveWindowFocused) {
                target.pushWindowFocusState(forceUnfocused = false)
            }
            return true
        }
        return false
    }

    fun summonSoftKeyboardForStream(target: StreamPanelSession): Boolean {
        val act = launcherRef?.get() ?: return false
        val session = xrSession ?: return false
        if (!isFullSpaceActive) return false
        val entry = panels[target.streamUriStr] ?: return false
        return try {
            imeAnchorFocusLostCleanupRunnable?.let { mainHandler.removeCallbacks(it) }
            imeAnchorFocusLostCleanupRunnable = null
            FullSpaceImeAnchorActivity.setPendingTarget(target)
            imeAnchorTargetUri = target.streamUriStr
            imeAnchorLastTargetUri = target.streamUriStr
            val existing = imeAnchorEntity
            if (existing != null) {
                val liveAct = FullSpaceImeAnchorActivity.activeInstanceRef?.get()
                if (liveAct != null && !liveAct.isFinishing && !liveAct.isDestroyed && liveAct.hasWindowFocus()) {
                    runCatching { existing.setEnabled(true) }
                    updateImeAnchorPoseFor(entry)
                    liveAct.retargetAndShowIme(target)
                    return true
                }
                if (liveAct == null && (SystemClock.uptimeMillis() - imeAnchorCreatedAtUptimeMs) < 400L) {
                    updateImeAnchorPoseFor(entry)
                    return true
                }
                runCatching {
                    liveAct?.hideImeOnly()
                    liveAct?.finish()
                }
                imeAnchorEntity = null
                runCatching {
                    existing.setEnabled(false)
                    existing.parent = null
                }
                @Suppress("DEPRECATION")
                runCatching { existing.dispose() }
            }
            val ent = ActivityPanelEntity.create(
                session = session,
                pixelDimensions = IntSize2d(360, 56),
                name = "desk2xr_ime_anchor",
                pose = entry.entity.getPose(Space.ACTIVITY),
                parent = session.scene.activitySpace,
            )
            imeAnchorEntity = ent
            imeAnchorCreatedAtUptimeMs = SystemClock.uptimeMillis()
            updateImeAnchorPoseFor(entry)
            ent.startActivity(Intent(act, FullSpaceImeAnchorActivity::class.java))
            true
        } catch (t: Throwable) {
            Log.w(TAG, "summonSoftKeyboardForStream ActivityPanelEntity failed: ${t.message}")
            hideImeAnchorPanel()
            false
        }
    }

    private fun disposeAllGroupShields() {
        for (state in groupPlacements.values) {
            disposeGroupShields(state)
        }
    }

    fun startGroupPlacementMode(hostKey: String): Boolean {
        val act = launcherRef?.get() ?: return false
        val session = xrSession ?: return false
        if (hostKey.isEmpty() || !isFullSpaceActive) return false
        val hostEntries = panels.values.filter { it.spec.hostKey == hostKey }
        if (hostEntries.isEmpty()) return false
        groupPlacements.remove(hostKey)?.let { prev -> disposeGroupShields(prev) }
        val pivot = computeHostGroupPivot(hostEntries)
        val state = GroupPlacementState(hostKey = hostKey, pivotPose = pivot)
        for (e in hostEntries) {
            val p = runCatching { e.entity.getPose(Space.ACTIVITY) }.getOrDefault(pivot)
            state.localOffsets[e.spec.uriStr] = pivot.inverse.compose(p)
            try { e.chrome.closeMenu() } catch (_: Throwable) {}
            clearManipulationTokensForTarget(e.spec.uriStr)
            setEntityAlphaIfChanged(e.spec.uriStr, e.entity, GROUP_PLACEMENT_ALPHA)
            // Detach BOTH movable and resizable so native reform_controller never fights rigid group drag.
            try { e.entity.removeComponent(e.movable) } catch (_: Throwable) {}
            try { e.entity.removeComponent(e.resizable) } catch (_: Throwable) {}
            runCatching {
                val sz = e.entity.size
                val shieldView = View(act).apply {
                    setBackgroundColor(Color.TRANSPARENT)
                    pointerIcon = PointerIcon.getSystemIcon(act, PointerIcon.TYPE_ALL_SCROLL)
                }
                val shield = PanelEntity.create(
                    session = session,
                    view = shieldView,
                    pixelDimensions = IntSize2d(64, 64),
                    name = "group_shield:${e.spec.hostKey}:${e.spec.id}",
                    pose = Pose(Vector3(0f, 0f, 0.008f), Quaternion.Identity),
                    parent = e.entity,
                )
                shield.size = FloatSize2d(
                    (sz.width + HALO_OUTER_M * 2f).coerceAtMost(MAX_PANEL_M_W + 0.12f),
                    (sz.height + HALO_OUTER_M * 2f).coerceAtMost(MAX_PANEL_M_H + 0.12f),
                )
                shield.cornerRadius = 0f
                val shieldInteractable = InteractableComponent.create(
                    session = session,
                    executor = act.mainExecutor,
                    inputEventListener = { xrEv ->
                        handleGroupShieldInputEvent(hostKey, e.spec.uriStr, xrEv)
                    },
                )
                if (shield.addComponent(shieldInteractable)) {
                    state.shieldsByUri[e.spec.uriStr] = shield to shieldInteractable
                } else {
                    shield.parent = null
                    @Suppress("DEPRECATION")
                    shield.dispose()
                }
            }.onFailure { t ->
                Log.w(TAG, "group_shield attach failed for ${e.spec.uriStr}: ${t.message}")
            }
            StreamWindowRegistry.getActivity(Uri.parse(e.spec.uriStr))?.setGroupPlacementVisualMode(true)
        }
        groupPlacements[hostKey] = state
        // Bring all panels of this host to the front (preserving their relative focus order).
        val orderedHostKeys = synchronized(focusOrderKeys) {
            val idxMap = focusOrderKeys.withIndex().associate { (i, k) -> k to i }
            hostEntries.map { it.spec.uriStr }.sortedByDescending { idxMap[it] ?: Int.MAX_VALUE }
        }
        for (uri in orderedHostKeys) {
            onPanelFocused(uri, notifyLauncherTab = false)
        }
        mainHandler.post { launcherRef?.get()?.onGroupPlacementStateChanged() }
        return true
    }

    fun finishGroupPlacementMode(hostKey: String, showToast: Boolean = false): Boolean {
        val state = groupPlacements.remove(hostKey) ?: return false
        if (activeGroupShieldGesture?.hostKey == hostKey) {
            activeGroupShieldGesture = null
        }
        if (activeGroupSurfaceGesture?.hostKey == hostKey) {
            activeGroupSurfaceGesture = null
        }
        disposeGroupShields(state)
        val hostEntries = panels.values.filter { it.spec.hostKey == hostKey }
        for (e in hostEntries) {
            try { e.entity.addComponent(e.movable) } catch (_: Throwable) {}
            try { e.entity.addComponent(e.resizable) } catch (_: Throwable) {}
            try {
                val sz = e.entity.size
                syncReformBounds(e.movable, e.resizable, sz.width, sz.height)
            } catch (_: Throwable) {}
            setEntityAlphaIfChanged(e.spec.uriStr, e.entity, currentSceneMotionAlpha)
            StreamWindowRegistry.getActivity(Uri.parse(e.spec.uriStr))?.setGroupPlacementVisualMode(false)
        }
        val session = xrSession
        if (session != null && hostEntries.isNotEmpty() && panels.values.all { it.spec.hostKey == hostKey }) {
            val eyePos = resolveViewerEyePositionInActivitySpace(session)
            val panelPositions = hostEntries.mapNotNull { runCatching { it.entity.getPose(Space.ACTIVITY).translation }.getOrNull() }
            if (panelPositions.isNotEmpty()) {
                val fallbackYaw = workspaceViewerRefPose?.rotation
                    ?: queryHeadYawPoseInActivitySpace(session)?.rotation
                    ?: Quaternion.Identity
                workspaceViewerRefPose = FullSpaceGeometry.computeGroupCenteredViewerRef(
                    viewerEyePos = eyePos,
                    panelPositions = panelPositions,
                    fallbackYaw = fallbackYaw,
                )
            }
        }
        persistHostSpatialAutosave(hostKey)
        xrSession?.let { applySceneAlphaIfNeeded(it) }
        if (showToast) {
            launcherRef?.get()?.let { act ->
                Toast.makeText(act, AppI18n.s(act).groupMoveLockedToast, Toast.LENGTH_SHORT).show()
            }
        }
        mainHandler.post { launcherRef?.get()?.onGroupPlacementStateChanged() }
        Log.i(TAG, "Locked group placement for host=$hostKey (panels=${state.localOffsets.size})")
        return true
    }

    private fun moveGroupToNewPivot(hostKey: String, newPivot: Pose, skipUri: String? = null) {
        val state = groupPlacements[hostKey] ?: return
        state.pivotPose = newPivot
        for (e in panels.values) {
            if (e.spec.hostKey != hostKey) continue
            if (e.spec.uriStr == skipUri) continue
            val localOff = state.localOffsets[e.spec.uriStr] ?: continue
            val nextPose = newPivot.compose(localOff)
            try {
                e.entity.setPose(nextPose, Space.ACTIVITY)
            } catch (_: Throwable) {
            }
        }
    }

    private fun handleGroupShieldInputEvent(hostKey: String, uriStr: String, xrEv: InputEvent) {
        notifyPointerRay(xrEv.origin, xrEv.direction)
        val state = groupPlacements[hostKey] ?: return
        val entry = panels[uriStr] ?: return
        when (xrEv.action) {
            InputEvent.Action.DOWN -> {
                val dir0 = normalizeVec(xrEv.direction) ?: return
                val panelPose = runCatching { entry.entity.getPose(Space.ACTIVITY) }.getOrDefault(state.pivotPose)
                val normal = panelPose.rotation * Vector3(0f, 0f, 1f)
                val denom = dotVec(normal, dir0)
                val grabDistM = if (abs(denom) > 1e-4f) {
                    val t = dotVec(panelPose.translation - xrEv.origin, normal) / denom
                    if (t.isFinite() && t > 0.25f) t.coerceIn(0.45f, 6.5f)
                    else (panelPose.translation - xrEv.origin).length.coerceIn(0.45f, 6.5f)
                } else {
                    (panelPose.translation - xrEv.origin).length.coerceIn(0.45f, 6.5f)
                }
                val downAnchorWorld = xrEv.origin + Vector3(dir0.x * grabDistM, dir0.y * grabDistM, dir0.z * grabDistM)
                activeGroupShieldGesture = GroupShieldGesture(
                    hostKey = hostKey,
                    uriStr = uriStr,
                    downUptimeMs = SystemClock.uptimeMillis(),
                    downOrigin = xrEv.origin,
                    downDir = dir0,
                    downAnchorWorld = downAnchorWorld,
                    downPivot = state.pivotPose,
                    grabDistM = grabDistM,
                    exceededSlop = false,
                )
            }
            InputEvent.Action.MOVE -> {
                val g = activeGroupShieldGesture ?: return
                if (g.hostKey != hostKey || g.uriStr != uriStr) return
                val dir = normalizeVec(xrEv.direction) ?: return
                val curAnchorWorld = xrEv.origin + Vector3(dir.x * g.grabDistM, dir.y * g.grabDistM, dir.z * g.grabDistM)
                if (!g.exceededSlop) {
                    if ((curAnchorWorld - g.downAnchorWorld).length < GROUP_TAP_SLOP_M) return
                    g.exceededSlop = true
                    playWindowGrabSound(entry.entity)
                }
                val horiz0 = g.downDir.x * g.downDir.x + g.downDir.z * g.downDir.z
                val horiz1 = dir.x * dir.x + dir.z * dir.z
                val deltaYawDeg = if (horiz0 > 1e-4f && horiz1 > 1e-4f) {
                    val yaw0 = atan2(-g.downDir.x.toDouble(), -g.downDir.z.toDouble())
                    val yaw1 = atan2(-dir.x.toDouble(), -dir.z.toDouble())
                    (((Math.toDegrees(yaw1 - yaw0)) + 540.0) % 360.0 - 180.0).toFloat()
                } else {
                    0f
                }
                val deltaQ = Quaternion.fromEulerAngles(0f, deltaYawDeg, 0f)
                val nextPivotPos = curAnchorWorld + (deltaQ * (g.downPivot.translation - g.downAnchorWorld))
                val nextPivotRot = extractHorizontalYaw(deltaQ * g.downPivot.rotation)
                moveGroupToNewPivot(hostKey, Pose(nextPivotPos, nextPivotRot), skipUri = null)
            }
            InputEvent.Action.UP, InputEvent.Action.CANCEL -> {
                val g = activeGroupShieldGesture ?: return
                if (g.hostKey != hostKey || g.uriStr != uriStr) return
                activeGroupShieldGesture = null
                if (g.exceededSlop) {
                    playWindowReleaseSound(entry.entity)
                }
                val elapsed = SystemClock.uptimeMillis() - g.downUptimeMs
                if (xrEv.action == InputEvent.Action.UP && !g.exceededSlop && elapsed <= GROUP_TAP_MAX_MS) {
                    finishGroupPlacementMode(hostKey, showToast = true)
                }
            }
            else -> {}
        }
    }

    fun onGroupPlacementSurfaceTouch(uriStr: String, viewW: Int, viewH: Int, ev: MotionEvent): Boolean {
        val entry = panels[uriStr] ?: return false
        val hostKey = entry.spec.hostKey
        if (!groupPlacements.containsKey(hostKey)) return false
        val tapSlopPx = 20f * (launcherRef?.get()?.resources?.displayMetrics?.density ?: 1f)
        when (ev.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                activeGroupSurfaceGesture = GroupSurfaceGesture(
                    hostKey = hostKey,
                    uriStr = uriStr,
                    downUptimeMs = SystemClock.uptimeMillis(),
                    downX = ev.x,
                    downY = ev.y,
                    exceededSlop = false,
                )
            }
            MotionEvent.ACTION_MOVE -> {
                val g = activeGroupSurfaceGesture ?: return true
                if (g.hostKey != hostKey || g.uriStr != uriStr) return true
                val dx = ev.x - g.downX
                val dy = ev.y - g.downY
                if (dx * dx + dy * dy > tapSlopPx * tapSlopPx) {
                    g.exceededSlop = true
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                val g = activeGroupSurfaceGesture ?: return true
                if (g.hostKey != hostKey || g.uriStr != uriStr) return true
                activeGroupSurfaceGesture = null
                val elapsed = SystemClock.uptimeMillis() - g.downUptimeMs
                if (ev.actionMasked == MotionEvent.ACTION_UP &&
                    !g.exceededSlop &&
                    elapsed <= GROUP_TAP_MAX_MS &&
                    activeGroupShieldGesture == null
                ) {
                    finishGroupPlacementMode(hostKey, showToast = true)
                }
            }
        }
        return true
    }

    private fun captureFreshViewerReferencePose(session: Session): Pose {
        queryHeadYawPoseInActivitySpace(session)?.let { return it }
        val mpu = activitySpaceMetersPerUnit(session)
        val ref = lastRecommendedPose?.takeIf { isFinitePose(it) }
            ?: workspaceAnchorPose?.takeIf { isFinitePose(it) }
            ?: runCatching { activeLauncherPanelEntity(session).getPose(Space.ACTIVITY) }
                .getOrNull()?.takeIf { isFinitePose(it) }
        if (ref != null) {
            val yaw = extractHorizontalYaw(ref.rotation)
            val dist = DEFAULT_VIEW_DISTANCE_M / mpu
            val eyePos = ref.translation - (yaw * Vector3(0f, 0f, -dist))
            return Pose(eyePos, yaw)
        }
        return Pose.Identity
    }

    private fun resolveWorkspaceViewerRefPose(session: Session, forceRefresh: Boolean = false): Pose {
        if (forceRefresh || workspaceViewerRefPose == null) {
            workspaceViewerRefPose = captureFreshViewerReferencePose(session)
        }
        return workspaceViewerRefPose!!
    }

    // ---- Per-host Spatial Preset Capture, Autosave, & Apply ----

    fun captureHostSpatialPoses(
        hostKey: String,
        centerOnGroup: Boolean = false,
    ): Pair<List<SavedSpatialPanelPose>, Float>? {
        val session = xrSession ?: return null
        val hostEntries = panels.values.filter { it.spec.hostKey == hostKey && it.spec.type == "monitor" }
        if (hostEntries.isEmpty()) return null
        val mpu = activitySpaceMetersPerUnit(session)
        val baseViewerRef = if (centerOnGroup) {
            val eyePos = resolveViewerEyePositionInActivitySpace(session)
            val panelPositions = hostEntries.mapNotNull { runCatching { it.entity.getPose(Space.ACTIVITY).translation }.getOrNull() }
            val fallbackYaw = workspaceViewerRefPose?.rotation
                ?: queryHeadYawPoseInActivitySpace(session)?.rotation
                ?: Quaternion.Identity
            FullSpaceGeometry.computeGroupCenteredViewerRef(eyePos, panelPositions, fallbackYaw)
        } else {
            resolveWorkspaceViewerRefPose(session, forceRefresh = false)
        }

        val saved = ArrayList<SavedSpatialPanelPose>(hostEntries.size)
        for (e in hostEntries.sortedBy { it.spec.id }) {
            val p = try { e.entity.getPose(Space.ACTIVITY) } catch (_: Throwable) { continue }
            val sz = try { e.entity.size } catch (_: Throwable) { continue }
            val sc = try { e.entity.getScale(Space.ACTIVITY).coerceAtLeast(0.35f) } catch (_: Throwable) { e.panelScale }
            saved.add(
                FullSpaceGeometry.encodeSpatialPoseFromActivitySpace(
                    monitorId = e.spec.id,
                    panelPose = p,
                    panelSizeMeters = sz,
                    panelScale = sc,
                    refPose = baseViewerRef,
                    metersPerUnit = mpu,
                )
            )
        }
        return if (saved.isNotEmpty()) saved to 0f else null
    }

    fun captureHostSpatialLayoutPreset(
        hostKey: String,
        isAutosave: Boolean = true,
        centerOnGroup: Boolean = true,
    ): SpatialLayoutPreset? {
        val (poses, yawOff) = captureHostSpatialPoses(hostKey, centerOnGroup = centerOnGroup) ?: return null
        return SpatialLayoutPreset(
            layoutId = if (isAutosave) HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID else "",
            name = "",
            isAutosave = isAutosave,
            panels = poses,
            updatedAtMs = System.currentTimeMillis(),
            groupYawOffsetDeg = yawOff,
            viewerRelative = true,
            poseVersion = HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2,
        )
    }

    fun persistHostSpatialAutosave(hostKey: String) {
        val act = launcherRef?.get() ?: return
        if (!isFullSpaceActive || hostKey.isEmpty()) return
        val appPresetId = activeAppPresetIdByHost[hostKey]
        val appSlotMap = activeAppSlotKeysByHost[hostKey]
        if (!appPresetId.isNullOrEmpty() && !appSlotMap.isNullOrEmpty()) {
            val appPoses = captureHostAppSpatialPoses(hostKey, appSlotMap, centerOnGroup = false)
            if (!appPoses.isNullOrEmpty()) {
                HostAppPresetStore.saveSpatialLayout(
                    context = act,
                    hostKey = hostKey,
                    presetId = appPresetId,
                    asAutosave = true,
                    panels = appPoses,
                    viewerRelative = true,
                    poseVersion = HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2,
                )
            }
        }
        val captured = captureHostSpatialPoses(hostKey, centerOnGroup = false) ?: return
        val (poses, yawOff) = captured
        val topo = panels.values.firstOrNull { it.spec.hostKey == hostKey && it.currentTopology.isNotEmpty() }
            ?.currentTopology
            ?: act.getKnownMonitorsByHost()[hostKey].orEmpty()
        val arOnly = act.currentDisplayStateForHost(hostKey)?.arOnlyMode ?: false
        val configId = HostDisplayProfileStore.resolveActiveConfigId(
            context = act,
            hostKey = hostKey,
            arOnlyMode = arOnly,
            monitors = topo,
            preferredConfigId = activeConfigIdByHost[hostKey],
        )
        HostDisplayProfileStore.saveSpatialLayoutPreset(
            context = act,
            hostKey = hostKey,
            configId = configId,
            asAutosave = true,
            panels = poses,
            groupYawOffsetDeg = yawOff,
            viewerRelative = true,
            poseVersion = HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2,
        )
    }

    fun persistAllHostsSpatialAutosave() {
        val hosts = panels.values.map { it.spec.hostKey }.distinct()
        for (h in hosts) {
            persistHostSpatialAutosave(h)
        }
    }

    fun saveManualSpatialPresetForHost(
        hostKey: String,
        configId: String,
        customName: String = "",
        overwriteLayoutId: String? = null,
    ): SpatialLayoutPreset? {
        val act = launcherRef?.get() ?: return null
        if (!isFullSpaceActive || hostKey.isEmpty()) return null
        val captured = captureHostSpatialPoses(hostKey, centerOnGroup = true) ?: return null
        val (poses, yawOff) = captured
        return HostDisplayProfileStore.saveSpatialLayoutPreset(
            context = act,
            hostKey = hostKey,
            configId = configId,
            asAutosave = false,
            customName = customName,
            panels = poses,
            groupYawOffsetDeg = yawOff,
            overwriteLayoutId = overwriteLayoutId,
            viewerRelative = true,
            poseVersion = HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2,
        )
    }

    private fun applySavedSpatialPosesToHost(
        hostEntries: List<PanelEntry>,
        layout: SpatialLayoutPreset,
        pivotPose: Pose,
        density: Float,
    ): Set<String> {
        val session = xrSession ?: return emptySet()
        val mpu = activitySpaceMetersPerUnit(session)
        val matched = FullSpaceGeometry.matchPanelEntriesToSavedPoses(
            panelIds = hostEntries.map { it.spec.id },
            savedPoses = layout.panels,
        )
        val nowMs = SystemClock.uptimeMillis()
        val applied = HashSet<String>()
        for (e in hostEntries) {
            val sp = matched[e.spec.id] ?: continue
            val (targetPose, targetScale) = FullSpaceGeometry.resolveSpatialPoseInActivitySpace(
                sp = sp,
                poseVersion = layout.poseVersion,
                refPose = pivotPose,
                metersPerUnit = mpu,
                legacyRefScale = CANONICAL_PANEL_SCALE,
            )
            val wm = sp.widthMeters.coerceIn(MIN_PANEL_M_W, MAX_PANEL_M_W)
            val hm = sp.heightMeters.coerceIn(MIN_PANEL_M_H, MAX_PANEL_M_H)
            e.panelScale = targetScale
            e.hasCustomPose = true
            e.presetRestoredSizeAtUptimeMs = nowMs
            e.streamSession.suppressAspectAdaptUntilMs = maxOf(e.streamSession.suppressAspectAdaptUntilMs, nowMs + 3000L)
            savedCustomLayouts.remove(e.spec.uriStr)
            try {
                e.entity.size = FloatSize2d(wm, hm)
                e.entity.setScale(targetScale, Space.ACTIVITY)
                e.entity.setPose(targetPose, Space.ACTIVITY)
                syncPanelCornerRadius(e.entity, density, targetScale, e.streamSession)
                syncReformBounds(e.movable, e.resizable, wm, hm)
                if (launcherRef?.get()?.let { isEffectivelyAspectLocked(it, e.spec) } == true) {
                    syncResizableLockedScaleBounds(e.resizable, wm, hm, targetScale)
                }
                e.chrome.updateForParentSize(wm, hm, targetScale, workspaceScale)
                applied.add(e.spec.uriStr)
            } catch (_: Throwable) {
            }
        }
        return applied
    }

    private val activeAppPresetIdByHost = ConcurrentHashMap<String, String>()
    private val activeAppSlotKeysByHost = ConcurrentHashMap<String, Map<String, String>>()

    fun captureFullSpaceTabWorkspace(hostKey: String, mode: String) {
        if (!isFullSpaceActive || hostKey.isEmpty() || (mode != "monitors" && mode != "apps")) return
        val wantType = if (mode == "apps") "window" else "monitor"
        val items = ArrayList<FullSpaceTabPanelSnapshot>()
        for (e in panels.values) {
            if (e.spec.hostKey != hostKey || e.spec.type != wantType) continue
            val pose = runCatching { e.entity.getPose(Space.ACTIVITY) }.getOrNull() ?: continue
            val sz = runCatching { e.entity.size }.getOrNull() ?: continue
            val sc = runCatching { e.entity.getScale(Space.ACTIVITY).coerceIn(MIN_LOCKED_PANEL_SCALE, MAX_LOCKED_PANEL_SCALE) }
                .getOrDefault(e.panelScale)
            items.add(
                FullSpaceTabPanelSnapshot(
                    type = e.spec.type,
                    id = e.spec.id,
                    pose = pose,
                    sizeMeters = sz,
                    scale = sc,
                )
            )
        }
        savedTabFullSpaceWorkspaces["$hostKey|$mode"] = FullSpaceTabWorkspaceSnapshot(items)
        Log.i(TAG, "Captured Full Space tab workspace $hostKey|$mode: ${items.size} panel(s)")
    }

    fun hasSavedTabWorkspace(hostKey: String, mode: String): Boolean {
        if (hostKey.isEmpty()) return false
        return savedTabFullSpaceWorkspaces.containsKey("$hostKey|$mode")
    }

    fun restoreFullSpaceTabWorkspace(
        hostKey: String,
        mode: String,
        host: DiscoveredHost,
        ip: String,
        token: String,
        sources: SourcesResult,
        fps: Int,
        bitrateMbps: Int,
        codec: String,
    ): Int {
        // Strictly Full Space ONLY — never auto-open panels in Home Space.
        if (!isFullSpaceActive || hostKey.isEmpty() || (mode != "monitors" && mode != "apps")) return 0
        val snap = savedTabFullSpaceWorkspaces["$hostKey|$mode"] ?: return 0
        if (snap.panels.isEmpty()) return 0
        val act = launcherRef?.get() ?: return 0
        val density = act.resources.displayMetrics.density
        val topoJson = if (sources.monitors.isNotEmpty()) encodeMonitorsTopologyJson(sources.monitors) else null
        val monsById = sources.monitors.associateBy { it.id }
        val winsById = sources.windows.associateBy { it.id }
        val nowMs = SystemClock.uptimeMillis()
        var restored = 0

        for (item in snap.panels) {
            val spec: FullSpaceStreamSpec = if (mode == "monitors") {
                val mon = monsById[item.id] ?: continue
                val uri = StreamWindowRegistry.buildUri(hostKey, "monitor", mon.id)
                FullSpaceStreamSpec(
                    uriStr = uri.toString(),
                    hostKey = hostKey,
                    ip = ip,
                    hostId = host.hostId,
                    hostName = host.name,
                    isUsbWired = host.isUsbWired || ip == "127.0.0.1",
                    port = host.port,
                    token = token,
                    type = "monitor",
                    id = mon.id,
                    label = "Monitor ${mon.id}: ${mon.name}",
                    fps = fps,
                    bitrate = bitrateMbps * 1_000_000,
                    codec = codec,
                    srcWidth = mon.width,
                    srcHeight = mon.height,
                    isPrimary = mon.isPrimary,
                    showPlacementOverlay = false,
                    overlayMonitorsJson = topoJson,
                )
            } else {
                val win = winsById[item.id] ?: continue
                val (winW, winH) = act.normalizeAppWindowSrcDims(win.width, win.height)
                val uri = StreamWindowRegistry.buildUri(hostKey, "window", win.id)
                FullSpaceStreamSpec(
                    uriStr = uri.toString(),
                    hostKey = hostKey,
                    ip = ip,
                    hostId = host.hostId,
                    hostName = host.name,
                    isUsbWired = host.isUsbWired || ip == "127.0.0.1",
                    port = host.port,
                    token = token,
                    type = "window",
                    id = win.id,
                    label = win.title,
                    fps = fps,
                    bitrate = bitrateMbps * 1_000_000,
                    codec = codec,
                    srcWidth = winW,
                    srcHeight = winH,
                    isPrimary = false,
                    showPlacementOverlay = false,
                    overlayMonitorsJson = null,
                    isResizable = win.resizable,
                )
            }

            if (!panels.containsKey(spec.uriStr)) {
                openStreamPanel(spec = spec, hostTopology = sources.monitors, deferLayout = true)
            }
            val e = panels[spec.uriStr] ?: continue
            val wm = item.sizeMeters.width.coerceIn(MIN_PANEL_M_W, MAX_PANEL_M_W)
            val hm = item.sizeMeters.height.coerceIn(MIN_PANEL_M_H, MAX_PANEL_M_H)
            val targetScale = item.scale.coerceIn(MIN_LOCKED_PANEL_SCALE, MAX_LOCKED_PANEL_SCALE)
            e.panelScale = targetScale
            e.hasCustomPose = true
            e.presetRestoredSizeAtUptimeMs = nowMs
            e.streamSession.suppressAspectAdaptUntilMs = maxOf(e.streamSession.suppressAspectAdaptUntilMs, nowMs + 3000L)
            savedCustomLayouts.remove(e.spec.uriStr)
            try {
                e.entity.size = FloatSize2d(wm, hm)
                e.entity.setScale(targetScale, Space.ACTIVITY)
                e.entity.setPose(item.pose, Space.ACTIVITY)
                syncPanelCornerRadius(e.entity, density, targetScale, e.streamSession)
                syncReformBounds(e.movable, e.resizable, wm, hm)
                if (isEffectivelyAspectLocked(act, e.spec)) {
                    syncResizableLockedScaleBounds(e.resizable, wm, hm, targetScale)
                }
                e.chrome.updateForParentSize(wm, hm, targetScale, workspaceScale)
                restored++
            } catch (_: Throwable) {
            }
        }
        Log.i(TAG, "Restored Full Space tab workspace $hostKey|$mode: $restored/${snap.panels.size} panel(s)")
        return restored
    }

    fun captureHostAppSpatialPoses(
        hostKey: String,
        slotKeyByWindowId: Map<String, String>,
        centerOnGroup: Boolean = false,
    ): List<SavedSpatialPanelPose>? {
        val session = xrSession ?: return null
        if (slotKeyByWindowId.isEmpty()) return null
        val hostEntries = panels.values.filter {
            it.spec.hostKey == hostKey && it.spec.type == "window" && slotKeyByWindowId.containsKey(it.spec.id)
        }
        if (hostEntries.isEmpty()) return null
        val mpu = activitySpaceMetersPerUnit(session)
        val viewerRef = if (centerOnGroup) {
            val eyePos = resolveViewerEyePositionInActivitySpace(session)
            val panelPositions = hostEntries.mapNotNull { runCatching { it.entity.getPose(Space.ACTIVITY).translation }.getOrNull() }
            val fallbackYaw = workspaceViewerRefPose?.rotation
                ?: queryHeadYawPoseInActivitySpace(session)?.rotation
                ?: Quaternion.Identity
            FullSpaceGeometry.computeGroupCenteredViewerRef(eyePos, panelPositions, fallbackYaw)
        } else {
            resolveWorkspaceViewerRefPose(session, forceRefresh = false)
        }
        val saved = ArrayList<SavedSpatialPanelPose>(hostEntries.size)
        for (e in hostEntries.sortedBy { slotKeyByWindowId[it.spec.id].orEmpty() }) {
            val slotKey = slotKeyByWindowId[e.spec.id] ?: continue
            val p = try { e.entity.getPose(Space.ACTIVITY) } catch (_: Throwable) { continue }
            val sz = try { e.entity.size } catch (_: Throwable) { continue }
            val sc = try { e.entity.getScale(Space.ACTIVITY).coerceAtLeast(0.35f) } catch (_: Throwable) { e.panelScale }
            saved.add(
                FullSpaceGeometry.encodeSpatialPoseFromActivitySpace(
                    monitorId = slotKey,
                    panelPose = p,
                    panelSizeMeters = sz,
                    panelScale = sc,
                    refPose = viewerRef,
                    metersPerUnit = mpu,
                )
            )
        }
        return saved.ifEmpty { null }
    }

    fun saveManualAppSpatialPresetForHost(
        hostKey: String,
        preset: HostAppConfigPreset,
        sources: SourcesResult?,
        customName: String = "",
        overwriteLayoutId: String? = null,
    ): SpatialLayoutPreset? {
        val act = launcherRef?.get() ?: return null
        if (!isFullSpaceActive || hostKey.isEmpty()) return null
        val openWinIds = panels.values.filter { it.spec.hostKey == hostKey && it.spec.type == "window" }
            .map { it.spec.id }.toSet()
        val liveSlotMap = HashMap<String, String>()
        activeAppSlotKeysByHost[hostKey]?.let { prev ->
            for ((wid, sk) in prev) {
                if (wid in openWinIds && preset.apps.any { it.slotKey == sk }) {
                    liveSlotMap[wid] = sk
                }
            }
        }
        val matched = HostAppPresetStore.matchWindowsToPresetSlots(preset.apps, sources, openWinIds)
        for ((sk, win) in matched) {
            if (win.id in openWinIds && !liveSlotMap.containsKey(win.id)) {
                liveSlotMap[win.id] = sk
            }
        }
        val poses = captureHostAppSpatialPoses(hostKey, liveSlotMap, centerOnGroup = true) ?: return null
        activeAppPresetIdByHost[hostKey] = preset.presetId
        activeAppSlotKeysByHost[hostKey] = liveSlotMap
        return HostAppPresetStore.saveSpatialLayout(
            context = act,
            hostKey = hostKey,
            presetId = preset.presetId,
            asAutosave = false,
            panels = poses,
            customName = customName,
            overwriteLayoutId = overwriteLayoutId,
            viewerRelative = true,
            poseVersion = HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2,
        )
    }

    private fun applySavedSpatialPosesToAppHost(
        hostEntries: List<PanelEntry>,
        slotKeyByWindowId: Map<String, String>,
        layout: SpatialLayoutPreset,
        pivotPose: Pose,
        density: Float,
    ): Set<String> {
        val session = xrSession ?: return emptySet()
        val mpu = activitySpaceMetersPerUnit(session)
        val bySlot = layout.panels.associateBy { it.monitorId }
        val nowMs = SystemClock.uptimeMillis()
        val applied = HashSet<String>()
        for (e in hostEntries) {
            val slotKey = slotKeyByWindowId[e.spec.id] ?: continue
            val sp = bySlot[slotKey] ?: continue
            val (targetPose, targetScale) = FullSpaceGeometry.resolveSpatialPoseInActivitySpace(
                sp = sp,
                poseVersion = layout.poseVersion,
                refPose = pivotPose,
                metersPerUnit = mpu,
                legacyRefScale = CANONICAL_PANEL_SCALE,
            )
            val wm = sp.widthMeters.coerceIn(MIN_PANEL_M_W, MAX_PANEL_M_W)
            val hm = sp.heightMeters.coerceIn(MIN_PANEL_M_H, MAX_PANEL_M_H)
            e.panelScale = targetScale
            e.hasCustomPose = true
            e.presetRestoredSizeAtUptimeMs = nowMs
            e.streamSession.suppressAspectAdaptUntilMs = maxOf(e.streamSession.suppressAspectAdaptUntilMs, nowMs + 3000L)
            savedCustomLayouts.remove(e.spec.uriStr)
            try {
                e.entity.size = FloatSize2d(wm, hm)
                e.entity.setScale(targetScale, Space.ACTIVITY)
                e.entity.setPose(targetPose, Space.ACTIVITY)
                syncPanelCornerRadius(e.entity, density, targetScale, e.streamSession)
                syncReformBounds(e.movable, e.resizable, wm, hm)
                if (launcherRef?.get()?.let { isEffectivelyAspectLocked(it, e.spec) } == true) {
                    syncResizableLockedScaleBounds(e.resizable, wm, hm, targetScale)
                }
                e.chrome.updateForParentSize(wm, hm, targetScale, workspaceScale)
                applied.add(e.spec.uriStr)
            } catch (_: Throwable) {
            }
        }
        return applied
    }

    fun applyAppSpatialLayoutPresetAndStartGroupMove(
        hostKey: String,
        presetId: String,
        layout: SpatialLayoutPreset?,
        specsToOpen: List<FullSpaceStreamSpec>,
        slotKeyByWindowId: Map<String, String>,
        hostTopology: List<MonitorItem>,
    ): Boolean {
        val act = launcherRef?.get() ?: return false
        val session = xrSession ?: return false
        if (!isFullSpaceActive || hostKey.isEmpty() || specsToOpen.isEmpty()) return false
        activeAppPresetIdByHost[hostKey] = presetId
        activeAppSlotKeysByHost[hostKey] = slotKeyByWindowId
        groupPlacements.remove(hostKey)?.let { prev -> disposeGroupShields(prev) }

        val mpu = activitySpaceMetersPerUnit(session)
        val liveViewerRef = captureFreshViewerReferencePose(session)
        workspaceViewerRefPose = liveViewerRef
        val anchor = computeAnchorFromViewerRef(liveViewerRef, mpu)
        workspaceAnchorPose = anchor

        val wantUris = specsToOpen.map { it.uriStr }.toSet()
        for (existing in panels.values.filter { it.spec.hostKey == hostKey && it.spec.type == "window" }) {
            if (existing.spec.uriStr !in wantUris) {
                StreamWindowRegistry.close(act, Uri.parse(existing.spec.uriStr))
            }
        }
        for (spec in specsToOpen) {
            openStreamPanel(spec = spec, hostTopology = hostTopology, deferLayout = true)
        }

        val hostEntries = panels.values.filter { it.spec.hostKey == hostKey && it.spec.uriStr in wantUris }
        if (hostEntries.isEmpty()) return false
        val density = act.resources.displayMetrics.density
        val arcPoses = computeDeterministicTidyArcPoses(hostEntries, listOf(hostKey), anchor)
        val appliedUris = if (layout != null && layout.panels.isNotEmpty()) {
            val effectiveViewerRel = layout.viewerRelative || FullSpaceGeometry.isLikelyMisflaggedViewerRelativeV1(layout)
            val refPose = if (effectiveViewerRel) {
                liveViewerRef
            } else {
                Pose(
                    anchor.translation,
                    extractHorizontalYaw(anchor.rotation) * Quaternion.fromEulerAngles(0f, layout.groupYawOffsetDeg, 0f),
                )
            }
            applySavedSpatialPosesToAppHost(hostEntries, slotKeyByWindowId, layout, refPose, density)
        } else {
            emptySet()
        }
        val occupied = ArrayList<OccupiedBox>()
        for (e in hostEntries) {
            if (e.spec.uriStr in appliedUris) {
                val p = runCatching { e.entity.getPose(Space.ACTIVITY) }.getOrNull()
                val sz = runCatching { e.entity.size }.getOrNull()
                val sc = runCatching { e.entity.getScale(Space.ACTIVITY).coerceAtLeast(0.35f) }.getOrDefault(e.panelScale)
                if (p != null && sz != null) {
                    occupied.add(OccupiedBox(p, sz.width * 0.5f * sc, sz.height * 0.5f * sc))
                }
            }
        }
        val defScale = defaultStreamPanelScale(hostKey)
        val gap = MONITOR_GAP_M / mpu
        val r = ARC_FRONT_RADIUS_M / mpu
        for (e in hostEntries) {
            if (e.spec.uriStr in appliedUris) continue
            val sz = runCatching { e.entity.size }.getOrDefault(FloatSize2d(0.75f, 0.42f))
            val basePose = arcPoses[e.spec.uriStr] ?: anchor
            val pose = if (occupied.isNotEmpty()) {
                nudgePoseClearOfExistingPanels(
                    candidate = basePose,
                    refPose = anchor,
                    radius = r,
                    candHalfW = sz.width * 0.5f * defScale,
                    candHalfH = sz.height * 0.5f * defScale,
                    gap = gap,
                    occupied = occupied,
                )
            } else {
                basePose
            }
            occupied.add(OccupiedBox(pose, sz.width * 0.5f * defScale, sz.height * 0.5f * defScale))
            e.panelScale = defScale
            try {
                e.entity.setScale(defScale, Space.ACTIVITY)
                e.entity.setPose(pose, Space.ACTIVITY)
            } catch (_: Throwable) {
            }
        }
        return startGroupPlacementMode(hostKey)
    }

    fun applySpatialLayoutPresetAndStartGroupMove(
        hostKey: String,
        configId: String,
        layout: SpatialLayoutPreset?,
        specsToOpen: List<FullSpaceStreamSpec>,
        hostTopology: List<MonitorItem>,
    ): Boolean {
        val act = launcherRef?.get() ?: return false
        val session = xrSession ?: return false
        if (!isFullSpaceActive || hostKey.isEmpty()) return false
        activeConfigIdByHost[hostKey] = configId
        groupPlacements.remove(hostKey)?.let { prev -> disposeGroupShields(prev) }

        val mpu = activitySpaceMetersPerUnit(session)
        val liveViewerRef = captureFreshViewerReferencePose(session)
        workspaceViewerRefPose = liveViewerRef
        val anchor = computeAnchorFromViewerRef(liveViewerRef, mpu)
        workspaceAnchorPose = anchor

        val wantUris = specsToOpen.map { it.uriStr }.toSet()
        for (existing in panels.values.filter { it.spec.hostKey == hostKey }) {
            if (existing.spec.uriStr !in wantUris) {
                StreamWindowRegistry.close(act, Uri.parse(existing.spec.uriStr))
            }
        }
        for (spec in specsToOpen) {
            openStreamPanel(spec = spec, hostTopology = hostTopology, deferLayout = true)
        }

        val hostEntries = panels.values.filter { it.spec.hostKey == hostKey && it.spec.uriStr in wantUris }
        if (hostEntries.isEmpty()) return false
        val density = act.resources.displayMetrics.density
        val arcPoses = computeDeterministicTidyArcPoses(hostEntries, listOf(hostKey), anchor)
        val appliedUris = if (layout != null && layout.panels.isNotEmpty()) {
            val effectiveViewerRel = layout.viewerRelative || FullSpaceGeometry.isLikelyMisflaggedViewerRelativeV1(layout)
            val refPose = if (effectiveViewerRel) {
                liveViewerRef
            } else {
                Pose(
                    anchor.translation,
                    extractHorizontalYaw(anchor.rotation) * Quaternion.fromEulerAngles(0f, layout.groupYawOffsetDeg, 0f),
                )
            }
            applySavedSpatialPosesToHost(hostEntries, layout, refPose, density)
        } else {
            emptySet()
        }
        val occupied = ArrayList<OccupiedBox>()
        for (e in hostEntries) {
            if (e.spec.uriStr in appliedUris) {
                val p = runCatching { e.entity.getPose(Space.ACTIVITY) }.getOrNull()
                val sz = runCatching { e.entity.size }.getOrNull()
                val sc = runCatching { e.entity.getScale(Space.ACTIVITY).coerceAtLeast(0.35f) }.getOrDefault(e.panelScale)
                if (p != null && sz != null) {
                    occupied.add(OccupiedBox(p, sz.width * 0.5f * sc, sz.height * 0.5f * sc))
                }
            }
        }
        val defScale = defaultStreamPanelScale(hostKey)
        val gap = MONITOR_GAP_M / mpu
        val r = ARC_FRONT_RADIUS_M / mpu
        for (e in hostEntries) {
            if (e.spec.uriStr in appliedUris) continue
            val sz = runCatching { e.entity.size }.getOrDefault(FloatSize2d(0.75f, 0.42f))
            val basePose = arcPoses[e.spec.uriStr] ?: anchor
            val pose = if (occupied.isNotEmpty()) {
                nudgePoseClearOfExistingPanels(
                    candidate = basePose,
                    refPose = anchor,
                    radius = r,
                    candHalfW = sz.width * 0.5f * defScale,
                    candHalfH = sz.height * 0.5f * defScale,
                    gap = gap,
                    occupied = occupied,
                )
            } else {
                basePose
            }
            occupied.add(OccupiedBox(pose, sz.width * 0.5f * defScale, sz.height * 0.5f * defScale))
            e.panelScale = defScale
            try {
                e.entity.setScale(defScale, Space.ACTIVITY)
                e.entity.setPose(pose, Space.ACTIVITY)
            } catch (_: Throwable) {
            }
        }
        return startGroupPlacementMode(hostKey)
    }

    fun openStreamBatchInFullSpace(
        specs: List<FullSpaceStreamSpec>,
        hostTopology: List<MonitorItem>,
    ): Boolean {
        val act = launcherRef?.get() ?: return false
        val session = xrSession ?: return false
        if (!isFullSpaceActive || specs.isEmpty()) return false
        val wasEmpty = panels.isEmpty()
        val viewerRef = resolveWorkspaceViewerRefPose(session, forceRefresh = wasEmpty)
        val mpu = activitySpaceMetersPerUnit(session)
        val anchor = if (wasEmpty) {
            computeAnchorFromViewerRef(viewerRef, mpu)
        } else {
            resolveDeskWorkspaceAnchor(session, preferLiveHeadYaw = false)
        }
        workspaceAnchorPose = anchor
        val density = act.resources.displayMetrics.density

        for (spec in specs) {
            openStreamPanel(spec = spec, hostTopology = hostTopology, deferLayout = true)
        }
        val byHost = specs.groupBy { it.hostKey }
        for ((hostKey, hSpecs) in byHost) {
            val wantUris = hSpecs.map { it.uriStr }.toSet()
            val hostEntries = panels.values.filter { it.spec.hostKey == hostKey && it.spec.uriStr in wantUris }
            if (hostEntries.isEmpty()) continue
            val openIds = hostEntries.filter { it.spec.type == "monitor" }.map { it.spec.id }
            val arOnly = act.currentDisplayStateForHost(hostKey)?.arOnlyMode
            val savedAuto = HostDisplayProfileStore.findLatestAutosaveSpatialLayout(
                context = act,
                hostKey = hostKey,
                openMonitorIds = openIds,
                arOnlyMode = arOnly,
                preferredConfigId = activeConfigIdByHost[hostKey],
            )
            val arcPoses = computeDeterministicTidyArcPoses(hostEntries, listOf(hostKey), anchor)
            val appliedUris = if (savedAuto != null && savedAuto.panels.isNotEmpty()) {
                val effectiveViewerRel = savedAuto.viewerRelative || FullSpaceGeometry.isLikelyMisflaggedViewerRelativeV1(savedAuto)
                val refPose = if (effectiveViewerRel) {
                    viewerRef
                } else {
                    Pose(
                        anchor.translation,
                        extractHorizontalYaw(anchor.rotation) * Quaternion.fromEulerAngles(0f, savedAuto.groupYawOffsetDeg, 0f),
                    )
                }
                applySavedSpatialPosesToHost(hostEntries, savedAuto, refPose, density)
            } else {
                emptySet()
            }
            val defScale = defaultStreamPanelScale(hostKey)
            for (e in hostEntries) {
                if (e.spec.uriStr in appliedUris) continue
                val pose = arcPoses[e.spec.uriStr] ?: anchor
                e.panelScale = defScale
                runCatching {
                    e.entity.setScale(defScale, Space.ACTIVITY)
                    e.entity.setPose(pose, Space.ACTIVITY)
                }
            }
        }
        if (wasEmpty && !followedTargets.containsKey(LAUNCHER_TARGET_KEY)) {
            positionLauncherForMonitors(session, hasOpenMonitors = true, keepCurrentIfClear = true)
        }
        applySceneAlphaIfNeeded(session)
        return true
    }

    private fun setupLauncherInFullSpace(session: Session) {
        val hostAct = launcherRef?.get() ?: return
        if (launcherChromeAttached) return
        try {
            val density = hostAct.resources.displayMetrics.density
            panelDepthTestDisabled = !runCatching {
                session.scene.panelClippingConfig = PanelClippingConfig(isDepthTestEnabled = true)
                true
            }.getOrDefault(false)

            val mainPanel = session.scene.mainPanelEntity
            val initSizeM = runCatching { mainPanel.size }.getOrNull()
                ?.takeIf { it.width >= 0.30f && it.height >= 0.20f }
                ?: FloatSize2d(0.535f, 0.334f)
            mainPanel.setEnabled(true)
            syncPanelCornerRadius(mainPanel, density)
            try {
                mainPanel.setScale(workspaceScale, Space.ACTIVITY)
            } catch (_: Throwable) {
            }

            val movable = MovableComponent.createSystemMovable(session, scaleInZ = false)
            val moveListener = createMoveListenerForTarget(LAUNCHER_TARGET_KEY, mainPanel)
            runCatching { movable.addMoveListener(hostAct.mainExecutor, moveListener) }
            mainPanel.addComponent(movable)
            launcherMovable = movable
            launcherMoveListener = moveListener

            var lastMainResizeMs = 0L
            val resizable = ResizableComponent.create(
                session = session,
                minimumSize = FloatSize3d(0.42f, 0.30f, 0.01f),
                maximumSize = FloatSize3d(1.30f, 0.90f, 0.01f),
                executor = hostAct.mainExecutor,
                resizeEventListener = Consumer { ev ->
                    if (ev.resizeState == ResizeEvent.ResizeState.START) {
                        setManipulationToken("resize:$LAUNCHER_TARGET_KEY", true)
                        playWindowGrabSound(mainPanel)
                        lastMainResizeMs = 0L
                        onLauncherFocused()
                    }
                    if (ev.resizeState == ResizeEvent.ResizeState.ONGOING || ev.resizeState == ResizeEvent.ResizeState.END) {
                        lastManipulationHeartbeatUptimeMs = SystemClock.uptimeMillis()
                        val nw = ev.newSize.width.coerceIn(0.42f, 1.30f)
                        val nh = ev.newSize.height.coerceIn(0.30f, 0.90f)
                        val nowMs = SystemClock.uptimeMillis()
                        if (ev.resizeState == ResizeEvent.ResizeState.END || (nowMs - lastMainResizeMs) >= MAIN_RESIZE_THROTTLE_MS) {
                            lastMainResizeMs = nowMs
                            try {
                                mainPanel.size = FloatSize2d(nw, nh)
                            } catch (_: Throwable) {
                            }
                            syncPanelCornerRadius(mainPanel, density)
                        }
                        syncReformBounds(launcherMovable, launcherResizable, nw, nh)
                        launcherChrome?.updateForParentSize(nw, nh)
                        if (ev.resizeState == ResizeEvent.ResizeState.END) {
                            setManipulationToken("resize:$LAUNCHER_TARGET_KEY", false)
                            playWindowReleaseSound(mainPanel)
                            runCatching {
                                recordUserMovedPose(
                                    LAUNCHER_TARGET_KEY,
                                    mainPanel.getPose(Space.ACTIVITY),
                                    mainPanel.getScale(Space.ACTIVITY),
                                )
                            }
                        }
                    }
                }
            )
            mainPanel.addComponent(resizable)
            launcherResizable = resizable
            syncReformBounds(movable, resizable, initSizeM.width, initSizeM.height)

            val chrome = FullSpaceWindowChrome(
                context = hostAct,
                session = session,
                parentPanel = mainPanel,
                name = "launcher",
                isLauncher = true,
                isFollowEnabled = { followedTargets.containsKey(LAUNCHER_TARGET_KEY) },
                onToggleFollowClick = { toggleFollowMode(LAUNCHER_TARGET_KEY) },
                onMinimizeClick = { hideLauncherPanel() },
                onCloseClick = { switchToHomeSpace() },
                onInfoOrSettingsClick = {
                    currentLauncher()?.let { uiAct -> uiAct.runOnUiThread { uiAct.openAppSettingsFromChrome() } }
                },
                isSpatialAudioEnabled = { isSpatialAudioEnabled(hostAct) },
                onToggleSpatialAudioClick = { setSpatialAudioEnabled(!isSpatialAudioEnabled(hostAct)) },
                onTidyUpClick = { recenterAllPanels() },
                onHomeSpaceClick = { switchToHomeSpace() },
                onMenuCloseClick = { switchToHomeSpace() },
                onPresentMenuOverlay = { view, open ->
                    currentLauncher()?.presentFullSpaceChromeMenu(view, open) ?: 0
                },
                onParentPoseDragged = { pose, finished ->
                    if (finished) {
                        recordUserMovedPose(LAUNCHER_TARGET_KEY, pose)
                    }
                },
                onChromeInteracted = { onLauncherFocused() },
                onManipulationActiveChanged = { active -> setManipulationToken("chrome:$LAUNCHER_TARGET_KEY", active) },
            )
            chrome.attach()
            launcherChrome = chrome
            launcherChromeAttached = true
            setEntityAlphaIfChanged(LAUNCHER_TARGET_KEY, mainPanel, currentSceneMotionAlpha)
            Log.i(TAG, "Attached MovableComponent + ResizableComponent + Chrome directly to mainPanelEntity (depthTestEnabled=${!panelDepthTestDisabled})")
        } catch (t: Throwable) {
            Log.w(TAG, "setupLauncherInFullSpace failed: ${t.message}")
        }
    }

    private fun applyTidyWorkspaceLayout(session: Session, respectSavedCustom: Boolean) {
        val mpu = activitySpaceMetersPerUnit(session)
        val viewerRef = resolveWorkspaceViewerRefPose(session, forceRefresh = !respectSavedCustom)
        val anchor = if (respectSavedCustom) {
            workspaceAnchorPose ?: computeAnchorFromViewerRef(viewerRef, mpu)
        } else {
            computeAnchorFromViewerRef(viewerRef, mpu)
        }
        workspaceAnchorPose = anchor
        val entries = panels.values.toList()
        if (entries.isNotEmpty()) {
            val act = launcherRef?.get()
            val density = act?.resources?.displayMetrics?.density ?: 1f
            val activeHost = act?.currentHostKey().orEmpty()
            val countByHost = entries.groupingBy { it.spec.hostKey }.eachCount()
            val hostsOrder = entries.map { it.spec.hostKey }.distinct().sortedWith(
                compareByDescending<String> { countByHost[it] ?: 0 }
                    .thenBy { if (activeHost.isNotEmpty() && it == activeHost) 0 else 1 }
                    .thenBy { it }
            )
            val arcPosesByUri = computeDeterministicTidyArcPoses(entries, hostsOrder, anchor)
            val restoredPanelUris = HashSet<String>()
            if (respectSavedCustom && act != null) {
                for (hostKey in hostsOrder) {
                    val hostEntries = entries.filter { it.spec.hostKey == hostKey }
                    val openIds = hostEntries.filter { it.spec.type == "monitor" }.map { it.spec.id }
                    val arOnly = act.currentDisplayStateForHost(hostKey)?.arOnlyMode
                    val savedAuto = HostDisplayProfileStore.findLatestAutosaveSpatialLayout(
                        context = act,
                        hostKey = hostKey,
                        openMonitorIds = openIds,
                        arOnlyMode = arOnly,
                        preferredConfigId = activeConfigIdByHost[hostKey],
                    )
                    if (savedAuto != null && savedAuto.panels.isNotEmpty()) {
                        val effectiveViewerRel = savedAuto.viewerRelative || FullSpaceGeometry.isLikelyMisflaggedViewerRelativeV1(savedAuto)
                        val refPose = if (effectiveViewerRel) {
                            viewerRef
                        } else {
                            Pose(
                                anchor.translation,
                                extractHorizontalYaw(anchor.rotation) * Quaternion.fromEulerAngles(0f, savedAuto.groupYawOffsetDeg, 0f),
                            )
                        }
                        val appliedUris = applySavedSpatialPosesToHost(hostEntries, savedAuto, refPose, density)
                        if (appliedUris.isNotEmpty()) {
                            restoredPanelUris.addAll(appliedUris)
                            Log.i(TAG, "Restored Full Space autosave for host=$hostKey (${appliedUris.size}/${hostEntries.size} panels, viewerRel=$effectiveViewerRel, poseVer=${savedAuto.poseVersion})")
                        }
                    }
                }
            }
            for (entry in entries) {
                val autoPose = arcPosesByUri[entry.spec.uriStr] ?: anchor
                entry.autoArcPose = autoPose
                if (entry.spec.uriStr in restoredPanelUris) continue
                if (followedTargets.containsKey(entry.spec.uriStr)) continue
                val saved = if (respectSavedCustom) savedCustomLayouts[entry.spec.uriStr] else null
                val targetPose: Pose
                val targetScale: Float
                if (saved != null) {
                    entry.hasCustomPose = true
                    targetPose = denormalizeFromAnchor(saved.relPoseNormalized, anchor, 1f)
                    targetScale = saved.scaleFactor.coerceIn(0.35f, 5.5f)
                } else {
                    targetPose = autoPose
                    targetScale = defaultStreamPanelScale(entry.spec.hostKey)
                }
                entry.panelScale = targetScale
                try {
                    entry.entity.setScale(targetScale, Space.ACTIVITY)
                    entry.entity.setPose(targetPose, Space.ACTIVITY)
                } catch (_: Throwable) {
                }
            }
        }
        if (!followedTargets.containsKey(LAUNCHER_TARGET_KEY)) {
            positionLauncherForMonitors(
                session = session,
                hasOpenMonitors = entries.isNotEmpty(),
                keepCurrentIfClear = respectSavedCustom,
            )
        }
        suppressAutoWindowFocusUntilUptimeMs = SystemClock.uptimeMillis() + 1100L
        updateSpatialOverlapAlpha(session)
    }

    private fun denormalizeFromAnchor(normRel: Pose, anchor: Pose, scale: Float): Pose = FullSpaceGeometry.denormalizeFromAnchor(normRel, anchor, scale)

    private fun collectOccupiedStreamBoxesOnly(): List<OccupiedBox> {
        val boxes = ArrayList<OccupiedBox>(panels.size)
        for (entry in panels.values) {
            try {
                if (!entry.entity.isEnabled()) continue
                val p = entry.entity.getPose(Space.ACTIVITY)
                val sc = entry.entity.getScale(Space.ACTIVITY).coerceAtLeast(0.35f)
                val sz = entry.entity.size
                boxes.add(OccupiedBox(p, sz.width * 0.5f * sc, sz.height * 0.5f * sc))
            } catch (_: Throwable) {
            }
        }
        return boxes
    }

    private fun positionLauncherForMonitors(
        session: Session,
        hasOpenMonitors: Boolean,
        keepCurrentIfClear: Boolean = false,
        preferLiveHeadYaw: Boolean = false,
    ) {
        try {
            val mainPanel = activeLauncherPanelEntity(session)
            val anchor = resolveDeskWorkspaceAnchor(session, preferLiveHeadYaw = preferLiveHeadYaw)
            workspaceAnchorPose = anchor
            val mpu = activitySpaceMetersPerUnit(session)
            val savedLauncher = savedLauncherCustomPoseNormalized
            val scale = resolveLauncherScale(session)
            val mpSize = try { mainPanel.size } catch (_: Throwable) { FloatSize2d(0.55f, 0.38f) }
            val occupiedStreams = if (hasOpenMonitors) collectOccupiedStreamBoxesOnly() else emptyList()
            val curPose = try { mainPanel.getPose(Space.ACTIVITY) } catch (_: Throwable) { null }
            val gap = MONITOR_GAP_M / mpu
            val deskRadius = LAUNCHER_DESK_RADIUS_M / mpu
            val canKeepCurrent = keepCurrentIfClear &&
                curPose != null &&
                isFinitePose(curPose) &&
                abs(curPose.translation.y - anchor.translation.y) <= (1.0f / mpu) &&
                run {
                    val curFwd = extractHorizontalYaw(curPose.rotation) * Vector3(0f, 0f, -1f)
                    val anchorFwd = extractHorizontalYaw(anchor.rotation) * Vector3(0f, 0f, -1f)
                    (curFwd.x * anchorFwd.x + curFwd.z * anchorFwd.z) >= 0.5f
                } &&
                !overlapsAnyBox(
                    candPose = curPose,
                    candHalfW = mpSize.width * 0.5f * scale,
                    candHalfH = mpSize.height * 0.5f * scale,
                    gap = gap,
                    occupied = occupiedStreams,
                )
            val pose = when {
                savedLauncher != null -> denormalizeFromAnchor(savedLauncher, anchor, 1f)
                canKeepCurrent -> curPose!!
                hasOpenMonitors -> FullSpaceGeometry.computeLauncherAvoidancePose(
                    anchor = anchor,
                    launcherHalfW = mpSize.width * 0.5f * scale,
                    launcherHalfH = mpSize.height * 0.5f * scale,
                    gapM = gap,
                    deskRadiusM = deskRadius,
                    occupied = occupiedStreams,
                )
                else -> anchor
            }
            mainPanel.setScale(scale, Space.ACTIVITY)
            mainPanel.setPose(pose, Space.ACTIVITY)
            syncReformBounds(launcherMovable, launcherResizable, mpSize.width, mpSize.height)
            launcherChrome?.updateForParentSize(mpSize.width, mpSize.height)
        } catch (_: Throwable) {
        }
    }

    private fun detachLauncherChrome() {
        clearManipulationTokensForTarget(LAUNCHER_TARGET_KEY)
        launcherChrome?.dispose()
        launcherChrome = null
        val targetPanel = try { xrSession?.scene?.mainPanelEntity } catch (_: Throwable) { null }
        launcherMovable?.let { m ->
            launcherMoveListener?.let { l ->
                try { m.removeMoveListener(l) } catch (_: Throwable) {}
            }
            try { targetPanel?.removeComponent(m) } catch (_: Throwable) {}
        }
        launcherMoveListener = null
        launcherMovable = null
        launcherResizable?.let { r ->
            try { targetPanel?.removeComponent(r) } catch (_: Throwable) {}
        }
        launcherResizable = null
        launcherChromeAttached = false
    }

    fun hideLauncherPanel() {
        val act = currentLauncher() ?: return
        val session = xrSession ?: return
        if (!isFullSpaceActive) return
        if (panels.isEmpty()) {
            Toast.makeText(act, "Open a monitor first, or switch back to Home Space", Toast.LENGTH_SHORT).show()
            return
        }
        try {
            activeLauncherPanelEntity(session).setEnabled(false)
            updateSpatialOverlapAlpha(session)
        } catch (_: Throwable) {
        }
    }

    fun showAndRecenterLauncherPanel() {
        val session = xrSession ?: return
        if (!isFullSpaceActive) return
        if (monitorsStashed) {
            restoreStashedMonitors(session, restoreLauncher = false)
        }
        try {
            activeManipulationTokens.clear()
            lastManipulationHeartbeatUptimeMs = 0L
            activePanelManipulationCount = 0
            currentSceneMotionAlpha = 1.0f
            runCatching { launcherChrome?.closeMenu() }
            for (entry in panels.values) {
                runCatching { entry.chrome.closeMenu() }
            }
            val mainPanel = activeLauncherPanelEntity(session)
            mainPanel.setEnabled(true)
            savedLauncherCustomPoseNormalized = null
            savedLauncherCustomScale = null
            positionLauncherForMonitors(
                session = session,
                hasOpenMonitors = panels.isNotEmpty(),
                keepCurrentIfClear = false,
                preferLiveHeadYaw = true,
            )
            updateSpatialOverlapAlpha(session)
        } catch (_: Throwable) {
        }
    }

    fun recenterAllPanels() {
        val session = xrSession ?: return
        if (!isFullSpaceActive) return
        savedCustomLayouts.clear()
        savedTabFullSpaceWorkspaces.clear()
        savedLauncherCustomPoseNormalized = null
        savedLauncherCustomScale = null
        synchronized(focusOrderKeys) { focusOrderKeys.clear() }
        disposeAllGroupShields()
        groupPlacements.clear()
        activeGroupShieldGesture = null
        activeGroupSurfaceGesture = null
        for (entry in panels.values) {
            entry.hasCustomPose = false
            setEntityAlphaIfChanged(entry.spec.uriStr, entry.entity, currentSceneMotionAlpha)
            runCatching {
                val sz = entry.entity.size
                syncReformBounds(entry.movable, entry.resizable, sz.width, sz.height)
            }
            StreamWindowRegistry.getActivity(Uri.parse(entry.spec.uriStr))?.setGroupPlacementVisualMode(false)
        }
        mainHandler.post { launcherRef?.get()?.onGroupPlacementStateChanged() }
        workspaceAnchorPose = null
        workspaceAnchorPose = resolveDeskWorkspaceAnchor(session, preferLiveHeadYaw = true)
        workspaceViewerRefPose = captureFreshViewerReferencePose(session)
        stopFollowLoop()
        followedTargets.clear()
        applyTidyWorkspaceLayout(session, respectSavedCustom = false)
        launcherInitialPlacementDone = true
        try {
            activeLauncherPanelEntity(session).setEnabled(true)
        } catch (_: Throwable) {
        }
        launcherChrome?.refreshDynamicStates()
        for (entry in panels.values) {
            entry.chrome.refreshDynamicStates()
        }
    }

    private fun toggleFollowMode(targetKey: String) {
        val act = launcherRef?.get() ?: return
        val session = xrSession ?: return
        if (!isFullSpaceActive) return
        if (followedTargets.containsKey(targetKey)) {
            followedTargets.remove(targetKey)
            if (followedTargets.isEmpty()) stopFollowLoop()
            launcherChrome?.refreshDynamicStates()
            panels[targetKey]?.chrome?.refreshDynamicStates()
            return
        }
        if (ContextCompat.checkSelfPermission(act, PERM_HEAD_TRACKING) != PackageManager.PERMISSION_GRANTED) {
            pendingFollowTargetKey = targetKey
            ActivityCompat.requestPermissions(act, arrayOf(PERM_HEAD_TRACKING), REQ_HEAD_TRACKING_FOLLOW)
            return
        }
        ensureHeadTrackingConfiguredIfPermitted(act, session)
        val entity: PanelEntity = if (targetKey == LAUNCHER_TARGET_KEY) {
            activeLauncherPanelEntity(session)
        } else {
            panels[targetKey]?.entity ?: return
        }
        val headPose = queryHeadYawPitchPoseInActivitySpace(session) ?: run {
            Toast.makeText(act, "Head tracking pose is not ready yet", Toast.LENGTH_SHORT).show()
            return
        }
        val localOffset = try {
            headPose.inverse.compose(entity.getPose(Space.ACTIVITY))
        } catch (_: Throwable) {
            Pose(Vector3(0f, 0f, -BASE_ARC_RADIUS_UNIT * workspaceScale))
        }
        followedTargets[targetKey] = FollowState(localOffset)
        startFollowLoop()
        launcherChrome?.refreshDynamicStates()
        panels[targetKey]?.chrome?.refreshDynamicStates()
    }

    private fun startFollowLoop() {
        mainHandler.removeCallbacks(followTickRunnable)
        mainHandler.postDelayed(followTickRunnable, FOLLOW_TICK_MS)
    }

    private fun stopFollowLoop() {
        mainHandler.removeCallbacks(followTickRunnable)
    }

    private fun resolveInitialPanelSizeMeters(
        session: Session,
        spec: FullSpaceStreamSpec,
        boundW: Int,
        boundH: Int,
    ): FloatSize2d {
        val ppm = resolveRuntimePixelsPerMeter(session)
        savedCustomLayouts[spec.uriStr]?.let { saved ->
            val sw = saved.sizeMeters.width.coerceIn(MIN_PANEL_M_W, MAX_PANEL_M_W)
            val sh = saved.sizeMeters.height.coerceIn(MIN_PANEL_M_H, MAX_PANEL_M_H)
            return FloatSize2d(sw, sh)
        }
        val hw = spec.homeWindowWidthPx.takeIf { it >= 480 } ?: (savedHomeBoundsByUri[spec.uriStr]?.first ?: 0)
        val hh = spec.homeWindowHeightPx.takeIf { it >= 270 } ?: (savedHomeBoundsByUri[spec.uriStr]?.second ?: 0)
        if (hw >= 480 && hh >= 270) {
            return FloatSize2d(
                (hw / ppm).coerceIn(MIN_PANEL_M_W, MAX_PANEL_M_W),
                (hh / ppm).coerceIn(MIN_PANEL_M_H, MAX_PANEL_M_H),
            )
        }
        val baseW = boundW / ppm
        val baseH = boundH / ppm
        return FloatSize2d(
            baseW.coerceIn(MIN_PANEL_M_W, MAX_PANEL_M_W),
            baseH.coerceIn(MIN_PANEL_M_H, MAX_PANEL_M_H),
        )
    }

    private fun collectOccupiedBoxes(session: Session): List<OccupiedBox> {
        val boxes = collectOccupiedStreamBoxesOnly().toMutableList()
        try {
            val mp = activeLauncherPanelEntity(session)
            if (mp.isEnabled()) {
                val p = mp.getPose(Space.ACTIVITY)
                val sc = mp.getScale(Space.ACTIVITY).coerceAtLeast(0.35f)
                val sz = mp.size
                boxes.add(OccupiedBox(p, sz.width * 0.5f * sc, sz.height * 0.5f * sc))
            }
        } catch (_: Throwable) {
        }
        return boxes
    }

    private fun overlapsAnyBox(
        candPose: Pose,
        candHalfW: Float,
        candHalfH: Float,
        gap: Float,
        occupied: List<OccupiedBox>,
    ): Boolean = FullSpaceGeometry.overlapsAnyBox(candPose, candHalfW, candHalfH, gap, occupied)

    private fun stepAlongForwardArc(
        refPose: Pose,
        radius: Float,
        dx: Float,
        dy: Float,
    ): Pose = FullSpaceGeometry.stepAlongForwardArc(refPose, radius, dx, dy)

    private fun nudgePoseClearOfExistingPanels(
        candidate: Pose,
        refPose: Pose,
        radius: Float,
        candHalfW: Float,
        candHalfH: Float,
        gap: Float,
        occupied: List<OccupiedBox>,
    ): Pose = FullSpaceGeometry.nudgePoseClearOfExistingPanels(candidate, refPose, radius, candHalfW, candHalfH, gap, occupied)

    private fun findNearestFreeArcSlot(
        baseAnchor: Pose,
        radius: Float,
        candHalfW: Float,
        candHalfH: Float,
        gap: Float,
        occupied: List<OccupiedBox>,
    ): Pose {
        val rowOffsets = floatArrayOf(0f, (candHalfH * 2f + gap), -(candHalfH * 2f + gap))
        val r = radius.coerceAtLeast(1.55f)
        for (rowY in rowOffsets) {
            val cand0 = stepAlongForwardArc(baseAnchor, r, 0f, rowY)
            if (!overlapsAnyBox(cand0, candHalfW, candHalfH, gap, occupied)) {
                return cand0
            }
            var deg = 4
            while (deg <= 64) {
                val rad = Math.toRadians(deg.toDouble()).toFloat()
                val pRight = stepAlongForwardArc(baseAnchor, r, r * rad, rowY)
                if (!overlapsAnyBox(pRight, candHalfW, candHalfH, gap, occupied)) return pRight
                val pLeft = stepAlongForwardArc(baseAnchor, r, -r * rad, rowY)
                if (!overlapsAnyBox(pLeft, candHalfW, candHalfH, gap, occupied)) return pLeft
                deg += 4
            }
        }
        return stepAlongForwardArc(baseAnchor, r, candHalfW * 2f + gap, 0f)
    }

    private fun rectEdgeGapScore(a: MonitorItem, b: MonitorItem): Float = FullSpaceGeometry.rectEdgeGapScore(a, b)

    private fun computeIncrementalNewPanelPlacement(
        session: Session,
        spec: FullSpaceStreamSpec,
        hostTopology: List<MonitorItem>,
        panelWm: Float,
        panelHm: Float,
    ): Pair<Pose, Float> {
        val anchor = workspaceAnchorPose ?: resolveBestAnchor(session).also { workspaceAnchorPose = it }
        val occupied = collectOccupiedBoxes(session)

        savedCustomLayouts[spec.uriStr]?.let { saved ->
            val sc = saved.scaleFactor.coerceIn(0.35f, 5.5f)
            val gap = MONITOR_GAP_UNIT * sc
            val cand = denormalizeFromAnchor(saved.relPoseNormalized, anchor, workspaceScale)
            val r = maxOf(BASE_ARC_RADIUS_UNIT * sc, 1.55f)
            val clearPose = nudgePoseClearOfExistingPanels(
                candidate = cand,
                refPose = anchor,
                radius = r,
                candHalfW = panelWm * 0.5f * sc,
                candHalfH = panelHm * 0.5f * sc,
                gap = gap,
                occupied = occupied,
            )
            return clearPose to sc
        }

        val sameHostEntries = panels.values.filter { it.spec.hostKey == spec.hostKey }
        if (sameHostEntries.isNotEmpty()) {
            val effectiveTopo = hostTopology.ifEmpty {
                sameHostEntries.firstOrNull { it.currentTopology.isNotEmpty() }?.currentTopology.orEmpty()
            }
            val newBox = if (spec.type == "monitor") {
                effectiveTopo.firstOrNull { it.id == spec.id }
            } else {
                null
            }
            val refEntry = if (newBox != null) {
                sameHostEntries.minByOrNull { e ->
                    val b = if (e.spec.type == "monitor") effectiveTopo.firstOrNull { it.id == e.spec.id } else null
                    if (b == null) {
                        Float.MAX_VALUE
                    } else {
                        rectEdgeGapScore(b, newBox)
                    }
                } ?: sameHostEntries.first()
            } else {
                sameHostEntries.first()
            }

            val refPose = runCatching { refEntry.entity.getPose(Space.ACTIVITY) }.getOrDefault(anchor)
            val refScale = runCatching {
                refEntry.entity.getScale(Space.ACTIVITY).takeIf { it.isFinite() && it in 0.35f..5.5f }
            }.getOrNull() ?: refEntry.panelScale
            val refSize = runCatching { refEntry.entity.size }.getOrDefault(FloatSize2d(0.75f, 0.42f))
            val gap = MONITOR_GAP_UNIT * refScale
            val r = maxOf(BASE_ARC_RADIUS_UNIT * refScale, 1.55f)
            val candHW = panelWm * 0.5f * refScale
            val candHH = panelHm * 0.5f * refScale

            val refBox = if (newBox != null && refEntry.spec.type == "monitor") {
                effectiveTopo.firstOrNull { it.id == refEntry.spec.id }
            } else {
                null
            }
            if (refBox != null && newBox != null && refBox.width > 0 && refBox.height > 0) {
                val nx = ((newBox.x + newBox.width * 0.5f) - (refBox.x + refBox.width * 0.5f)) /
                    ((refBox.width + newBox.width) * 0.5f).coerceAtLeast(1f)
                val ny = -((newBox.y + newBox.height * 0.5f) - (refBox.y + refBox.height * 0.5f)) /
                    ((refBox.height + newBox.height) * 0.5f).coerceAtLeast(1f)
                val dx = nx * ((refSize.width + panelWm) * 0.5f * refScale + gap)
                val dy = ny * ((refSize.height + panelHm) * 0.5f * refScale + gap)
                val candPose = stepAlongForwardArc(refPose, r, dx, dy)
                val clearPose = nudgePoseClearOfExistingPanels(candPose, refPose, r, candHW, candHH, gap, occupied)
                return clearPose to refScale
            }

            val freeSlot = findNearestFreeArcSlot(refPose, r, candHW, candHH, gap, occupied)
            return freeSlot to refScale
        }

        val basePose = if (panels.isEmpty()) {
            runCatching { levelPose(activeLauncherPanelEntity(session).getPose(Space.ACTIVITY)) }.getOrNull() ?: anchor
        } else {
            anchor
        }
        val sc = workspaceScale.coerceAtLeast(0.35f)
        val gap = MONITOR_GAP_UNIT * sc
        val r = maxOf(BASE_ARC_RADIUS_UNIT * sc, 1.55f)
        val freeSlot = findNearestFreeArcSlot(basePose, r, panelWm * 0.5f * sc, panelHm * 0.5f * sc, gap, occupied)
        return freeSlot to sc
    }

    fun openStreamPanel(
        spec: FullSpaceStreamSpec,
        hostTopology: List<MonitorItem> = emptyList(),
        deferLayout: Boolean = false,
    ): Boolean {
        val act = launcherRef?.get() ?: return false
        val session = xrSession ?: return false
        if (!isFullSpaceActive) return false
        if (panels.containsKey(spec.uriStr)) return true

        val resolvedTopology = hostTopology.ifEmpty {
            decodeMonitorsTopologyJson(spec.overlayMonitorsJson)
        }
        val density = act.resources.displayMetrics.density
        if (panels.isEmpty() && workspaceAnchorPose == null) {
            workspaceAnchorPose = resolveBestAnchor(session)
        }

        val (boundW, boundH) = clampPanelPixels(spec.srcWidth, spec.srcHeight)
        val initPanelSize = resolveInitialPanelSizeMeters(session, spec, boundW, boundH)
        val alignedInit = FullSpaceGeometry.clampPanelMetersPreservingAspect(
            initPanelSize.width,
            initPanelSize.height,
            boundW.toFloat() / boundH.toFloat().coerceAtLeast(1f),
            MIN_PANEL_M_W,
            MAX_PANEL_M_W,
            MIN_PANEL_M_H,
            MAX_PANEL_M_H,
        )
        val panelWm = alignedInit.width
        val panelHm = alignedInit.height

        val (initialPose, initialScale) = if (deferLayout) {
            (workspaceAnchorPose ?: resolveBestAnchor(session)) to workspaceScale
        } else {
            // Clear stale closed pose after reading preferred size above so newly opened
            // panels always appear in front of the user's live gaze and never snap back.
            savedCustomLayouts.remove(spec.uriStr)
            computeComfortableGazeCenterPlacement(
                session = session,
                panelWm = panelWm,
                panelHm = panelHm,
            )
        }

        val seq = StreamWindowRegistry.markLaunching(Uri.parse(spec.uriStr))
        var streamSessionRef: StreamPanelSession? = null
        return try {
            val streamSession = StreamPanelSession(
                hostActivity = act,
                isFullSpacePanel = true,
                params = StreamLaunchParams.fromFullSpaceSpec(spec, seq, resolvedTopology),
            )
            streamSessionRef = streamSession
            if (!streamSession.start()) {
                return false
            }

            val panelEntity = PanelEntity.create(
                session = session,
                view = streamSession.rootView,
                pixelDimensions = IntSize2d(boundW, boundH),
                name = "stream:${spec.hostKey}:${spec.type}:${spec.id}",
                pose = initialPose,
                parent = session.scene.activitySpace,
            )
            panelEntity.size = FloatSize2d(panelWm, panelHm)
            syncPanelCornerRadius(panelEntity, density, initialScale, streamSession)
            try {
                panelEntity.setScale(initialScale, Space.ACTIVITY)
            } catch (_: Throwable) {
            }

            val movable = MovableComponent.createSystemMovable(session, scaleInZ = false)
            val moveListener = createMoveListenerForTarget(spec.uriStr, panelEntity)
            runCatching { movable.addMoveListener(act.mainExecutor, moveListener) }
            panelEntity.addComponent(movable)

            val locked = isEffectivelyAspectLocked(act, spec)
            val initRatio = (boundW.toFloat() / boundH.toFloat().coerceAtLeast(1f)).coerceIn(0.15f, 8.0f)
            val (initMinSz, initMaxSz) = if (locked) {
                computeLockedScaleResizeBounds(panelWm, panelHm, initialScale)
            } else {
                FloatSize3d(MIN_PANEL_M_W, MIN_PANEL_M_H, 0.01f) to
                    FloatSize3d(MAX_PANEL_M_W, MAX_PANEL_M_H, 0.01f)
            }
            var chromeRef: FullSpaceWindowChrome? = null
            var resizableRef: ResizableComponent? = null
            var lastStreamResizeMs = 0L
            var dragStartScale = initialScale
            var dragStartW = panelWm
            var dragStartH = panelHm
            var dragStartLocked = locked
            val resizable = ResizableComponent.create(
                session = session,
                minimumSize = initMinSz,
                maximumSize = initMaxSz,
                executor = act.mainExecutor,
                resizeEventListener = Consumer { ev ->
                    if (ev.resizeState == ResizeEvent.ResizeState.START) {
                        setManipulationToken("resize:${spec.uriStr}", true)
                        playWindowGrabSound(panelEntity)
                        lastStreamResizeMs = 0L
                        dragStartScale = runCatching { panelEntity.getScale(Space.ACTIVITY) }
                            .getOrDefault(initialScale)
                            .coerceIn(MIN_LOCKED_PANEL_SCALE, MAX_LOCKED_PANEL_SCALE)
                        dragStartLocked = isEffectivelyAspectLocked(act, spec)
                        dragStartW = runCatching { panelEntity.size.width }
                            .getOrDefault(panelWm)
                            .coerceIn(MIN_PANEL_M_W, MAX_PANEL_M_W)
                        dragStartH = runCatching { panelEntity.size.height }
                            .getOrDefault(panelHm)
                            .coerceIn(MIN_PANEL_M_H, MAX_PANEL_M_H)
                        onPanelFocused(spec.uriStr)
                        streamSession.onFullSpaceUserResizeStart()
                    }
                    when (ev.resizeState) {
                        ResizeEvent.ResizeState.ONGOING -> {
                            lastManipulationHeartbeatUptimeMs = SystemClock.uptimeMillis()
                            if (dragStartLocked) {
                                return@Consumer
                            }
                            val nw = ev.newSize.width.coerceIn(MIN_PANEL_M_W, MAX_PANEL_M_W)
                            val nh = ev.newSize.height.coerceIn(MIN_PANEL_M_H, MAX_PANEL_M_H)
                            val nowMs = SystemClock.uptimeMillis()
                            if (nowMs - lastStreamResizeMs >= STREAM_RESIZE_THROTTLE_MS) {
                                lastStreamResizeMs = nowMs
                                try {
                                    panelEntity.size = FloatSize2d(nw, nh)
                                } catch (_: Throwable) {
                                }
                                syncPanelCornerRadius(panelEntity, density, streamSession = streamSession)
                            }
                            syncReformBounds(movable, resizableRef, nw, nh)
                            chromeRef?.updateForParentSize(nw, nh)
                            panels[spec.uriStr]?.let { e ->
                                FullSpaceWindowStereoHelper.syncSurfaceSize(e.stereoState, nw, nh)
                            }
                        }
                        ResizeEvent.ResizeState.END -> {
                            setManipulationToken("resize:${spec.uriStr}", false)
                            playWindowReleaseSound(panelEntity)
                            val nw = ev.newSize.width.coerceIn(MIN_PANEL_M_W, MAX_PANEL_M_W)
                            val nh = ev.newSize.height.coerceIn(MIN_PANEL_M_H, MAX_PANEL_M_H)
                            var finalW = nw
                            var finalH = nh
                            var finalScale = runCatching { panelEntity.getScale(Space.ACTIVITY) }.getOrDefault(initialScale)
                            var appliedPxW = 0
                            var appliedPxH = 0
                            var lockedAtEnd = false
                            try {
                                val aspectLockedNow = isEffectivelyAspectLocked(act, spec)
                                lockedAtEnd = aspectLockedNow
                                if (!aspectLockedNow) {
                                    val (newPxW, newPxH) = clampPanelPixels(
                                        (nw * PIXELS_PER_METER).roundToInt(),
                                        (nh * PIXELS_PER_METER).roundToInt(),
                                    )
                                    val alignedSize = FullSpaceGeometry.clampPanelMetersPreservingAspect(
                                        nw,
                                        nh,
                                        newPxW.toFloat() / newPxH.toFloat().coerceAtLeast(1f),
                                        MIN_PANEL_M_W,
                                        MAX_PANEL_M_W,
                                        MIN_PANEL_M_H,
                                        MAX_PANEL_M_H,
                                    )
                                    finalW = alignedSize.width
                                    finalH = alignedSize.height
                                    appliedPxW = newPxW
                                    appliedPxH = newPxH
                                    panelEntity.sizeInPixels = IntSize2d(newPxW, newPxH)
                                    panelEntity.size = alignedSize
                                    savedHomeBoundsByUri[spec.uriStr] = newPxW to newPxH
                                    syncResizableAspectBounds(resizableRef, false, newPxW.toFloat() / newPxH.toFloat().coerceAtLeast(1f))
                                } else {
                                    val trueRatio = resolveLockedAspectRatio(streamSession, spec)
                                    val baseAligned = FullSpaceGeometry.clampPanelMetersPreservingAspect(
                                        dragStartW,
                                        dragStartH,
                                        trueRatio,
                                        MIN_PANEL_M_W,
                                        MAX_PANEL_M_W,
                                        MIN_PANEL_M_H,
                                        MAX_PANEL_M_H,
                                    )
                                    val baseW = baseAligned.width
                                    val baseH = baseAligned.height
                                    val dragW = ev.newSize.width.coerceAtLeast(0.05f)
                                    val dragH = ev.newSize.height.coerceAtLeast(0.05f)
                                    val dragFactor = sqrt(((dragW / baseW) * (dragH / baseH)).coerceAtLeast(0.01f)).coerceIn(0.10f, 4.0f)
                                    val nextScale = (dragStartScale * dragFactor).coerceIn(MIN_LOCKED_PANEL_SCALE, MAX_LOCKED_PANEL_SCALE)
                                    finalW = baseW
                                    finalH = baseH
                                    finalScale = nextScale
                                    val rawStreamW = streamSession.codecWidth.takeIf { it > 0 } ?: spec.srcWidth.coerceAtLeast(1)
                                    val rawStreamH = streamSession.codecHeight.takeIf { it > 0 } ?: spec.srcHeight.coerceAtLeast(1)
                                    val (effStreamW, effStreamH) = streamSession.effectiveWindowDims(rawStreamW, rawStreamH)
                                    val curPx = try { panelEntity.sizeInPixels } catch (_: Throwable) { null }
                                    val drifted = curPx == null || curPx.width <= 0 || curPx.height <= 0 ||
                                        abs((curPx.width.toFloat() / curPx.height.toFloat().coerceAtLeast(1f)) - trueRatio) / trueRatio > 0.015f
                                    if (drifted) {
                                        val (fixPxW, fixPxH) = clampPanelPixels(effStreamW, effStreamH)
                                        panelEntity.sizeInPixels = IntSize2d(fixPxW, fixPxH)
                                    }
                                    panelEntity.size = FloatSize2d(baseW, baseH)
                                    panelEntity.setScale(nextScale, Space.ACTIVITY)
                                    panels[spec.uriStr]?.panelScale = nextScale
                                    syncResizableLockedScaleBounds(resizableRef, baseW, baseH, nextScale)
                                    savedHomeBoundsByUri[spec.uriStr] =
                                        (baseW * PIXELS_PER_METER).roundToInt().coerceIn(MIN_PIXEL_DIM, MAX_PIXEL_W) to
                                            (baseH * PIXELS_PER_METER).roundToInt().coerceIn(MIN_PIXEL_DIM, MAX_PIXEL_H)
                                }
                                recordUserMovedPose(
                                    spec.uriStr,
                                    panelEntity.getPose(Space.ACTIVITY),
                                    finalScale,
                                )
                            } catch (_: Throwable) {
                            }
                            syncReformBounds(movable, resizableRef, finalW, finalH)
                            syncPanelCornerRadius(panelEntity, density, finalScale, streamSession)
                            chromeRef?.updateForParentSize(finalW, finalH, finalScale, workspaceScale)
                            panels[spec.uriStr]?.let { e ->
                                FullSpaceWindowStereoHelper.syncSurfaceSize(
                                    e.stereoState, finalW, finalH,
                                    streamSession.codecWidth, streamSession.codecHeight,
                                )
                            }
                            streamSession.onFullSpaceUserResizeEnd(appliedPxW, appliedPxH, lockedAtEnd)
                            panels[spec.uriStr]?.let { e ->
                                if (imeAnchorTargetUri == spec.uriStr) {
                                    updateImeAnchorPoseFor(e)
                                }
                            }
                        }
                        else -> {}
                    }
                }
            )
            resizableRef = resizable
            panelEntity.addComponent(resizable)
            syncReformBounds(movable, resizable, panelWm, panelHm)
            resizable.isAutoHideContentWhileResizingEnabled = false
            resizable.isFixedAspectRatioEnabled = locked
            if (locked) {
                syncResizableLockedScaleBounds(resizable, panelWm, panelHm, initialScale)
            } else {
                syncResizableAspectBounds(resizable, false, initRatio)
            }

            val closePanelAction: () -> Unit = {
                if (spec.type == "window") {
                    StreamWindowRegistry.closeAndTerminateRemoteAppWindow(
                        context = act,
                        uri = Uri.parse(spec.uriStr),
                        hostKey = spec.hostKey,
                        ip = spec.ip,
                        port = spec.port,
                        token = spec.token,
                        windowId = spec.id,
                    )
                } else {
                    StreamWindowRegistry.close(act, Uri.parse(spec.uriStr))
                }
            }
            val chrome = FullSpaceWindowChrome(
                context = act,
                session = session,
                parentPanel = panelEntity,
                name = "${spec.hostKey}:${spec.id}",
                isLauncher = false,
                isAppWindow = (spec.type != "monitor"),
                isFollowEnabled = { followedTargets.containsKey(spec.uriStr) },
                onToggleFollowClick = { toggleFollowMode(spec.uriStr) },
                onMinimizeClick = {
                    StreamWindowRegistry.close(act, Uri.parse(spec.uriStr))
                },
                onCloseClick = closePanelAction,
                onInfoOrSettingsClick = {
                    streamSession.openMonitorSettingsFromChrome()
                },
                isSpatialAudioEnabled = if (spec.type == "window") {
                    { isAppWindowSpatialAudioEnabled(spec.hostKey, spec.id, act) }
                } else {
                    { isHostSpatialAudioEnabled(spec.hostKey, act) }
                },
                onToggleSpatialAudioClick = if (spec.type == "window") {
                    {
                        setAppWindowSpatialAudioEnabled(
                            spec.hostKey,
                            spec.id,
                            !isAppWindowSpatialAudioEnabled(spec.hostKey, spec.id, act),
                            act,
                        )
                    }
                } else {
                    {
                        setHostSpatialAudioEnabled(
                            spec.hostKey,
                            !isHostSpatialAudioEnabled(spec.hostKey, act),
                            act,
                        )
                    }
                },
                onTidyUpClick = { recenterAllPanels() },
                onHomeSpaceClick = { switchToHomeSpace() },
                onMenuCloseClick = closePanelAction,
                onPresentMenuOverlay = { view, open ->
                    streamSession.presentFullSpaceChromeMenu(view, open)
                },
                onParentPoseDragged = { pose, finished ->
                    val state = groupPlacements[spec.hostKey]
                    if (state != null) {
                        val localOff = state.localOffsets[spec.uriStr]
                        if (localOff != null) {
                            val rawPivot = pose.compose(localOff.inverse)
                            val leveled = Pose(rawPivot.translation, extractHorizontalYaw(rawPivot.rotation))
                            moveGroupToNewPivot(spec.hostKey, leveled, skipUri = null)
                        }
                    } else if (finished) {
                        recordUserMovedPose(spec.uriStr, pose)
                    }
                },
                onChromeInteracted = { onPanelFocused(spec.uriStr) },
                onManipulationActiveChanged = { active -> setManipulationToken("chrome:${spec.uriStr}", active) },
                getStereo3dMode = if (spec.type == "monitor" || spec.type == "window") {
                    { panels[spec.uriStr]?.stereoState?.activeMode ?: Desk2XRProtocol.STEREO_3D_NONE }
                } else {
                    null
                },
                onStereo3dMenuClick = if (spec.type == "monitor" || spec.type == "window") {
                    { toggleOrPromptWindowStereo(spec.uriStr) }
                } else {
                    null
                },
            )
            chromeRef = chrome
            chrome.attach()
            chrome.updateForParentSize(panelWm, panelHm, initialScale, workspaceScale)
            syncPanelCornerRadius(panelEntity, density, initialScale, streamSession)

            val entry = PanelEntry(
                spec = spec,
                entity = panelEntity,
                streamSession = streamSession,
                movable = movable,
                moveListener = moveListener,
                resizable = resizable,
                chrome = chrome,
                currentTopology = resolvedTopology,
                autoArcPose = initialPose,
                panelScale = initialScale,
                hasCustomPose = savedCustomLayouts.containsKey(spec.uriStr),
            )
            panels[spec.uriStr] = entry
            if (spec.type == "monitor" || spec.type == "window") {
                streamSession.onStereo3dHintChanged = { mode, confidence, flags ->
                    handleWindowStereoHint(spec.uriStr, mode, confidence, flags)
                }
                val prevDecodedCb = streamSession.onDecodedSizeChanged
                streamSession.onDecodedSizeChanged = { decW, decH ->
                    prevDecodedCb?.invoke(decW, decH)
                    panels[spec.uriStr]?.let { e ->
                        if (e.stereoState.activeMode != Desk2XRProtocol.STEREO_3D_NONE) {
                            val sz = runCatching { e.entity.size }.getOrNull()
                            FullSpaceWindowStereoHelper.syncSurfaceSize(
                                e.stereoState, sz?.width ?: 0f, sz?.height ?: 0f, decW, decH
                            )
                        }
                    }
                }
            }
            clearHostHiddenOnNewWindow(spec.hostKey)
            applySceneAlphaIfNeeded(session)
            AudioBridge.onFullSpaceRoutingChanged()
            if (spec.type == "secure") {
                bringPanelInFrontOfUser(spec.uriStr)
            }
            if (spec.type == "shell" && spec.id == "flyout") {
                mainHandler.post {
                    if (!streamSession.isDisposed) {
                        streamSession.flyoutHasGainedFocus = true
                        streamSession.markThisStreamInteracted(switchLauncherTab = false)
                    }
                }
            }
            Log.i(
                TAG,
                "Opened Full Space PanelEntity ${spec.uriStr} (${boundW}x${boundH}px, ${panelWm}x${panelHm}m, scale=$initialScale, topo=${resolvedTopology.size}, pose=${initialPose.translation})"
            )
            true
        } catch (t: Throwable) {
            Log.w(TAG, "openStreamPanel failed for ${spec.uriStr}: ${t.message}")
            runCatching { streamSessionRef?.dispose() }
            disposePanelOnly(spec.uriStr)
            false
        }
    }

    fun onEmbeddedStreamSizeOrAspectChanged(
        uriStr: String,
        rawW: Int,
        rawH: Int,
        locked: Boolean,
        snapSize: Boolean,
        resetToNative1To1: Boolean = false,
        prevRawW: Int = 0,
        prevRawH: Int = 0,
    ) {
        val entry = panels[uriStr] ?: return
        val session = xrSession
        val density = launcherRef?.get()?.resources?.displayMetrics?.density ?: 1f
        mainHandler.post {
            try {
                val effectiveLocked = launcherRef?.get()?.let { isEffectivelyAspectLocked(it, entry.spec) } ?: locked
                val curScale = runCatching { entry.entity.getScale(Space.ACTIVITY) }.getOrDefault(entry.panelScale)
                if (entry.stereoState.activeMode != Desk2XRProtocol.STEREO_3D_NONE && rawW > 0 && rawH > 0) {
                    val sz = runCatching { entry.entity.size }.getOrNull()
                    FullSpaceWindowStereoHelper.syncSurfaceSize(
                        entry.stereoState, sz?.width ?: 0f, sz?.height ?: 0f, rawW, rawH
                    )
                    return@post
                }
                entry.resizable.isFixedAspectRatioEnabled = effectiveLocked
                if (rawW > 0 && rawH > 0) {
                    val (bw, bh) = clampPanelPixels(rawW, rawH)
                    val newRatio = bw.toFloat() / bh.toFloat().coerceAtLeast(1f)
                    if (snapSize) {
                        val curSize = entry.entity.size
                        val rawNewW: Float
                        val rawNewH: Float
                        if (resetToNative1To1) {
                            val ppm = session?.let { resolveRuntimePixelsPerMeter(it) } ?: PIXELS_PER_METER
                            rawNewW = bw / ppm
                            rawNewH = bh / ppm
                        } else if (prevRawW > 0 && prevRawH > 0) {
                            val ppm = session?.let { resolveRuntimePixelsPerMeter(it) } ?: PIXELS_PER_METER
                            val (prevBw, _) = clampPanelPixels(prevRawW, prevRawH)
                            val curZoom = (curSize.width / (prevBw / ppm).coerceAtLeast(0.05f)).coerceIn(0.45f, 2.5f)
                            rawNewW = (bw / ppm) * curZoom
                            rawNewH = (bh / ppm) * curZoom
                        } else {
                            val curRatio = curSize.width / curSize.height.coerceAtLeast(0.05f)
                            if (abs(curRatio - newRatio) / newRatio <= 0.005f) {
                                rawNewW = curSize.width
                                rawNewH = curSize.height
                            } else {
                                val area = (curSize.width * curSize.height).coerceIn(0.10f, 3.2f)
                                rawNewH = sqrt(area / newRatio)
                                rawNewW = rawNewH * newRatio
                            }
                        }
                        val aligned = FullSpaceGeometry.clampPanelMetersPreservingAspect(
                            rawNewW,
                            rawNewH,
                            newRatio,
                            MIN_PANEL_M_W,
                            MAX_PANEL_M_W,
                            MIN_PANEL_M_H,
                            MAX_PANEL_M_H,
                        )
                        val newW = aligned.width
                        val newH = aligned.height
                        entry.entity.sizeInPixels = IntSize2d(bw, bh)
                        entry.entity.size = aligned
                        syncReformBounds(entry.movable, entry.resizable, newW, newH)
                        if (effectiveLocked) {
                            entry.resizable.isFixedAspectRatioEnabled = false
                            entry.resizable.isFixedAspectRatioEnabled = true
                            syncResizableLockedScaleBounds(entry.resizable, newW, newH, curScale)
                        } else {
                            syncResizableAspectBounds(entry.resizable, false, newRatio)
                        }
                        syncPanelCornerRadius(entry.entity, density, curScale, entry.streamSession)
                        entry.chrome.updateForParentSize(newW, newH, curScale, workspaceScale)
                        groupPlacements[entry.spec.hostKey]?.shieldsByUri?.get(uriStr)?.first?.let { shield ->
                            runCatching {
                                shield.size = FloatSize2d(
                                    (newW + HALO_OUTER_M * 2f).coerceAtMost(MAX_PANEL_M_W + 0.12f),
                                    (newH + HALO_OUTER_M * 2f).coerceAtMost(MAX_PANEL_M_H + 0.12f),
                                )
                            }
                        }
                    } else if (effectiveLocked) {
                        val sz = entry.entity.size
                        syncResizableLockedScaleBounds(entry.resizable, sz.width, sz.height, curScale)
                        syncPanelCornerRadius(entry.entity, density, curScale, entry.streamSession)
                        entry.chrome.updateForParentSize(sz.width, sz.height, curScale, workspaceScale)
                    } else {
                        syncResizableAspectBounds(entry.resizable, false, newRatio)
                    }
                }
            } catch (t: Throwable) {
                Log.w(TAG, "onEmbeddedStreamSizeOrAspectChanged failed for $uriStr: ${t.message}")
            }
        }
    }

    private fun applyStereoModeForPanel(uriStr: String, targetMode: Int) {
        val entry = panels[uriStr] ?: return
        val session = xrSession ?: return
        val density = launcherRef?.get()?.resources?.displayMetrics?.density ?: 1f
        val rawW = entry.streamSession.codecWidth.takeIf { it > 0 } ?: entry.spec.srcWidth
        val rawH = entry.streamSession.codecHeight.takeIf { it > 0 } ?: entry.spec.srcHeight
        FullSpaceWindowStereoHelper.applyStereoMode(
            session = session,
            parentPanel = entry.entity,
            streamSession = entry.streamSession,
            state = entry.stereoState,
            targetMode = targetMode,
            rawW = rawW,
            rawH = rawH,
            minW = MIN_PANEL_M_W,
            maxW = MAX_PANEL_M_W,
            minH = MIN_PANEL_M_H,
            maxH = MAX_PANEL_M_H,
            onPanelSizeAdjusted = { newW, newH ->
                val curScale = runCatching { entry.entity.getScale(Space.ACTIVITY) }.getOrDefault(entry.panelScale)
                syncReformBounds(entry.movable, entry.resizable, newW, newH)
                syncPanelCornerRadius(entry.entity, density, curScale, entry.streamSession)
                entry.chrome.updateForParentSize(newW, newH, curScale, workspaceScale)
            },
        )
        entry.chrome.refreshDynamicStates()
    }

    private fun toggleOrPromptWindowStereo(uriStr: String) {
        val entry = panels[uriStr] ?: return
        val session = xrSession ?: return
        val act = launcherRef?.get() ?: return
        if (!isFullSpaceActive) return
        if (entry.stereoState.activeMode != Desk2XRProtocol.STEREO_3D_NONE) {
            applyStereoModeForPanel(uriStr, Desk2XRProtocol.STEREO_3D_NONE)
            return
        }
        val initialMode = entry.stereoState.detectedMode.takeIf { it != Desk2XRProtocol.STEREO_3D_NONE }
            ?: Desk2XRProtocol.STEREO_3D_HALF_SBS
        FullSpaceWindowStereoHelper.showPromptInFrontOfPanel(
            context = act,
            session = session,
            parentPanel = entry.entity,
            panelScale = entry.panelScale,
            state = entry.stereoState,
            initialMode = initialMode,
            isAutoDetected = false,
            executor = act.mainExecutor,
            onAcceptMode = { chosen -> applyStereoModeForPanel(uriStr, chosen) },
            onDecline = {},
        )
    }

    private fun handleWindowStereoHint(uriStr: String, mode: Int, confidence: Int, flags: Int) {
        val entry = panels[uriStr] ?: return
        val session = xrSession ?: return
        val act = launcherRef?.get() ?: return
        entry.stereoState.detectedMode = mode
        if (mode == Desk2XRProtocol.STEREO_3D_NONE) {
            entry.stereoState.dismissedEpisode = false
            FullSpaceWindowStereoHelper.dismissPrompt(entry.stereoState)
            return
        }
        if (entry.stereoState.activeMode != Desk2XRProtocol.STEREO_3D_NONE) return
        if (entry.stereoState.dismissedEpisode) return
        if (entry.stereoState.promptEntity != null) return
        if (!isFullSpaceActive) return
        Log.i(TAG, "Auto-detected 3D stereo on $uriStr: mode=$mode conf=$confidence flags=0x${flags.toString(16)}")
        FullSpaceWindowStereoHelper.showPromptInFrontOfPanel(
            context = act,
            session = session,
            parentPanel = entry.entity,
            panelScale = entry.panelScale,
            state = entry.stereoState,
            initialMode = mode,
            isAutoDetected = true,
            executor = act.mainExecutor,
            onAcceptMode = { chosen -> applyStereoModeForPanel(uriStr, chosen) },
            onDecline = { entry.stereoState.dismissedEpisode = true },
        )
    }

    fun releaseAllCodecsForShutdown() {
        pcvrAppAudioMutedEndpoint?.let { ep ->
            pcvrAppAudioMutedEndpoint = null
            pushVrAppAudioMutedAsync(ep.ip, ep.port, ep.token, muted = false)
        }
        runCatching { FullSpaceVrSurfaceController.stop() }
        runCatching { FullSpaceVrSurfaceController.emergencyReleaseCodec() }
        runCatching { StreamWindowRegistry.emergencyReleaseAllCodecs() }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            runCatching { cleanupAllPanels() }
        }
    }

    fun disposePanelOnly(uriStr: String) {
        if (uriStr.isEmpty()) return
        if (imeAnchorTargetUri == uriStr) {
            hideImeAnchorPanel()
        }
        followedTargets.remove(uriStr)
        savedCustomLayouts.remove(uriStr)
        synchronized(focusOrderKeys) { focusOrderKeys.remove(uriStr) }
        if (followedTargets.isEmpty()) stopFollowLoop()
        val entry = panels.remove(uriStr) ?: return
        val gState = groupPlacements[entry.spec.hostKey]
        if (gState != null) {
            gState.localOffsets.remove(uriStr)
            gState.shieldsByUri.remove(uriStr)?.let { (shield, interactable) ->
                runCatching { shield.removeComponent(interactable) }
                runCatching { shield.parent = null }
                @Suppress("DEPRECATION")
                runCatching { shield.dispose() }
            }
            if (activeGroupShieldGesture?.uriStr == uriStr) {
                activeGroupShieldGesture = null
            }
            if (gState.localOffsets.isEmpty()) {
                groupPlacements.remove(entry.spec.hostKey)
                mainHandler.post { launcherRef?.get()?.onGroupPlacementStateChanged() }
            }
        }
        lastAppliedEntityAlpha.remove(uriStr)
        clearManipulationTokensForTarget(uriStr)
        mainHandler.post {
            try { FullSpaceWindowStereoHelper.disposeForPanel(entry.stereoState, entry.streamSession) } catch (_: Throwable) {}
            try { entry.streamSession.dispose() } catch (_: Throwable) {}
            try { entry.chrome.dispose() } catch (_: Throwable) {}
            try { entry.movable.removeMoveListener(entry.moveListener) } catch (_: Throwable) {}
            try { entry.entity.removeComponent(entry.movable) } catch (_: Throwable) {}
            try { entry.entity.removeComponent(entry.resizable) } catch (_: Throwable) {}
            try {
                entry.entity.setEnabled(false)
                entry.entity.parent = null
            } catch (_: Throwable) {}
            @Suppress("DEPRECATION")
            try { entry.entity.dispose() } catch (_: Throwable) {}
            AudioBridge.onFullSpaceRoutingChanged()
            xrSession?.let { applySceneAlphaIfNeeded(it) }
            if (panels.isEmpty() && isFullSpaceActive && !userRequestedHomeSpace && !recyclingToHomeSpace) {
                showAndRecenterLauncherPanel()
            }
        }
    }

    fun disposePanelsForHost(targetHostKey: String) {
        if (targetHostKey.isEmpty()) return
        val matchingUris = panels.entries
            .filter { (_, entry) -> entry.spec.hostKey == targetHostKey }
            .map { it.key }
        for (uriStr in matchingUris) {
            disposePanelOnly(uriStr)
        }
    }

    private fun cleanupAllPanels() {
        imeAnchorLastTargetUri = null
        hideImeAnchorPanel()
        palmGestureDetector.reset()
        palmHudController?.dispose()
        palmHudController = null
        vrStickGuideController?.dispose()
        vrStickGuideController = null
        disposeVrStatusToast()
        disposeVrTextHud()
        focusFrameAnimatingTargetUri = ""
        focusFrameController?.dispose()
        focusFrameController = null
        disposeAllGroupShields()
        val snapshot = panels.values.toList()
        panels.clear()
        for (entry in snapshot) {
            followedTargets.remove(entry.spec.uriStr)
            lastAppliedEntityAlpha.remove(entry.spec.uriStr)
            clearManipulationTokensForTarget(entry.spec.uriStr)
            try { FullSpaceWindowStereoHelper.disposeForPanel(entry.stereoState, entry.streamSession) } catch (_: Throwable) {}
            try { entry.streamSession.dispose() } catch (_: Throwable) {}
            try { entry.chrome.dispose() } catch (_: Throwable) {}
            try { entry.movable.removeMoveListener(entry.moveListener) } catch (_: Throwable) {}
            try { entry.entity.removeComponent(entry.movable) } catch (_: Throwable) {}
            try { entry.entity.removeComponent(entry.resizable) } catch (_: Throwable) {}
            try {
                entry.entity.setEnabled(false)
                entry.entity.parent = null
            } catch (_: Throwable) {}
            @Suppress("DEPRECATION")
            try { entry.entity.dispose() } catch (_: Throwable) {}
        }
        AudioBridge.onFullSpaceRoutingChanged()
        if (followedTargets.isEmpty()) stopFollowLoop()
    }

    fun configureSpatialAudioIfAvailable(
        hostKey: String,
        primaryMonitorId: String,
        builder: AudioTrack.Builder,
        targetWindowId: String = "",
        preferLauncherWhenNoMonitor: Boolean = false,
    ): Boolean {
        if (!isSpatialAudioEnabledForRoute(hostKey, targetWindowId)) return false
        val session = xrSession ?: return false
        if (!isFullSpaceActive) return false
        return try {
            if (!session.scene.spatialCapabilities.contains(SpatialCapability.SPATIAL_AUDIO)) {
                return false
            }
            val target = resolveSpatialAudioTargetEntity(
                session,
                hostKey,
                primaryMonitorId,
                targetWindowId,
                preferLauncherWhenNoMonitor
            ) ?: return false
            SpatialAudioTrackBuilder.setPointSourceParams(
                session,
                builder,
                PointSourceParams(),
                target
            )
            true
        } catch (t: Throwable) {
            Log.w(TAG, "SpatialAudioTrackBuilder failed for $hostKey: ${t.message}")
            false
        }
    }

    fun driveChromeForTest(target: String, action: String): Boolean {
        val chrome = when (target) {
            "launcher" -> launcherChrome
            "first_stream" -> panels.values
                .sortedWith(compareBy<PanelEntry> { it.spec.type != "monitor" }.thenBy { it.spec.id })
                .firstOrNull()?.chrome
            "second_stream" -> panels.values
                .sortedWith(compareBy<PanelEntry> { it.spec.type != "monitor" }.thenBy { it.spec.id })
                .getOrNull(1)?.chrome
            else -> panels[target]?.chrome
        } ?: return false
        chrome.driveForTest(action)
        return true
    }

    fun nudgeFirstPanelForTest(dx: Float, dy: Float, dz: Float): Boolean {
        val entry = panels.values
            .sortedWith(compareBy<PanelEntry> { it.spec.type != "monitor" }.thenBy { it.spec.id })
            .firstOrNull() ?: return false
        return try {
            val cur = entry.entity.getPose(Space.ACTIVITY)
            val next = Pose(cur.translation + Vector3(dx, dy, dz), cur.rotation)
            entry.entity.setPose(next, Space.ACTIVITY)
            recordUserMovedPose(entry.spec.uriStr, next, entry.entity.getScale(Space.ACTIVITY))
            true
        } catch (_: Throwable) {
            false
        }
    }

    fun overlapFirstTwoPanelsForTest(): Boolean {
        val session = xrSession ?: return false
        if (!isFullSpaceActive) return false
        val sorted = panels.values
            .sortedWith(compareBy<PanelEntry> { it.spec.type != "monitor" }.thenBy { it.spec.id })
        if (sorted.size < 2) return false
        val p0 = sorted[0]
        val p1 = sorted[1]
        val anchor = workspaceAnchorPose ?: resolveDeskWorkspaceAnchor(session, preferLiveHeadYaw = false)
        val rot = extractHorizontalYaw(anchor.rotation)
        val right = rot * Vector3(1f, 0f, 0f)
        val sc = workspaceScale.coerceAtLeast(0.35f)
        val basePos = anchor.translation
        val pos0 = basePos + Vector3(-right.x * 0.14f * sc, 0f, -right.z * 0.14f * sc)
        val pos1 = basePos + Vector3(right.x * 0.14f * sc, 0f, right.z * 0.14f * sc)
        return try {
            p0.entity.setPose(Pose(pos0, rot), Space.ACTIVITY)
            p1.entity.setPose(Pose(pos1, rot), Space.ACTIVITY)
            true
        } catch (_: Throwable) {
            false
        }
    }

    fun focusPanelByIndexForTest(index: Int): Boolean {
        if (index == -1) {
            onLauncherFocused()
            return true
        }
        val sorted = panels.values
            .sortedWith(compareBy<PanelEntry> { it.spec.type != "monitor" }.thenBy { it.spec.id })
        val entry = sorted.getOrNull(index) ?: return false
        onPanelFocused(entry.spec.uriStr)
        return true
    }

    fun runHeadTurnMotionAlphaSelfTest(): Boolean {
        val tr = HeadTurnMotionAlphaTracker(
            startDegPerSec = HEAD_TURN_START_DEG_PER_SEC,
            continueDegPerSec = HEAD_TURN_CONTINUE_DEG_PER_SEC,
            minAlpha = HEAD_TURN_MIN_ALPHA,
            omegaSmoothTauMs = HEAD_TURN_OMEGA_TAU_MS,
            onsetDelayMs = HEAD_TURN_ONSET_DELAY_MS,
            minStartAngleDeg = HEAD_TURN_MIN_START_ANGLE_DEG,
            fadeInDurationMs = HEAD_TURN_FADE_IN_MS,
            fadeOutDurationMs = HEAD_TURN_FADE_OUT_MS,
            stopConfirmMs = HEAD_TURN_STOP_CONFIRM_MS,
        )
        var t = 1000L
        var yaw = 0f
        fun yawQ(deg: Float): Quaternion = Quaternion.fromEulerAngles(0f, deg, 0f)

        // 1) Intra-window glances stay strictly 1.000:
        //    a) 45 deg/s sustained sweep
        //    b) brief 80 deg/s 100ms saccade (8 deg < 10 deg & < 140ms)
        tr.onHeadRotationSample(yawQ(yaw), t)
        var minGlanceAlpha = 1.0f
        for (i in 0 until 16) {
            t += 25L
            yaw += 1.125f // 45 deg/s
            val a = tr.onHeadRotationSample(yawQ(yaw), t)
            if (a < minGlanceAlpha) minGlanceAlpha = a
        }
        for (i in 0 until 10) {
            t += 25L
            tr.onHeadRotationSample(yawQ(yaw), t)
        }
        for (i in 0 until 4) { // 100ms saccade at 80 deg/s = 8 deg
            t += 25L
            yaw += 2.0f
            val a = tr.onHeadRotationSample(yawQ(yaw), t)
            if (a < minGlanceAlpha) minGlanceAlpha = a
        }
        val glanceOk = abs(minGlanceAlpha - 1.0f) < 1e-5f

        // Settle back to rest before sustained turn
        for (i in 0 until 16) {
            t += 25L
            tr.onHeadRotationSample(yawQ(yaw), t)
        }

        // 2) Sustained 90 deg/s turn crosses onset (140ms & >= 10 deg), fades smoothly over 550ms,
        //    continues across a +90 -> -90 deg/s reversal without resetting, and reaches 0.875
        var onsetTick = -1
        var aEarly = 1.0f
        var aFull = 1.0f
        for (i in 1..45) {
            t += 25L
            yaw += if (i <= 24) 2.25f else -2.25f // +/-90 deg/s reversal mid-fade
            val a = tr.onHeadRotationSample(yawQ(yaw), t)
            if (onsetTick < 0 && tr.isTurningActive) onsetTick = i
            if (onsetTick >= 0 && i == onsetTick + 8) aEarly = a // ~200ms post-onset
            aFull = a
        }
        val fadeInOk = onsetTick > 0 &&
            aEarly in 0.88f..0.98f &&
            abs(aFull - HEAD_TURN_MIN_ALPHA) < 0.006f

        // 3a) 1-second grace hold: after 800ms stopped, fade-out has NOT begun yet
        var aHold800 = aFull
        for (i in 0 until 32) { // 800ms stopped (< ~100ms EMA decay + 1000ms stop confirm)
            t += 25L
            aHold800 = tr.onHeadRotationSample(yawQ(yaw), t)
        }
        val holdOk = abs(aHold800 - HEAD_TURN_MIN_ALPHA) < 0.006f && tr.isTurningActive

        // 3b) Fade-out at 950ms pace after the 1000ms hold -> mid-recovery around 460ms into fade-out
        var aMid = aHold800
        for (i in 0 until 30) { // +750ms stopped (total 1550ms stopped)
            t += 25L
            aMid = tr.onHeadRotationSample(yawQ(yaw), t)
        }
        val recoverPaceOk = aMid in 0.91f..0.985f

        // 4) Resume turning mid-recovery -> bypasses 140ms onset & immediately dims darker again
        var aRes = aMid
        for (i in 0 until 8) { // allow EMA to cross 55 deg/s and fade darker
            t += 25L
            yaw += 2.25f // 90 deg/s
            aRes = tr.onHeadRotationSample(yawQ(yaw), t)
        }
        val resumeOk = aRes < aMid

        // 5) Full stop -> exact 1.000 opaque snap + verify setEntityAlphaIfChanged never skips 0.997 -> 1.000
        var aFinal = aRes
        for (i in 0 until 110) { // 2750ms stopped (covers EMA decay + 1000ms hold + 950ms fade-out)
            t += 25L
            aFinal = tr.onHeadRotationSample(yawQ(yaw), t)
        }
        val exactOpaqueCommitOk = !shouldSkipEntityAlphaUpdate(0.997f, 1.0f) &&
            shouldSkipEntityAlphaUpdate(1.0f, 1.0f)
        val finalOk = (aFinal == 1.0f) && exactOpaqueCommitOk

        val ok = glanceOk && fadeInOk && holdOk && recoverPaceOk && resumeOk && finalOk
        headTurnAlphaDiag = "ok=$ok glance=${"%.3f".format(minGlanceAlpha)} onsetTick=$onsetTick early=${"%.3f".format(aEarly)} full=${"%.3f".format(aFull)} hold800=${"%.3f".format(aHold800)} midRec=${"%.3f".format(aMid)} res=${"%.3f".format(aRes)} final=${"%.3f".format(aFinal)} exactCommit=$exactOpaqueCommitOk"
        Log.i(TAG, "runHeadTurnMotionAlphaSelfTest: $headTurnAlphaDiag")
        return ok
    }

    fun runOverlapAlphaSelfTest(): Boolean {
        val session = xrSession ?: return false
        if (!isFullSpaceActive) return false
        val sorted = panels.values
            .sortedWith(compareBy<PanelEntry> { it.spec.type != "monitor" }.thenBy { it.spec.id })
        if (sorted.size < 2) {
            overlapAlphaDiag = "err:need_2_panels(${sorted.size})"
            return false
        }
        val mainPanel = activeLauncherPanelEntity(session)
        val p0 = sorted[0]
        val p1 = sorted[1]
        val saved0 = runCatching { p0.entity.getPose(Space.ACTIVITY) }.getOrNull() ?: return false
        val saved1 = runCatching { p1.entity.getPose(Space.ACTIVITY) }.getOrNull() ?: return false
        val savedTokens = HashSet(activeManipulationTokens)
        return try {
            val viewerEye = resolveViewerEyePositionInActivitySpace(session)
            val anchor = workspaceAnchorPose ?: resolveDeskWorkspaceAnchor(session, preferLiveHeadYaw = false)
            val rot = extractHorizontalYaw(anchor.rotation)
            val right = rot * Vector3(1f, 0f, 0f)
            val fwd = normalizeVec(anchor.translation - viewerEye) ?: (rot * Vector3(0f, 0f, -1f))
            val sc = workspaceScale.coerceAtLeast(0.35f)

            // 1) Stationary overlapping panels MUST remain 1.00 / 1.00 (no static overlap dimming)
            val p0Near = anchor.translation + Vector3(-right.x * 0.14f * sc, 0f, -right.z * 0.14f * sc) - Vector3(fwd.x * 0.22f, fwd.y * 0.22f, fwd.z * 0.22f)
            val p1Far = anchor.translation + Vector3(right.x * 0.14f * sc, 0f, right.z * 0.14f * sc)
            p0.entity.setPose(Pose(p0Near, rot), Space.ACTIVITY)
            p1.entity.setPose(Pose(p1Far, rot), Space.ACTIVITY)
            activeManipulationTokens.clear()
            activePanelManipulationCount = 0
            headTurnAlphaTracker.reset()
            currentSceneMotionAlpha = 1.0f
            applySceneAlphaIfNeeded(session)
            val a0Stat = runCatching { p0.entity.getAlpha() }.getOrDefault(-1f)
            val a1Stat = runCatching { p1.entity.getAlpha() }.getOrDefault(-1f)
            val aMainStat = runCatching { mainPanel.getAlpha() }.getOrDefault(-1f)

            // 2) Active manipulation dims ALL panels (including grabbed panel and mainPanel) to 0.75
            setManipulationToken("selftest", true)
            val a0Manip = runCatching { p0.entity.getAlpha() }.getOrDefault(-1f)
            val a1Manip = runCatching { p1.entity.getAlpha() }.getOrDefault(-1f)
            val aMainManip = runCatching { mainPanel.getAlpha() }.getOrDefault(-1f)

            // 3) Release -> restore ALL panels to 1.00
            setManipulationToken("selftest", false)
            activeManipulationTokens.clear()
            activeManipulationTokens.addAll(savedTokens)
            activePanelManipulationCount = activeManipulationTokens.size
            headTurnAlphaTracker.reset()
            currentSceneMotionAlpha = if (activePanelManipulationCount > 0) MOTION_DIM_ALPHA else 1.0f
            applySceneAlphaIfNeeded(session)
            val a0Rest = runCatching { p0.entity.getAlpha() }.getOrDefault(-1f)
            val a1Rest = runCatching { p1.entity.getAlpha() }.getOrDefault(-1f)
            val aMainRest = runCatching { mainPanel.getAlpha() }.getOrDefault(-1f)

            p0.entity.setPose(saved0, Space.ACTIVITY)
            p1.entity.setPose(saved1, Space.ACTIVITY)

            val ok = abs(a0Stat - 1.0f) < 0.02f &&
                abs(a1Stat - 1.0f) < 0.02f &&
                abs(aMainStat - 1.0f) < 0.02f &&
                abs(a0Manip - MOTION_DIM_ALPHA) < 0.02f &&
                abs(a1Manip - MOTION_DIM_ALPHA) < 0.02f &&
                abs(aMainManip - MOTION_DIM_ALPHA) < 0.02f &&
                abs(a0Rest - 1.0f) < 0.02f &&
                abs(a1Rest - 1.0f) < 0.02f &&
                abs(aMainRest - 1.0f) < 0.02f
            overlapAlphaDiag = "ok=$ok stationary=${"%.2f".format(a0Stat)}/${"%.2f".format(a1Stat)}/main=${"%.2f".format(aMainStat)} manipulating=${"%.2f".format(a0Manip)}/${"%.2f".format(a1Manip)}/main=${"%.2f".format(aMainManip)} restored=${"%.2f".format(a0Rest)}/${"%.2f".format(a1Rest)}/main=${"%.2f".format(aMainRest)}"
            Log.i(TAG, "runOverlapAlphaSelfTest: $overlapAlphaDiag")
            ok
        } catch (t: Throwable) {
            activeManipulationTokens.clear()
            activeManipulationTokens.addAll(savedTokens)
            activePanelManipulationCount = activeManipulationTokens.size
            headTurnAlphaTracker.reset()
            currentSceneMotionAlpha = if (activePanelManipulationCount > 0) MOTION_DIM_ALPHA else 1.0f
            runCatching { p0.entity.setPose(saved0, Space.ACTIVITY) }
            runCatching { p1.entity.setPose(saved1, Space.ACTIVITY) }
            applySceneAlphaIfNeeded(session)
            overlapAlphaDiag = "err:${t.javaClass.simpleName}:${t.message}"
            false
        }
    }

    fun runViewerRelPresetSelfTest(): Boolean {
        val session = xrSession ?: return false
        val act = launcherRef?.get() ?: return false
        if (!isFullSpaceActive) return false
        val targetEntry = panels.values
            .filter { it.spec.type == "monitor" }
            .sortedBy { it.spec.id }
            .firstOrNull() ?: run {
            viewerRelPresetDiag = "err:no_monitor_panel"
            return false
        }
        val hostKey = targetEntry.spec.hostKey
        val hostEntries = panels.values.filter { it.spec.hostKey == hostKey && it.spec.type == "monitor" }
        val savedPoses = hostEntries.associate { it.spec.uriStr to runCatching { it.entity.getPose(Space.ACTIVITY) }.getOrNull() }
        val savedRef = workspaceViewerRefPose
        val savedAnchor = workspaceAnchorPose
        val savedScale = workspaceScale
        val savedAutoBefore = HostDisplayProfileStore.findLatestAutosaveSpatialLayout(act, hostKey, hostEntries.map { it.spec.id })
        return try {
            val baseRef = resolveWorkspaceViewerRefPose(session, forceRefresh = false)
            val mpu = activitySpaceMetersPerUnit(session)
            val distM = 1.65f / mpu
            val localPos30 = Quaternion.fromEulerAngles(0f, -30f, 0f) * Vector3(0f, 0f, -distM)
            val localRot30 = Quaternion.fromEulerAngles(0f, -30f, 0f)
            val placedPose = baseRef.compose(Pose(localPos30, localRot30))
            workspaceScale = 1.75f
            targetEntry.entity.setScale(1.75f, Space.ACTIVITY)
            targetEntry.entity.setPose(placedPose, Space.ACTIVITY)
            persistHostSpatialAutosave(hostKey)

            // Rotate viewer reference +50 deg AND change workspaceScale (1.75 -> 2.35)
            // (simulate entering Full Space facing a different wall with a different recommendedScale)
            val rotRef = Pose(baseRef.translation, extractHorizontalYaw(baseRef.rotation) * Quaternion.fromEulerAngles(0f, 50f, 0f))
            workspaceViewerRefPose = rotRef
            workspaceScale = 2.35f
            workspaceAnchorPose = computeAnchorFromViewerRef(rotRef, mpu)

            // Restore via applyTidyWorkspaceLayout(respectSavedCustom = true)
            applyTidyWorkspaceLayout(session, respectSavedCustom = true)
            val restoredPose = targetEntry.entity.getPose(Space.ACTIVITY)
            val restoredScale = runCatching { targetEntry.entity.getScale(Space.ACTIVITY) }.getOrDefault(0f)
            val expectedPose = rotRef.compose(Pose(localPos30, localRot30))
            val posErrM = (restoredPose.translation - expectedPose.translation).length
            val scaleErr = abs(restoredScale - 1.75f)
            val fRes = restoredPose.rotation * Vector3(0f, 0f, -1f)
            val fExp = expectedPose.rotation * Vector3(0f, 0f, -1f)
            val yawRes = Math.toDegrees(atan2(-fRes.x.toDouble(), -fRes.z.toDouble()))
            val yawExp = Math.toDegrees(atan2(-fExp.x.toDouble(), -fExp.z.toDouble()))
            val yawErrDeg = abs((((yawRes - yawExp) + 540.0) % 360.0) - 180.0)
            val restoredLocal = rotRef.inverse.compose(restoredPose)

            // Restore original poses, scale, and autosave
            workspaceViewerRefPose = savedRef
            workspaceAnchorPose = savedAnchor
            workspaceScale = savedScale
            for (e in hostEntries) {
                savedPoses[e.spec.uriStr]?.let { p -> runCatching { e.entity.setPose(p, Space.ACTIVITY) } }
                runCatching { e.entity.setScale(savedScale, Space.ACTIVITY) }
            }
            if (savedAutoBefore != null) {
                val arOnly = act.currentDisplayStateForHost(hostKey)?.arOnlyMode ?: false
                val cfgId = HostDisplayProfileStore.resolveActiveConfigId(act, hostKey, arOnly, targetEntry.currentTopology, activeConfigIdByHost[hostKey])
                HostDisplayProfileStore.saveSpatialLayoutPreset(
                    context = act,
                    hostKey = hostKey,
                    configId = cfgId,
                    asAutosave = true,
                    panels = savedAutoBefore.panels,
                    groupYawOffsetDeg = savedAutoBefore.groupYawOffsetDeg,
                    viewerRelative = savedAutoBefore.viewerRelative,
                    poseVersion = savedAutoBefore.poseVersion,
                )
            }
            updateSpatialOverlapAlpha(session)

            val ok = restoredLocal.translation.x > 0.35f && posErrM < 0.02f && yawErrDeg < 1.5 && scaleErr < 0.02f
            viewerRelPresetDiag = "ok=$ok id=${targetEntry.spec.id} localX=${"%.3f".format(restoredLocal.translation.x)} posErrM=${"%.4f".format(posErrM)} yawErrDeg=${"%.2f".format(yawErrDeg)} scaleErr=${"%.4f".format(scaleErr)}"
            Log.i(TAG, "runViewerRelPresetSelfTest: $viewerRelPresetDiag")
            ok
        } catch (t: Throwable) {
            workspaceViewerRefPose = savedRef
            workspaceAnchorPose = savedAnchor
            workspaceScale = savedScale
            for (e in hostEntries) {
                savedPoses[e.spec.uriStr]?.let { p -> runCatching { e.entity.setPose(p, Space.ACTIVITY) } }
            }
            viewerRelPresetDiag = "err:${t.javaClass.simpleName}:${t.message}"
            false
        }
    }

    fun runHaloProxySelfTest(): Boolean = runNativeHaloDepthSelfTest()

    fun runNativeHaloDepthSelfTest(): Boolean {
        val session = xrSession ?: return false
        if (!isFullSpaceActive) return false
        val sorted = panels.values
            .sortedWith(compareBy<PanelEntry> { it.spec.type != "monitor" }.thenBy { it.spec.id })
        if (sorted.isEmpty()) {
            lastHaloProxyDiag = "err:need_1_panel(0)"
            return false
        }
        val mainPanel = activeLauncherPanelEntity(session)
        val mainNotActivity = mainPanel !is androidx.xr.scenecore.ActivityPanelEntity
        val streamsNotActivity = sorted.all { it.entity !is androidx.xr.scenecore.ActivityPanelEntity }
        val mainReformAttached = launcherMovable != null && launcherResizable != null
        val reformSynced = sorted.all { e ->
            val sz = runCatching { e.entity.size }.getOrNull() ?: return@all false
            val mv = runCatching { e.movable.size }.getOrNull() ?: return@all false
            val rz = runCatching { e.resizable.affordanceSize }.getOrNull() ?: return@all false
            abs(mv.width - sz.width) < 0.01f && abs(mv.height - sz.height) < 0.01f &&
                abs(rz.width - sz.width) < 0.01f && abs(rz.height - sz.height) < 0.01f
        }
        val target = sorted.first()
        val chromeIconsOk = target.chrome.runInterruptCollapseSelfTest()
        target.chrome.driveForTest("collapse")

        // Verify 2-axis yaw+pitch follow extractor keeps yaw+pitch and drops roll
        val testHead = Quaternion.fromEulerAngles(0f, 35f, 0f) *
            Quaternion.fromEulerAngles(-24f, 0f, 0f) *
            Quaternion.fromEulerAngles(0f, 0f, 18f)
        val yp = extractHeadYawPitch(testHead)
        val fOrig = testHead * Vector3(0f, 0f, -1f)
        val fYp = yp * Vector3(0f, 0f, -1f)
        val followDot = dotVec(normalizeVec(fOrig) ?: Vector3(0f, 0f, -1f), normalizeVec(fYp) ?: Vector3(0f, 0f, -1f))
        val rightYp = yp * Vector3(1f, 0f, 0f)
        val followOk = followDot > 0.998f && abs(rightYp.y) < 0.005f

        val ok = !panelDepthTestDisabled && mainNotActivity && streamsNotActivity &&
            mainReformAttached && reformSynced && chromeIconsOk && followOk
        lastHaloProxyDiag = "ok=$ok depthTestEnabled=${!panelDepthTestDisabled} mainNotActivity=$mainNotActivity streamsNotActivity=$streamsNotActivity mainReform=$mainReformAttached reformSynced=$reformSynced chromeIcons=$chromeIconsOk follow=$followOk(dot=${"%.4f".format(followDot)},rollY=${"%.4f".format(rightYp.y)}) panels=${sorted.size}"
        Log.i(TAG, "runNativeHaloDepthSelfTest: $lastHaloProxyDiag")
        return ok
    }

    fun runFocusNoMoveSelfTest(): Boolean {
        val sorted = panels.values
            .sortedWith(compareBy<PanelEntry> { it.spec.type != "monitor" }.thenBy { it.spec.id })
        if (sorted.size < 2) {
            focusNoMoveDiag = "err:need_2_panels(${sorted.size})"
            return false
        }
        val p0 = sorted[0]
        val p1 = sorted[1]
        val pos0Before = p0.entity.getPose(Space.ACTIVITY).translation
        val pos1Before = p1.entity.getPose(Space.ACTIVITY).translation
        onPanelFocused(p0.spec.uriStr, notifyLauncherTab = false)
        val after0P0 = p0.entity.getPose(Space.ACTIVITY).translation
        val after0P1 = p1.entity.getPose(Space.ACTIVITY).translation
        onPanelFocused(p1.spec.uriStr, notifyLauncherTab = false)
        val after1P0 = p0.entity.getPose(Space.ACTIVITY).translation
        val after1P1 = p1.entity.getPose(Space.ACTIVITY).translation
        onPanelFocused(p0.spec.uriStr, notifyLauncherTab = false)
        val after2P0 = p0.entity.getPose(Space.ACTIVITY).translation
        val after2P1 = p1.entity.getPose(Space.ACTIVITY).translation
        val maxDrift = listOf(
            (after0P0 - pos0Before).length,
            (after0P1 - pos1Before).length,
            (after1P0 - pos0Before).length,
            (after1P1 - pos1Before).length,
            (after2P0 - pos0Before).length,
            (after2P1 - pos1Before).length,
        ).maxOrNull() ?: 0f
        val topFocus = synchronized(focusOrderKeys) { focusOrderKeys.firstOrNull().orEmpty() }
        focusNoMoveDiag = "depthTestDisabled=$panelDepthTestDisabled maxDriftM=${"%.6f".format(maxDrift)} topFocus=${topFocus.substringAfterLast('/')}"
        Log.i(TAG, "runFocusNoMoveSelfTest: $focusNoMoveDiag")
        return maxDrift < 0.0005f
    }

    fun runGroupDragAndTapLockSelfTest(): Boolean {
        val session = xrSession ?: return false
        val act = launcherRef?.get() ?: return false
        val targetHost = act.currentHostKey().ifEmpty {
            panels.values.firstOrNull()?.spec?.hostKey.orEmpty()
        }
        val hostEntries = panels.values.filter { it.spec.hostKey == targetHost }
        if (hostEntries.size < 2) {
            lastGroupMoveDiag = "err:need_2_host_panels(${hostEntries.size},host=$targetHost)"
            return false
        }
        val otherEntries = panels.values.filter { it.spec.hostKey != targetHost }
        if (!startGroupPlacementMode(targetHost)) {
            lastGroupMoveDiag = "err:start_failed"
            return false
        }
        val dragEntry = hostEntries.first()
        val beforeByUri = hostEntries.associate { it.spec.uriStr to it.entity.getPose(Space.ACTIVITY).translation }
        val otherBefore = otherEntries.associate { it.spec.uriStr to it.entity.getPose(Space.ACTIVITY).translation }
        val alphaDuring = try { dragEntry.entity.getAlpha() } catch (_: Throwable) { 1f }
        val distBefore = (beforeByUri.getValue(hostEntries[0].spec.uriStr) - beforeByUri.getValue(hostEntries[1].spec.uriStr)).length

        val rayOrigin = resolveBestPointerRayOrigin(session)
        val dragPos = beforeByUri.getValue(dragEntry.spec.uriStr)
        val dir0 = normalizeVec(dragPos - rayOrigin) ?: Vector3(0f, 0f, -1f)
        val shieldCount = groupPlacements[targetHost]?.shieldsByUri?.size ?: 0

        handleGroupShieldInputEvent(
            targetHost,
            dragEntry.spec.uriStr,
            InputEvent(
                source = InputEvent.Source.CONTROLLER,
                pointerType = InputEvent.Pointer.RIGHT,
                timestamp = SystemClock.uptimeMillis(),
                origin = rayOrigin,
                direction = dir0,
                action = InputEvent.Action.DOWN,
            ),
        )
        var maxStepJump = 0f
        var prevPos = dragPos
        var curDir = dir0
        for (step in 1..10) {
            val yawStep = Quaternion.fromEulerAngles(0f, step * 1.4f, 0f)
            val elevStep = Vector3(0f, step * 0.008f, 0f)
            curDir = normalizeVec((yawStep * dir0) + elevStep) ?: dir0
            handleGroupShieldInputEvent(
                targetHost,
                dragEntry.spec.uriStr,
                InputEvent(
                    source = InputEvent.Source.CONTROLLER,
                    pointerType = InputEvent.Pointer.RIGHT,
                    timestamp = SystemClock.uptimeMillis(),
                    origin = rayOrigin,
                    direction = curDir,
                    action = InputEvent.Action.MOVE,
                ),
            )
            val nowPos = dragEntry.entity.getPose(Space.ACTIVITY).translation
            val jump = (nowPos - prevPos).length
            if (jump > maxStepJump) maxStepJump = jump
            prevPos = nowPos
        }
        handleGroupShieldInputEvent(
            targetHost,
            dragEntry.spec.uriStr,
            InputEvent(
                source = InputEvent.Source.CONTROLLER,
                pointerType = InputEvent.Pointer.RIGHT,
                timestamp = SystemClock.uptimeMillis(),
                origin = rayOrigin,
                direction = curDir,
                action = InputEvent.Action.UP,
            ),
        )

        val afterDrag = hostEntries.associate { it.spec.uriStr to it.entity.getPose(Space.ACTIVITY).translation }
        val movedDeltas = hostEntries.map { (afterDrag.getValue(it.spec.uriStr) - beforeByUri.getValue(it.spec.uriStr)).length }
        val distAfter = (afterDrag.getValue(hostEntries[0].spec.uriStr) - afterDrag.getValue(hostEntries[1].spec.uriStr)).length
        val relDrift = abs(distAfter - distBefore)
        val otherDrift = otherEntries.maxOfOrNull {
            (it.entity.getPose(Space.ACTIVITY).translation - otherBefore.getValue(it.spec.uriStr)).length
        } ?: 0f

        // Single-tap on shield to lock
        val tapDir = normalizeVec(afterDrag.getValue(dragEntry.spec.uriStr) - rayOrigin) ?: curDir
        handleGroupShieldInputEvent(
            targetHost,
            dragEntry.spec.uriStr,
            InputEvent(
                source = InputEvent.Source.CONTROLLER,
                pointerType = InputEvent.Pointer.RIGHT,
                timestamp = SystemClock.uptimeMillis(),
                origin = rayOrigin,
                direction = tapDir,
                action = InputEvent.Action.DOWN,
            ),
        )
        handleGroupShieldInputEvent(
            targetHost,
            dragEntry.spec.uriStr,
            InputEvent(
                source = InputEvent.Source.CONTROLLER,
                pointerType = InputEvent.Pointer.RIGHT,
                timestamp = SystemClock.uptimeMillis(),
                origin = rayOrigin,
                direction = tapDir,
                action = InputEvent.Action.UP,
            ),
        )

        val locked = !isGroupPlacementActive(targetHost)
        val alphaAfter = try { dragEntry.entity.getAlpha() } catch (_: Throwable) { 0f }
        lastGroupMoveDiag = "host=${targetHost.take(6)} shields=$shieldCount alphaDuring=${"%.2f".format(alphaDuring)} alphaAfter=${"%.2f".format(alphaAfter)} moved=${movedDeltas.joinToString(",") { "%.4f".format(it) }} maxStepJump=${"%.4f".format(maxStepJump)} relDrift=${"%.4f".format(relDrift)} otherDrift=${"%.4f".format(otherDrift)} locked=$locked"
        Log.i(TAG, "runGroupDragAndTapLockSelfTest: $lastGroupMoveDiag")
        return movedDeltas.all { it > 0.15f } && maxStepJump < 0.08f && relDrift < 0.002f && otherDrift < 0.001f && locked
    }

    private fun poseToJson(p: Pose?): JSONObject? = FullSpaceGeometry.poseToJson(p)

    fun buildTestTelemetryJson(act: LauncherActivity): JSONObject {
        val session = xrSession
        val capsArr = JSONArray()
        if (session != null) {
            try {
                for (c in session.scene.spatialCapabilities) {
                    capsArr.put(c.toString())
                }
            } catch (_: Throwable) {
            }
        }
        val mainPanelJson = JSONObject().apply {
            val mp = try { session?.let { activeLauncherPanelEntity(it) } } catch (_: Throwable) { null }
            put("enabled", try { mp?.isEnabled() ?: false } catch (_: Throwable) { false })
            put("hostMainPanelEnabled", try { session?.scene?.mainPanelEntity?.isEnabled() ?: false } catch (_: Throwable) { false })
            put("isActivityPanel", try { mp is androidx.xr.scenecore.ActivityPanelEntity } catch (_: Throwable) { false })
            put("panelClass", try { mp?.javaClass?.simpleName ?: "" } catch (_: Throwable) { "" })
            put("scale", try { mp?.getScale(Space.ACTIVITY)?.toDouble() ?: 0.0 } catch (_: Throwable) { 0.0 })
            put("poseActivity", try { poseToJson(mp?.getPose(Space.ACTIVITY)) } catch (_: Throwable) { null })
            put("sizeMeters", try {
                mp?.size?.let { JSONArray().put(it.width.toDouble()).put(it.height.toDouble()) }
            } catch (_: Throwable) { null })
            put("sizePixels", try {
                mp?.sizeInPixels?.let { JSONArray().put(it.width).put(it.height) }
            } catch (_: Throwable) { null })
            put("nativeReformAttached", launcherMovable != null && launcherResizable != null)
            put("cornerRadius", try { mp?.cornerRadius?.toDouble() ?: 0.0 } catch (_: Throwable) { 0.0 })
            put("alpha", try { mp?.getAlpha()?.toDouble() ?: 1.0 } catch (_: Throwable) { 1.0 })
            put("chrome", launcherChrome?.buildTelemetryJson())
        }
        val panelsArr = JSONArray()
        for ((uri, entry) in panels.entries.sortedBy { it.value.spec.id }) {
            panelsArr.put(JSONObject().apply {
                put("uri", uri)
                put("type", entry.spec.type)
                put("id", entry.spec.id)
                put("hostKey", entry.spec.hostKey)
                put("topologySize", entry.currentTopology.size)
                put("enabled", try { entry.entity.isEnabled() } catch (_: Throwable) { false })
                put("scale", try { entry.entity.getScale(Space.ACTIVITY).toDouble() } catch (_: Throwable) { 0.0 })
                put("hasCustomPose", entry.hasCustomPose)
                put("poseActivity", try { poseToJson(entry.entity.getPose(Space.ACTIVITY)) } catch (_: Throwable) { null })
                put("sizeMeters", try {
                    entry.entity.size.let { JSONArray().put(it.width.toDouble()).put(it.height.toDouble()) }
                } catch (_: Throwable) { null })
                put("sizePixels", try {
                    entry.entity.sizeInPixels.let { JSONArray().put(it.width).put(it.height) }
                } catch (_: Throwable) { null })
                put("nativeReformAttached", true)
                put("fixedAspectRatio", try { entry.resizable.isFixedAspectRatioEnabled } catch (_: Throwable) { false })
                put("cornerRadius", try { entry.entity.cornerRadius.toDouble() } catch (_: Throwable) { 0.0 })
                put("alpha", try { entry.entity.getAlpha().toDouble() } catch (_: Throwable) { 1.0 })
                put("isActivityPanel", entry.entity is androidx.xr.scenecore.ActivityPanelEntity)
                put("panelClass", entry.entity.javaClass.simpleName)
                put("followed", followedTargets.containsKey(uri))
                put("chrome", entry.chrome.buildTelemetryJson())
            })
        }
        val actsArr = JSONArray()
        for (sa in StreamWindowRegistry.listActiveActivities()) {
            actsArr.put(sa.buildTestTelemetryJson())
        }
        val focusArr = JSONArray()
        synchronized(focusOrderKeys) {
            for (k in focusOrderKeys) focusArr.put(k)
        }
        val stageOriginJson = session?.let { poseToJson(queryStageOriginInActivitySpace(it)) }
        val headYawJson = session?.let { poseToJson(queryHeadYawPoseInActivitySpace(it)) }
        val groupArr = JSONArray()
        for (hk in groupPlacements.keys.sorted()) groupArr.put(hk)
        return JSONObject().apply {
            put("timestampMs", System.currentTimeMillis())
            put("isFullSpaceActive", isFullSpaceActive)
            put("hasXrSession", session != null)
            put("pendingFullSpaceEntryRequest", pendingFullSpaceEntryRequest)
            put("pendingFullSpaceInitialBatch", pendingFullSpaceInitialBatch)
            put("recyclingToHomeSpace", recyclingToHomeSpace)
            put("headTrackingGranted", ContextCompat.checkSelfPermission(act, PERM_HEAD_TRACKING) == PackageManager.PERMISSION_GRANTED)
            put("palmGesture", JSONObject().apply {
                put("enabled", palmGestureEnabledCached)
                put("handMode", palmHandModeCached)
                put("slots", JSONArray().apply {
                    for (slot in palmBarLayoutCached.slots) put(slot.id)
                })
                put("centerIndex", palmBarLayoutCached.centerIndex)
                put("resolvedSide", resolveSecondaryPalmHandSide(act).name)
                put("state", palmGestureDetector.state.name)
                put("barExpanded", palmGestureDetector.barExpanded)
                put("selectedOffsetK", palmGestureDetector.selectedOffsetK)
                put("palmDot", palmGestureDetector.lastPalmDot.toDouble())
                put("fovDot", palmGestureDetector.lastFovDot.toDouble())
                put("lastU", palmGestureDetector.lastU.toDouble())
                put("lastV", palmGestureDetector.lastV.toDouble())
                put("quatAgreement", palmGestureDetector.lastQuatAgreement.toDouble())
                put("lastFiredAction", palmGestureDetector.lastFiredAction?.id ?: "none")
                put("handTrackingConfigured", handTrackingConfigured)
                put(
                    "lastHandTrackingSampleAgeMs",
                    if (lastAnyHandTrackingSampleUptimeMs > 0L) {
                        SystemClock.uptimeMillis() - lastAnyHandTrackingSampleUptimeMs
                    } else {
                        -1L
                    }
                )
                put("reconfigureCount", handTrackerReconfigureCount)
                put("reconfigureReason", handTrackerReconfigureReason)
            })
            put("panelDepthTestDisabled", panelDepthTestDisabled)
            put("groupPlacementHosts", groupArr)
            put("activeNativeReformCount", activePanelManipulationCount)
            put("activePanelManipulationCount", activePanelManipulationCount)
            put("currentSceneMotionAlpha", currentSceneMotionAlpha.toDouble())
            put("spatialAudioEnabled", isSpatialAudioEnabled(act))
            put("audioBridge", AudioBridge.buildDiagnosticsJson())
            put("audioSelfTestDiag", AudioBridge.lastSelfTestDiag)
            put("lastGroupMoveDiag", lastGroupMoveDiag)
            put("focusNoMoveDiag", focusNoMoveDiag)
            put("overlapAlphaDiag", overlapAlphaDiag)
            put("headTurnAlphaDiag", headTurnAlphaDiag)
            put("headTurnActive", headTurnAlphaTracker.isTurningActive)
            put("headTurnOmegaDegPerSec", headTurnAlphaTracker.lastOmegaDegPerSec.toDouble())
            put("viewerRelPresetDiag", viewerRelPresetDiag)
            put("spatialCapabilities", capsArr)
            put("lastHaloProxyDiag", lastHaloProxyDiag)
            put("workspaceViewerRefPose", poseToJson(workspaceViewerRefPose))
            put("focusOrder", focusArr)
            put("stageOriginInActivitySpace", stageOriginJson)
            put("headYawInActivitySpace", headYawJson)
            put("lastRecommendedPose", poseToJson(lastRecommendedPose))
            put("lastRecommendedScale", lastRecommendedScale?.toDouble())
            put("workspaceAnchorPose", poseToJson(workspaceAnchorPose))
            put("workspaceScale", workspaceScale.toDouble())
            put("savedCustomLayoutsCount", savedCustomLayouts.size)
            put("mainPanel", mainPanelJson)
            put("fullSpacePanels", panelsArr)
            put("activeStreamActivities", actsArr)
        }
    }

    private fun queryStageOriginInActivitySpace(session: Session): Pose? {
        return try {
            val pose = session.scene.perceptionSpace
                .getScenePoseFromPerceptionPose(Pose.Identity)
                .transformPoseTo(Pose.Identity, session.scene.activitySpace)
            if (isFinitePose(pose)) pose else null
        } catch (t: Throwable) {
            Log.i(TAG, "queryStageOriginInActivitySpace unavailable: ${t.message}")
            null
        }
    }

    private fun resolveViewerEyePositionInActivitySpace(session: Session): Vector3 {
        queryHeadYawPoseInActivitySpace(session)?.let { return it.translation }
        val anchor = workspaceAnchorPose ?: lastRecommendedPose?.let { levelPose(it) }
        if (anchor != null) {
            val fwd = extractHorizontalYaw(anchor.rotation) * Vector3(0f, 0f, -1f)
            val dist = DEFAULT_VIEW_DISTANCE_M / activitySpaceMetersPerUnit(session)
            return anchor.translation - Vector3(fwd.x * dist, fwd.y * dist, fwd.z * dist)
        }
        return Vector3.Zero
    }

    private fun resolveDeskWorkspaceAnchor(session: Session, preferLiveHeadYaw: Boolean): Pose {
        val headYaw = queryHeadYawPoseInActivitySpace(session)
        if (headYaw != null) {
            val dist = DEFAULT_VIEW_DISTANCE_M / activitySpaceMetersPerUnit(session)
            val forward = headYaw.rotation * Vector3(0f, 0f, -dist)
            return Pose(headYaw.translation + forward, headYaw.rotation)
        }
        if (!preferLiveHeadYaw) {
            workspaceAnchorPose?.let { return it }
            lastRecommendedPose?.let { return levelPose(it) }
        }
        try {
            return levelPose(activeLauncherPanelEntity(session).getPose(Space.ACTIVITY))
        } catch (_: Throwable) {
        }
        return Pose.Identity
    }

    private fun resolveBestAnchor(session: Session): Pose =
        resolveDeskWorkspaceAnchor(session, preferLiveHeadYaw = false)

    private fun transformPerceptionPoseToActivitySpace(session: Session, percPose: Pose): Pose? {
        return try {
            session.scene.perceptionSpace
                .getScenePoseFromPerceptionPose(percPose)
                .transformPoseTo(Pose.Identity, session.scene.activitySpace)
        } catch (_: Throwable) {
            null
        }
    }

    private fun transformActivityPoseToPerceptionSpace(session: Session, actPose: Pose): Pose? {
        return try {
            session.scene.activitySpace
                .transformPoseTo(actPose, session.scene.perceptionSpace)
        } catch (_: Throwable) {
            null
        }
    }

    private fun queryLiveHeadPoseInActivitySpace(session: Session): Pose? {
        val act = launcherRef?.get() ?: return null
        if (ContextCompat.checkSelfPermission(act, PERM_HEAD_TRACKING) != PackageManager.PERMISSION_GRANTED) {
            return null
        }
        if (!ensureHeadTrackingConfiguredIfPermitted(act, session)) {
            return null
        }
        return try {
            val dev = arDevice ?: return null
            val percHead = dev.state.value.devicePose
            if (percHead.translation.length < 1e-4f && abs(percHead.rotation.w - 1f) < 1e-5f) {
                return null
            }
            session.scene.perceptionSpace
                .getScenePoseFromPerceptionPose(percHead)
                .transformPoseTo(Pose.Identity, session.scene.activitySpace)
        } catch (_: Throwable) {
            null
        }
    }

    private fun computeComfortableGazeCenterPlacement(
        session: Session,
        panelWm: Float,
        panelHm: Float,
    ): Pair<Pose, Float> {
        val mpu = activitySpaceMetersPerUnit(session)
        val sc = defaultStreamPanelScale()
        val physW = panelWm * sc * mpu
        val physH = panelHm * sc * mpu
        val distM = maxOf(1.65f, maxOf(physW * 0.72f, physH * 0.92f)).coerceIn(1.35f, 2.15f) / mpu
        val headAct = queryLiveHeadPoseInActivitySpace(session)
        if (headAct != null) {
            val rawFwd = normalizeVec(headAct.rotation * Vector3(0f, 0f, -1f)) ?: Vector3(0f, 0f, -1f)
            val clampedY = rawFwd.y.coerceIn(-0.42f, 0.48f)
            val gazeDir = normalizeVec(Vector3(rawFwd.x, clampedY, rawFwd.z)) ?: Vector3(0f, 0f, -1f)
            var centerPos = headAct.translation + Vector3(gazeDir.x * distM, gazeDir.y * distM, gazeDir.z * distM)
            val rot = yawFacingPoint(centerPos, headAct.translation, extractHorizontalYaw(headAct.rotation))
            val existingPositions = panels.values.mapNotNull { runCatching { it.entity.getPose(Space.ACTIVITY).translation }.getOrNull() }
            var cascade = 0
            while (cascade < 6 && existingPositions.any { (it - centerPos).length < 0.06f }) {
                cascade++
                centerPos = headAct.translation +
                    Vector3(gazeDir.x * distM, gazeDir.y * distM, gazeDir.z * distM) +
                    (rot * Vector3(0.08f * cascade, -0.06f * cascade, 0f))
            }
            return Pose(centerPos, rot) to sc
        }
        val base = resolveDeskWorkspaceAnchor(session, preferLiveHeadYaw = true)
        return base to sc
    }

    private fun queryHeadYawPitchPoseInActivitySpace(session: Session): Pose? {
        val headAct = queryLiveHeadPoseInActivitySpace(session) ?: return null
        return Pose(headAct.translation, extractHeadYawPitch(headAct.rotation))
    }

    private fun extractHeadYawPitch(q: Quaternion): Quaternion = FullSpaceGeometry.extractHeadYawPitch(q)

    private fun queryHeadYawPoseInActivitySpace(session: Session): Pose? {
        val headAct = queryLiveHeadPoseInActivitySpace(session) ?: return null
        return Pose(headAct.translation, extractHorizontalYaw(headAct.rotation))
    }

    private fun queryHeadFrontAnchor(session: Session): Pose? {
        val headYaw = queryHeadYawPoseInActivitySpace(session) ?: return null
        val dist = DEFAULT_VIEW_DISTANCE_M / activitySpaceMetersPerUnit(session)
        val forward = headYaw.rotation * Vector3(0f, 0f, -dist)
        return Pose(headYaw.translation + forward, headYaw.rotation)
    }

    private fun levelPose(p: Pose): Pose = FullSpaceGeometry.levelPose(p)

    private fun extractHorizontalYaw(q: Quaternion): Quaternion = FullSpaceGeometry.extractHorizontalYaw(q)

    private fun lerpVec(a: Vector3, b: Vector3, t: Float): Vector3 = FullSpaceGeometry.lerpVec(a, b, t)

    private fun slerpQuat(a: Quaternion, b: Quaternion, t: Float): Quaternion = FullSpaceGeometry.slerpQuat(a, b, t)

    private fun clampPanelPixels(rawW: Int, rawH: Int): Pair<Int, Int> = FullSpaceGeometry.clampPanelPixels(rawW, rawH)

    private fun computeDeterministicTidyArcPoses(
        entries: List<PanelEntry>,
        hostsOrder: List<String>,
        anchor: Pose,
    ): Map<String, Pose> {
        val result = HashMap<String, Pose>()
        val mpu = xrSession?.let { activitySpaceMetersPerUnit(it) } ?: 1f
        val defScale = defaultStreamPanelScale()
        val anchorYaw = extractHorizontalYaw(anchor.rotation)
        val gap = MONITOR_GAP_M / mpu
        val hostGap = HOST_GROUP_GAP_M / mpu
        val byHost = entries.groupBy { it.spec.hostKey }

        data class PlacedNode(
            val entry: PanelEntry,
            val wAct: Float,
            val hAct: Float,
            var cx: Float,
            var cy: Float,
            val isAnchor: Boolean,
        )

        data class HostGroupLayout(
            val hostKey: String,
            val nodes: List<PlacedNode>,
            val minX: Float,
            val maxX: Float,
        )

        fun sizeActOf(e: PanelEntry): Pair<Float, Float> {
            val sz = try { e.entity.size } catch (_: Throwable) { FloatSize2d(0.75f, 0.42f) }
            val sc = e.panelScale.takeIf { it.isFinite() && it in 0.35f..5.5f } ?: defScale
            val wAct = (sz.width * sc).coerceAtLeast(MIN_PANEL_M_W * sc)
            val hAct = (sz.height * sc).coerceAtLeast(MIN_PANEL_M_H * sc)
            return wAct to hAct
        }

        val hostLayouts = ArrayList<HostGroupLayout>(hostsOrder.size)
        for (hostKey in hostsOrder) {
            val hostEntries = byHost[hostKey].orEmpty()
            if (hostEntries.isEmpty()) continue
            val topology = hostEntries.firstOrNull { it.currentTopology.isNotEmpty() }?.currentTopology.orEmpty()
            val boxById = topology.associateBy { it.id }

            val monitorEntries = hostEntries.filter { it.spec.type == "monitor" && boxById.containsKey(it.spec.id) }
            val extraEntries = hostEntries
                .filterNot { it.spec.type == "monitor" && boxById.containsKey(it.spec.id) }
                .sortedWith(compareBy<PanelEntry> { it.spec.type != "monitor" }.thenBy { it.spec.id })

            val allHostNodes = ArrayList<PlacedNode>(hostEntries.size)

            if (monitorEntries.isNotEmpty()) {
                val rootEntry = monitorEntries.firstOrNull { boxById[it.spec.id]?.isPrimary == true }
                    ?: monitorEntries.minByOrNull { e ->
                        val b = boxById.getValue(e.spec.id)
                        abs(b.x) + abs(b.y)
                    }!!
                val (rootW, rootH) = sizeActOf(rootEntry)
                val placedMonitorNodes = ArrayList<PlacedNode>(monitorEntries.size)
                placedMonitorNodes.add(PlacedNode(rootEntry, rootW, rootH, 0f, 0f, isAnchor = true))

                val unplaced = monitorEntries.filter { it !== rootEntry }.toMutableList()
                while (unplaced.isNotEmpty()) {
                    var bestParent = placedMonitorNodes[0]
                    var bestChildIdx = 0
                    var bestDistSq = Float.MAX_VALUE
                    for (pNode in placedMonitorNodes) {
                        val pBox = boxById.getValue(pNode.entry.spec.id)
                        for ((ci, cEntry) in unplaced.withIndex()) {
                            val cBox = boxById.getValue(cEntry.spec.id)
                            val score = rectEdgeGapScore(pBox, cBox)
                            if (score < bestDistSq) {
                                bestDistSq = score
                                bestParent = pNode
                                bestChildIdx = ci
                            }
                        }
                    }
                    val childEntry = unplaced.removeAt(bestChildIdx)
                    val pBox = boxById.getValue(bestParent.entry.spec.id)
                    val cBox = boxById.getValue(childEntry.spec.id)
                    val (cW, cH) = sizeActOf(childEntry)
                    val dPxX = (cBox.x + cBox.width * 0.5f) - (pBox.x + pBox.width * 0.5f)
                    val dPxY = -((cBox.y + cBox.height * 0.5f) - (pBox.y + pBox.height * 0.5f))
                    val nx = dPxX / ((pBox.width + cBox.width) * 0.5f).coerceAtLeast(1f)
                    val ny = dPxY / ((pBox.height + cBox.height) * 0.5f).coerceAtLeast(1f)
                    val childCx = bestParent.cx + nx * ((bestParent.wAct + cW) * 0.5f + gap)
                    val childCy = bestParent.cy + ny * ((bestParent.hAct + cH) * 0.5f + gap)
                    placedMonitorNodes.add(PlacedNode(childEntry, cW, cH, childCx, childCy, isAnchor = false))
                }

                // Iterative push-apart keeping the Primary root anchor locked at (0, 0).
                for (iter in 0 until 8) {
                    var adjusted = false
                    for (i in 0 until placedMonitorNodes.size) {
                        for (j in i + 1 until placedMonitorNodes.size) {
                            val a = placedMonitorNodes[i]
                            val b = placedMonitorNodes[j]
                            val dx = b.cx - a.cx
                            val dy = b.cy - a.cy
                            val reqX = (a.wAct + b.wAct) * 0.5f + gap
                            val reqY = (a.hAct + b.hAct) * 0.5f + gap
                            if (abs(dx) < reqX && abs(dy) < reqY) {
                                val normX = abs(dx) / reqX.coerceAtLeast(1e-3f)
                                val normY = abs(dy) / reqY.coerceAtLeast(1e-3f)
                                if (normX >= normY) {
                                    val sign = if (dx >= 0f) 1f else -1f
                                    val push = reqX - abs(dx)
                                    when {
                                        a.isAnchor -> b.cx += sign * push
                                        b.isAnchor -> a.cx -= sign * push
                                        else -> {
                                            a.cx -= sign * push * 0.5f
                                            b.cx += sign * push * 0.5f
                                        }
                                    }
                                } else {
                                    val sign = if (dy >= 0f) 1f else -1f
                                    val push = reqY - abs(dy)
                                    when {
                                        a.isAnchor -> b.cy += sign * push
                                        b.isAnchor -> a.cy -= sign * push
                                        else -> {
                                            a.cy -= sign * push * 0.5f
                                            b.cy += sign * push * 0.5f
                                        }
                                    }
                                }
                                adjusted = true
                            }
                        }
                    }
                    if (!adjusted) break
                }

                // Ergonomic vertical lift when a host has stacked monitors below Primary.
                if (placedMonitorNodes.minOf { it.cy - it.hAct * 0.5f } < (-1.10f / mpu)) {
                    for (pNode in placedMonitorNodes) {
                        pNode.cy += (0.40f / mpu)
                    }
                }

                allHostNodes.addAll(placedMonitorNodes)
                var monRight = placedMonitorNodes.maxOf { it.cx + it.wAct * 0.5f }
                var monLeft = placedMonitorNodes.minOf { it.cx - it.wAct * 0.5f }
                for ((ei, ex) in extraEntries.withIndex()) {
                    val (eW, eH) = sizeActOf(ex)
                    val cx = if (ei % 2 == 0) {
                        val c = monRight + gap + eW * 0.5f
                        monRight = c + eW * 0.5f
                        c
                    } else {
                        val c = monLeft - gap - eW * 0.5f
                        monLeft = c - eW * 0.5f
                        c
                    }
                    allHostNodes.add(PlacedNode(ex, eW, eH, cx, 0f, isAnchor = false))
                }
            } else {
                var rightEdge = 0f
                var leftEdge = 0f
                for ((ei, ex) in extraEntries.withIndex()) {
                    val (eW, eH) = sizeActOf(ex)
                    val cx = when {
                        ei == 0 -> {
                            leftEdge = -eW * 0.5f
                            rightEdge = eW * 0.5f
                            0f
                        }
                        ei % 2 == 1 -> {
                            val c = rightEdge + gap + eW * 0.5f
                            rightEdge = c + eW * 0.5f
                            c
                        }
                        else -> {
                            val c = leftEdge - gap - eW * 0.5f
                            leftEdge = c - eW * 0.5f
                            c
                        }
                    }
                    allHostNodes.add(PlacedNode(ex, eW, eH, cx, 0f, isAnchor = (ei == 0)))
                }
            }

            val minX = allHostNodes.minOf { it.cx - it.wAct * 0.5f }
            val maxX = allHostNodes.maxOf { it.cx + it.wAct * 0.5f }
            hostLayouts.add(HostGroupLayout(hostKey, allHostNodes, minX, maxX))
        }

        if (hostLayouts.isEmpty()) return result

        // Keep Primary monitor dead-center at cx = 0; pack secondary hosts onto the shorter side.
        val allPacked = ArrayList<PlacedNode>()
        var rightEdge = 0f
        var leftEdge = 0f
        for ((idx, group) in hostLayouts.withIndex()) {
            val width = group.maxX - group.minX
            val shiftX = when {
                idx == 0 -> {
                    leftEdge = group.minX
                    rightEdge = group.maxX
                    0f
                }
                abs(leftEdge) <= abs(rightEdge) -> {
                    val targetMaxX = leftEdge - hostGap
                    val s = targetMaxX - group.maxX
                    leftEdge = targetMaxX - width
                    s
                }
                else -> {
                    val targetMinX = rightEdge + hostGap
                    val s = targetMinX - group.minX
                    rightEdge = targetMinX + width
                    s
                }
            }
            for (n in group.nodes) {
                n.cx += shiftX
                allPacked.add(n)
            }
        }

        // C0-continuous Stadium-Hinge Cockpit Curve: Primary flat at 0 deg, side monitors wrap smoothly.
        val primaryHalfW = hostLayouts.first().nodes.firstOrNull { it.isAnchor }?.let { it.wAct * 0.5f }
            ?: (0.75f / mpu)
        val rFront = ARC_FRONT_RADIUS_M / mpu
        val rSide = sqrt(rFront * rFront + primaryHalfW * primaryHalfW)
        val phi0 = atan2(primaryHalfW.toDouble(), rFront.toDouble()).toFloat()
        val viewerCenter = anchor.translation + (anchorYaw * Vector3(0f, 0f, rFront))

        for (n in allPacked) {
            val clampedY = n.cy.coerceIn(-2.50f / mpu, 2.50f / mpu)
            val pitchDeg = if (clampedY < (-0.60f / mpu)) -10f else 0f
            val localPos: Vector3
            val relYawDeg: Float
            if (abs(n.cx) <= primaryHalfW + 1e-3f) {
                localPos = Vector3(n.cx, clampedY, -rFront)
                relYawDeg = 0f
            } else {
                val sign = if (n.cx >= 0f) 1f else -1f
                val s = abs(n.cx) - primaryHalfW
                val theta = sign * (phi0 + (s / rSide)).coerceAtMost(1.48f)
                localPos = Vector3(
                    (rSide * sin(theta.toDouble())).toFloat(),
                    clampedY,
                    -(rSide * cos(theta.toDouble())).toFloat(),
                )
                relYawDeg = -Math.toDegrees(theta.toDouble()).toFloat()
            }
            val worldPos = viewerCenter + (anchorYaw * localPos)
            val worldRot = anchorYaw * Quaternion.fromEulerAngles(pitchDeg, relYawDeg, 0f)
            result[n.entry.spec.uriStr] = Pose(worldPos, worldRot)
        }
        return result
    }
}
