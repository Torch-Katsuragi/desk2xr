package com.k_root.desk2xr

import android.os.SystemClock
import android.util.Log
import androidx.xr.arcore.ArDevice
import androidx.xr.arcore.Hand
import androidx.xr.runtime.math.Pose
import androidx.xr.runtime.math.Quaternion
import androidx.xr.runtime.math.Vector3
import java.io.OutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong
import java.util.concurrent.atomic.AtomicLongArray
import javax.crypto.spec.SecretKeySpec
import kotlin.math.abs
import kotlin.math.acos
import kotlin.math.asin
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * Samples ArDevice 6DoF head poses, applies a unified seated/standing floor calibration
 * and recenter transform (shared between HMD and both hands), computes filtered velocity
 * strictly on changed samples (eliminating sawtooth prediction wobble), and transmits
 * encrypted UDP KUE2 (Wi-Fi) or TCP KDE2 (USB adb reverse fallback).
 */
internal class FullSpaceVrPoseBridge(
    private val arDeviceProvider: () -> ArDevice?,
    private val leftHandProvider: () -> Hand.State?,
    private val rightHandProvider: () -> Hand.State?,
    private val hostIp: String,
    private val udpPort: Int,
    private val isUsbWired: Boolean,
    private val udpSessionKey: Long,
    private val ctrlKey: SecretKeySpec?,
    private val tcpOutputStream: OutputStream?,
    private val tcpWriteLock: Any,
    initialSeatedMode: Boolean = true,
    initialHandAimMode: Int = MonitorControlPrefs.PCVR_HAND_AIM_PRE_PINCH,
    initialRightTurnUseStickX: Boolean = false,
    initialEffectiveGenericProfile: Boolean = false,
    initialDanceLockActive: Boolean = false,
    initialPushFrameMaxYawRad: Float = 0f,
    initialPushFrameMaxPitchRad: Float = 0f,
    private val onLeftRingToggleFired: (() -> Unit)? = null,
    private val onLeftPinkyDanceLockToggle: (() -> Unit)? = null,
    private val onSurfaceRayDemandChanged: ((Boolean) -> Unit)? = null,
) {
    internal data class CalibrationEpoch(
        val epochId: Int,
        val anchorPos: Vector3,
        val invYawQuat: Quaternion,
        val yawQuat: Quaternion,
        val targetEyeHeightM: Float,
        val seatedMode: Boolean,
    ) {
        fun perceptionToVrHmd(
            p: Pose,
            fpsYaw: Float = 0f,
            fpsPitch: Float = 0f,
            fallbackHeadYaw: Float = 0f,
        ): Pose {
            val qHeadRel = qNormalize(qMul(invYawQuat, p.rotation))
            val vrQuat = if (abs(fpsYaw) < 1e-5f && abs(fpsPitch) < 1e-5f) {
                qHeadRel
            } else {
                val headYawRad = extractYawRad(qHeadRel, fallbackHeadYaw)
                val qHeadYaw = quatYaw(headYawRad)
                val qHeadPR = qNormalize(qMul(qConj(qHeadYaw), qHeadRel))
                val qTotalYaw = qNormalize(qMul(quatYaw(fpsYaw), qHeadYaw))
                qNormalize(qMul(qTotalYaw, qMul(quatPitch(fpsPitch), qHeadPR)))
            }
            if (seatedMode) {
                // Pivot the seated HMD eye pose around the anatomical neck-head joint so tilting
                // never sways the avatar torso and looking down never lifts the neck onto tiptoes.
                val eyeFromNeck = qRotate(vrQuat, Vector3(0f, NECK_TO_EYE_UP_M, -NECK_TO_EYE_FWD_M))
                val eyePos = Vector3(
                    eyeFromNeck.x,
                    (targetEyeHeightM - NECK_TO_EYE_UP_M) + eyeFromNeck.y,
                    eyeFromNeck.z,
                )
                return Pose(eyePos, vrQuat)
            }
            val rel = Vector3(
                p.translation.x - anchorPos.x,
                p.translation.y - anchorPos.y,
                p.translation.z - anchorPos.z,
            )
            val rotPos = qRotate(invYawQuat, rel)
            val yVr = (rotPos.y + targetEyeHeightM).coerceIn(STANDING_Y_MIN_M, STANDING_Y_MAX_M)
            return Pose(Vector3(rotPos.x, yVr, rotPos.z), vrQuat)
        }

        fun perceptionToVrHand(p: Pose, curHeadPos: Vector3): Pose {
            val refOrigin = if (seatedMode) curHeadPos else anchorPos
            val rel = Vector3(
                p.translation.x - refOrigin.x,
                p.translation.y - refOrigin.y,
                p.translation.z - refOrigin.z,
            )
            val rotPos = qRotate(invYawQuat, rel)
            val vrQuat = qNormalize(qMul(invYawQuat, p.rotation))
            return Pose(Vector3(rotPos.x, rotPos.y + targetEyeHeightM, rotPos.z), vrQuat)
        }

        fun perceptionToVrHandWithView(
            p: Pose,
            curHeadPos: Vector3,
            vrHmdPos: Vector3,
            qViewFromPerc: Quaternion,
        ): Pose {
            val relFromHead = Vector3(
                p.translation.x - curHeadPos.x,
                p.translation.y - curHeadPos.y,
                p.translation.z - curHeadPos.z,
            )
            val rotRel = qRotate(qViewFromPerc, relFromHead)
            val vrPos = Vector3(
                vrHmdPos.x + rotRel.x,
                vrHmdPos.y + rotRel.y,
                vrHmdPos.z + rotRel.z,
            )
            val vrQuat = qNormalize(qMul(qViewFromPerc, p.rotation))
            return Pose(vrPos, vrQuat)
        }

        fun vrToPerception(vrPos: Vector3, vrQuat: Quaternion, fallbackPercPos: Vector3?): Pose {
            val outQuat = qNormalize(qMul(yawQuat, vrQuat))
            if (seatedMode) {
                // Pure 3DoF orientation anchor at the live physical head position.
                return Pose(fallbackPercPos ?: anchorPos, outQuat)
            }
            val unshifted = Vector3(vrPos.x, vrPos.y - targetEyeHeightM, vrPos.z)
            val percPos = qRotate(yawQuat, unshifted)
            val outPos = Vector3(
                anchorPos.x + percPos.x,
                anchorPos.y + percPos.y,
                anchorPos.z + percPos.z,
            )
            return Pose(outPos, outQuat)
        }
    }

    internal data class PoseHistorySample(
        val poseSeq: Int,
        val percPose: Pose,
        val vrQuat: Quaternion,
        val epoch: CalibrationEpoch?,
    )

    private val leftHandMapper = FullSpaceVrHandInputMapper(
        side = 0,
        onLeftRingToggleFired = onLeftRingToggleFired,
        onLeftPinkyDanceLockToggle = onLeftPinkyDanceLockToggle,
    )
    private val rightHandMapper = FullSpaceVrHandInputMapper(side = 1)
    private val surfaceRayDemandTracker = SurfaceRayDemandTracker()
    private val keySendExecutor = Executors.newSingleThreadExecutor { r ->
        Thread(r, "Desk2XR-VrKeySend").apply { isDaemon = true }
    }
    private val running = AtomicBoolean(false)
    private var senderThread: Thread? = null
    private var udpSocket: DatagramSocket? = null
    private var udpDestAddr: InetAddress? = null
    private var udpDestPort: Int = udpPort

    @Volatile
    private var leftRayOverride: FullSpaceVrHandInputMapper.SystemRayOverride? = null

    @Volatile
    private var rightRayOverride: FullSpaceVrHandInputMapper.SystemRayOverride? = null

    private val activeVrKbKeys = arrayOf(
        java.util.concurrent.ConcurrentHashMap.newKeySet<Int>(),
        java.util.concurrent.ConcurrentHashMap.newKeySet<Int>(),
    )

    private val kbMouseHandSuppressed = arrayOf(AtomicBoolean(false), AtomicBoolean(false))
    private val kbMouseActiveDebounceUntilMs = AtomicLongArray(2)
    private val kbAnchorResetGen = arrayOf(AtomicInteger(0), AtomicInteger(0))
    private val kbAnchorPercPos = arrayOfNulls<Vector3>(2)
    private val kbAbsentSinceMs = LongArray(2)
    private val kbWasAbsentLong = BooleanArray(2)
    private val kbWakeHitFrames = IntArray(2)

    private fun kbMouseSuppressSide(vk: Int): Int = when (vk) {
        0x57, 0x41, 0x53, 0x44, // W, A, S, D
        0x51, 0x45,             // Q, E
        0x10, 0xA0, 0xA1,       // Shift
        0x20,                   // Space
        0x43, 0x5A,             // C, Z
        0x4D, 0x56,             // M, V
        -> 0
        0x25, 0x27,             // Left, Right arrows
        -> 1
        else -> -1
    }

    private fun engageKbMouseSuppression(side: Int, nowUptime: Long) {
        if (side != 0 && side != 1) return
        val holdingGrip = if (side == 0) leftHandMapper.isGripHeld else rightHandMapper.isGripHeld
        if (!holdingGrip) {
            kbMouseHandSuppressed[side].set(true)
        }
        kbMouseActiveDebounceUntilMs.set(side, nowUptime + KB_MOUSE_ACTIVE_DEBOUNCE_MS)
        kbAnchorResetGen[side].incrementAndGet()
    }

    private fun clearKbMouseHandSuppressionSide(side: Int) {
        if (side != 0 && side != 1) return
        activeVrKbKeys[side].clear()
        kbMouseHandSuppressed[side].set(false)
        kbMouseActiveDebounceUntilMs.set(side, 0L)
        kbAnchorResetGen[side].incrementAndGet()
    }

    fun clearKbMouseHandSuppression() {
        clearKbMouseHandSuppressionSide(0)
        clearKbMouseHandSuppressionSide(1)
    }

    private fun evaluateSideSuppressed(
        side: Int,
        state: Hand.State?,
        headPos: Vector3,
        nowMs: Long,
        kbActive: Boolean,
    ): Boolean {
        if (!kbMouseHandSuppressed[side].get()) return false
        if (kbActive) {
            kbAnchorPercPos[side] = null
            kbWakeHitFrames[side] = 0
            kbAbsentSinceMs[side] = 0L
            kbWasAbsentLong[side] = false
            return true
        }
        val palm = FullSpaceVrHandInputMapper.readPalmPercPos(state)
        if (palm == null) {
            if (kbAbsentSinceMs[side] == 0L) {
                kbAbsentSinceMs[side] = nowMs
            } else if (nowMs - kbAbsentSinceMs[side] >= KB_MOUSE_WAKE_REAPPEAR_ABSENT_MS) {
                kbWasAbsentLong[side] = true
                kbAnchorPercPos[side] = null
            }
            kbWakeHitFrames[side] = 0
            return true
        }
        kbAbsentSinceMs[side] = 0L
        val relY = palm.y - headPos.y
        if (kbWasAbsentLong[side] && relY > KB_MOUSE_WAKE_REAPPEAR_RAISED_REL_Y_M) {
            kbWakeHitFrames[side]++
            if (kbWakeHitFrames[side] >= KB_MOUSE_WAKE_CONFIRM_FRAMES) {
                kbMouseHandSuppressed[side].set(false)
                kbAnchorPercPos[side] = null
                kbWasAbsentLong[side] = false
                kbWakeHitFrames[side] = 0
                Log.i(TAG, "hand side=$side kbMouse wake (reappeared raised relY=${"%.2f".format(relY)})")
                return false
            }
            return true
        }
        val anchor = kbAnchorPercPos[side]
        if (anchor == null) {
            kbAnchorPercPos[side] = palm
            kbWakeHitFrames[side] = 0
            return true
        }
        val dx = palm.x - anchor.x
        val dy = palm.y - anchor.y
        val dz = palm.z - anchor.z
        val disp = sqrt(dx * dx + dy * dy + dz * dz)
        if (!disp.isFinite() || disp > KB_MOUSE_WAKE_MAX_GLITCH_M) {
            kbWakeHitFrames[side] = 0
            return true
        }
        val dispThresh = if (kbWasAbsentLong[side]) KB_MOUSE_WAKE_REAPPEAR_DISP_M else KB_MOUSE_WAKE_DISP_M
        if (disp >= dispThresh || dy >= KB_MOUSE_WAKE_LIFT_Y_M) {
            kbWakeHitFrames[side]++
            if (kbWakeHitFrames[side] >= KB_MOUSE_WAKE_CONFIRM_FRAMES) {
                kbMouseHandSuppressed[side].set(false)
                kbAnchorPercPos[side] = null
                kbWasAbsentLong[side] = false
                kbWakeHitFrames[side] = 0
                Log.i(
                    TAG,
                    "hand side=$side kbMouse wake (dispMm=${(disp * 1000f).toInt()} liftMm=${(dy * 1000f).toInt()} reappeared=${kbWasAbsentLong[side]})",
                )
                return false
            }
        } else {
            kbWakeHitFrames[side] = 0
        }
        return true
    }

    private val poseSeq = AtomicInteger(0)
    private val udpSeq = AtomicInteger(0)
    private val tcpSeq = AtomicLong(0L)
    private val epochSeq = AtomicInteger(0)

    private val ringLock = Any()
    private val historyRing = arrayOfNulls<PoseHistorySample>(RING_SIZE)
    private var ringWriteIdx = 0

    private val fpsLookLock = Any()
    @Volatile
    private var fpsYawRad: Float = 0f
    @Volatile
    private var fpsPitchRad: Float = 0f
    private val fpsPoseDirty = AtomicBoolean(false)
    @Volatile
    private var latestVrQuat: Quaternion = Quaternion.Identity
    @Volatile
    private var latestSentPercPose: Pose = Pose(Vector3(0f, TARGET_EYE_HEIGHT_M, 0f), Quaternion.Identity)
    @Volatile
    private var latestSentVrHmdPose: Pose = Pose(Vector3(0f, TARGET_EYE_HEIGHT_M, 0f), Quaternion.Identity)
    @Volatile
    private var pushFrameMaxYawRad: Float = initialPushFrameMaxYawRad.coerceAtLeast(0f)
    @Volatile
    private var pushFrameMaxPitchRad: Float = initialPushFrameMaxPitchRad.coerceAtLeast(0f)
    private val pushFrameResetDirty = AtomicBoolean(false)
    private var lastPhysicalHeadYawRad: Float = 0f

    @Volatile
    private var seatedMode: Boolean = initialSeatedMode

    @Volatile
    private var activeCalib: CalibrationEpoch? = null

    @Volatile
    private var pendingRecenter: Boolean = false

    @Volatile
    var suppressVrHandClicks: Boolean = false

    @Volatile
    var palmSuppressHandSide: Int = -1 // -1 = none, 0 = left, 1 = right

    @Volatile
    var palmSuppressIndexOnly: Boolean = false

    @Volatile
    var handAimMode: Int = initialHandAimMode.coerceIn(0, 2)

    @Volatile
    var rightTurnUseThumbstickX: Boolean = initialRightTurnUseStickX

    @Volatile
    var effectiveGenericProfile: Boolean = initialEffectiveGenericProfile

    @Volatile
    private var danceLockActive: Boolean = initialDanceLockActive

    fun setDanceLockActive(locked: Boolean) {
        danceLockActive = locked
        if (locked) {
            clearKbMouseHandSuppression()
        }
    }

    fun updateSystemPointerRay(side: Int, percAimPose: Pose, isPinching: Boolean, nowUptimeMs: Long) {
        val ov = FullSpaceVrHandInputMapper.SystemRayOverride(percAimPose, isPinching, nowUptimeMs)
        if (side == 0) leftRayOverride = ov else rightRayOverride = ov
    }

    fun getStickGuideState(side: Int): FullSpaceVrHandInputMapper.StickGuideState =
        if (side == 0) leftHandMapper.stickGuideState else rightHandMapper.stickGuideState

    fun clearSystemPointerRay(side: Int) {
        if (side == 0) leftRayOverride = null else rightRayOverride = null
    }

    fun sendVrKeyEvent(vk: Int, down: Boolean, isExt: Boolean = false) {
        if (!running.get() || vk <= 0) return
        val nowUptime = SystemClock.uptimeMillis()
        val supSide = kbMouseSuppressSide(vk)
        if (!danceLockActive && supSide >= 0) {
            if (down) {
                activeVrKbKeys[supSide].add(vk)
            } else {
                activeVrKbKeys[supSide].remove(vk)
            }
            engageKbMouseSuppression(supSide, nowUptime)
        } else if (!danceLockActive && down && (vk == 0x1B || vk == 0x09 || vk == 0x52)) {
            if (activeVrKbKeys[0].isEmpty()) {
                clearKbMouseHandSuppressionSide(0)
            }
        }
        if (down && (vk == 0x1B || vk == 0x09 || vk == 0x52 || vk == 0x43 || vk == 0x5A ||
                vk == 0x4D || vk == 0x56 || vk == 0x20 || vk == 0x10 || vk == 0xA0 || vk == 0xA1)
        ) {
            Log.i(TAG, "VR key -> host vk=0x${vk.toString(16)} down=$down ext=$isExt")
        }
        val plain = ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN).apply {
            putShort(vk.toShort())
            put(if (down) 1.toByte() else 0.toByte())
            put((if (isExt) KEY_FLAG_EXTENDED else 0).toByte())
        }.array()
        keySendExecutor.execute {
            if (running.get()) {
                sendReliableInputPacket(plain)
            }
        }
    }

    fun sendVrTurnDelta(dx: Int, @Suppress("UNUSED_PARAMETER") dy: Int) {
        if (!running.get() || dx == 0 || danceLockActive) return
        engageKbMouseSuppression(1, SystemClock.uptimeMillis())
        val cdx = dx.coerceIn(-FPS_MAX_DELTA_PER_EVENT, FPS_MAX_DELTA_PER_EVENT)
        if (rightTurnUseThumbstickX) {
            val plain = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).apply {
                putShort(TURN_IMPULSE_MAGIC)
                putShort(cdx.toShort())
                putShort(0)
                putShort(0)
            }.array()
            keySendExecutor.execute {
                if (running.get()) {
                    sendHandInputPacket(plain)
                }
            }
            return
        }
        synchronized(fpsLookLock) {
            var nextYaw = fpsYawRad - cdx * FPS_MOUSE_RAD_PER_COUNT
            val pi = kotlin.math.PI.toFloat()
            val twoPi = pi * 2f
            while (nextYaw > pi) nextYaw -= twoPi
            while (nextYaw < -pi) nextYaw += twoPi
            fpsYawRad = nextYaw
            fpsPitchRad = 0f
        }
        fpsPoseDirty.set(true)
    }

    fun sendVrMouseButtons(btnMask: Int) {
        if (!running.get() || danceLockActive) return
        val flags = MOUSE_FLAG_HAS_BUTTONS or ((btnMask and 0x07) shl 1)
        val plain = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).apply {
            putShort(TURN_IMPULSE_MAGIC)
            putShort(0)
            putShort(0)
            putShort(flags.toShort())
        }.array()
        keySendExecutor.execute {
            if (running.get()) {
                sendReliableInputPacket(plain)
            }
        }
    }

    fun sendVrMouseWheel(wheelSteps: Int) {
        if (!running.get() || wheelSteps == 0 || danceLockActive) return
        val clamped = wheelSteps.coerceIn(-32, 32).toShort()
        val plain = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).apply {
            putShort(TURN_IMPULSE_MAGIC)
            putShort(0)
            putShort(clamped)
            putShort(MOUSE_FLAG_HAS_WHEEL.toShort())
        }.array()
        keySendExecutor.execute {
            if (running.get()) {
                sendReliableInputPacket(plain)
            }
        }
    }

    @Volatile
    private var latestPose: Pose = Pose(Vector3(0f, TARGET_EYE_HEIGHT_M, 0f), Quaternion.Identity)

    fun getLatestPose(): Pose = latestPose

    fun setPushFrameLimits(maxYawRad: Float, maxPitchRad: Float) {
        pushFrameMaxYawRad = maxYawRad.coerceAtLeast(0f)
        pushFrameMaxPitchRad = maxPitchRad.coerceAtLeast(0f)
        pushFrameResetDirty.set(true)
        fpsPoseDirty.set(true)
    }

    fun recenter() {
        synchronized(fpsLookLock) {
            fpsYawRad = 0f
            fpsPitchRad = 0f
        }
        pushFrameResetDirty.set(true)
        fpsPoseDirty.set(true)
        pendingRecenter = true
    }

    fun setSeatedMode(seated: Boolean) {
        seatedMode = seated
        synchronized(fpsLookLock) {
            fpsYawRad = 0f
            fpsPitchRad = 0f
        }
        pushFrameResetDirty.set(true)
        fpsPoseDirty.set(true)
        pendingRecenter = true
    }

    fun lookupPose(targetSeq: Int): Pose? {
        if (targetSeq <= 0) return null
        synchronized(ringLock) {
            for (i in 0 until RING_SIZE) {
                val e = historyRing[i]
                if (e != null && e.poseSeq == targetSeq) {
                    return e.percPose
                }
            }
        }
        return null
    }

    fun lookupVrQuat(targetSeq: Int): Quaternion? {
        if (targetSeq <= 0) return null
        synchronized(ringLock) {
            for (i in 0 until RING_SIZE) {
                val e = historyRing[i]
                if (e != null && e.poseSeq == targetSeq) {
                    return e.vrQuat
                }
            }
        }
        return null
    }

    fun vrPoseToPerceptionPose(vrPos: Vector3, vrQuat: Quaternion, targetSeq: Int): Pose? {
        val liveHeadPos = readArDevicePose()?.translation ?: latestPose.translation
        return synchronized(ringLock) {
            resolvePerceptionPoseFromHistory(
                vrPos = vrPos,
                vrQuat = vrQuat,
                targetSeq = targetSeq,
                history = historyRing,
                latestSentPercPose = latestSentPercPose,
                latestVrQuat = latestVrQuat,
                liveHeadPos = liveHeadPos,
            )
        }
    }

    fun start() {
        if (!running.compareAndSet(false, true)) return
        val useUdp = !isUsbWired && hostIp != "127.0.0.1" && udpSessionKey != 0L && ctrlKey != null && udpPort in 1..65535
        if (useUdp) {
            try {
                val ep = Desk2XRNet.resolveUdpEndpoint(hostIp, udpPort)
                if (ep != null) {
                    udpDestAddr = ep.first
                    udpDestPort = ep.second
                    udpSocket = DatagramSocket()
                } else {
                    Log.w(TAG, "UDP endpoint unavailable for $hostIp:$udpPort, falling back to TCP KDE2")
                    udpSocket = null
                    udpDestAddr = null
                }
            } catch (t: Throwable) {
                Log.w(TAG, "UDP socket unavailable, falling back to TCP KDE2: ${t.message}")
                udpSocket = null
                udpDestAddr = null
            }
        }
        senderThread = Thread({ runPoseLoop() }, "Desk2XR-VrPoseBridge").apply {
            isDaemon = true
            priority = Thread.MAX_PRIORITY - 1
            start()
        }
    }

    fun stop() {
        running.set(false)
        senderThread?.interrupt()
        try {
            senderThread?.join(250L)
        } catch (_: InterruptedException) {}
        senderThread = null
        try {
            udpSocket?.close()
        } catch (_: Throwable) {}
        udpSocket = null
        leftRayOverride = null
        rightRayOverride = null
        clearKbMouseHandSuppression()
        leftHandMapper.reset()
        rightHandMapper.reset()
        if (surfaceRayDemandTracker.reset()) {
            onSurfaceRayDemandChanged?.invoke(false)
        }
        runCatching { keySendExecutor.shutdownNow() }
    }

    fun sendSessionConfig(
        qualityTier: Int,
        cutoutMode: Int,
        testPattern: Boolean,
        danceLock: Boolean,
        vrLuminance: Float,
        targetFps: Int = 0,
        vrFocused: Boolean? = null,
        micMuted: Boolean? = null,
        vrTextMode: Boolean? = null,
        virtualCtrlMode: Int? = null,
        inputProfile: Int? = null,
        rightTurnMode: Int? = null,
    ): Boolean {
        val key = ctrlKey ?: return false
        val out = tcpOutputStream ?: return false
        var resFlags = 0
        if (vrFocused != null) {
            resFlags = resFlags or CFG_FLAG_FOCUSED_VALID
            if (vrFocused) resFlags = resFlags or CFG_FLAG_FOCUSED_VALUE
        }
        if (micMuted != null) {
            resFlags = resFlags or CFG_FLAG_MIC_MUTED_VALID
            if (micMuted) resFlags = resFlags or CFG_FLAG_MIC_MUTED_VALUE
        }
        if (vrTextMode != null) {
            resFlags = resFlags or CFG_FLAG_TEXT_MODE_VALID
            if (vrTextMode) resFlags = resFlags or CFG_FLAG_TEXT_MODE_VALUE
        }
        if (virtualCtrlMode != null) {
            resFlags = resFlags or CFG_FLAG_CTRL_MODE_VALID or ((virtualCtrlMode.coerceIn(0, 2) and 0x3) shl CFG_CTRL_MODE_SHIFT)
        }
        if (inputProfile != null) {
            resFlags = resFlags or CFG_FLAG_INPUT_PROFILE_VALID or ((inputProfile.coerceIn(0, 2) and 0x3) shl CFG_INPUT_PROFILE_SHIFT)
        }
        if (rightTurnMode != null) {
            resFlags = resFlags or CFG_FLAG_RIGHT_TURN_VALID or ((rightTurnMode.coerceIn(0, 2) and 0x3) shl CFG_RIGHT_TURN_SHIFT)
        }
        val plain = ByteBuffer.allocate(12).order(ByteOrder.LITTLE_ENDIAN).apply {
            put(qualityTier.coerceIn(0, 3).toByte())
            put(cutoutMode.coerceIn(0, 2).toByte())
            put((if (testPattern) 1 else 0).toByte())
            put((if (danceLock) 1 else 0).toByte())
            putFloat(vrLuminance.coerceIn(0.05f, 1.00f))
            putShort(targetFps.coerceIn(0, 120).toShort())
            putShort(resFlags.toShort())
        }.array()
        val seq = tcpSeq.incrementAndGet()
        val pkt = StreamWireCodec.buildKde2Packet(
            key = key,
            dir = Desk2XRProtocol.DIR_C2H,
            chan = Desk2XRProtocol.CHAN_CONTROL,
            type = Desk2XRProtocol.TYPE_CTRL_VR_SESSION_CONFIG,
            flags = 0,
            seq = seq,
            plain = plain,
        )
        return try {
            synchronized(tcpWriteLock) {
                out.write(pkt)
                out.flush()
            }
            true
        } catch (t: Throwable) {
            Log.w(TAG, "Failed sending VR session config: ${t.message}")
            false
        }
    }

    private fun buildCalibrationEpoch(anchorPose: Pose, seated: Boolean): CalibrationEpoch {
        val fwd = qRotate(anchorPose.rotation, Vector3(0f, 0f, -1f))
        val horizLen = sqrt(fwd.x * fwd.x + fwd.z * fwd.z)
        val yawRad = if (horizLen > 1e-4f) {
            atan2(-fwd.x, -fwd.z)
        } else {
            0f
        }
        val halfYaw = yawRad * 0.5f
        val yawQuat = Quaternion(0f, sin(halfYaw), 0f, cos(halfYaw))
        val invYawQuat = Quaternion(0f, -sin(halfYaw), 0f, cos(halfYaw))
        val epoch = CalibrationEpoch(
            epochId = epochSeq.incrementAndGet(),
            anchorPos = anchorPose.translation,
            invYawQuat = invYawQuat,
            yawQuat = yawQuat,
            targetEyeHeightM = TARGET_EYE_HEIGHT_M,
            seatedMode = seated,
        )
        Log.i(
            TAG,
            "VR calibration epoch=${epoch.epochId} seated=$seated targetEyeY=${epoch.targetEyeHeightM} " +
                "anchor=(${"%.3f".format(anchorPose.translation.x)},${"%.3f".format(anchorPose.translation.y)},${"%.3f".format(anchorPose.translation.z)}) " +
                "yawDeg=${"%.1f".format(Math.toDegrees(yawRad.toDouble()))}"
        )
        return epoch
    }

    private fun runPoseLoop() {
        var prevRawPos: Vector3? = null
        var prevRawQuat: Quaternion? = null
        var prevChangedNs = 0L
        var lastSendNs = 0L
        var lastHandSendMs = 0L
        var seenKbResetGen = intArrayOf(kbAnchorResetGen[0].get(), kbAnchorResetGen[1].get())

        var filtVx = 0f; var filtVy = 0f; var filtVz = 0f
        var filtWx = 0f; var filtWy = 0f; var filtWz = 0f
        var pushFrameInitialized = false
        var pushBigYawRad = 0f
        var pushBigPitchRad = 0f

        val payloadBuf = ByteBuffer.allocate(64).order(ByteOrder.LITTLE_ENDIAN)

        while (running.get()) {
            val nowNs = SystemClock.elapsedRealtimeNanos()
            val curPose = readArDevicePose()
            if (curPose != null) {
                latestPose = curPose

                val needRecalib = activeCalib == null || pendingRecenter
                if (needRecalib) {
                    pendingRecenter = false
                    synchronized(fpsLookLock) {
                        fpsYawRad = 0f
                        fpsPitchRad = 0f
                    }
                    fpsPoseDirty.set(false)
                    activeCalib = buildCalibrationEpoch(curPose, seatedMode)
                    lastPhysicalHeadYawRad = extractYawRad(
                        qNormalize(qMul(activeCalib!!.invYawQuat, curPose.rotation)),
                        0f,
                    )
                    prevRawPos = curPose.translation
                    prevRawQuat = curPose.rotation
                    prevChangedNs = nowNs
                    filtVx = 0f; filtVy = 0f; filtVz = 0f
                    filtWx = 0f; filtWy = 0f; filtWz = 0f
                }
                val calib = activeCalib!!
                val fpsChanged = fpsPoseDirty.getAndSet(false)
                val pushReset = pushFrameResetDirty.getAndSet(false)

                val pp = prevRawPos
                val pq = prevRawQuat
                val poseChanged = if (pp == null || pq == null) {
                    true
                } else {
                    val dx = curPose.translation.x - pp.x
                    val dy = curPose.translation.y - pp.y
                    val dz = curPose.translation.z - pp.z
                    val posChanged = (dx * dx + dy * dy + dz * dz) > (1e-5f * 1e-5f)
                    val qDot = abs(
                        curPose.rotation.x * pq.x +
                            curPose.rotation.y * pq.y +
                            curPose.rotation.z * pq.z +
                            curPose.rotation.w * pq.w
                    )
                    val rotChanged = (1f - qDot) > 1e-8f
                    posChanged || rotChanged
                }
                val heartbeatDue = lastSendNs == 0L || (nowNs - lastSendNs) >= HEARTBEAT_INTERVAL_NS

                if (poseChanged || fpsChanged || heartbeatDue || needRecalib || pushReset) {
                    if (poseChanged && pp != null && pq != null && prevChangedNs > 0L && !needRecalib) {
                        val dtSec = ((nowNs - prevChangedNs).toDouble() / 1e9).toFloat().coerceIn(0.004f, 0.12f)
                        val rawVelPerc = Vector3(
                            (curPose.translation.x - pp.x) / dtSec,
                            (curPose.translation.y - pp.y) / dtSec,
                            (curPose.translation.z - pp.z) / dtSec,
                        )
                        val rawVelVr = qRotate(calib.invYawQuat, rawVelPerc)

                        // Relative rotation dq = q_cur * conj(q_prev) in perception world space.
                        val dq = qMul(curPose.rotation, qConj(pq))
                        var rx = dq.x; var ry = dq.y; var rz = dq.z; var rw = dq.w
                        if (rw < 0f) { rx = -rx; ry = -ry; rz = -rz; rw = -rw }
                        val sinHalf = sqrt(rx * rx + ry * ry + rz * rz)
                        val rawAngPerc = if (sinHalf > 1e-5f) {
                            val angle = 2f * acos(rw.coerceIn(-1f, 1f))
                            val scale = (angle / sinHalf) / dtSec
                            Vector3(rx * scale, ry * scale, rz * scale)
                        } else {
                            Vector3.Zero
                        }
                        val rawAngVr = qRotate(calib.invYawQuat, rawAngPerc)

                        val alpha = VELOCITY_EMA_ALPHA
                        filtVx = (filtVx + alpha * (rawVelVr.x - filtVx)).coerceIn(-MAX_LIN_VEL_MPS, MAX_LIN_VEL_MPS)
                        filtVy = (filtVy + alpha * (rawVelVr.y - filtVy)).coerceIn(-MAX_LIN_VEL_MPS, MAX_LIN_VEL_MPS)
                        filtVz = (filtVz + alpha * (rawVelVr.z - filtVz)).coerceIn(-MAX_LIN_VEL_MPS, MAX_LIN_VEL_MPS)
                        filtWx = (filtWx + alpha * (rawAngVr.x - filtWx)).coerceIn(-MAX_ANG_VEL_RPS, MAX_ANG_VEL_RPS)
                        filtWy = (filtWy + alpha * (rawAngVr.y - filtWy)).coerceIn(-MAX_ANG_VEL_RPS, MAX_ANG_VEL_RPS)
                        filtWz = (filtWz + alpha * (rawAngVr.z - filtWz)).coerceIn(-MAX_ANG_VEL_RPS, MAX_ANG_VEL_RPS)

                        prevRawPos = curPose.translation
                        prevRawQuat = curPose.rotation
                        prevChangedNs = nowNs
                    } else if (!poseChanged) {
                        // Stationary heartbeat: decay velocities smoothly toward zero to prevent prediction drift.
                        filtVx *= 0.25f; filtVy *= 0.25f; filtVz *= 0.25f
                        filtWx *= 0.25f; filtWy *= 0.25f; filtWz *= 0.25f
                    } else {
                        prevRawPos = curPose.translation
                        prevRawQuat = curPose.rotation
                        prevChangedNs = nowNs
                    }

                    val curHeadRel = qNormalize(qMul(calib.invYawQuat, curPose.rotation))
                    val headYaw = extractYawRad(curHeadRel, lastPhysicalHeadYawRad)
                    lastPhysicalHeadYawRad = headYaw
                    val maxYaw = pushFrameMaxYawRad
                    val maxPitch = pushFrameMaxPitchRad
                    val bigFramePercPose: Pose
                    val sentFallbackYaw: Float
                    if (maxYaw <= 1e-4f && maxPitch <= 1e-4f) {
                        pushFrameInitialized = false
                        bigFramePercPose = curPose
                        sentFallbackYaw = headYaw
                    } else {
                        val fwd = qRotate(curHeadRel, Vector3(0f, 0f, -1f))
                        val headPitch = asin(fwd.y.coerceIn(-1f, 1f))
                        val qNoYawPitch = qNormalize(
                            qMul(qConj(quatPitch(headPitch)), qMul(qConj(quatYaw(headYaw)), curHeadRel)),
                        )
                        val up = qRotate(qNoYawPitch, Vector3(0f, 1f, 0f))
                        val headRoll = atan2(-up.x, up.y)
                        if (!pushFrameInitialized || needRecalib || pushReset) {
                            pushBigYawRad = headYaw
                            pushBigPitchRad = headPitch.coerceIn(-1.535f, 1.535f)
                            pushFrameInitialized = true
                        } else {
                            val cosPitch = cos(headPitch).coerceIn(0f, 1f)
                            val poleFade = ((cosPitch - 0.08f) / 0.12f).coerceIn(0f, 1f)
                            val effYawPlay = maxYaw * cosPitch * poleFade
                            val dYaw = wrapPi(headYaw - pushBigYawRad)
                            if (dYaw > effYawPlay) {
                                pushBigYawRad = wrapPi(headYaw - effYawPlay)
                            } else if (dYaw < -effYawPlay) {
                                pushBigYawRad = wrapPi(headYaw + effYawPlay)
                            }
                            val dPitch = headPitch - pushBigPitchRad
                            if (dPitch > maxPitch) {
                                pushBigPitchRad = (headPitch - maxPitch).coerceIn(-1.535f, 1.535f)
                            } else if (dPitch < -maxPitch) {
                                pushBigPitchRad = (headPitch + maxPitch).coerceIn(-1.535f, 1.535f)
                            }
                        }
                        val qBigRel = qNormalize(
                            qMul(quatYaw(pushBigYawRad), qMul(quatPitch(pushBigPitchRad), quatRoll(headRoll))),
                        )
                        bigFramePercPose = Pose(curPose.translation, qNormalize(qMul(calib.yawQuat, qBigRel)))
                        sentFallbackYaw = pushBigYawRad
                    }
                    val vrPose = calib.perceptionToVrHmd(bigFramePercPose, fpsYawRad, fpsPitchRad, sentFallbackYaw)
                    latestVrQuat = vrPose.rotation
                    latestSentPercPose = bigFramePercPose
                    latestSentVrHmdPose = vrPose
                    val pSeq = poseSeq.incrementAndGet()
                    synchronized(ringLock) {
                        historyRing[ringWriteIdx] = PoseHistorySample(pSeq, bigFramePercPose, vrPose.rotation, calib)
                        ringWriteIdx = (ringWriteIdx + 1) % RING_SIZE
                    }

                    payloadBuf.clear()
                    payloadBuf.putInt(pSeq)
                    payloadBuf.putLong(nowNs)
                    payloadBuf.putFloat(vrPose.translation.x)
                    payloadBuf.putFloat(vrPose.translation.y)
                    payloadBuf.putFloat(vrPose.translation.z)
                    payloadBuf.putFloat(vrPose.rotation.x)
                    payloadBuf.putFloat(vrPose.rotation.y)
                    payloadBuf.putFloat(vrPose.rotation.z)
                    payloadBuf.putFloat(vrPose.rotation.w)
                    // Zero prediction velocity to eliminate finite-difference ripple on head rotation.
                    payloadBuf.putFloat(0f)
                    payloadBuf.putFloat(0f)
                    payloadBuf.putFloat(0f)
                    payloadBuf.putFloat(0f)
                    payloadBuf.putFloat(0f)
                    payloadBuf.putFloat(0f)

                    sendPosePacket(payloadBuf.array())
                    lastSendNs = nowNs
                }
            }

            // Send 26-joint hand skeleton + pre-pinch locked aim at ~60 Hz using the exact same calibration epoch + FPS look.
            val nowUptime = SystemClock.uptimeMillis()
            if (nowUptime - lastHandSendMs >= HAND_INTERVAL_MS) {
                val handDtSec = if (lastHandSendMs > 0L) {
                    ((nowUptime - lastHandSendMs) / 1000f).coerceIn(0.004f, 0.08f)
                } else {
                    0.016f
                }
                lastHandSendMs = nowUptime
                val calib = activeCalib
                val headPose = curPose ?: latestPose
                val physVrHmdPose = if (calib != null) {
                    calib.perceptionToVrHmd(headPose, fpsYawRad, fpsPitchRad, lastPhysicalHeadYawRad)
                } else {
                    Pose(Vector3(0f, TARGET_EYE_HEIGHT_M, 0f), latestVrQuat)
                }
                val camVrHmdPos = if (calib != null) latestSentVrHmdPose.translation else physVrHmdPose.translation
                val curVrHmdPose = Pose(camVrHmdPos, physVrHmdPose.rotation)
                val qViewFromPerc = qNormalize(qMul(physVrHmdPose.rotation, qConj(headPose.rotation)))
                val tx: (Pose) -> Pose = if (calib != null) {
                    { p -> calib.perceptionToVrHandWithView(p, headPose.translation, camVrHmdPos, qViewFromPerc) }
                } else {
                    { p -> p }
                }
                val suppress = suppressVrHandClicks
                val palmSide = palmSuppressHandSide
                val palmIdxOnly = palmSuppressIndexOnly
                val suppressLeftAll = suppress || (palmSide == 0 && !palmIdxOnly)
                val suppressRightAll = suppress || (palmSide == 1 && !palmIdxOnly)
                val suppressLeftIndex = suppressLeftAll || (palmSide == 0 && palmIdxOnly)
                val suppressRightIndex = suppressRightAll || (palmSide == 1 && palmIdxOnly)
                val aimMode = handAimMode
                val lRay = leftRayOverride
                val rRay = rightRayOverride
                val lState = leftHandProvider()
                val rState = rightHandProvider()
                for (sIdx in 0..1) {
                    val curResetGen = kbAnchorResetGen[sIdx].get()
                    if (curResetGen != seenKbResetGen[sIdx]) {
                        seenKbResetGen[sIdx] = curResetGen
                        kbAnchorPercPos[sIdx] = null
                        kbAbsentSinceMs[sIdx] = 0L
                        kbWasAbsentLong[sIdx] = false
                        kbWakeHitFrames[sIdx] = 0
                    }
                }
                val genProf = effectiveGenericProfile
                val dLock = danceLockActive
                val leftKbActive =
                    !dLock && (activeVrKbKeys[0].isNotEmpty() || (nowUptime < kbMouseActiveDebounceUntilMs.get(0)))
                val rightKbActive =
                    !dLock && (activeVrKbKeys[1].isNotEmpty() || (nowUptime < kbMouseActiveDebounceUntilMs.get(1)))
                val leftSuppressed = if (dLock || leftHandMapper.isGripHeld) {
                    kbMouseHandSuppressed[0].set(false)
                    false
                } else {
                    evaluateSideSuppressed(0, lState, headPose.translation, nowUptime, leftKbActive)
                }
                val rightSuppressed = if (dLock || rightHandMapper.isGripHeld) {
                    kbMouseHandSuppressed[1].set(false)
                    false
                } else {
                    evaluateSideSuppressed(1, rState, headPose.translation, nowUptime, rightKbActive)
                }
                val lPkt = if (leftSuppressed) {
                    leftHandMapper.encodeSuppressedPose(nowUptime, curVrHmdPose)
                } else {
                    leftHandMapper.encode(
                        lState, nowUptime, tx, suppressLeftAll, suppressLeftIndex, lRay, aimMode,
                        curVrHmdPose, headPose,
                        effectiveGenericProfile = genProf,
                        danceLockActive = dLock,
                    )
                        ?: (if (!dLock && !suppressLeftIndex && lRay != null && lRay.isPinching) leftHandMapper.encodeSystemRayOnly(nowUptime, tx, lRay) else null)
                        ?: leftHandMapper.encodeUntrackedFallback(nowUptime, curVrHmdPose, danceLockActive = dLock)
                }
                val useRightStickX = rightTurnUseThumbstickX
                val rPkt = if (rightSuppressed) {
                    rightHandMapper.encodeSuppressedPose(nowUptime, curVrHmdPose)
                } else {
                    rightHandMapper.encode(
                        rState, nowUptime, tx, suppressRightAll, suppressRightIndex, rRay, aimMode,
                        curVrHmdPose, headPose, useRightStickX,
                        effectiveGenericProfile = genProf,
                        danceLockActive = dLock,
                    )
                        ?: (if (!dLock && !suppressRightIndex && rRay != null && rRay.isPinching) rightHandMapper.encodeSystemRayOnly(nowUptime, tx, rRay) else null)
                        ?: rightHandMapper.encodeUntrackedFallback(nowUptime, curVrHmdPose, danceLockActive = dLock)
                }
                if (!dLock && !rightSuppressed && !useRightStickX) {
                    val handTurnRadS = rightHandMapper.smoothTurnRadPerSec
                    if (abs(handTurnRadS) > 1e-4f) {
                        synchronized(fpsLookLock) {
                            var nextYaw = fpsYawRad - handTurnRadS * handDtSec
                            val pi = kotlin.math.PI.toFloat()
                            val twoPi = pi * 2f
                            while (nextYaw > pi) nextYaw -= twoPi
                            while (nextYaw < -pi) nextYaw += twoPi
                            fpsYawRad = nextYaw
                        }
                        fpsPoseDirty.set(true)
                    }
                }
                val leftWantsRay = !leftSuppressed && leftHandMapper.wantsSystemPointerRay
                val rightWantsRay = !rightSuppressed && rightHandMapper.wantsSystemPointerRay
                val immediateDropRay = dLock ||
                    (leftSuppressed && rightSuppressed) ||
                    aimMode != MonitorControlPrefs.PCVR_HAND_AIM_PRE_PINCH
                if (surfaceRayDemandTracker.step(nowUptime, leftWantsRay || rightWantsRay, immediateDropRay)) {
                    onSurfaceRayDemandChanged?.invoke(surfaceRayDemandTracker.active)
                }
                sendHandInputPacket(lPkt)
                sendHandInputPacket(rPkt)
            }

            try {
                Thread.sleep(POSE_POLL_MS)
            } catch (_: InterruptedException) {
                break
            }
        }
    }

    private fun readArDevicePose(): Pose? {
        return try {
            val dev = arDeviceProvider() ?: return null
            val pose = dev.state.value.devicePose
            if (!pose.translation.x.isFinite() || !pose.translation.y.isFinite() || !pose.translation.z.isFinite()) {
                return null
            }
            pose
        } catch (_: Throwable) {
            null
        }
    }

    private fun sendPosePacket(plain64: ByteArray) {
        val key = ctrlKey ?: return
        val sock = udpSocket
        val addr = udpDestAddr
        if (sock != null && addr != null && udpSessionKey != 0L) {
            try {
                val uSeq = udpSeq.incrementAndGet()
                val pktBytes = StreamWireCodec.buildKue2Packet(
                    key = key,
                    sessionKey = udpSessionKey,
                    dir = Desk2XRProtocol.DIR_C2H,
                    chan = Desk2XRProtocol.CHAN_CONTROL,
                    type = Desk2XRProtocol.TYPE_CTRL_VR_HMD_HAND_POSE,
                    flags = 0,
                    seq = uSeq,
                    plain = plain64,
                )
                sock.send(DatagramPacket(pktBytes, pktBytes.size, addr, udpDestPort))
                return
            } catch (_: Throwable) {
                // Fall through to TCP KDE2 fallback.
            }
        }
        val out = tcpOutputStream ?: return
        try {
            val tSeq = tcpSeq.incrementAndGet()
            val pktBytes = StreamWireCodec.buildKde2Packet(
                key = key,
                dir = Desk2XRProtocol.DIR_C2H,
                chan = Desk2XRProtocol.CHAN_CONTROL,
                type = Desk2XRProtocol.TYPE_CTRL_VR_HMD_HAND_POSE,
                flags = 0,
                seq = tSeq,
                plain = plain64,
            )
            synchronized(tcpWriteLock) {
                out.write(pktBytes)
                out.flush()
            }
        } catch (_: Throwable) {
            // Stream closing handles shutdown.
        }
    }

    private fun sendReliableInputPacket(plain: ByteArray) {
        val key = ctrlKey ?: return
        val out = tcpOutputStream
        if (out != null) {
            try {
                val tSeq = tcpSeq.incrementAndGet()
                val pktBytes = StreamWireCodec.buildKde2Packet(
                    key = key,
                    dir = Desk2XRProtocol.DIR_C2H,
                    chan = Desk2XRProtocol.CHAN_CONTROL,
                    type = Desk2XRProtocol.TYPE_CTRL_VR_INPUT_STATE,
                    flags = 0,
                    seq = tSeq,
                    plain = plain,
                )
                synchronized(tcpWriteLock) {
                    out.write(pktBytes)
                    out.flush()
                }
                return
            } catch (_: Throwable) {}
        }
        sendHandInputPacket(plain)
    }

    private fun sendHandInputPacket(plain: ByteArray) {
        val key = ctrlKey ?: return
        val sock = udpSocket
        val addr = udpDestAddr
        if (sock != null && addr != null && udpSessionKey != 0L) {
            try {
                val uSeq = udpSeq.incrementAndGet()
                val pktBytes = StreamWireCodec.buildKue2Packet(
                    key = key,
                    sessionKey = udpSessionKey,
                    dir = Desk2XRProtocol.DIR_C2H,
                    chan = Desk2XRProtocol.CHAN_CONTROL,
                    type = Desk2XRProtocol.TYPE_CTRL_VR_INPUT_STATE,
                    flags = 0,
                    seq = uSeq,
                    plain = plain,
                )
                sock.send(DatagramPacket(pktBytes, pktBytes.size, addr, udpDestPort))
                return
            } catch (_: Throwable) {}
        }
        val out = tcpOutputStream ?: return
        try {
            val tSeq = tcpSeq.incrementAndGet()
            val pktBytes = StreamWireCodec.buildKde2Packet(
                key = key,
                dir = Desk2XRProtocol.DIR_C2H,
                chan = Desk2XRProtocol.CHAN_CONTROL,
                type = Desk2XRProtocol.TYPE_CTRL_VR_INPUT_STATE,
                flags = 0,
                seq = tSeq,
                plain = plain,
            )
            synchronized(tcpWriteLock) {
                out.write(pktBytes)
                out.flush()
            }
        } catch (_: Throwable) {}
    }

    companion object {
        private const val TAG = "Desk2XR-VrPose"
        private const val POSE_POLL_MS = 4L
        private const val TURN_IMPULSE_MAGIC: Short = 0x5452.toShort()
        private const val MOUSE_FLAG_HAS_BUTTONS = 1 shl 0
        private const val MOUSE_FLAG_HAS_WHEEL = 1 shl 4
        private const val FPS_MOUSE_RAD_PER_COUNT = 0.0020f
        private const val MAX_FPS_PITCH_RAD = 1.134464f // 65 deg
        private const val FPS_MAX_DELTA_PER_EVENT = 400
        private const val HEARTBEAT_INTERVAL_NS = 25_000_000L
        private const val HAND_INTERVAL_MS = 16L
        private const val KB_MOUSE_ACTIVE_DEBOUNCE_MS = 120L
        private const val KB_MOUSE_WAKE_DISP_M = 0.030f
        private const val KB_MOUSE_WAKE_LIFT_Y_M = 0.020f
        private const val KB_MOUSE_WAKE_REAPPEAR_ABSENT_MS = 120L
        private const val KB_MOUSE_WAKE_REAPPEAR_DISP_M = 0.018f
        private const val KB_MOUSE_WAKE_REAPPEAR_RAISED_REL_Y_M = -0.46f
        private const val KB_MOUSE_WAKE_MAX_GLITCH_M = 1.20f
        private const val KB_MOUSE_WAKE_CONFIRM_FRAMES = 2
        private const val RING_SIZE = 128

        internal fun resolvePerceptionPoseFromHistory(
            vrPos: Vector3,
            vrQuat: Quaternion,
            targetSeq: Int,
            history: Array<PoseHistorySample?>,
            latestSentPercPose: Pose,
            latestVrQuat: Quaternion,
            liveHeadPos: Vector3,
        ): Pose? {
            val qLen = sqrt(vrQuat.x * vrQuat.x + vrQuat.y * vrQuat.y + vrQuat.z * vrQuat.z + vrQuat.w * vrQuat.w)
            if (!qLen.isFinite() || qLen < 0.5f ||
                !vrPos.x.isFinite() || !vrPos.y.isFinite() || !vrPos.z.isFinite()
            ) {
                return null
            }
            val normVrQuat = qNormalize(vrQuat)
            var seqMatch: PoseHistorySample? = null
            var bestQuatMatch: PoseHistorySample? = null
            var bestQuatDot = -1f
            for (i in history.indices) {
                val e = history[i] ?: continue
                if (targetSeq > 0 && e.poseSeq == targetSeq) {
                    seqMatch = e
                }
                val dot = abs(
                    e.vrQuat.x * normVrQuat.x +
                        e.vrQuat.y * normVrQuat.y +
                        e.vrQuat.z * normVrQuat.z +
                        e.vrQuat.w * normVrQuat.w,
                )
                if (dot.isFinite() && dot > bestQuatDot) {
                    bestQuatDot = dot
                    bestQuatMatch = e
                }
            }
            val selected: PoseHistorySample? = when {
                seqMatch != null && run {
                    val sd = abs(
                        seqMatch.vrQuat.x * normVrQuat.x +
                            seqMatch.vrQuat.y * normVrQuat.y +
                            seqMatch.vrQuat.z * normVrQuat.z +
                            seqMatch.vrQuat.w * normVrQuat.w,
                    )
                    sd >= 0.99999f
                } -> seqMatch
                bestQuatMatch != null && bestQuatDot >= 0.985f -> bestQuatMatch
                seqMatch != null -> seqMatch
                else -> null
            }
            if (selected != null) {
                val deltaVr = qNormalize(qMul(qConj(selected.vrQuat), normVrQuat))
                val outQuat = qNormalize(qMul(selected.percPose.rotation, deltaVr))
                val ep = selected.epoch
                if (ep == null || ep.seatedMode) {
                    return Pose(liveHeadPos, outQuat)
                }
                val unshifted = Vector3(vrPos.x, vrPos.y - ep.targetEyeHeightM, vrPos.z)
                val percOff = qRotate(ep.yawQuat, unshifted)
                return Pose(
                    Vector3(ep.anchorPos.x + percOff.x, ep.anchorPos.y + percOff.y, ep.anchorPos.z + percOff.z),
                    outQuat,
                )
            }
            val deltaVr = qNormalize(qMul(qConj(latestVrQuat), normVrQuat))
            val outQuat = qNormalize(qMul(latestSentPercPose.rotation, deltaVr))
            return Pose(liveHeadPos, outQuat)
        }
        internal const val SURFACE_RAY_RELEASE_HOLD_MS = 2200L

        internal class SurfaceRayDemandTracker(
            private val releaseHoldMs: Long = SURFACE_RAY_RELEASE_HOLD_MS,
        ) {
            var active: Boolean = false
                private set
            private var releaseDeadlineMs: Long = 0L

            fun reset(): Boolean {
                val wasActive = active
                active = false
                releaseDeadlineMs = 0L
                return wasActive
            }

            fun step(nowMs: Long, rawDemand: Boolean, immediateDrop: Boolean): Boolean {
                val prev = active
                if (immediateDrop) {
                    active = false
                    releaseDeadlineMs = 0L
                } else if (rawDemand) {
                    active = true
                    releaseDeadlineMs = nowMs + releaseHoldMs
                } else if (active && nowMs >= releaseDeadlineMs) {
                    active = false
                    releaseDeadlineMs = 0L
                }
                return active != prev
            }
        }

        private const val TARGET_EYE_HEIGHT_M = 1.58f
        private const val NECK_TO_EYE_UP_M = 0.080f
        private const val NECK_TO_EYE_FWD_M = 0.085f
        private const val SEATED_Y_MIN_M = 1.38f
        private const val SEATED_Y_MAX_M = 1.78f
        private const val STANDING_Y_MIN_M = 0.25f
        private const val STANDING_Y_MAX_M = 2.40f
        private const val VELOCITY_EMA_ALPHA = 0.45f
        private const val MAX_ANG_VEL_RPS = 12.0f
        private const val MAX_LIN_VEL_MPS = 4.0f
        private const val CFG_FLAG_FOCUSED_VALID = 1 shl 0
        private const val CFG_FLAG_FOCUSED_VALUE = 1 shl 1
        private const val CFG_FLAG_MIC_MUTED_VALID = 1 shl 2
        private const val CFG_FLAG_MIC_MUTED_VALUE = 1 shl 3
        private const val CFG_FLAG_TEXT_MODE_VALID = 1 shl 4
        private const val CFG_FLAG_TEXT_MODE_VALUE = 1 shl 5
        private const val CFG_FLAG_CTRL_MODE_VALID = 1 shl 6
        private const val CFG_CTRL_MODE_SHIFT = 7
        private const val CFG_FLAG_INPUT_PROFILE_VALID = 1 shl 9
        private const val CFG_INPUT_PROFILE_SHIFT = 10
        private const val CFG_FLAG_RIGHT_TURN_VALID = 1 shl 12
        private const val CFG_RIGHT_TURN_SHIFT = 13
        private const val KEY_FLAG_EXTENDED = 1

        private fun qConj(q: Quaternion): Quaternion = Quaternion(-q.x, -q.y, -q.z, q.w)

        private fun quatYaw(rad: Float): Quaternion = Quaternion(0f, sin(rad * 0.5f), 0f, cos(rad * 0.5f))

        private fun quatPitch(rad: Float): Quaternion = Quaternion(sin(rad * 0.5f), 0f, 0f, cos(rad * 0.5f))

        private fun quatRoll(rad: Float): Quaternion = Quaternion(0f, 0f, sin(rad * 0.5f), cos(rad * 0.5f))

        private fun wrapPi(rad: Float): Float {
            val pi = kotlin.math.PI.toFloat()
            val twoPi = pi * 2f
            var r = rad
            while (r > pi) r -= twoPi
            while (r < -pi) r += twoPi
            return r
        }

        private fun extractYawRad(q: Quaternion, fallbackRad: Float): Float {
            val fwd = qRotate(q, Vector3(0f, 0f, -1f))
            val hLen = sqrt(fwd.x * fwd.x + fwd.z * fwd.z)
            return if (hLen > 1e-4f) atan2(-fwd.x, -fwd.z) else fallbackRad
        }

        private fun qNormalize(q: Quaternion): Quaternion {
            val len = sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w)
            if (!len.isFinite() || len < 1e-6f) return Quaternion.Identity
            val inv = 1f / len
            return Quaternion(q.x * inv, q.y * inv, q.z * inv, q.w * inv)
        }

        private fun qMul(a: Quaternion, b: Quaternion): Quaternion = Quaternion(
            a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
        )

        private fun qRotate(q: Quaternion, v: Vector3): Vector3 {
            val tx = 2f * (q.y * v.z - q.z * v.y)
            val ty = 2f * (q.z * v.x - q.x * v.z)
            val tz = 2f * (q.x * v.y - q.y * v.x)
            return Vector3(
                v.x + q.w * tx + (q.y * tz - q.z * ty),
                v.y + q.w * ty + (q.z * tx - q.x * tz),
                v.z + q.w * tz + (q.x * ty - q.y * tx),
            )
        }
    }
}
