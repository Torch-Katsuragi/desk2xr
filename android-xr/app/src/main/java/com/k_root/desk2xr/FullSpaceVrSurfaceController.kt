@file:OptIn(androidx.xr.scenecore.ExperimentalSurfaceEntityPixelDimensionsApi::class)

package com.k_root.desk2xr

import android.media.MediaCodec
import android.media.MediaCodecList
import android.media.MediaFormat
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.Process
import android.os.SystemClock
import android.util.Log
import android.view.Choreographer
import android.view.KeyEvent
import android.view.Surface
import androidx.xr.arcore.ArDevice
import androidx.xr.arcore.Hand
import androidx.xr.runtime.Session
import androidx.xr.runtime.math.FloatSize2d
import androidx.xr.runtime.math.Pose
import androidx.xr.runtime.math.Quaternion
import androidx.xr.runtime.math.Vector3
import androidx.xr.scenecore.InputEvent
import androidx.xr.scenecore.InteractableComponent
import androidx.xr.scenecore.Space
import androidx.xr.scenecore.SurfaceEntity
import androidx.xr.scenecore.scene
import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.EOFException
import java.io.InputStream
import java.io.OutputStream
import java.net.InetSocketAddress
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong
import kotlin.math.abs
import kotlin.math.acos
import kotlin.math.tan
import java.util.Locale

/**
 * Manages a SceneCore Full Space SIDE_BY_SIDE SurfaceEntity receiving /stream?type=vr
 * (zero-copy MediaCodec into SurfaceEntity.surface) as a background layer behind
 * floating PanelEntity desktop windows.
 *
 * Each decoded video frame is anchored in ActivitySpace at the EXACT pose that rendered
 * that frame (matched by presentationTimeUs -> KdvVrHeader mHmdPose), allowing the
 * headset compositor / spatial coprocessor to perform native ATW reprojection across
 * the overscanned quad without anti-ATW dragging or snap-back wobble.
 */
internal object FullSpaceVrSurfaceController {
    private const val TAG = "Desk2XR-VrSurface"
    private const val HEADER_BYTES = 64
    private const val QUAD_DISTANCE_M = 6.0f
    private const val PTS_RING_SIZE = 64

    private val mainHandler by lazy { Handler(Looper.getMainLooper()) }
    private val active = AtomicBoolean(false)

    @Volatile
    private var surfaceEntity: SurfaceEntity? = null
    @Volatile
    private var surfaceInteractable: InteractableComponent? = null
    @Volatile
    private var surfaceInteractableAttached: Boolean = false
    @Volatile
    private var panelsVisibleInVr: Boolean = false
    @Volatile
    private var handPrePinchRayActive: Boolean = false
    @Volatile
    private var onVrSurfaceHoverChangedCallback: ((Boolean) -> Unit)? = null
    @Volatile
    private var poseBridge: FullSpaceVrPoseBridge? = null
    @Volatile
    private var currentSocket: Socket? = null
    @Volatile
    private var streamThread: Thread? = null
    @Volatile
    private var lastStatus: String = "idle"
    @Volatile
    private var currentConfig = RuntimeVrCfg()
    @Volatile
    private var onStoppedCallback: (() -> Unit)? = null
    @Volatile
    private var onVrEscapePressedCallback: (() -> Unit)? = null
    @Volatile
    private var onVrVSyncTickCallback: (() -> Unit)? = null
    @Volatile
    private var onVrMicGestureTriggeredCallback: (() -> Unit)? = null
    @Volatile
    private var onVrDanceLockGestureTriggeredCallback: (() -> Unit)? = null
    @Volatile
    private var vrEscapeHeld: Boolean = false
    @Volatile
    private var vrVisualHidden: Boolean = false
    private val poseOkCount = AtomicInteger(0)
    private val poseNullCount = AtomicInteger(0)
    private val metaHitCount = AtomicInteger(0)
    private val statsDecFramesAtomic = AtomicInteger(0)
    private val statsDroppedFramesAtomic = AtomicInteger(0)
    private val maxErrMdeg = AtomicInteger(0)
    private val liveDecFramesAtomic = AtomicInteger(0)
    private val liveMaxErrMdeg = AtomicInteger(0)
    @Volatile internal var liveVrRxFps: Float = 0f
    @Volatile internal var liveVrDecFps: Float = 0f
    @Volatile internal var liveVrMbps: Float = 0f
    @Volatile internal var liveVrErrDeg: Float = 0f
    private val inputEventLogCount = AtomicInteger(0)
    private val decoderLock = Any()
    private val ptsRingLock = Any()
    private val ptsRing = arrayOfNulls<FrameRenderMeta>(PTS_RING_SIZE)
    private var ptsRingIdx = 0
    private val decoderDrainRunning = AtomicBoolean(false)
    @Volatile
    private var drainThread: Thread? = null
    @Volatile
    private var lastAppliedQuadPose: Pose? = null
    private var pendingFrame: PendingDecodedFrame? = null
    @Volatile
    private var activeDecoder: MediaCodec? = null
    @Volatile
    private var choreographerCallback: Choreographer.FrameCallback? = null
    @Volatile
    private var activePercToActProvider: ((Pose) -> Pose?)? = null
    @Volatile
    private var activeHeadActProvider: (() -> Pose?)? = null
    @Volatile
    private var activeMpuProvider: (() -> Float)? = null

    private data class PendingDecodedFrame(
        val outIdx: Int,
        val ptsUs: Long,
        val meta: FrameRenderMeta?,
        val decoder: MediaCodec,
    )

    private data class RuntimeVrCfg(
        val qualityTier: Int = MonitorControlPrefs.PCVR_TIER_STANDARD,
        val vrLuminance: Float = 1.0f,
        val cutoutMode: Int = MonitorControlPrefs.PCVR_CUTOUT_OFF,
        val testPattern: Boolean = false,
        val danceLock: Boolean = false,
        val vrFocused: Boolean = true,
        val micMuted: Boolean = false, // default ON (VR app applies its own mic brake)
        val seatedMode: Boolean = true, // seated default
        val vrTextMode: Boolean = false,
        val handAimMode: Int = MonitorControlPrefs.PCVR_HAND_AIM_PRE_PINCH,
        val virtualCtrlMode: Int = MonitorControlPrefs.PCVR_VIRTUAL_CTRL_AUTO,
        val inputProfile: Int = MonitorControlPrefs.PCVR_INPUT_PROFILE_AUTO,
        val rightTurnMode: Int = MonitorControlPrefs.PCVR_RIGHT_TURN_FOLLOW_PROFILE,
        val activeVrAppName: String = "",
        val deviceOptics: VrDeviceOptics = VrOpticsCalibration.fallbackDefault(),
        val hudFitScale: Float = 1.0f,
        val pushFrameMaxYawRad: Float = 0f,
        val pushFrameMaxPitchRad: Float = 0f,
    )

    private data class FrameRenderMeta(
        val ptsUs: Long,
        val poseSeq: Int,
        val vrPos: Vector3,
        val vrQuat: Quaternion,
        val isTestPattern: Boolean,
    )

    fun isActive(): Boolean = active.get()
    fun isVrFocused(): Boolean = active.get() && currentConfig.vrFocused
    fun isVrTextMode(): Boolean = active.get() && currentConfig.vrTextMode
    fun isVrVisualHidden(): Boolean = active.get() && vrVisualHidden
    fun statusText(): String = lastStatus

    fun getStickGuideState(side: Int): FullSpaceVrHandInputMapper.StickGuideState? =
        if (active.get()) poseBridge?.getStickGuideState(side) else null

    fun setVrVisualHidden(hidden: Boolean) {
        if (!active.get()) {
            vrVisualHidden = false
            return
        }
        if (vrVisualHidden == hidden) return
        vrVisualHidden = hidden
        val ent = surfaceEntity
        if (ent != null) {
            val applyVis = Runnable {
                if (surfaceEntity === ent) {
                    runCatching { ent.setEnabled(!hidden) }
                }
            }
            if (Looper.myLooper() == Looper.getMainLooper()) {
                applyVis.run()
            } else {
                mainHandler.post(applyVis)
            }
        }
        Log.i(TAG, "VR Surface visual hidden=$hidden")
    }

    fun sendVrKeyEvent(vk: Int, down: Boolean, isExt: Boolean = false) {
        if (vk == 0x1B) {
            if (down) {
                if (!vrEscapeHeld && !currentConfig.vrTextMode) {
                    vrEscapeHeld = true
                    onVrEscapePressedCallback?.invoke()
                }
            } else {
                vrEscapeHeld = false
            }
        }
        poseBridge?.sendVrKeyEvent(vk, down, isExt)
    }

    fun sendVrTurnDelta(dx: Int, dy: Int) {
        poseBridge?.sendVrTurnDelta(dx, dy)
    }

    fun sendVrMouseButtons(btnMask: Int) {
        poseBridge?.sendVrMouseButtons(btnMask)
    }

    fun sendVrMouseWheel(wheelSteps: Int) {
        poseBridge?.sendVrMouseWheel(wheelSteps)
    }

    fun androidKeyCodeToWinVk(keyCode: Int): Int = VrKeyMap.androidKeyCodeToWinVk(keyCode)

    internal fun shouldAttachSurfaceInteractable(
        panelsVisibleInVr: Boolean,
        handAimMode: Int,
        handPrePinchRayActive: Boolean = false,
    ): Boolean =
        panelsVisibleInVr ||
            handAimMode == MonitorControlPrefs.PCVR_HAND_AIM_PINCH_RAY ||
            (handAimMode == MonitorControlPrefs.PCVR_HAND_AIM_PRE_PINCH && handPrePinchRayActive)

    internal fun setHandPrePinchRayActive(rayActive: Boolean) {
        if (handPrePinchRayActive == rayActive) return
        handPrePinchRayActive = rayActive
        syncSurfaceInteractable()
    }

    private fun syncSurfaceInteractable() {
        val ent = surfaceEntity ?: return
        val comp = surfaceInteractable ?: return
        val apply = Runnable {
            if (surfaceEntity !== ent || surfaceInteractable !== comp) return@Runnable
            val curPrePinch = handPrePinchRayActive
            val wantAttached = shouldAttachSurfaceInteractable(panelsVisibleInVr, currentConfig.handAimMode, curPrePinch)
            if (wantAttached && !surfaceInteractableAttached) {
                val added = runCatching { ent.addComponent(comp) }.getOrDefault(false)
                surfaceInteractableAttached = added
                Log.i(TAG, "SurfaceEntity InteractableComponent attached=$added (panelsVisible=$panelsVisibleInVr mode=${currentConfig.handAimMode} prePinch=$curPrePinch)")
            } else if (!wantAttached && surfaceInteractableAttached) {
                runCatching { ent.removeComponent(comp) }
                surfaceInteractableAttached = false
                poseBridge?.clearSystemPointerRay(0)
                poseBridge?.clearSystemPointerRay(1)
                onVrSurfaceHoverChangedCallback?.invoke(false)
                Log.i(TAG, "SurfaceEntity InteractableComponent detached (panelsVisible=$panelsVisibleInVr mode=${currentConfig.handAimMode} prePinch=$curPrePinch)")
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            apply.run()
        } else if (shouldAttachSurfaceInteractable(panelsVisibleInVr, currentConfig.handAimMode, handPrePinchRayActive)) {
            mainHandler.postAtFrontOfQueue(apply)
        } else {
            mainHandler.post(apply)
        }
    }

    fun setPanelsVisibleInVr(visible: Boolean) {
        if (panelsVisibleInVr == visible) return
        panelsVisibleInVr = visible
        syncSurfaceInteractable()
    }

    fun start(
        session: Session,
        arDeviceProvider: () -> ArDevice?,
        headPoseInActivitySpaceProvider: () -> Pose?,
        perceptionToActivitySpaceProvider: (Pose) -> Pose?,
        activityToPerceptionSpaceProvider: (Pose) -> Pose?,
        metersPerUnitProvider: () -> Float,
        leftHandProvider: () -> Hand.State?,
        rightHandProvider: () -> Hand.State?,
        hostIp: String,
        hostPort: Int,
        authToken: String,
        isUsbWired: Boolean,
        qualityTier: Int,
        vrLuminance: Float,
        cutoutMode: Int,
        testPattern: Boolean = false,
        danceLock: Boolean = false,
        micMuted: Boolean = false,
        seatedMode: Boolean = true,
        handAimMode: Int = MonitorControlPrefs.PCVR_HAND_AIM_PRE_PINCH,
        virtualCtrlMode: Int = MonitorControlPrefs.PCVR_VIRTUAL_CTRL_AUTO,
        inputProfile: Int = MonitorControlPrefs.PCVR_INPUT_PROFILE_AUTO,
        rightTurnMode: Int = MonitorControlPrefs.PCVR_RIGHT_TURN_FOLLOW_PROFILE,
        activeVrAppName: String = "",
        viewportPlan: VrViewportPlan = VrOpticsCalibration.resolveViewportPlan(
            VrOpticsCalibration.fallbackDefault(),
            MonitorControlPrefs.PCVR_FOV_FIT_PUSH_FRAME,
        ),
        codec: String = "hevc",
        onVrBackgroundTapped: (() -> Unit)? = null,
        onVrSurfaceHoverChanged: ((Boolean) -> Unit)? = null,
        onVrEscapePressed: (() -> Unit)? = null,
        onVrVSyncTick: (() -> Unit)? = null,
        onVrMicGestureTriggered: (() -> Unit)? = null,
        onVrDanceLockGestureTriggered: (() -> Unit)? = null,
        onStatusChanged: ((String) -> Unit)? = null,
        onStopped: (() -> Unit)? = null,
    ) {
        stop()
        if (!active.compareAndSet(false, true)) return
        onStoppedCallback = onStopped
        onVrSurfaceHoverChangedCallback = onVrSurfaceHoverChanged
        onVrEscapePressedCallback = onVrEscapePressed
        onVrVSyncTickCallback = onVrVSyncTick
        onVrMicGestureTriggeredCallback = onVrMicGestureTriggered
        onVrDanceLockGestureTriggeredCallback = onVrDanceLockGestureTriggered
        vrEscapeHeld = false
        vrVisualHidden = false
        currentConfig = RuntimeVrCfg(
            qualityTier = qualityTier.coerceIn(0, 3),
            vrLuminance = vrLuminance.coerceIn(0.05f, 1.00f),
            cutoutMode = cutoutMode.coerceIn(0, 2),
            testPattern = testPattern,
            danceLock = danceLock,
            vrFocused = true,
            micMuted = micMuted,
            seatedMode = seatedMode,
            handAimMode = handAimMode.coerceIn(0, 2),
            virtualCtrlMode = virtualCtrlMode.coerceIn(0, 2),
            inputProfile = inputProfile.coerceIn(0, 2),
            rightTurnMode = rightTurnMode.coerceIn(0, 2),
            activeVrAppName = activeVrAppName,
            deviceOptics = viewportPlan.renderOptics,
            hudFitScale = viewportPlan.hudFitScale.coerceIn(1.00f, 2.00f),
            pushFrameMaxYawRad = viewportPlan.maxYawPlayRad.coerceAtLeast(0f),
            pushFrameMaxPitchRad = viewportPlan.maxPitchPlayRad.coerceAtLeast(0f),
        )
        AudioBridge.pcvrMicMutedGate = micMuted
        notifyStatus("connecting", onStatusChanged)

        val mpu = metersPerUnitProvider().takeIf { it.isFinite() && it in 0.15f..3.0f } ?: 1f
        val (quadWMeters, quadHMeters, quadOffsetYMeters) = VrOpticsCalibration.computeQuadMeters(viewportPlan.renderOptics, QUAD_DISTANCE_M)
        val quadWUnits = quadWMeters / mpu
        val quadHUnits = quadHMeters / mpu
        val distUnits = QUAD_DISTANCE_M / mpu
        val offsetYUnits = quadOffsetYMeters / mpu
        val initialPose = computeHeadLockedPose(headPoseInActivitySpaceProvider(), distUnits, offsetYUnits)

        val createdEntity = try {
            SurfaceEntity.create(
                session = session,
                pose = initialPose,
                shape = SurfaceEntity.Shape.Quad(FloatSize2d(quadWUnits, quadHUnits)),
                stereoMode = SurfaceEntity.StereoMode.SIDE_BY_SIDE,
                mediaBlendingMode = SurfaceEntity.MediaBlendingMode.OPAQUE,
                superSampling = SurfaceEntity.SuperSampling.NONE,
                surfaceProtection = SurfaceEntity.SurfaceProtection.NONE,
                parent = session.scene.activitySpace,
            )
        } catch (t: Throwable) {
            Log.e(TAG, "SurfaceEntity.create failed: ${t.message}", t)
            active.set(false)
            fireOnStoppedOnce()
            notifyStatus("error: ${t.message}", onStatusChanged)
            return
        }
        Log.i(
            TAG,
            "SurfaceEntity created (OPAQUE, ATW-anchored, seated=$seatedMode) mpu=$mpu dist=$distUnits offY=$offsetYUnits " +
                "quad=${quadWUnits}x${quadHUnits} optValid=${viewportPlan.renderOptics.valid} " +
                "hudFit=${viewportPlan.hudFitScale} push=${viewportPlan.pushFrameActive} " +
                "pushYawDeg=${"%.2f".format(viewportPlan.maxYawPlayDeg)} pushPitchDeg=${"%.2f".format(viewportPlan.maxPitchPlayDeg)}",
        )
        surfaceEntity = createdEntity
        val leftPinching = BooleanArray(1)
        val rightPinching = BooleanArray(1)
        val mainExecutor = java.util.concurrent.Executor { r -> mainHandler.post(r) }
        val interactable = runCatching {
            InteractableComponent.create(
                session = session,
                executor = mainExecutor,
                inputEventListener = { xrEv ->
                    val handSide = when {
                        xrEv.source == InputEvent.Source.MOUSE || xrEv.source == InputEvent.Source.HEAD -> -1
                        xrEv.pointerType == InputEvent.Pointer.LEFT -> 0
                        xrEv.pointerType == InputEvent.Pointer.RIGHT -> 1
                        else -> -1
                    }
                    val pinArr = when (handSide) {
                        0 -> leftPinching
                        1 -> rightPinching
                        else -> null
                    }
                    val ox = xrEv.origin.x; val oy = xrEv.origin.y; val oz = xrEv.origin.z
                    val dx = xrEv.direction.x; val dy = xrEv.direction.y; val dz = xrEv.direction.z
                    if (ox.isFinite() && oy.isFinite() && oz.isFinite() &&
                        dx.isFinite() && dy.isFinite() && dz.isFinite()
                    ) {
                        val hitPos = xrEv.hitInfoList.firstOrNull()?.hitPosition
                        val logIdx = inputEventLogCount.incrementAndGet()
                        if (logIdx <= 5) {
                            val hitStr = if (hitPos != null && hitPos.x.isFinite() && hitPos.y.isFinite() && hitPos.z.isFinite()) {
                                " hit=(${"%.3f".format(hitPos.x)},${"%.3f".format(hitPos.y)},${"%.3f".format(hitPos.z)})"
                            } else {
                                ""
                            }
                            Log.i(TAG, "SurfaceEntity InputEvent #$logIdx src=${xrEv.source} ptr=${xrEv.pointerType} side=$handSide action=${xrEv.action} " +
                                "orig=(${"%.3f".format(ox)},${"%.3f".format(oy)},${"%.3f".format(oz)}) " +
                                "dir=(${"%.3f".format(dx)},${"%.3f".format(dy)},${"%.3f".format(dz)})$hitStr")
                        }
                        val actAimPose = Pose(xrEv.origin, quatFromForward(xrEv.direction))
                        val percAimPose = if (handSide >= 0) {
                            runCatching { activityToPerceptionSpaceProvider(actAimPose) }.getOrNull()
                        } else {
                            null
                        }
                        val nowUp = SystemClock.uptimeMillis()
                        when (xrEv.action) {
                            InputEvent.Action.DOWN -> {
                                if (pinArr != null) pinArr[0] = true
                                if (!FullSpaceSessionController.shouldSuppressBareHandPanelClickForPalmGesture(nowUp)) {
                                    Log.i(TAG, "SurfaceEntity InputEvent DOWN src=${xrEv.source} ptr=${xrEv.pointerType} side=$handSide -> focus VR")
                                    onVrBackgroundTapped?.invoke()
                                }
                                if (handSide >= 0 && percAimPose != null) {
                                    poseBridge?.updateSystemPointerRay(handSide, percAimPose, true, nowUp)
                                }
                                onVrSurfaceHoverChanged?.invoke(true)
                            }
                            InputEvent.Action.MOVE -> {
                                if (handSide >= 0 && percAimPose != null && pinArr != null) {
                                    poseBridge?.updateSystemPointerRay(handSide, percAimPose, pinArr[0], nowUp)
                                }
                                onVrSurfaceHoverChanged?.invoke(true)
                            }
                            InputEvent.Action.UP, InputEvent.Action.CANCEL -> {
                                if (pinArr != null) pinArr[0] = false
                                if (handSide >= 0 && percAimPose != null) {
                                    poseBridge?.updateSystemPointerRay(handSide, percAimPose, false, nowUp)
                                }
                                onVrSurfaceHoverChanged?.invoke(true)
                            }
                            InputEvent.Action.HOVER_ENTER, InputEvent.Action.HOVER_MOVE -> {
                                if (pinArr != null) pinArr[0] = false
                                if (handSide >= 0 && percAimPose != null) {
                                    poseBridge?.updateSystemPointerRay(handSide, percAimPose, false, nowUp)
                                }
                                onVrSurfaceHoverChanged?.invoke(true)
                            }
                            InputEvent.Action.HOVER_EXIT -> {
                                if (pinArr != null) pinArr[0] = false
                                if (handSide >= 0) {
                                    poseBridge?.clearSystemPointerRay(handSide)
                                }
                                onVrSurfaceHoverChanged?.invoke(false)
                            }
                            else -> Unit
                        }
                    }
                },
            )
        }.getOrNull()
        handPrePinchRayActive = false
        val wantInteractable = shouldAttachSurfaceInteractable(panelsVisibleInVr, currentConfig.handAimMode, handPrePinchRayActive = false)
        surfaceInteractable = interactable
        surfaceInteractableAttached = false
        val addedInteractable = if (wantInteractable && interactable != null) {
            runCatching { createdEntity.addComponent(interactable) }.getOrDefault(false)
        } else {
            false
        }
        surfaceInteractableAttached = addedInteractable
        Log.i(TAG, "SurfaceEntity InteractableComponent attached=$addedInteractable (want=$wantInteractable panelsVisible=$panelsVisibleInVr mode=${currentConfig.handAimMode} prePinch=$handPrePinchRayActive)")
        val targetSurface = try {
            createdEntity.getSurface()
        } catch (t: Throwable) {
            Log.e(TAG, "SurfaceEntity.surface failed: ${t.message}", t)
            runCatching { createdEntity.parent = null }
            surfaceEntity = null
            active.set(false)
            fireOnStoppedOnce()
            notifyStatus("error: ${t.message}", onStatusChanged)
            return
        }

        poseOkCount.set(0)
        poseNullCount.set(0)
        metaHitCount.set(0)
        statsDecFramesAtomic.set(0)
        statsDroppedFramesAtomic.set(0)
        maxErrMdeg.set(0)
        liveDecFramesAtomic.set(0)
        liveMaxErrMdeg.set(0)
        liveVrRxFps = 0f
        liveVrDecFps = 0f
        liveVrMbps = 0f
        liveVrErrDeg = 0f
        inputEventLogCount.set(0)
        lastAppliedQuadPose = null
        clearPtsRing()
        activePercToActProvider = perceptionToActivitySpaceProvider
        activeHeadActProvider = headPoseInActivitySpaceProvider
        activeMpuProvider = metersPerUnitProvider
        startChoreographerLoop(createdEntity)

        streamThread = Thread({
            runVrStreamLoop(
                arDeviceProvider = arDeviceProvider,
                headPoseInActivitySpaceProvider = headPoseInActivitySpaceProvider,
                perceptionToActivitySpaceProvider = perceptionToActivitySpaceProvider,
                metersPerUnitProvider = metersPerUnitProvider,
                leftHandProvider = leftHandProvider,
                rightHandProvider = rightHandProvider,
                entity = createdEntity,
                surface = targetSurface,
                hostIp = hostIp,
                hostPort = hostPort,
                authToken = authToken,
                isUsbWired = isUsbWired,
                codec = codec,
                onStatusChanged = onStatusChanged,
            )
        }, "Desk2XR-VrStream").apply {
            isDaemon = true
            start()
        }
    }

    fun recenter() {
        poseBridge?.recenter()
    }

    fun setSeatedMode(seated: Boolean) {
        currentConfig = currentConfig.copy(seatedMode = seated)
        poseBridge?.setSeatedMode(seated)
    }

    fun setHandAimMode(mode: Int) {
        val clamped = mode.coerceIn(0, 2)
        currentConfig = currentConfig.copy(handAimMode = clamped)
        poseBridge?.handAimMode = clamped
        syncSurfaceInteractable()
    }

    fun updateControllerAndInputConfig(
        virtualCtrlMode: Int,
        inputProfile: Int,
        rightTurnMode: Int,
    ) {
        val prev = currentConfig
        val next = prev.copy(
            virtualCtrlMode = virtualCtrlMode.coerceIn(0, 2),
            inputProfile = inputProfile.coerceIn(0, 2),
            rightTurnMode = rightTurnMode.coerceIn(0, 2),
        )
        currentConfig = next
        poseBridge?.rightTurnUseThumbstickX = MonitorControlPrefs.resolvePcvrRightTurnUsesThumbstickX(
            inputProfile = next.inputProfile,
            rightTurnMode = next.rightTurnMode,
            activeVrAppName = next.activeVrAppName,
        )
        poseBridge?.effectiveGenericProfile = MonitorControlPrefs.resolvePcvrEffectiveGenericProfile(
            inputProfile = next.inputProfile,
            activeVrAppName = next.activeVrAppName,
        )
        if (prev.virtualCtrlMode != next.virtualCtrlMode ||
            prev.inputProfile != next.inputProfile ||
            prev.rightTurnMode != next.rightTurnMode
        ) {
            sendConfigAsync(next)
        }
    }

    fun setActiveVrAppName(appName: String) {
        val prev = currentConfig
        if (prev.activeVrAppName == appName) return
        val next = prev.copy(activeVrAppName = appName)
        currentConfig = next
        poseBridge?.rightTurnUseThumbstickX = MonitorControlPrefs.resolvePcvrRightTurnUsesThumbstickX(
            inputProfile = next.inputProfile,
            rightTurnMode = next.rightTurnMode,
            activeVrAppName = next.activeVrAppName,
        )
        poseBridge?.effectiveGenericProfile = MonitorControlPrefs.resolvePcvrEffectiveGenericProfile(
            inputProfile = next.inputProfile,
            activeVrAppName = next.activeVrAppName,
        )
    }

    fun updateOptics(plan: VrViewportPlan) {
        val clampedFit = plan.hudFitScale.coerceIn(1.00f, 2.00f)
        currentConfig = currentConfig.copy(
            deviceOptics = plan.renderOptics,
            hudFitScale = clampedFit,
            pushFrameMaxYawRad = plan.maxYawPlayRad.coerceAtLeast(0f),
            pushFrameMaxPitchRad = plan.maxPitchPlayRad.coerceAtLeast(0f),
        )
        poseBridge?.setPushFrameLimits(plan.maxYawPlayRad, plan.maxPitchPlayRad)
        val ent = surfaceEntity ?: return
        val mpu = activeMpuProvider?.invoke()?.takeIf { it.isFinite() && it in 0.15f..3.0f } ?: 1f
        val (quadWMeters, quadHMeters, offYMeters) = VrOpticsCalibration.computeQuadMeters(plan.renderOptics, QUAD_DISTANCE_M)
        val newW = quadWMeters / mpu
        val newH = quadHMeters / mpu
        val applyShape = Runnable {
            if (surfaceEntity === ent) {
                runCatching {
                    ent.shape = SurfaceEntity.Shape.Quad(FloatSize2d(newW, newH))
                }
            }
        }
        lastAppliedQuadPose = null
        Log.i(
            TAG,
            "Optics updated: valid=${plan.renderOptics.valid} fov=${"%.1f".format(plan.renderOptics.horizontalFovDeg)}x${"%.1f".format(plan.renderOptics.verticalFovDeg)} " +
                "hudFit=${"%.2f".format(clampedFit)} push=${plan.pushFrameActive} " +
                "pushYawDeg=${"%.2f".format(plan.maxYawPlayDeg)} pushPitchDeg=${"%.2f".format(plan.maxPitchPlayDeg)} offYM=${"%.3f".format(offYMeters)}",
        )
        if (Looper.myLooper() == Looper.getMainLooper()) {
            applyShape.run()
        } else {
            mainHandler.post(applyShape)
        }
    }

    fun setSuppressHandClicks(suppress: Boolean) {
        poseBridge?.suppressVrHandClicks = suppress
    }

    fun setPalmSuppressHandSide(side: Int, indexOnly: Boolean = false) {
        poseBridge?.palmSuppressHandSide = side
        poseBridge?.palmSuppressIndexOnly = indexOnly
    }

    fun setVrFocused(focused: Boolean, force: Boolean = false) {
        val prev = currentConfig.vrFocused
        val prevText = currentConfig.vrTextMode
        if (!force && prev == focused && (focused || !prevText)) return
        val next = currentConfig.copy(vrFocused = focused, vrTextMode = if (focused) prevText else false)
        currentConfig = next
        if (!focused) {
            poseBridge?.clearKbMouseHandSuppression()
        }
        sendConfigAsync(next)
    }

    fun setVrTextMode(enabled: Boolean, force: Boolean = false) {
        val prev = currentConfig.vrTextMode
        if (!force && prev == enabled) return
        val next = currentConfig.copy(vrTextMode = enabled)
        currentConfig = next
        sendConfigAsync(next)
    }

    fun setDanceLock(locked: Boolean) {
        val next = currentConfig.copy(danceLock = locked)
        currentConfig = next
        poseBridge?.setDanceLockActive(locked)
        sendConfigAsync(next)
    }

    fun setMicMuted(muted: Boolean) {
        val next = currentConfig.copy(micMuted = muted)
        currentConfig = next
        if (active.get()) {
            AudioBridge.pcvrMicMutedGate = muted
        }
        sendConfigAsync(next)
    }

    fun updateRuntimeConfig(
        qualityTier: Int,
        vrLuminance: Float,
        cutoutMode: Int,
        testPattern: Boolean = false,
        danceLock: Boolean = currentConfig.danceLock,
        micMuted: Boolean = currentConfig.micMuted,
    ) {
        val next = currentConfig.copy(
            qualityTier = qualityTier.coerceIn(0, 3),
            vrLuminance = vrLuminance.coerceIn(0.05f, 1.00f),
            cutoutMode = cutoutMode.coerceIn(0, 2),
            testPattern = testPattern,
            danceLock = danceLock,
            micMuted = micMuted,
        )
        currentConfig = next
        poseBridge?.setDanceLockActive(danceLock)
        if (active.get()) {
            AudioBridge.pcvrMicMutedGate = micMuted
        }
        sendConfigAsync(next)
    }

    private fun sendConfigAsync(cfg: RuntimeVrCfg) {
        val bridge = poseBridge ?: return
        Thread({
            bridge.sendSessionConfig(
                qualityTier = cfg.qualityTier,
                cutoutMode = cfg.cutoutMode,
                testPattern = cfg.testPattern,
                danceLock = cfg.danceLock,
                vrLuminance = cfg.vrLuminance,
                vrFocused = cfg.vrFocused,
                micMuted = cfg.micMuted,
                vrTextMode = cfg.vrTextMode,
                virtualCtrlMode = cfg.virtualCtrlMode,
                inputProfile = cfg.inputProfile,
                rightTurnMode = cfg.rightTurnMode,
            )
        }, "Desk2XR-VrCfgSend").start()
    }

    private fun clearPtsRing() {
        synchronized(ptsRingLock) {
            for (i in 0 until PTS_RING_SIZE) {
                ptsRing[i] = null
            }
            ptsRingIdx = 0
        }
    }

    private fun startDrainThread(mc: MediaCodec) {
        stopDrainThread()
        decoderDrainRunning.set(true)
        val dt = Thread({
            runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_DISPLAY) }
            val bufInfo = MediaCodec.BufferInfo()
            val nextInfo = MediaCodec.BufferInfo()
            while (decoderDrainRunning.get() && active.get() && activeDecoder === mc && !Thread.currentThread().isInterrupted) {
                try {
                    var outIdx = mc.dequeueOutputBuffer(bufInfo, 12_000L)
                    if (outIdx >= 0) {
                        var nextIdx = mc.dequeueOutputBuffer(nextInfo, 0L)
                        while (nextIdx >= 0) {
                            runCatching { mc.releaseOutputBuffer(outIdx, false) }
                            statsDroppedFramesAtomic.incrementAndGet()
                            bufInfo.set(nextInfo.offset, nextInfo.size, nextInfo.presentationTimeUs, nextInfo.flags)
                            outIdx = nextIdx
                            nextIdx = mc.dequeueOutputBuffer(nextInfo, 0L)
                        }
                        val latestPtsUs = bufInfo.presentationTimeUs
                        var matchedMeta: FrameRenderMeta? = null
                        synchronized(ptsRingLock) {
                            for (i in 0 until PTS_RING_SIZE) {
                                val m = ptsRing[i]
                                if (m != null && m.ptsUs == latestPtsUs) {
                                    matchedMeta = m
                                    break
                                }
                            }
                        }
                        var stopDrain = false
                        synchronized(decoderLock) {
                            if (!active.get() || activeDecoder !== mc) {
                                runCatching { mc.releaseOutputBuffer(outIdx, false) }
                                stopDrain = true
                            } else {
                                pendingFrame?.let { prev ->
                                    runCatching { prev.decoder.releaseOutputBuffer(prev.outIdx, false) }
                                    statsDroppedFramesAtomic.incrementAndGet()
                                }
                                pendingFrame = PendingDecodedFrame(outIdx, latestPtsUs, matchedMeta, mc)
                            }
                        }
                        if (stopDrain) break
                    } else if (outIdx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                        continue
                    }
                } catch (_: InterruptedException) {
                    break
                } catch (_: Throwable) {
                    if (!decoderDrainRunning.get() || !active.get() || activeDecoder !== mc) {
                        break
                    }
                }
            }
        }, "Desk2XR-VrDecDrain").apply {
            isDaemon = true
            start()
        }
        drainThread = dt
    }

    private fun stopDrainThread(maxJoinMs: Long = 1500L) {
        decoderDrainRunning.set(false)
        val dt = drainThread
        drainThread = null
        dt?.interrupt()
        if (dt != null && Thread.currentThread() !== dt) {
            runCatching { dt.join(maxJoinMs) }
        }
    }

    private fun releaseDecoderLocked(mc: MediaCodec?) {
        pendingFrame?.let { pf ->
            runCatching { pf.decoder.releaseOutputBuffer(pf.outIdx, false) }
        }
        pendingFrame = null
        if (mc != null) {
            runCatching { mc.flush() }
            runCatching { mc.stop() }
            runCatching { mc.release() }
        }
        if (activeDecoder === mc) {
            activeDecoder = null
        }
    }

    private fun detachAndDisposeSurfaceEntity(ent: SurfaceEntity?, comp: InteractableComponent?, wasAttached: Boolean) {
        if (ent == null) return
        val detachAction = Runnable {
            if (comp != null && wasAttached) runCatching { ent.removeComponent(comp) }
            runCatching { ent.setEnabled(false) }
            runCatching { ent.parent = null }
            @Suppress("DEPRECATION")
            runCatching { ent.dispose() }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            detachAction.run()
        } else {
            mainHandler.post(detachAction)
        }
    }

    fun emergencyReleaseCodec() {
        runCatching { active.set(false) }
        runCatching { currentSocket?.close() }
        runCatching { streamThread?.interrupt() }
        runCatching { stopDrainThread(300L) }
        runCatching {
            synchronized(decoderLock) {
                releaseDecoderLocked(activeDecoder)
            }
        }
        runCatching { clearPtsRing() }
        lastAppliedQuadPose = null
    }

    fun stop() {
        val wasActive = active.getAndSet(false)
        onVrSurfaceHoverChangedCallback = null
        onVrEscapePressedCallback = null
        onVrVSyncTickCallback = null
        onVrMicGestureTriggeredCallback = null
        onVrDanceLockGestureTriggeredCallback = null
        vrEscapeHeld = false
        vrVisualHidden = false
        AudioBridge.pcvrMicMutedGate = false
        stopChoreographerLoop()
        poseBridge?.stop()
        poseBridge = null
        try {
            currentSocket?.close()
        } catch (_: Throwable) {}
        currentSocket = null
        val t = streamThread
        t?.interrupt()
        if (t != null && Thread.currentThread() !== t) {
            try {
                t.join(2500L)
            } catch (_: InterruptedException) {}
        }
        streamThread = null
        stopDrainThread()
        synchronized(decoderLock) {
            releaseDecoderLocked(activeDecoder)
        }
        clearPtsRing()
        lastAppliedQuadPose = null
        activePercToActProvider = null
        activeHeadActProvider = null
        activeMpuProvider = null
        val comp = surfaceInteractable
        val wasAttached = surfaceInteractableAttached
        surfaceInteractable = null
        surfaceInteractableAttached = false
        val ent = surfaceEntity
        surfaceEntity = null
        detachAndDisposeSurfaceEntity(ent, comp, wasAttached)
        if (wasActive) {
            lastStatus = "stopped"
        }
        fireOnStoppedOnce()
    }

    private fun fireOnStoppedOnce() {
        val cb = onStoppedCallback ?: return
        onStoppedCallback = null
        if (Looper.myLooper() == Looper.getMainLooper()) {
            cb()
        } else {
            mainHandler.post { cb() }
        }
    }

    private fun quatFromForward(fwdRaw: Vector3): Quaternion {
        val len = kotlin.math.sqrt(fwdRaw.x * fwdRaw.x + fwdRaw.y * fwdRaw.y + fwdRaw.z * fwdRaw.z)
        if (!len.isFinite() || len < 1e-5f) return Quaternion.Identity
        val fx = fwdRaw.x / len; val fy = fwdRaw.y / len; val fz = fwdRaw.z / len
        val dot = (-fz).coerceIn(-1f, 1f)
        if (dot > 0.9999f) return Quaternion.Identity
        if (dot < -0.9999f) return Quaternion(0f, 1f, 0f, 0f)
        val cx = fy; val cy = -fx; val cz = 0f
        val qw = 1f + dot
        val norm = kotlin.math.sqrt(cx * cx + cy * cy + cz * cz + qw * qw)
        if (!norm.isFinite() || norm < 1e-6f) return Quaternion.Identity
        return Quaternion(cx / norm, cy / norm, cz / norm, qw / norm)
    }

    private fun computeHeadLockedPose(
        headPoseInActivitySpace: Pose?,
        distUnits: Float,
        offsetYUnits: Float = 0f,
    ): Pose {
        val base = headPoseInActivitySpace ?: return Pose(Vector3(0f, offsetYUnits, -distUnits), Quaternion.Identity)
        val offset = base.rotation * Vector3(0f, offsetYUnits, -distUnits)
        val targetPos = Vector3(
            base.translation.x + offset.x,
            base.translation.y + offset.y,
            base.translation.z + offset.z,
        )
        return Pose(targetPos, base.rotation)
    }

    private fun notifyStatus(status: String, cb: ((String) -> Unit)?) {
        lastStatus = status
        if (cb != null) {
            mainHandler.post { cb(status) }
        }
    }

    private fun startChoreographerLoop(entity: SurfaceEntity) {
        stopChoreographerLoop()
        val loggedFirst = AtomicBoolean(false)
        val cb = object : Choreographer.FrameCallback {
            override fun doFrame(frameTimeNanos: Long) {
                if (!active.get() || surfaceEntity !== entity) {
                    choreographerCallback = null
                    return
                }
                Choreographer.getInstance().postFrameCallback(this)
                onVrVSyncTickCallback?.invoke()
                val pf: PendingDecodedFrame
                synchronized(decoderLock) {
                    val taken = pendingFrame ?: return
                    pendingFrame = null
                    pf = taken
                }
                if (vrVisualHidden) {
                    synchronized(decoderLock) {
                        if (activeDecoder === pf.decoder) {
                            runCatching { pf.decoder.releaseOutputBuffer(pf.outIdx, false) }
                        }
                    }
                    return
                }
                val bridge = poseBridge
                val meta = pf.meta
                val renderPercPose: Pose? = if (bridge != null && meta != null && !meta.isTestPattern) {
                    bridge.vrPoseToPerceptionPose(meta.vrPos, meta.vrQuat, meta.poseSeq)
                        ?: bridge.lookupPose(meta.poseSeq)
                } else if (bridge != null && meta != null) {
                    bridge.lookupPose(meta.poseSeq)
                } else {
                    null
                }
                if (bridge != null && meta != null) {
                    metaHitCount.incrementAndGet()
                    val sentQ = bridge.lookupVrQuat(meta.poseSeq)
                    if (sentQ != null) {
                        val mq = meta.vrQuat
                        val dot = abs(sentQ.x * mq.x + sentQ.y * mq.y + sentQ.z * mq.z + sentQ.w * mq.w).coerceIn(0f, 1f)
                        val errMdeg = Math.toDegrees((2.0 * acos(dot.toDouble()))).times(1000.0).toInt()
                        while (true) {
                            val cur = maxErrMdeg.get()
                            if (errMdeg <= cur || maxErrMdeg.compareAndSet(cur, errMdeg)) break
                        }
                        while (true) {
                            val cur = liveMaxErrMdeg.get()
                            if (errMdeg <= cur || liveMaxErrMdeg.compareAndSet(cur, errMdeg)) break
                        }
                    }
                }
                val percToAct = activePercToActProvider
                val headActFallback = activeHeadActProvider
                val mpuFn = activeMpuProvider
                val headAct = (if (renderPercPose != null && percToAct != null) {
                    runCatching { percToAct(renderPercPose) }.getOrNull()
                } else null) ?: runCatching { headActFallback?.invoke() }.getOrNull()
                if (headAct != null) {
                    val liveMpu = runCatching { mpuFn?.invoke() ?: 1f }.getOrDefault(1f)
                        .takeIf { it.isFinite() && it in 0.15f..3.0f } ?: 1f
                    val (_, _, offYM) = VrOpticsCalibration.computeQuadMeters(currentConfig.deviceOptics, QUAD_DISTANCE_M)
                    val quadPose = computeHeadLockedPose(headAct, QUAD_DISTANCE_M / liveMpu, offYM / liveMpu)
                    val prevPose = lastAppliedQuadPose
                    val unchanged = prevPose != null && run {
                        val dx = quadPose.translation.x - prevPose.translation.x
                        val dy = quadPose.translation.y - prevPose.translation.y
                        val dz = quadPose.translation.z - prevPose.translation.z
                        val posUnchanged = (dx * dx + dy * dy + dz * dz) < (0.0015f * 0.0015f)
                        val qDot = abs(
                            quadPose.rotation.x * prevPose.rotation.x +
                                quadPose.rotation.y * prevPose.rotation.y +
                                quadPose.rotation.z * prevPose.rotation.z +
                                quadPose.rotation.w * prevPose.rotation.w,
                        )
                        posUnchanged && (1f - qDot) < 1e-7f
                    }
                    if (!unchanged) {
                        runCatching { entity.setPose(quadPose, Space.ACTIVITY) }
                        lastAppliedQuadPose = quadPose
                    }
                    poseOkCount.incrementAndGet()
                } else {
                    poseNullCount.incrementAndGet()
                }
                // Release decoded buffer right after setPose in the same Choreographer VSync frame.
                synchronized(decoderLock) {
                    if (active.get() && activeDecoder === pf.decoder) {
                        runCatching { pf.decoder.releaseOutputBuffer(pf.outIdx, true) }
                    }
                }
                statsDecFramesAtomic.incrementAndGet()
                liveDecFramesAtomic.incrementAndGet()
                if (loggedFirst.compareAndSet(false, true)) {
                    Log.i(TAG, "First VR frame rendered (Choreographer VSync): testPattern=${meta?.isTestPattern} metaHit=${meta != null}")
                }
            }
        }
        choreographerCallback = cb
        val postStart = Runnable {
            if (active.get() && choreographerCallback === cb) {
                Choreographer.getInstance().postFrameCallback(cb)
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            postStart.run()
        } else {
            mainHandler.post(postStart)
        }
    }

    private fun stopChoreographerLoop() {
        val cb = choreographerCallback ?: return
        choreographerCallback = null
        val removeAct = Runnable {
            runCatching { Choreographer.getInstance().removeFrameCallback(cb) }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            removeAct.run()
        } else {
            mainHandler.post(removeAct)
        }
    }

    private fun runVrStreamLoop(
        arDeviceProvider: () -> ArDevice?,
        headPoseInActivitySpaceProvider: () -> Pose?,
        perceptionToActivitySpaceProvider: (Pose) -> Pose?,
        metersPerUnitProvider: () -> Float,
        leftHandProvider: () -> Hand.State?,
        rightHandProvider: () -> Hand.State?,
        entity: SurfaceEntity,
        surface: Surface,
        hostIp: String,
        hostPort: Int,
        authToken: String,
        isUsbWired: Boolean,
        codec: String,
        onStatusChanged: ((String) -> Unit)?,
    ) {
        var decoder: MediaCodec? = null
        var decoderCodecId = -1
        var decoderW = 0
        var decoderH = 0
        val tcpWriteLock = Any()
        runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_DISPLAY) }

        try {
            val cfg = currentConfig
            val optQuery = buildString {
                if (cfg.deviceOptics.valid) {
                    append(String.format(Locale.US, "&tan_h=%.5f&tan_u=%.5f&tan_d=%.5f&ipd=%.5f&overscan=%.4f",
                        cfg.deviceOptics.tanHalfH,
                        cfg.deviceOptics.tanUp,
                        cfg.deviceOptics.tanDown,
                        cfg.deviceOptics.ipdMeters,
                        cfg.deviceOptics.overscanScale))
                }
                if (cfg.deviceOptics.valid || abs(cfg.hudFitScale - 1.0f) > 1e-3f) {
                    append(String.format(Locale.US, "&fov_zoom=%.3f", cfg.hudFitScale))
                }
            }
            val path = "/stream?type=vr&tier=${cfg.qualityTier}&luminance=${String.format(Locale.US, "%.3f", cfg.vrLuminance)}" +
                "&cutout=${cfg.cutoutMode}&test_pattern=${if (cfg.testPattern) 1 else 0}&codec=$codec$optQuery"
            val sock = Desk2XRNet.connectTcp(hostIp, hostPort, 4000) { s ->
                currentSocket = s
                s.tcpNoDelay = true
                s.soTimeout = 2000
            }
            currentSocket = sock
            sock.tcpNoDelay = true
            sock.soTimeout = 2000

            val out: OutputStream = sock.getOutputStream()
            val req = buildString {
                append("GET ").append(path).append(" HTTP/1.1\r\n")
                append("Host: ").append(hostIp).append(':').append(hostPort).append("\r\n")
                append("Authorization: Bearer ").append(authToken).append("\r\n")
                append("X-Desk2XR-Input-Enc: aes256gcm\r\n")
                append("X-Desk2XR-Proto: 2\r\n")
                append("Connection: close\r\n\r\n")
            }
            out.write(req.toByteArray(Charsets.UTF_8))
            out.flush()

            val bis = BufferedInputStream(sock.getInputStream(), 256 * 1024)
            val (statusLine, headers) = readHttpHeaders(bis)
            if (!statusLine.contains(" 200 ")) {
                throw IllegalStateException("VR stream HTTP rejected: $statusLine")
            }

            var udpPort = hostPort + 1
            var udpSessionKey = 0L
            headers["x-desk2xr-udp-input"]?.split(',')?.let { parts ->
                if (parts.size == 2) {
                    udpPort = parts[0].trim().toIntOrNull() ?: udpPort
                    udpSessionKey = parts[1].trim().toULongOrNull(16)?.toLong() ?: 0L
                }
            }
            val nonceHex = headers["x-desk2xr-input-nonce"].orEmpty()
            val ctrlKey = StreamWireCodec.deriveV2ChannelAesKey(
                authToken, nonceHex, Desk2XRProtocol.DIR_C2H, Desk2XRProtocol.CHAN_CONTROL
            )

            val bridge = FullSpaceVrPoseBridge(
                arDeviceProvider = arDeviceProvider,
                leftHandProvider = leftHandProvider,
                rightHandProvider = rightHandProvider,
                hostIp = hostIp,
                udpPort = udpPort,
                isUsbWired = isUsbWired,
                udpSessionKey = udpSessionKey,
                ctrlKey = ctrlKey,
                tcpOutputStream = out,
                tcpWriteLock = tcpWriteLock,
                initialSeatedMode = cfg.seatedMode,
                initialHandAimMode = cfg.handAimMode,
                initialRightTurnUseStickX = MonitorControlPrefs.resolvePcvrRightTurnUsesThumbstickX(
                    inputProfile = cfg.inputProfile,
                    rightTurnMode = cfg.rightTurnMode,
                    activeVrAppName = cfg.activeVrAppName,
                ),
                initialEffectiveGenericProfile = MonitorControlPrefs.resolvePcvrEffectiveGenericProfile(
                    inputProfile = cfg.inputProfile,
                    activeVrAppName = cfg.activeVrAppName,
                ),
                initialDanceLockActive = cfg.danceLock,
                initialPushFrameMaxYawRad = cfg.pushFrameMaxYawRad,
                initialPushFrameMaxPitchRad = cfg.pushFrameMaxPitchRad,
                onLeftRingToggleFired = { onVrMicGestureTriggeredCallback?.invoke() },
                onLeftPinkyDanceLockToggle = { onVrDanceLockGestureTriggeredCallback?.invoke() },
                onSurfaceRayDemandChanged = { demand -> setHandPrePinchRayActive(demand) },
            )
            poseBridge = bridge
            bridge.start()
            bridge.sendSessionConfig(
                qualityTier = cfg.qualityTier,
                cutoutMode = cfg.cutoutMode,
                testPattern = cfg.testPattern,
                danceLock = cfg.danceLock,
                vrLuminance = cfg.vrLuminance,
                vrFocused = cfg.vrFocused,
                micMuted = cfg.micMuted,
                vrTextMode = cfg.vrTextMode,
                virtualCtrlMode = cfg.virtualCtrlMode,
                inputProfile = cfg.inputProfile,
                rightTurnMode = cfg.rightTurnMode,
            )
            notifyStatus("streaming", onStatusChanged)

            val hdrBytes = ByteArray(HEADER_BYTES)
            val hdrBuf = ByteBuffer.wrap(hdrBytes).order(ByteOrder.LITTLE_ENDIAN)
            var payloadBuf = ByteArray(128 * 1024)
            var statsStartMs = System.currentTimeMillis()
            var statsRxFrames = 0
            var statsBytes = 0L
            var liveStatsStartMs = statsStartMs
            var liveRxFrames = 0
            var liveBytes = 0L

            while (active.get() && !Thread.currentThread().isInterrupted) {
                readExact(bis, hdrBytes, HEADER_BYTES)
                hdrBuf.rewind()
                val magic = hdrBuf.int
                if (magic != Desk2XRProtocol.KDVR_MAGIC) {
                    throw IllegalStateException("Bad KDVR magic: 0x${magic.toString(16)}")
                }
                val flags = hdrBuf.short.toInt() and 0xFFFF
                val width = hdrBuf.short.toInt() and 0xFFFF
                val height = hdrBuf.short.toInt() and 0xFFFF
                val codecId = hdrBuf.get().toInt() and 0xFF
                hdrBuf.get() // quality_tier
                hdrBuf.int   // frame_id
                val framePoseSeq = hdrBuf.int
                val hqx = hdrBuf.float; val hqy = hdrBuf.float; val hqz = hdrBuf.float; val hqw = hdrBuf.float
                val hpx = hdrBuf.float; val hpy = hdrBuf.float; val hpz = hdrBuf.float
                val ptsUs = hdrBuf.long
                val payloadLen = hdrBuf.int
                hdrBuf.int // reserved

                if (payloadLen < 0 || payloadLen > 8 * 1024 * 1024) {
                    throw IllegalStateException("Invalid KDVR payload length: $payloadLen")
                }
                if (payloadLen == 0 || (flags and Desk2XRProtocol.KDVR_FLAG_IDLE_KEEPALIVE) != 0) {
                    continue
                }
                if (payloadBuf.size < payloadLen) {
                    payloadBuf = ByteArray(payloadLen + 32 * 1024)
                }
                readExact(bis, payloadBuf, payloadLen)

                val needNewDecoder = (decoder == null) ||
                    (codecId != decoderCodecId) ||
                    (width != decoderW) ||
                    (height != decoderH) ||
                    ((flags and Desk2XRProtocol.KDVR_FLAG_RES_CHANGED) != 0)
                if (needNewDecoder && width >= 64 && height >= 64) {
                    stopDrainThread()
                    var aborted = false
                    var startedDecoder: MediaCodec? = null
                    synchronized(decoderLock) {
                        releaseDecoderLocked(decoder)
                        decoder = null
                        clearPtsRing()
                        if (!active.get()) {
                            aborted = true
                        } else {
                            val tierTargetFps = when (currentConfig.qualityTier) {
                                MonitorControlPrefs.PCVR_TIER_SMOOTH_90 -> 90
                                MonitorControlPrefs.PCVR_TIER_LIGHT -> 60
                                else -> 72
                            }
                            val created = createLowLatencyDecoder(codecId, width, height, surface, tierTargetFps)
                            decoder = created
                            activeDecoder = created
                            startedDecoder = created
                        }
                    }
                    if (aborted) break
                    decoderCodecId = codecId
                    decoderW = width
                    decoderH = height
                    startedDecoder?.let { startDrainThread(it) }
                }
                statsRxFrames++
                statsBytes += (HEADER_BYTES + payloadLen).toLong()
                liveRxFrames++
                liveBytes += (HEADER_BYTES + payloadLen).toLong()

                val isTestPat = (flags and Desk2XRProtocol.KDVR_FLAG_TEST_PATTERN) != 0
                synchronized(ptsRingLock) {
                    ptsRing[ptsRingIdx] = FrameRenderMeta(
                        ptsUs = ptsUs,
                        poseSeq = framePoseSeq,
                        vrPos = Vector3(hpx, hpy, hpz),
                        vrQuat = Quaternion(hqx, hqy, hqz, hqw),
                        isTestPattern = isTestPat,
                    )
                    ptsRingIdx = (ptsRingIdx + 1) % PTS_RING_SIZE
                }

                val mc = decoder ?: continue
                synchronized(decoderLock) {
                    if (!active.get() || activeDecoder !== mc) return@synchronized
                    val inIdx = mc.dequeueInputBuffer(2_000L)
                    if (inIdx >= 0) {
                        mc.getInputBuffer(inIdx)?.apply {
                            clear()
                            put(payloadBuf, 0, payloadLen)
                        }
                        val isKey = (flags and Desk2XRProtocol.KDVR_FLAG_KEYFRAME) != 0
                        val mcFlags = if (isKey) MediaCodec.BUFFER_FLAG_KEY_FRAME else 0
                        mc.queueInputBuffer(inIdx, 0, payloadLen, ptsUs, mcFlags)
                    }
                }

                val nowStatsMs = System.currentTimeMillis()
                val liveElapsedMs = nowStatsMs - liveStatsStartMs
                if (liveElapsedMs >= 1000L) {
                    val liveSec = liveElapsedMs / 1000.0
                    liveVrRxFps = (liveRxFrames / liveSec).toFloat()
                    liveVrDecFps = (liveDecFramesAtomic.getAndSet(0) / liveSec).toFloat()
                    liveVrMbps = ((liveBytes * 8.0) / (liveSec * 1_000_000.0)).toFloat()
                    liveVrErrDeg = (liveMaxErrMdeg.getAndSet(0) / 1000.0).toFloat()
                    liveStatsStartMs = nowStatsMs
                    liveRxFrames = 0
                    liveBytes = 0L
                }
                val elapsedMs = nowStatsMs - statsStartMs
                if (elapsedMs >= 5000L) {
                    val sec = elapsedMs / 1000.0
                    val rxFps = statsRxFrames / sec
                    val decFps = statsDecFramesAtomic.getAndSet(0) / sec
                    val dropped = statsDroppedFramesAtomic.getAndSet(0)
                    val mbps = (statsBytes * 8.0) / (sec * 1_000_000.0)
                    val pOk = poseOkCount.getAndSet(0)
                    val pNull = poseNullCount.getAndSet(0)
                    val mHit = metaHitCount.getAndSet(0)
                    val errDeg = maxErrMdeg.getAndSet(0) / 1000.0
                    Log.i(
                        TAG,
                        "VR STATS ${width}x${height} | rx=${"%.1f".format(rxFps)}fps dec=${"%.1f".format(decFps)}fps " +
                            "drop=$dropped | ${"%.2f".format(mbps)} Mbps | poseOk=$pOk poseNull=$pNull metaHit=$mHit errDeg=${"%.2f".format(errDeg)}"
                    )
                    statsStartMs = nowStatsMs
                    statsRxFrames = 0
                    statsBytes = 0L
                }
            }
        } catch (t: Throwable) {
            if (active.get()) {
                Log.w(TAG, "VR stream ended: ${t.message}")
                notifyStatus("error: ${t.message}", onStatusChanged)
            }
        } finally {
            stopChoreographerLoop()
            stopDrainThread()
            synchronized(decoderLock) {
                releaseDecoderLocked(decoder)
                decoder = null
            }
            clearPtsRing()
            lastAppliedQuadPose = null
            poseBridge?.stop()
            poseBridge = null
            runCatching { currentSocket?.close() }
            currentSocket = null
            if (active.getAndSet(false)) {
                liveVrRxFps = 0f
                liveVrDecFps = 0f
                liveVrMbps = 0f
                liveVrErrDeg = 0f
                liveDecFramesAtomic.set(0)
                liveMaxErrMdeg.set(0)
                AudioBridge.pcvrMicMutedGate = false
                vrVisualHidden = false
                handPrePinchRayActive = false
                onVrSurfaceHoverChangedCallback = null
        onVrEscapePressedCallback = null
                onVrVSyncTickCallback = null
                activePercToActProvider = null
                activeHeadActProvider = null
                activeMpuProvider = null
                val comp = surfaceInteractable
                val wasAttached = surfaceInteractableAttached
                surfaceInteractable = null
                surfaceInteractableAttached = false
                val ent = surfaceEntity
                surfaceEntity = null
                detachAndDisposeSurfaceEntity(ent, comp, wasAttached)
                fireOnStoppedOnce()
            }
        }
    }

    private fun createLowLatencyDecoder(
        codecId: Int,
        width: Int,
        height: Int,
        surface: Surface,
        targetFps: Int = 72,
    ): MediaCodec {
        val mime = when (codecId) {
            1, 2 -> MediaFormat.MIMETYPE_VIDEO_HEVC
            3 -> "video/av01"
            else -> MediaFormat.MIMETYPE_VIDEO_AVC
        }
        val (mc, decName) = if (codecId == 1 || codecId == 2) {
            pickPreferredHevcDecoder(mime)
        } else {
            val created = MediaCodec.createDecoderByType(mime)
            created to created.name
        }
        val normFps = targetFps.coerceIn(30, 120)
        val fmt = MediaFormat.createVideoFormat(mime, width, height).apply {
            setInteger(MediaFormat.KEY_LOW_LATENCY, 1)
            setInteger(MediaFormat.KEY_PRIORITY, 0)
            setInteger(MediaFormat.KEY_FRAME_RATE, normFps)
            setInteger(MediaFormat.KEY_OPERATING_RATE, maxOf(normFps, 90))
            setInteger(MediaFormat.KEY_COLOR_STANDARD, MediaFormat.COLOR_STANDARD_BT709)
            setInteger(MediaFormat.KEY_COLOR_RANGE, MediaFormat.COLOR_RANGE_LIMITED)
            setInteger(MediaFormat.KEY_COLOR_TRANSFER, MediaFormat.COLOR_TRANSFER_SDR_VIDEO)
            if (decName.contains("qti", ignoreCase = true) || decName.contains("qcom", ignoreCase = true)) {
                setInteger("vendor.qti-ext-dec-low-latency.enable", 1)
                setInteger("vendor.qti-ext-dec-picture-order.enable", if (decName.startsWith("c2.", ignoreCase = true)) 1 else 0)
                setInteger("vendor.qti-ext-dec-frame-drop.enable", 1)
            }
        }
        mc.configure(fmt, surface, null, 0)
        mc.start()
        runCatching {
            mc.setParameters(Bundle().apply {
                putInt(MediaCodec.PARAMETER_KEY_LOW_LATENCY, 1)
                putInt("priority", 0)
            })
        }
        return mc
    }

    private fun pickPreferredHevcDecoder(mime: String): Pair<MediaCodec, String> {
        return try {
            val list = MediaCodecList(MediaCodecList.REGULAR_CODECS)
            val preferred = list.codecInfos.firstOrNull {
                !it.isEncoder && it.name.equals("c2.qti.hevc.decoder.low_latency", ignoreCase = true)
            }
            if (preferred != null) {
                MediaCodec.createByCodecName(preferred.name) to preferred.name
            } else {
                val created = MediaCodec.createDecoderByType(mime)
                created to created.name
            }
        } catch (_: Throwable) {
            val created = MediaCodec.createDecoderByType(mime)
            created to created.name
        }
    }

    private fun readHttpHeaders(input: InputStream): Pair<String, Map<String, String>> {
        val baos = ByteArrayOutputStream(512)
        var state = 0
        while (baos.size() < 16384) {
            val b = input.read()
            if (b < 0) throw EOFException("EOF while reading VR HTTP headers")
            baos.write(b)
            state = when {
                b == '\r'.code && (state == 0 || state == 2) -> state + 1
                b == '\n'.code && (state == 1 || state == 3) -> state + 1
                else -> 0
            }
            if (state == 4) break
        }
        val lines = baos.toString("UTF-8").split("\r\n")
        val statusLine = lines.firstOrNull().orEmpty()
        val map = LinkedHashMap<String, String>()
        for (i in 1 until lines.size) {
            val ln = lines[i]
            val idx = ln.indexOf(':')
            if (idx > 0) {
                map[ln.substring(0, idx).trim().lowercase()] = ln.substring(idx + 1).trim()
            }
        }
        return statusLine to map
    }

    private fun readExact(input: InputStream, dst: ByteArray, len: Int) {
        var off = 0
        while (off < len) {
            val n = input.read(dst, off, len - off)
            if (n < 0) throw EOFException("EOF in VR stream ($off/$len)")
            off += n
        }
    }
}
