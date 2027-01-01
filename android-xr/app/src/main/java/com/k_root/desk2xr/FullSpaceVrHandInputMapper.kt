package com.k_root.desk2xr

import android.os.SystemClock
import android.util.Log
import androidx.xr.arcore.Hand
import androidx.xr.arcore.HandJointType
import androidx.xr.arcore.TrackingState
import androidx.xr.runtime.math.Pose
import androidx.xr.runtime.math.Quaternion
import androidx.xr.runtime.math.Vector3
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.abs
import kotlin.math.acos
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * Converts Android XR hand tracking state and OS pointer ray into a compact 396-byte
 * virtual controller payload (VrHandSkeletonWirePayload) using the knuckles profile
 * with VRSkeletalTracking_Partial.
 *
 * Extracts 20 real anatomical joint angles (thumb tuck/oppose/MCP/IP + 4 fingers MCP/PIP/DIP/splay)
 * strictly from 3D joint positions so the host driver reconstructs a twist-free 31-bone OpenVR
 * skeleton, while keeping 1:1 wrist alignment (+53 deg X) and smooth pre-pinch ray alignment (+40 deg X).
 */
internal class FullSpaceVrHandInputMapper(
    private val side: Int, // 0 = left, 1 = right
    private val onLeftRingToggleFired: (() -> Unit)? = null,
    private val onLeftPinkyDanceLockToggle: (() -> Unit)? = null,
) {
    internal data class SystemRayOverride(
        val percAimPose: Pose,
        val isPinching: Boolean,
        val uptimeMs: Long,
    )

    internal data class StickGuideState(
        val active: Boolean = false,
        val side: Int = 0, // 0 = left (XZ move), 1 = right (XY turn/vert or Action Menu 2D disc)
        val anchorPercPos: Vector3 = Vector3.Zero,
        val anchorRight: Vector3 = Vector3(1f, 0f, 0f),
        val anchorFwd: Vector3 = Vector3(0f, 0f, -1f),
        val rawDxM: Float = 0f,
        val rawDyM: Float = 0f,
        val deadzoneXM: Float = STICK_LEFT_DEADZONE_M,
        val deadzoneYM: Float = STICK_LEFT_DEADZONE_M,
        val maxRadiusXM: Float = STICK_LEFT_MAX_M,
        val maxRadiusYM: Float = STICK_LEFT_MAX_M,
        val intensity: Float = 0f,
        val outX: Float = 0f,
        val outY: Float = 0f,
        val is2dDisc: Boolean = (side == 0),
    ) {
        companion object {
            val INACTIVE = StickGuideState(active = false)
        }
    }

    private enum class FingerGesture { NONE, MIDDLE_STICK, RING_A, PINKY_B }

    private var triggerClicked = false
    private var activeGesture = FingerGesture.NONE
    private var pendingGesture = FingerGesture.NONE
    private var pendingGestureFrames = 0
    private var btnMinHoldUntilMs = 0L
    private var stickAnchorRelPos: Vector3? = null
    private var stickAnchorRight = Vector3(1f, 0f, 0f)
    private var stickAnchorFwd = Vector3(0f, 0f, -1f)
    var smoothTurnRadPerSec: Float = 0f
        private set

    @Volatile
    var stickGuideState: StickGuideState = StickGuideState.INACTIVE
        private set

    @Volatile
    var isGripHeld: Boolean = false
        private set

    @Volatile
    var wantsSystemPointerRay: Boolean = false
        private set

    private var gripEngageFrames: Int = 0
    private var gripLastSeenMs: Long = 0L
    private var gripReleaseCooldownUntilMs: Long = 0L
    private var gripPeakAvgCurlDeg: Float = 0f
    private var lastHandSpeedMps: Float = 0f
    private var speedPrevPalmPos: Vector3? = null
    private var speedPrevMs: Long = 0L
    private var pinkyPressStartMs: Long = 0L
    private var rightActionMenuUntilMs: Long = 0L

    private var smStickX = 0f
    private var smStickY = 0f
    private var smAimBlend = 0f
    private var prePinchHoldUntilMs = 0L
    private var lastRayOrigin: Vector3? = null
    private var lastRayDir: Vector3? = null
    private var lastDiagLogMs = 0L

    private var smInit = false
    private var smAnglesInit = false
    private val smAngles = FloatArray(20)
    private var smIndex = 1.0f
    private var smMiddle = 1.0f
    private var smRing = 1.0f
    private var smLittle = 1.0f
    private var smThumb = 0.5f

    private var lastTrackedVrPos: Vector3? = null
    private var lastTrackedVrQuat: Quaternion? = null
    private var lastTrackedUptimeMs: Long = 0L
    private val lastSentAngles = REST_ANGLES.copyOf()
    private var restBlend: Float = 0f
    private var wasPoseInvalid: Boolean = false
    private var middleStickReleaseGraceUntilMs: Long = 0L
    private var leftRingHoldStartMs: Long = 0L
    private var leftRingLastSeenMs: Long = 0L
    private var leftRingActiveLastSeenMs: Long = 0L
    private val leftPinkyTracker = LeftPinkyDanceLockTracker()

    private fun clearFingerGesture() {
        activeGesture = FingerGesture.NONE
        pendingGesture = FingerGesture.NONE
        pendingGestureFrames = 0
        btnMinHoldUntilMs = 0L
        stickAnchorRelPos = null
        smoothTurnRadPerSec = 0f
        smStickX = 0f
        smStickY = 0f
        stickGuideState = StickGuideState.INACTIVE
        leftRingHoldStartMs = 0L
        leftRingLastSeenMs = 0L
        leftRingActiveLastSeenMs = 0L
    }

    fun reset() {
        triggerClicked = false
        clearFingerGesture()
        smAimBlend = 0f
        prePinchHoldUntilMs = 0L
        lastRayOrigin = null
        lastRayDir = null
        lastDiagLogMs = 0L
        smInit = false
        smAnglesInit = false
        smAngles.fill(0f)
        smIndex = 1.0f
        smMiddle = 1.0f
        smRing = 1.0f
        smLittle = 1.0f
        smThumb = 0.5f
        lastTrackedVrPos = null
        lastTrackedVrQuat = null
        lastTrackedUptimeMs = 0L
        System.arraycopy(REST_ANGLES, 0, lastSentAngles, 0, 20)
        restBlend = 0f
        wasPoseInvalid = false
        middleStickReleaseGraceUntilMs = 0L
        isGripHeld = false
        wantsSystemPointerRay = false
        gripEngageFrames = 0
        gripLastSeenMs = 0L
        gripReleaseCooldownUntilMs = 0L
        gripPeakAvgCurlDeg = 0f
        lastHandSpeedMps = 0f
        speedPrevPalmPos = null
        speedPrevMs = 0L
        pinkyPressStartMs = 0L
        rightActionMenuUntilMs = 0L
        leftPinkyTracker.reset()
    }

    private fun computeRestPoseInVr(vrHmdPose: Pose): Pose {
        val fwd = qRotate(vrHmdPose.rotation, Vector3(0f, 0f, -1f))
        val hLen = sqrt(fwd.x * fwd.x + fwd.z * fwd.z)
        val yawRad = if (hLen > 1e-4f) atan2(-fwd.x, -fwd.z) else 0f
        val hmdYaw = Quaternion(0f, sin(yawRad * 0.5f), 0f, cos(yawRad * 0.5f))

        // Natural hanging-arm standing basis: fingers straight down (6 deg forward),
        // palms facing inward toward outer thighs (15 deg slight backward rotation).
        val distal = Vector3(0f, -0.9945219f, -0.1045285f)
        val zAxis = Vector3(-distal.x, -distal.y, -distal.z)
        val palmNorm = Vector3(if (side == 0) 0.9659258f else -0.9659258f, 0f, 0.25881904f)
        val rawX = if (side == 0) palmNorm else Vector3(-palmNorm.x, -palmNorm.y, -palmNorm.z)
        val dotXZ = rawX.x * zAxis.x + rawX.y * zAxis.y + rawX.z * zAxis.z
        val xAxis = normalizeOrNull(
            Vector3(
                rawX.x - zAxis.x * dotXZ,
                rawX.y - zAxis.y * dotXZ,
                rawX.z - zAxis.z * dotXZ,
            )
        ) ?: Vector3(1f, 0f, 0f)
        val yAxis = cross(zAxis, xAxis)
        val restTouchLocal = basisToQuat(xAxis, yAxis, zAxis)
        val qHandConj = if (side == 0) Q_HAND_CONJ_LEFT else Q_HAND_CONJ_RIGHT
        val restQuat = qNormalize(qMul(qMul(hmdYaw, restTouchLocal), qHandConj))

        // Target actual avatar palm at natural standing height (~50% eye height, clearing skirt/hips),
        // subtracting HAND_ORIGIN so the 13cm controller-to-palm offset does not lift hands to the waist.
        val localPalmPos = Vector3(if (side == 0) -0.18f else 0.18f, -0.78f, -0.02f)
        val palmOff = qRotate(hmdYaw, localPalmPos)
        val palmWorld = Vector3(
            vrHmdPose.translation.x + palmOff.x,
            vrHmdPose.translation.y + palmOff.y,
            vrHmdPose.translation.z + palmOff.z,
        )
        val handLocalInRaw = if (side == 0) HAND_ORIGIN_LEFT else HAND_ORIGIN_RIGHT
        val handOffWorld = qRotate(restQuat, handLocalInRaw)
        val restPos = Vector3(
            palmWorld.x - handOffWorld.x,
            palmWorld.y - handOffWorld.y,
            palmWorld.z - handOffWorld.z,
        )
        return Pose(restPos, restQuat)
    }

    /**
     * Holds the last tracked pose briefly during short occlusions, then reports poseIsValid = false
     * (valid = 0) while keeping the virtual controller connected so WASD/Esc/Tab/R keep working.
     */
    fun encodeUntrackedFallback(
        nowMs: Long,
        vrHmdPose: Pose,
        danceLockActive: Boolean = false,
    ): ByteArray {
        wantsSystemPointerRay = false
        leftPinkyTracker.onUntracked(nowMs)
        val keepLeftRingActive = !danceLockActive && (side == 0) &&
            (activeGesture == FingerGesture.RING_A) &&
            (nowMs < btnMinHoldUntilMs ||
                (nowMs - leftRingActiveLastSeenMs) <= LEFT_RING_ACTIVE_OCCLUSION_GRACE_MS)
        if (!keepLeftRingActive) {
            activeGesture = FingerGesture.NONE
            btnMinHoldUntilMs = 0L
            leftRingActiveLastSeenMs = 0L
        }
        pendingGesture = FingerGesture.NONE
        pendingGestureFrames = 0
        stickAnchorRelPos = null
        smoothTurnRadPerSec = 0f
        smStickX = 0f
        smStickY = 0f
        stickGuideState = StickGuideState.INACTIVE
        if (side == 0 && (danceLockActive || (leftRingHoldStartMs != 0L &&
                (nowMs - leftRingLastSeenMs) > LEFT_RING_HOLD_OCCLUSION_GRACE_MS))
        ) {
            leftRingHoldStartMs = 0L
            leftRingLastSeenMs = 0L
        }
        val keepGripActive = !danceLockActive && isGripHeld && (nowMs - gripLastSeenMs) <= GRIP_OCCLUSION_GRACE_MS
        if (!keepGripActive && isGripHeld) {
            isGripHeld = false
            gripEngageFrames = 0
            gripLastSeenMs = 0L
            gripReleaseCooldownUntilMs = nowMs + GRIP_RELEASE_COOLDOWN_MS
            gripPeakAvgCurlDeg = 0f
        }
        val restPose = computeRestPoseInVr(vrHmdPose)
        val prevPos = lastTrackedVrPos
        val prevQuat = lastTrackedVrQuat
        val hasPrev = prevPos != null && prevQuat != null && lastTrackedUptimeMs != 0L
        val lostMs = if (!hasPrev) {
            HAND_LOST_GRACE_MS + HAND_LOST_LOWER_MS
        } else {
            (nowMs - lastTrackedUptimeMs).coerceAtLeast(0L)
        }
        val outPos: Vector3
        val outQuat: Quaternion
        val outAngles = FloatArray(20)
        val poseValid: Boolean
        val confidence: Float
        if (hasPrev && lostMs < HAND_LOST_HOLD_MS) {
            poseValid = true
            confidence = 0.5f
            restBlend = 0f
            outPos = prevPos!!
            outQuat = prevQuat!!
            System.arraycopy(lastSentAngles, 0, outAngles, 0, 20)
        } else if (hasPrev && lostMs < HAND_LOST_RELAX_END_MS) {
            val u = ((lostMs - HAND_LOST_HOLD_MS).toFloat() / (HAND_LOST_RELAX_END_MS - HAND_LOST_HOLD_MS).toFloat()).coerceIn(0f, 1f)
            val s = u * u * (3f - 2f * u)
            poseValid = true
            confidence = lerpF(0.5f, 0.25f, s)
            restBlend = 0f
            outPos = prevPos!!
            outQuat = prevQuat!!
            for (i in 0 until 20) {
                outAngles[i] = lerpF(lastSentAngles[i], REST_ANGLES[i], s)
            }
        } else if (hasPrev && lostMs < HAND_LOST_GRACE_MS) {
            poseValid = true
            confidence = 0.2f
            restBlend = 0f
            outPos = prevPos!!
            outQuat = prevQuat!!
            System.arraycopy(REST_ANGLES, 0, outAngles, 0, 20)
        } else {
            poseValid = false
            confidence = 0.0f
            restBlend = 0f
            smAimBlend = 0f
            prePinchHoldUntilMs = 0L
            lastRayOrigin = null
            lastRayDir = null
            triggerClicked = false
            smInit = false
            smAnglesInit = false
            outPos = prevPos ?: restPose.translation
            outQuat = prevQuat ?: restPose.rotation
            System.arraycopy(REST_ANGLES, 0, outAngles, 0, 20)
            System.arraycopy(REST_ANGLES, 0, lastSentAngles, 0, 20)
            if (!wasPoseInvalid) {
                wasPoseInvalid = true
                Log.i(TAG, "hand side=$side untracked->POSE_INVALID lostMs=$lostMs")
            }
        }
        val out = ByteBuffer.allocate(PAYLOAD_BYTES).order(ByteOrder.LITTLE_ENDIAN)
        out.put(side.toByte())
        out.put((if (poseValid) 1 else 0).toByte()) // valid (false after grace so VR apps can release arm IK while keeping buttons/sticks active)
        out.putShort((FLAG_RAW_POSE or FLAG_FINGER_ANGLES).toShort())
        out.putFloat(outPos.x); out.putFloat(outPos.y); out.putFloat(outPos.z)
        out.putFloat(outQuat.x); out.putFloat(outQuat.y); out.putFloat(outQuat.z); out.putFloat(outQuat.w)
        out.putFloat(outPos.x); out.putFloat(outPos.y); out.putFloat(outPos.z)
        out.putFloat(outQuat.x); out.putFloat(outQuat.y); out.putFloat(outQuat.z); out.putFloat(outQuat.w)
        out.putFloat(0f) // triggerVal
        out.putFloat(if (keepGripActive) 1.0f else 0f) // gripVal
        out.putFloat(0f) // thumbstick x
        out.putFloat(0f) // thumbstick y
        // Keep thumb capacitive touch active (with trigger/grip zeroed) so VRChat's Knuckles
        // gesture classifier evaluates Gesture = 0 (Neutral) rather than HandOpen (2) or HandGun (6).
        // Preserve an active left-ring BTN_A hold across brief optical occlusions (keeps PTT
        // uninterrupted mid-sentence and guarantees the minimum toggle press duration).
        // Also preserve an active grip hold across brief optical occlusions so held objects do not drop.
        val keepQuickMenuPulse = !danceLockActive && (side == 0) && leftPinkyTracker.isPulseActive(nowMs)
        val fallbackBtns = if (danceLockActive) {
            BTN_TOUCH_VALID or BTN_THUMB_TOUCH
        } else {
            BTN_TOUCH_VALID or BTN_THUMB_TOUCH or
                (if (keepLeftRingActive) BTN_A else 0) or
                (if (keepQuickMenuPulse) BTN_B else 0) or
                (if (keepGripActive) (BTN_GRIP_CLICK or BTN_GRIP_TOUCH) else 0)
        }
        out.putInt(fallbackBtns)
        out.putFloat(if (keepGripActive && confidence < 0.5f) 0.5f else confidence) // handConfidence
        writeFingerAngles(
            out = out,
            thumbTuckDeg = outAngles[0],
            thumbOpposeDeg = outAngles[1],
            thumbCurl1Deg = outAngles[2],
            thumbCurl2Deg = outAngles[3],
            idxMcp = outAngles[4],
            idxPip = outAngles[5],
            idxDip = outAngles[6],
            midMcp = outAngles[7],
            midPip = outAngles[8],
            midDip = outAngles[9],
            rngMcp = outAngles[10],
            rngPip = outAngles[11],
            rngDip = outAngles[12],
            pnkMcp = outAngles[13],
            pnkPip = outAngles[14],
            pnkDip = outAngles[15],
            splay0 = outAngles[16],
            splay1 = outAngles[17],
            splay2 = outAngles[18],
            splay3 = outAngles[19],
        )
        return out.array()
    }

    /**
     * Emits a clean POSE_INVALID controller packet with neutral fingers when KB&Mouse
     * owns VR control so SteamVR/VRChat releases the avatar's hand IK instead of freezing
     * hands mid-air while moving.
     */
    fun encodeSuppressedPose(nowMs: Long, vrHmdPose: Pose): ByteArray {
        wantsSystemPointerRay = false
        clearFingerGesture()
        triggerClicked = false
        smAimBlend = 0f
        prePinchHoldUntilMs = 0L
        lastRayOrigin = null
        lastRayDir = null
        smInit = false
        smAnglesInit = false
        lastTrackedUptimeMs = 0L
        middleStickReleaseGraceUntilMs = 0L
        isGripHeld = false
        gripEngageFrames = 0
        gripLastSeenMs = 0L
        gripReleaseCooldownUntilMs = 0L
        gripPeakAvgCurlDeg = 0f
        lastHandSpeedMps = 0f
        speedPrevPalmPos = null
        speedPrevMs = 0L
        pinkyPressStartMs = 0L
        rightActionMenuUntilMs = 0L
        leftPinkyTracker.reset()
        restBlend = 0f
        System.arraycopy(REST_ANGLES, 0, lastSentAngles, 0, 20)
        if (!wasPoseInvalid) {
            wasPoseInvalid = true
            Log.i(TAG, "hand side=$side kbMouse->POSE_INVALID")
        }
        val outPos = lastTrackedVrPos ?: computeRestPoseInVr(vrHmdPose).translation
        val outQuat = lastTrackedVrQuat ?: computeRestPoseInVr(vrHmdPose).rotation
        val out = ByteBuffer.allocate(PAYLOAD_BYTES).order(ByteOrder.LITTLE_ENDIAN)
        out.put(side.toByte())
        out.put(0.toByte()) // valid = false
        out.putShort((FLAG_RAW_POSE or FLAG_FINGER_ANGLES).toShort())
        out.putFloat(outPos.x); out.putFloat(outPos.y); out.putFloat(outPos.z)
        out.putFloat(outQuat.x); out.putFloat(outQuat.y); out.putFloat(outQuat.z); out.putFloat(outQuat.w)
        out.putFloat(outPos.x); out.putFloat(outPos.y); out.putFloat(outPos.z)
        out.putFloat(outQuat.x); out.putFloat(outQuat.y); out.putFloat(outQuat.z); out.putFloat(outQuat.w)
        out.putFloat(0f) // triggerVal
        out.putFloat(0f) // gripVal
        out.putFloat(0f) // thumbstick x
        out.putFloat(0f) // thumbstick y
        out.putInt(BTN_TOUCH_VALID or BTN_THUMB_TOUCH)
        out.putFloat(0.0f) // handConfidence
        writeFingerAngles(
            out = out,
            thumbTuckDeg = REST_ANGLES[0],
            thumbOpposeDeg = REST_ANGLES[1],
            thumbCurl1Deg = REST_ANGLES[2],
            thumbCurl2Deg = REST_ANGLES[3],
            idxMcp = REST_ANGLES[4],
            idxPip = REST_ANGLES[5],
            idxDip = REST_ANGLES[6],
            midMcp = REST_ANGLES[7],
            midPip = REST_ANGLES[8],
            midDip = REST_ANGLES[9],
            rngMcp = REST_ANGLES[10],
            rngPip = REST_ANGLES[11],
            rngDip = REST_ANGLES[12],
            pnkMcp = REST_ANGLES[13],
            pnkPip = REST_ANGLES[14],
            pnkDip = REST_ANGLES[15],
            splay0 = REST_ANGLES[16],
            splay1 = REST_ANGLES[17],
            splay2 = REST_ANGLES[18],
            splay3 = REST_ANGLES[19],
        )
        return out.array()
    }

    /**
     * Builds the 396-byte wire payload from a system pointer ray alone (bonesValid = 0, no raw-pose flag)
     * when hand joint state is temporarily unavailable.
     */
    fun encodeSystemRayOnly(
        nowMs: Long,
        transformPose: (Pose) -> Pose,
        rayOverride: SystemRayOverride,
    ): ByteArray? {
        wantsSystemPointerRay = false
        clearFingerGesture()
        if (!rayOverride.isPinching) {
            return null
        }
        if ((nowMs - rayOverride.uptimeMs) !in 0L..SYSTEM_RAY_ONLY_MAX_AGE_MS) {
            return null
        }
        val rayDir = normalizeOrNull(qRotate(rayOverride.percAimPose.rotation, Vector3(0f, 0f, -1f))) ?: return null
        wantsSystemPointerRay = true
        val qTipConj = if (side == 0) Q_TIP_CONJ_LEFT else Q_TIP_CONJ_RIGHT
        val rawQuat = qNormalize(qMul(lookRotationWithUp(rayDir), qTipConj))
        val tipLocalInRaw = if (side == 0) TIP_ORIGIN_LEFT else TIP_ORIGIN_RIGHT
        val tipOffWorld = qRotate(rawQuat, tipLocalInRaw)
        val rawPos = Vector3(
            rayOverride.percAimPose.translation.x - tipOffWorld.x,
            rayOverride.percAimPose.translation.y - tipOffWorld.y,
            rayOverride.percAimPose.translation.z - tipOffWorld.z,
        )
        val vrAim = transformPose(Pose(rawPos, rawQuat))
        lastTrackedVrPos = vrAim.translation
        lastTrackedVrQuat = vrAim.rotation
        lastTrackedUptimeMs = nowMs
        restBlend = 0f
        wasPoseInvalid = false
        lastSentAngles[0] = POINT_THUMB_TUCK_DEG; lastSentAngles[1] = POINT_THUMB_OPPOSE_DEG
        lastSentAngles[2] = POINT_THUMB_CURL1_DEG; lastSentAngles[3] = POINT_THUMB_CURL2_DEG
        lastSentAngles[4] = 0f; lastSentAngles[5] = 0f; lastSentAngles[6] = 0f
        lastSentAngles[7] = POINT_MID_MCP_DEG; lastSentAngles[8] = POINT_MID_PIP_DEG; lastSentAngles[9] = POINT_MID_DIP_DEG
        lastSentAngles[10] = POINT_RNG_MCP_DEG; lastSentAngles[11] = POINT_RNG_PIP_DEG; lastSentAngles[12] = POINT_RNG_DIP_DEG
        lastSentAngles[13] = POINT_PNK_MCP_DEG; lastSentAngles[14] = POINT_PNK_PIP_DEG; lastSentAngles[15] = POINT_PNK_DIP_DEG
        lastSentAngles[16] = POINT_INDEX_SPLAY_DEG; lastSentAngles[17] = 0f
        lastSentAngles[18] = 0f; lastSentAngles[19] = 0f
        val triggerVal = if (rayOverride.isPinching) 1.0f else 0.0f
        val buttonsMask = BTN_TOUCH_VALID or (
            if (rayOverride.isPinching) {
                BTN_TRIGGER_CLICK or BTN_TRIGGER_TOUCH or BTN_THUMB_TOUCH
            } else {
                BTN_TRIGGER_TOUCH or BTN_THUMB_TOUCH
            }
            )

        val out = ByteBuffer.allocate(PAYLOAD_BYTES).order(ByteOrder.LITTLE_ENDIAN)
        out.put(side.toByte())
        out.put(1.toByte()) // valid
        out.putShort((FLAG_SYSTEM_RAY_ACTIVE or FLAG_RAW_POSE or FLAG_FINGER_ANGLES).toShort()) // bit0=0 (no bones), bit1=1 (system ray active), bit2=1 (aimPose is final /pose/raw), bit3=1 (finger angles)

        // aimPose[7]
        out.putFloat(vrAim.translation.x); out.putFloat(vrAim.translation.y); out.putFloat(vrAim.translation.z)
        out.putFloat(vrAim.rotation.x); out.putFloat(vrAim.rotation.y); out.putFloat(vrAim.rotation.z); out.putFloat(vrAim.rotation.w)

        // gripPose[7]
        out.putFloat(vrAim.translation.x); out.putFloat(vrAim.translation.y); out.putFloat(vrAim.translation.z)
        out.putFloat(vrAim.rotation.x); out.putFloat(vrAim.rotation.y); out.putFloat(vrAim.rotation.z); out.putFloat(vrAim.rotation.w)

        out.putFloat(triggerVal)
        out.putFloat(0f) // gripVal
        out.putFloat(0f) // thumbstick x
        out.putFloat(0f) // thumbstick y
        out.putInt(buttonsMask)
        out.putFloat(1.0f) // handConfidence
        writeFingerAngles(
            out = out,
            thumbTuckDeg = POINT_THUMB_TUCK_DEG,
            thumbOpposeDeg = POINT_THUMB_OPPOSE_DEG,
            thumbCurl1Deg = POINT_THUMB_CURL1_DEG,
            thumbCurl2Deg = POINT_THUMB_CURL2_DEG,
            idxMcp = 0f,
            idxPip = 0f,
            idxDip = 0f,
            midMcp = POINT_MID_MCP_DEG,
            midPip = POINT_MID_PIP_DEG,
            midDip = POINT_MID_DIP_DEG,
            rngMcp = POINT_RNG_MCP_DEG,
            rngPip = POINT_RNG_PIP_DEG,
            rngDip = POINT_RNG_DIP_DEG,
            pnkMcp = POINT_PNK_MCP_DEG,
            pnkPip = POINT_PNK_PIP_DEG,
            pnkDip = POINT_PNK_DIP_DEG,
            splay0 = POINT_INDEX_SPLAY_DEG,
            splay1 = 0f,
            splay2 = 0f,
            splay3 = 0f,
        )
        // Remaining 264 bytes stay zeroed.
        return out.array()
    }

    /**
     * Builds the 396-byte wire payload or returns null when the hand is unavailable.
     */
    fun encode(
        state: Hand.State?,
        nowMs: Long = SystemClock.uptimeMillis(),
        transformPose: (Pose) -> Pose = { it },
        suppressClicks: Boolean = false,
        suppressIndexOnly: Boolean = suppressClicks,
        rayOverride: SystemRayOverride? = null,
        handAimMode: Int = MonitorControlPrefs.PCVR_HAND_AIM_PRE_PINCH,
        vrHmdPose: Pose? = null,
        percHeadPose: Pose? = null,
        rightHandUseThumbstickX: Boolean = false,
        effectiveGenericProfile: Boolean = false,
        danceLockActive: Boolean = false,
    ): ByteArray? {
        wantsSystemPointerRay = false
        if (state == null || state.trackingState != TrackingState.TRACKING) {
            return null
        }
        val buf = state.handJointsBuffer
        if (buf.limit() < MIN_FLOATS) {
            return null
        }

        val palmPos = readPos(buf, JOINT_PALM) ?: return null
        val palmQuat = readQuat(buf, JOINT_PALM)
        val wristPos = readPos(buf, JOINT_WRIST) ?: return null
        val wristQuat = readQuat(buf, JOINT_WRIST)
        val thumbTip = readPos(buf, JOINT_THUMB_TIP) ?: return null
        val indexTip = readPos(buf, JOINT_INDEX_TIP) ?: return null
        val middleTip = readPos(buf, JOINT_MIDDLE_TIP) ?: return null
        val ringTip = readPos(buf, JOINT_RING_TIP) ?: return null
        val littleTip = readPos(buf, JOINT_LITTLE_TIP) ?: return null
        val indexProximal = readPos(buf, JOINT_INDEX_PROXIMAL)
        val middleProximal = readPos(buf, JOINT_MIDDLE_PROXIMAL)
        val littleProximal = readPos(buf, JOINT_LITTLE_PROXIMAL)

        // Runtime-independent anatomical hand basis (decoupled from WRIST quaternion bias),
        // with bracketed +53 deg X wrist offset for 1:1 hand pose and +40 deg X for UI-laser tip.
        val handTouchQuat = buildAnatomicalHandTouchQuat(wristPos, indexProximal, middleProximal, littleProximal)
            ?: (palmQuat ?: wristQuat)?.let { qNormalize(qMul(it, if (side == 0) ROTZ_N90 else ROTZ_P90)) }
            ?: lookRotationWithUp(Vector3(indexTip.x - palmPos.x, indexTip.y - palmPos.y, indexTip.z - palmPos.z))
        val qHandConj = if (side == 0) Q_HAND_CONJ_LEFT else Q_HAND_CONJ_RIGHT
        val qTipConj = if (side == 0) Q_TIP_CONJ_LEFT else Q_TIP_CONJ_RIGHT
        val rawQuat1to1 = qNormalize(qMul(handTouchQuat, qHandConj))
        val handLocalInRaw = if (side == 0) HAND_ORIGIN_LEFT else HAND_ORIGIN_RIGHT
        val handOffWorld = qRotate(rawQuat1to1, handLocalInRaw)
        val rawPos1to1 = Vector3(
            palmPos.x - handOffWorld.x,
            palmPos.y - handOffWorld.y,
            palmPos.z - handOffWorld.z,
        )

        // Compute normalized finger extension ratios with EMA smoothing for clean Touch gestures.
        val handScale = if (middleProximal != null) {
            dist(wristPos, middleProximal).coerceIn(0.06f, 0.14f)
        } else {
            0.09f
        }
        val indexExt = dist(indexTip, palmPos) / handScale
        val middleExt = dist(middleTip, palmPos) / handScale
        val ringExt = dist(ringTip, palmPos) / handScale
        val littleExt = dist(littleTip, palmPos) / handScale
        val thumbOut = if (indexProximal != null) {
            dist(thumbTip, indexProximal) / handScale
        } else {
            dist(thumbTip, palmPos) / handScale
        }
        if (!smInit) {
            smIndex = indexExt
            smMiddle = middleExt
            smRing = ringExt
            smLittle = littleExt
            smThumb = thumbOut
            smInit = true
        } else {
            smIndex += GESTURE_EMA_ALPHA * (indexExt - smIndex)
            smMiddle += GESTURE_EMA_ALPHA * (middleExt - smMiddle)
            smRing += GESTURE_EMA_ALPHA * (ringExt - smRing)
            smLittle += GESTURE_EMA_ALPHA * (littleExt - smLittle)
            smThumb += GESTURE_EMA_ALPHA * (thumbOut - smThumb)
        }

        val indexCurled = smIndex < 0.78f
        val middleCurled = smMiddle < 0.78f
        val ringCurled = smRing < 0.74f
        val littleCurled = smLittle < 0.68f
        val thumbUp = smThumb > 0.46f
        val lower3Curled = middleCurled && ringCurled && littleCurled

        val indexThumbDist = dist(indexTip, thumbTip)
        val middleThumbDist = dist(middleTip, thumbTip)
        val ringThumbDist = dist(ringTip, thumbTip)
        val pinkyThumbDist = dist(littleTip, thumbTip)
        val thDist = readPos(buf, JOINT_THUMB_DISTAL)
        val ringDist = readPos(buf, FINGER_DIST_JOINTS[2])
        val littleDist = readPos(buf, FINGER_DIST_JOINTS[3])
        val ringPinchDist = minOf(
            if (thDist != null) pointToSegmentDist(ringTip, thDist, thumbTip) else ringThumbDist,
            if (ringDist != null) dist(ringDist, thumbTip) else ringThumbDist,
            ringThumbDist,
        )
        val pinkyPinchDist = minOf(
            if (thDist != null) pointToSegmentDist(littleTip, thDist, thumbTip) else pinkyThumbDist,
            if (littleDist != null) dist(littleDist, thumbTip) else pinkyThumbDist,
            pinkyThumbDist,
        )
        val indexPrePinchDist = if (thDist != null) {
            minOf(indexThumbDist, pointToSegmentDist(indexTip, thDist, thumbTip))
        } else {
            indexThumbDist
        }
        val effectiveSuppressClicks = suppressClicks || danceLockActive
        val blockIndex = effectiveSuppressClicks || suppressIndexOnly
        val useSystemRay = !blockIndex && rayOverride != null && (nowMs - rayOverride.uptimeMs) in 0L..SYSTEM_RAY_MAX_AGE_MS

        val isPinching: Boolean
        if (blockIndex) {
            triggerClicked = false
            isPinching = false
        } else if (useSystemRay) {
            triggerClicked = rayOverride!!.isPinching
            isPinching = rayOverride.isPinching
        } else {
            triggerClicked = when {
                !triggerClicked && indexPrePinchDist < 0.021f -> true
                triggerClicked && indexPrePinchDist > 0.029f -> false
                else -> triggerClicked
            }
            isPinching = triggerClicked
        }
        if (isPinching) {
            middleStickReleaseGraceUntilMs = 0L
        }
        // Extract 20 real anatomical joint angles directly from 3D joint positions.
        val distalDir = qRotate(handTouchQuat, Vector3(0f, 0f, -1f))
        val radialDir = qRotate(handTouchQuat, Vector3(0f, 1f, 0f))
        val palmNormal = qRotate(handTouchQuat, if (side == 0) Vector3(1f, 0f, 0f) else Vector3(-1f, 0f, 0f))
        val rawAngles = FloatArray(20)

        // Thumb CMC tuck/oppose + MCP/IP flexion
        val thMeta = readPos(buf, JOINT_THUMB_METACARPAL)
        val thProx = readPos(buf, JOINT_THUMB_PROXIMAL)
        val vThMeta = if (thProx != null) normalizeOrNull(sub(thProx, thMeta ?: wristPos)) else null
        val vThProx = if (thDist != null && thProx != null) normalizeOrNull(sub(thDist, thProx)) else null
        val vThDist = if (thDist != null) normalizeOrNull(sub(thumbTip, thDist)) else null
        if (vThMeta != null) {
            rawAngles[0] = ((0.60f - dot(vThMeta, radialDir)) * 65f).coerceIn(-15f, 48f) // thumbTuckDeg
            rawAngles[1] = ((dot(vThMeta, palmNormal) - 0.25f) * 70f).coerceIn(-15f, 48f) // thumbOpposeDeg
        }
        if (vThMeta != null && vThProx != null) {
            rawAngles[2] = acosDeg(vThMeta, vThProx).coerceIn(0f, 65f) // thumbCurl1Deg
        }
        if (vThProx != null && vThDist != null) {
            rawAngles[3] = acosDeg(vThProx, vThDist).coerceIn(0f, 80f) // thumbCurl2Deg
        }

        // 4 fingers (0=Index, 1=Middle, 2=Ring, 3=Pinky): MCP/PIP/DIP flexion + MCP splay
        val fallbackHinge = if (side == 0) Vector3(-radialDir.x, -radialDir.y, -radialDir.z) else radialDir
        for (f in 0 until 4) {
            val jMeta = readPos(buf, FINGER_META_JOINTS[f])
            val jProx = readPos(buf, FINGER_PROX_JOINTS[f])
            val jInt = readPos(buf, FINGER_INT_JOINTS[f])
            val jDist = readPos(buf, FINGER_DIST_JOINTS[f])
            val jTip = readPos(buf, FINGER_TIP_JOINTS[f])
            val vMeta = if (jProx != null) normalizeOrNull(sub(jProx, jMeta ?: wristPos)) ?: distalDir else distalDir
            val vProx = if (jInt != null && jProx != null) normalizeOrNull(sub(jInt, jProx)) ?: vMeta else vMeta
            val vInt = if (jDist != null && jInt != null) normalizeOrNull(sub(jDist, jInt)) ?: vProx else vProx
            val vDist = if (jTip != null && jDist != null) normalizeOrNull(sub(jTip, jDist)) ?: vInt else vInt
            val hinge = normalizeOrNull(cross(vMeta, palmNormal)) ?: fallbackHinge

            val mcpDeg = signedBendDeg(vMeta, vProx, hinge).coerceIn(-10f, 95f)
            val pipDeg = signedBendDeg(vProx, vInt, hinge).coerceIn(0f, 105f)
            val dipDeg = signedBendDeg(vInt, vDist, hinge).coerceIn(0f, 85f)

            val dotNP = dot(vProx, palmNormal)
            val vProxPalm = normalizeOrNull(
                Vector3(
                    vProx.x - palmNormal.x * dotNP,
                    vProx.y - palmNormal.y * dotNP,
                    vProx.z - palmNormal.z * dotNP,
                )
            )
            val splayDeg = if (vProxPalm != null) {
                val rawSp = Math.toDegrees(
                    atan2(dot(vProxPalm, radialDir).toDouble(), dot(vProxPalm, distalDir).toDouble())
                ).toFloat() - REST_SPLAY_DEG[f]
                val fade = ((80f - mcpDeg) / 25f).coerceIn(0f, 1f)
                (rawSp * fade).coerceIn(-22f, 22f)
            } else {
                0f
            }

            val curlBase = 4 + f * 3
            rawAngles[curlBase + 0] = mcpDeg
            rawAngles[curlBase + 1] = pipDeg
            rawAngles[curlBase + 2] = dipDeg
            rawAngles[16 + f] = splayDeg
        }

        if (!smAnglesInit) {
            System.arraycopy(rawAngles, 0, smAngles, 0, 20)
            smAnglesInit = true
        } else {
            for (i in 0 until 20) {
                smAngles[i] += ANGLE_EMA_ALPHA * (rawAngles[i] - smAngles[i])
            }
        }

        val thumbTuckDeg = smAngles[0]
        val thumbOpposeDeg = smAngles[1]
        val thumbCurl1Deg = smAngles[2]
        val thumbCurl2Deg = smAngles[3]
        val idxMcp = smAngles[4]; val idxPip = smAngles[5]; val idxDip = smAngles[6]
        val midMcp = smAngles[7]; val midPip = smAngles[8]; val midDip = smAngles[9]
        val rngMcp = smAngles[10]; val rngPip = smAngles[11]; val rngDip = smAngles[12]
        val pnkMcp = smAngles[13]; val pnkPip = smAngles[14]; val pnkDip = smAngles[15]
        val avgLower3Curl = ((midMcp + midPip) + (rngMcp + rngPip) + (pnkMcp + pnkPip)) / 3f
        val rawMidCurl = rawAngles[7] + rawAngles[8]
        val rawRngCurl = rawAngles[10] + rawAngles[11]
        val rawPnkCurl = rawAngles[13] + rawAngles[14]
        val rawLower3Avg = (rawMidCurl + rawRngCurl + rawPnkCurl) / 3f
        val prevPalmForSpeed = speedPrevPalmPos
        val dtSpeedMs = nowMs - speedPrevMs
        if (prevPalmForSpeed == null || dtSpeedMs > 120L || dtSpeedMs < 0L) {
            lastHandSpeedMps = 0f
            speedPrevPalmPos = palmPos
            speedPrevMs = nowMs
        } else if (dtSpeedMs in 12L..100L) {
            lastHandSpeedMps = (dist(palmPos, prevPalmForSpeed) / (dtSpeedMs / 1000f)).coerceIn(0f, 15f)
            speedPrevPalmPos = palmPos
            speedPrevMs = nowMs
        }

        val isClenchedFistOrThumb = (idxMcp + idxPip > 145f) && avgLower3Curl > 125f && !isPinching

        // VRChat hand-tracking-inspired non-index pinch gestures + native hysteresis Grip (Grab):
        // - Lower 3 fingers curled -> isGripHeld (Grab), keeping 1:1 hand pose and independent index Trigger (Use)
        // - Middle drag: virtual thumbstick (locomotion / turn, or 2D disc when right Action Menu is armed)
        // - Left ring: hold ~300ms to engage, then sustain BTN_A while pinched (works for both Toggle Mic and PTT)
        // - Left pinky (VRChat profile): short press -> Quick Menu BTN_B pulse; long hold >= 550ms -> Dance Lock toggle
        //   (Dance Lock unlock remains active even while Dance Lock is ON or in Generic profile!)
        // - Right ring: quick pinch for A (jump)
        // - Right pinky: B (menu / action; long hold >= 380ms arms 2D Action Menu stick)
        if (effectiveGenericProfile || (side == 1 && rightActionMenuUntilMs != 0L && nowMs >= rightActionMenuUntilMs)) {
            rightActionMenuUntilMs = 0L
            if (effectiveGenericProfile) {
                pinkyPressStartMs = 0L
                leftRingHoldStartMs = 0L
                leftRingLastSeenMs = 0L
            }
        }
        val leftPinkyStep = if (side == 0) {
            val allowLeftPinkyDetect = !suppressClicks && !isGripHeld &&
                activeGesture == FingerGesture.NONE && leftRingHoldStartMs == 0L
            val pinkyOpenCurl = (idxMcp + idxPip) < 48f
            val pinkyThumbCrossed = (thumbTuckDeg + thumbOpposeDeg)
            val pinkyEntryOk = allowLeftPinkyDetect &&
                indexPrePinchDist >= 0.025f &&
                indexThumbDist >= NON_INDEX_MIN_INDEX_SEP_M &&
                (idxMcp + idxPip) < NON_INDEX_MAX_INDEX_CURL_DEG &&
                !isClenchedFistOrThumb
            val middleRawHit = pinkyEntryOk &&
                middleThumbDist <= STICK_ENGAGE_M &&
                middleThumbDist < indexThumbDist - NON_INDEX_INDEX_MARGIN_M &&
                middleThumbDist <= ringPinchDist &&
                middleThumbDist <= pinkyPinchDist
            val pDirect = pinkyEntryOk && !middleRawHit &&
                pinkyPinchDist <= PINKY_ENGAGE_M &&
                pinkyPinchDist < ringPinchDist - 0.008f &&
                pinkyPinchDist < middleThumbDist - 0.018f &&
                pinkyPinchDist < indexThumbDist - 0.018f
            val pFallback = pinkyEntryOk && !middleRawHit &&
                pinkyPinchDist <= PINKY_FALLBACK_M &&
                pnkMcp >= 32f &&
                pinkyOpenCurl &&
                (midMcp + midPip) < 48f &&
                pinkyThumbCrossed >= 42f &&
                middleThumbDist >= 0.065f &&
                indexThumbDist >= 0.075f
            val leftPinkyCand = pDirect || pFallback
            val leftPinkyStillHeld = leftPinkyCand || (
                allowLeftPinkyDetect &&
                    pinkyPinchDist <= PINKY_RELEASE_M &&
                    !middleRawHit &&
                    indexPrePinchDist >= 0.025f &&
                    !isClenchedFistOrThumb
                )
            val leftPinkyClearlyOpened =
                pinkyPinchDist > LEFT_PINKY_FAST_RELEASE_M ||
                    middleRawHit ||
                    indexPrePinchDist < 0.021f
            val step = leftPinkyTracker.step(
                nowMs = nowMs,
                pinkyCand = leftPinkyCand,
                pinkyStillHeld = leftPinkyStillHeld,
                clearlyOpened = leftPinkyClearlyOpened,
                suppressAll = suppressClicks,
                danceLockActive = danceLockActive,
                effectiveGenericProfile = effectiveGenericProfile,
            )
            if (step.danceLockToggled) {
                Log.i(
                    TAG,
                    "vrGest side=0 LEFT_PINKY_HOLD->DANCE_LOCK_TOGGLE " +
                        "pnkSegMm=${(pinkyPinchDist * 1000f).toInt()} wasLocked=$danceLockActive",
                )
                onLeftPinkyDanceLockToggle?.invoke()
            }
            step
        } else {
            LeftPinkyStepResult()
        }
        if (effectiveSuppressClicks) {
            clearFingerGesture()
            isGripHeld = false
            gripEngageFrames = 0
            gripLastSeenMs = 0L
            pinkyPressStartMs = 0L
            rightActionMenuUntilMs = 0L
        } else {
            // Update hysteresis grip state only when not executing a non-index pinch gesture.
            if (activeGesture == FingerGesture.NONE && leftRingHoldStartMs == 0L && !leftPinkyStep.holding) {
                val gripCond = evaluateGripHysteresis(
                    wasHeld = isGripHeld,
                    midCurlDeg = midMcp + midPip,
                    rngCurlDeg = rngMcp + rngPip,
                    pnkCurlDeg = pnkMcp + pnkPip,
                    rawMidCurlDeg = rawMidCurl,
                    rawRngCurlDeg = rawRngCurl,
                    rawPnkCurlDeg = rawPnkCurl,
                    handSpeedMps = lastHandSpeedMps,
                    peakHoldAvgCurlDeg = gripPeakAvgCurlDeg,
                )
                if (!isGripHeld) {
                    if (gripCond) {
                        gripEngageFrames++
                        if (gripEngageFrames >= GRIP_ENGAGE_FRAMES) {
                            isGripHeld = true
                            gripLastSeenMs = nowMs
                            gripEngageFrames = 0
                            gripReleaseCooldownUntilMs = 0L
                            gripPeakAvgCurlDeg = maxOf(avgLower3Curl, rawLower3Avg)
                            pendingGesture = FingerGesture.NONE
                            pendingGestureFrames = 0
                            prePinchHoldUntilMs = 0L
                            rightActionMenuUntilMs = 0L
                            Log.i(
                                TAG,
                                "vrGrip side=$side NONE->HELD mid=${(midMcp + midPip).toInt()} " +
                                    "rng=${(rngMcp + rngPip).toInt()} pnk=${(pnkMcp + pnkPip).toInt()}",
                            )
                        }
                    } else {
                        gripEngageFrames = 0
                    }
                } else {
                    if (gripCond) {
                        gripLastSeenMs = nowMs
                        gripPeakAvgCurlDeg = maxOf(gripPeakAvgCurlDeg, rawLower3Avg)
                    } else {
                        isGripHeld = false
                        gripEngageFrames = 0
                        gripLastSeenMs = 0L
                        gripReleaseCooldownUntilMs = nowMs + GRIP_RELEASE_COOLDOWN_MS
                        gripPeakAvgCurlDeg = 0f
                        Log.i(
                            TAG,
                            "vrGrip side=$side HELD->NONE mid=${(midMcp + midPip).toInt()} " +
                                "rng=${(rngMcp + rngPip).toInt()} pnk=${(pnkMcp + pnkPip).toInt()} " +
                                "spd=${"%.2f".format(lastHandSpeedMps)}",
                        )
                    }
                }
            }
            if (activeGesture != FingerGesture.NONE) {
                if (activeGesture == FingerGesture.PINKY_B && pinkyPressStartMs != 0L &&
                    shouldArmRightActionMenu(side, effectiveGenericProfile, nowMs - pinkyPressStartMs)
                ) {
                    rightActionMenuUntilMs = nowMs + RIGHT_ACTION_MENU_IDLE_TIMEOUT_MS
                }
                val shouldRelease = when (activeGesture) {
                    FingerGesture.MIDDLE_STICK -> middleThumbDist > STICK_RELEASE_M
                    FingerGesture.RING_A -> if (shouldUseLeftRingHoldDelay(side, effectiveGenericProfile)) {
                        val stillHeld = !isPinching && ringPinchDist <= LEFT_RING_ACTIVE_RELEASE_M
                        if (stillHeld) {
                            leftRingActiveLastSeenMs = nowMs
                        }
                        val clearlyOpened = ringPinchDist > LEFT_RING_FAST_RELEASE_M
                        val releaseGraceExpired = (nowMs - leftRingActiveLastSeenMs) > LEFT_RING_ACTIVE_RELEASE_DEBOUNCE_MS
                        nowMs >= btnMinHoldUntilMs && (isPinching || clearlyOpened || releaseGraceExpired)
                    } else {
                        nowMs >= btnMinHoldUntilMs && ringPinchDist > RING_RELEASE_M
                    }
                    FingerGesture.PINKY_B -> nowMs >= btnMinHoldUntilMs && pinkyPinchDist > PINKY_RELEASE_M
                    FingerGesture.NONE -> true
                }
                if (shouldRelease) {
                    if (activeGesture == FingerGesture.MIDDLE_STICK) {
                        middleStickReleaseGraceUntilMs = nowMs + MIDDLE_STICK_RELEASE_GRACE_MS
                    } else if (side == 1 && activeGesture == FingerGesture.PINKY_B) {
                        val heldMs = if (pinkyPressStartMs != 0L) (nowMs - pinkyPressStartMs) else 0L
                        if (shouldArmRightActionMenu(side, effectiveGenericProfile, heldMs)) {
                            rightActionMenuUntilMs = nowMs + RIGHT_ACTION_MENU_IDLE_TIMEOUT_MS
                            Log.i(TAG, "vrGest side=1 RIGHT_ACTION_MENU->ARMED holdMs=$heldMs")
                        } else {
                            rightActionMenuUntilMs = 0L
                        }
                        pinkyPressStartMs = 0L
                    }
                    Log.i(TAG, "vrGest side=$side $activeGesture->NONE")
                    clearFingerGesture()
                }
            } else if (!isGripHeld) {
                val entryOk = !isPinching &&
                    indexThumbDist >= NON_INDEX_MIN_INDEX_SEP_M &&
                    (idxMcp + idxPip) < NON_INDEX_MAX_INDEX_CURL_DEG &&
                    !isClenchedFistOrThumb
                val postMiddleGraceOk = nowMs >= middleStickReleaseGraceUntilMs
                val idxOpenCurl = (idxMcp + idxPip) < 48f
                val thumbCrossed = (thumbTuckDeg + thumbOpposeDeg)
                val middleHit = entryOk &&
                    middleThumbDist <= STICK_ENGAGE_M &&
                    middleThumbDist < indexThumbDist - NON_INDEX_INDEX_MARGIN_M &&
                    middleThumbDist <= ringPinchDist &&
                    middleThumbDist <= pinkyPinchDist
                val ringDirect = entryOk && postMiddleGraceOk &&
                    ringPinchDist <= RING_ENGAGE_M &&
                    ringPinchDist < middleThumbDist - 0.012f &&
                    ringPinchDist < indexThumbDist - 0.015f &&
                    ringPinchDist <= pinkyPinchDist + 0.004f
                val ringFallback = entryOk && postMiddleGraceOk &&
                    ringPinchDist <= RING_FALLBACK_M &&
                    (rngMcp + rngPip) >= 62f &&
                    idxOpenCurl &&
                    (midMcp + midPip) < 52f &&
                    thumbCrossed >= 48f &&
                    middleThumbDist >= 0.058f &&
                    indexThumbDist >= 0.070f &&
                    ringPinchDist < pinkyPinchDist
                val pinkyDirect = entryOk && postMiddleGraceOk &&
                    pinkyPinchDist <= PINKY_ENGAGE_M &&
                    pinkyPinchDist < ringPinchDist - 0.008f &&
                    pinkyPinchDist < middleThumbDist - 0.018f &&
                    pinkyPinchDist < indexThumbDist - 0.018f
                val pinkyFallback = entryOk && postMiddleGraceOk &&
                    pinkyPinchDist <= PINKY_FALLBACK_M &&
                    pnkMcp >= 32f &&
                    idxOpenCurl &&
                    (midMcp + midPip) < 48f &&
                    thumbCrossed >= 42f &&
                    middleThumbDist >= 0.065f &&
                    indexThumbDist >= 0.075f

                if (shouldUseLeftRingHoldDelay(side, effectiveGenericProfile)) {
                    val leftRingCand = !middleHit && !leftPinkyStep.holding && (ringDirect || ringFallback)
                    if (leftRingCand) {
                        pendingGesture = FingerGesture.NONE
                        pendingGestureFrames = 0
                        if (leftRingHoldStartMs == 0L) {
                            leftRingHoldStartMs = nowMs
                        }
                        leftRingLastSeenMs = nowMs
                        val heldMs = nowMs - leftRingHoldStartMs
                        if (heldMs >= LEFT_RING_HOLD_MS) {
                            activeGesture = FingerGesture.RING_A
                            btnMinHoldUntilMs = nowMs + LEFT_RING_MIN_ACTIVE_HOLD_MS
                            leftRingActiveLastSeenMs = nowMs
                            leftRingHoldStartMs = 0L
                            leftRingLastSeenMs = 0L
                            Log.i(
                                TAG,
                                "vrGest side=0 LEFT_RING_HOLD->RING_A holdMs=$heldMs " +
                                    "rngSegMm=${(ringPinchDist * 1000f).toInt()}"
                            )
                            onLeftRingToggleFired?.invoke()
                        }
                    } else if (leftRingHoldStartMs != 0L) {
                        val keepOcclusionAlive = ringPinchDist <= RING_RELEASE_M &&
                            (nowMs - leftRingLastSeenMs) <= LEFT_RING_HOLD_OCCLUSION_GRACE_MS &&
                            !isPinching &&
                            !suppressClicks &&
                            !middleHit
                        if (!keepOcclusionAlive) {
                            leftRingHoldStartMs = 0L
                            leftRingLastSeenMs = 0L
                        }
                    }
                }

                if (activeGesture == FingerGesture.NONE) {
                    val cand = if (entryOk) {
                        when {
                            middleHit && !leftPinkyStep.holding -> FingerGesture.MIDDLE_STICK
                            shouldUseDirectRingGesture(side, effectiveGenericProfile) && (ringDirect || ringFallback) -> FingerGesture.RING_A
                            (side == 1 || effectiveGenericProfile) && (side != 0 || leftRingHoldStartMs == 0L) && (pinkyDirect || pinkyFallback) -> FingerGesture.PINKY_B
                            else -> FingerGesture.NONE
                        }
                    } else {
                        FingerGesture.NONE
                    }
                    if (cand != FingerGesture.NONE && cand == pendingGesture) {
                        pendingGestureFrames++
                        if (pendingGestureFrames >= GESTURE_DEBOUNCE_FRAMES) {
                            activeGesture = cand
                            pendingGesture = FingerGesture.NONE
                            pendingGestureFrames = 0
                            if (cand == FingerGesture.RING_A || cand == FingerGesture.PINKY_B) {
                                btnMinHoldUntilMs = nowMs + MIN_BTN_HOLD_MS
                                if (side == 1 && !effectiveGenericProfile && cand == FingerGesture.PINKY_B) {
                                    pinkyPressStartMs = nowMs
                                }
                            } else if (cand == FingerGesture.MIDDLE_STICK) {
                                val midPerc = lerpVec3(thumbTip, middleTip, 0.5f)
                                val refPos = percHeadPose?.translation ?: (vrHmdPose?.translation ?: Vector3.Zero)
                                val refRot = percHeadPose?.rotation ?: (vrHmdPose?.rotation ?: Quaternion.Identity)
                                val midSample = if (percHeadPose != null) midPerc else transformPose(Pose(midPerc, Quaternion.Identity)).translation
                                stickAnchorRelPos = sub(midSample, refPos)
                                val hmdFwdRaw = qRotate(refRot, Vector3(0f, 0f, -1f))
                                val fwdFlat = normalizeOrNull(Vector3(hmdFwdRaw.x, 0f, hmdFwdRaw.z)) ?: Vector3(0f, 0f, -1f)
                                stickAnchorFwd = fwdFlat
                                // cross(fwdFlat, +Y) -> (-fwdFlat.z, 0, fwdFlat.x)
                                stickAnchorRight = Vector3(-fwdFlat.z, 0f, fwdFlat.x)
                                smoothTurnRadPerSec = 0f
                                smStickX = 0f
                                smStickY = 0f
                            }
                            Log.i(
                                TAG,
                                "vrGest side=$side NONE->$activeGesture " +
                                    "midMm=${(middleThumbDist * 1000f).toInt()} " +
                                    "rngSegMm=${(ringPinchDist * 1000f).toInt()} " +
                                    "pnkSegMm=${(pinkyPinchDist * 1000f).toInt()} " +
                                    "idxMm=${(indexThumbDist * 1000f).toInt()}"
                            )
                        }
                    } else if (cand != FingerGesture.NONE) {
                        pendingGesture = cand
                        pendingGestureFrames = 1
                    } else {
                        pendingGesture = FingerGesture.NONE
                        pendingGestureFrames = 0
                    }
                }
            }
        }
        val rightActionMenuActive = (side == 1 && !effectiveGenericProfile && rightActionMenuUntilMs != 0L)
        if (rightActionMenuActive && (activeGesture == FingerGesture.MIDDLE_STICK || isPinching)) {
            rightActionMenuUntilMs = nowMs + RIGHT_ACTION_MENU_IDLE_TIMEOUT_MS
        }
        val effectiveIsPinching = if (isGripHeld && !blockIndex && !useSystemRay) {
            triggerClicked = when {
                !triggerClicked && indexPrePinchDist < GRIP_PINCH_ENGAGE_M -> true
                triggerClicked && indexPrePinchDist > GRIP_PINCH_RELEASE_M -> false
                else -> triggerClicked
            }
            triggerClicked
        } else {
            isPinching
        }

        // Evaluate virtual thumbstick drag offset relative to physical head-yaw basis captured at pinch start.
        if (activeGesture == FingerGesture.MIDDLE_STICK) {
            val midPerc = lerpVec3(thumbTip, middleTip, 0.5f)
            val refPos = percHeadPose?.translation ?: (vrHmdPose?.translation ?: Vector3.Zero)
            val midSample = if (percHeadPose != null) midPerc else transformPose(Pose(midPerc, Quaternion.Identity)).translation
            val relPos = sub(midSample, refPos)
            val anchor = stickAnchorRelPos ?: relPos.also { stickAnchorRelPos = it }
            val delta = sub(relPos, anchor)
            val dx = dot(delta, stickAnchorRight)
            val targetX: Float
            val targetY: Float
            var dzFwd = 0f
            if (side == 0) {
                // Left hand: horizontal XZ plane walk/strafe relative to initial head yaw
                smoothTurnRadPerSec = 0f
                dzFwd = dot(delta, stickAnchorFwd)
                val r = sqrt(dx * dx + dzFwd * dzFwd)
                if (r <= STICK_LEFT_DEADZONE_M) {
                    targetX = 0f
                    targetY = 0f
                } else {
                    val u = ((r - STICK_LEFT_DEADZONE_M) / (STICK_LEFT_MAX_M - STICK_LEFT_DEADZONE_M)).coerceIn(0f, 1f)
                    val curved = u.toDouble().pow(STICK_RESPONSE_EXP).toFloat()
                    targetX = (dx / r) * curved
                    targetY = (dzFwd / r) * curved
                }
            } else {
                // Right hand: isotropic 2D radial stick when Action Menu is armed;
                // otherwise right thumbstick X (Generic / override) or smooth HMD fpsYawRad (VRChat).
                val absDx = abs(dx)
                val dy = delta.y
                val absDy = abs(dy)
                if (rightActionMenuActive) {
                    smoothTurnRadPerSec = 0f
                    val r = sqrt(dx * dx + dy * dy)
                    if (r <= STICK_LEFT_DEADZONE_M) {
                        targetX = 0f
                        targetY = 0f
                    } else {
                        val u = ((r - STICK_LEFT_DEADZONE_M) / (STICK_LEFT_MAX_M - STICK_LEFT_DEADZONE_M)).coerceIn(0f, 1f)
                        val curved = u.toDouble().pow(STICK_RESPONSE_EXP).toFloat()
                        targetX = (dx / r) * curved
                        targetY = (dy / r) * curved
                    }
                } else {
                    if (rightHandUseThumbstickX) {
                        smoothTurnRadPerSec = 0f
                        targetX = if (absDx <= TURN_DEADZONE_M) {
                            0f
                        } else {
                            val u = ((absDx - TURN_DEADZONE_M) / (TURN_MAX_M - TURN_DEADZONE_M)).coerceIn(0f, 1f)
                            val curved = u.toDouble().pow(STICK_RESPONSE_EXP).toFloat()
                            if (dx >= 0f) curved else -curved
                        }
                    } else {
                        val targetTurnRadS = if (absDx <= TURN_DEADZONE_M) {
                            0f
                        } else {
                            val u = ((absDx - TURN_DEADZONE_M) / (TURN_MAX_M - TURN_DEADZONE_M)).coerceIn(0f, 1f)
                            val shaped = 0.18f * u + 0.82f * u.toDouble().pow(1.8).toFloat()
                            val r = shaped * TURN_MAX_RAD_PER_SEC
                            if (dx >= 0f) r else -r
                        }
                        val nextTurn = smoothTurnRadPerSec + TURN_EMA_ALPHA * (targetTurnRadS - smoothTurnRadPerSec)
                        smoothTurnRadPerSec = if (targetTurnRadS == 0f && abs(nextTurn) < 0.005f) 0f else nextTurn
                        targetX = 0f
                    }
                    targetY = if (absDy <= STICK_RIGHT_Y_DEADZONE_M || absDx > absDy * RIGHT_Y_SUPPRESS_RATIO) {
                        0f
                    } else {
                        val u = ((absDy - STICK_RIGHT_Y_DEADZONE_M) / (STICK_RIGHT_MAX_M - STICK_RIGHT_Y_DEADZONE_M)).coerceIn(0f, 1f)
                        val curved = u.toDouble().pow(STICK_RESPONSE_EXP).toFloat()
                        if (dy >= 0f) curved else -curved
                    }
                }
            }
            smStickX += STICK_EMA_ALPHA * (targetX - smStickX)
            smStickY += STICK_EMA_ALPHA * (targetY - smStickY)
            if (percHeadPose != null) {
                val anchorPercPos = Vector3(refPos.x + anchor.x, refPos.y + anchor.y, refPos.z + anchor.z)
                stickGuideState = if (side == 0) {
                    val mag = sqrt(smStickX * smStickX + smStickY * smStickY).coerceIn(0f, 1f)
                    StickGuideState(
                        active = true,
                        side = 0,
                        anchorPercPos = anchorPercPos,
                        anchorRight = stickAnchorRight,
                        anchorFwd = stickAnchorFwd,
                        rawDxM = dx,
                        rawDyM = dzFwd,
                        deadzoneXM = STICK_LEFT_DEADZONE_M,
                        deadzoneYM = STICK_LEFT_DEADZONE_M,
                        maxRadiusXM = STICK_LEFT_MAX_M,
                        maxRadiusYM = STICK_LEFT_MAX_M,
                        intensity = mag,
                        outX = smStickX.coerceIn(-1f, 1f),
                        outY = smStickY.coerceIn(-1f, 1f),
                        is2dDisc = true,
                    )
                } else if (rightActionMenuActive) {
                    val mag = sqrt(smStickX * smStickX + smStickY * smStickY).coerceIn(0f, 1f)
                    StickGuideState(
                        active = true,
                        side = 1,
                        anchorPercPos = anchorPercPos,
                        anchorRight = stickAnchorRight,
                        anchorFwd = stickAnchorFwd,
                        rawDxM = dx,
                        rawDyM = delta.y,
                        deadzoneXM = STICK_LEFT_DEADZONE_M,
                        deadzoneYM = STICK_LEFT_DEADZONE_M,
                        maxRadiusXM = STICK_LEFT_MAX_M,
                        maxRadiusYM = STICK_LEFT_MAX_M,
                        intensity = mag,
                        outX = smStickX.coerceIn(-1f, 1f),
                        outY = smStickY.coerceIn(-1f, 1f),
                        is2dDisc = true,
                    )
                } else {
                    val turnNorm = if (rightHandUseThumbstickX) {
                        smStickX.coerceIn(-1f, 1f)
                    } else {
                        (smoothTurnRadPerSec / TURN_MAX_RAD_PER_SEC).coerceIn(-1f, 1f)
                    }
                    val mag = maxOf(abs(turnNorm), abs(smStickY)).coerceIn(0f, 1f)
                    StickGuideState(
                        active = true,
                        side = 1,
                        anchorPercPos = anchorPercPos,
                        anchorRight = stickAnchorRight,
                        anchorFwd = stickAnchorFwd,
                        rawDxM = dx,
                        rawDyM = delta.y,
                        deadzoneXM = TURN_DEADZONE_M,
                        deadzoneYM = STICK_RIGHT_Y_DEADZONE_M,
                        maxRadiusXM = TURN_MAX_M,
                        maxRadiusYM = STICK_RIGHT_MAX_M,
                        intensity = mag,
                        outX = turnNorm,
                        outY = smStickY.coerceIn(-1f, 1f),
                        is2dDisc = false,
                    )
                }
            } else {
                stickGuideState = StickGuideState.INACTIVE
            }
        } else {
            smoothTurnRadPerSec = 0f
            smStickX = 0f
            smStickY = 0f
            stickGuideState = StickGuideState.INACTIVE
        }

        val prePinchThresh = computePrePinchThresholds(idxMcp + idxPip, avgLower3Curl)
        if (isPinching) {
            prePinchHoldUntilMs = nowMs + PRE_PINCH_HOLD_MS
        }
        if (indexPrePinchDist > prePinchThresh.releaseM) {
            prePinchHoldUntilMs = 0L
        }
        val nonIndexActive = activeGesture != FingerGesture.NONE
        val rayBlocked = effectiveSuppressClicks || blockIndex || nonIndexActive ||
            leftPinkyStep.holding || leftPinkyStep.quickMenuPulseActive || isGripHeld
        wantsSystemPointerRay = computeWantsSystemPointerRay(
            handAimMode = handAimMode,
            indexPrePinchDistM = indexPrePinchDist,
            prePinchStartM = prePinchThresh.startM,
            isPinching = effectiveIsPinching,
            prePinchHoldActive = nowMs < prePinchHoldUntilMs,
            isClenchedFistOrThumb = isClenchedFistOrThumb,
            blocked = rayBlocked,
        )
        val targetBlend: Float = when {
            effectiveSuppressClicks || blockIndex || nonIndexActive || leftPinkyStep.holding || leftPinkyStep.quickMenuPulseActive || isGripHeld || !useSystemRay -> 0f
            handAimMode == MonitorControlPrefs.PCVR_HAND_AIM_REAL_1TO1 -> 0f
            handAimMode == MonitorControlPrefs.PCVR_HAND_AIM_PINCH_RAY -> 1f
            effectiveIsPinching || nowMs < prePinchHoldUntilMs -> 1f
            isClenchedFistOrThumb -> 0f
            indexPrePinchDist < prePinchThresh.startM -> {
                val span = (prePinchThresh.startM - prePinchThresh.fullM).coerceAtLeast(0.005f)
                val u = ((prePinchThresh.startM - indexPrePinchDist) / span).coerceIn(0f, 1f)
                u * u * (3f - 2f * u)
            }
            else -> 0f
        }
        if (isGripHeld) {
            smAimBlend = 0f
        } else {
            val blendAlpha = if (targetBlend >= smAimBlend) AIM_BLEND_ENGAGE_ALPHA else AIM_BLEND_RELEASE_ALPHA
            smAimBlend = (smAimBlend + blendAlpha * (targetBlend - smAimBlend)).coerceIn(0f, 1f)
            if (targetBlend == 0f && smAimBlend < 0.002f) smAimBlend = 0f
            if (targetBlend == 1f && smAimBlend > 0.998f) smAimBlend = 1f
        }

        var outRawPos = rawPos1to1
        var outRawQuat = rawQuat1to1
        val activeRayOrigin: Vector3?
        val activeRayDir: Vector3?
        if (useSystemRay) {
            val ro = rayOverride!!.percAimPose.translation
            val rd = normalizeOrNull(qRotate(rayOverride.percAimPose.rotation, Vector3(0f, 0f, -1f)))
            if (rd != null) {
                lastRayOrigin = ro
                lastRayDir = rd
            }
            activeRayOrigin = ro
            activeRayDir = rd
        } else if (smAimBlend > 0.001f) {
            // Smoothly unwind from the last valid OS ray back to 1:1 while smAimBlend decays to 0.
            activeRayOrigin = lastRayOrigin
            activeRayDir = lastRayDir
        } else {
            lastRayOrigin = null
            lastRayDir = null
            activeRayOrigin = null
            activeRayDir = null
        }

        if (smAimBlend > 0.001f && activeRayOrigin != null && activeRayDir != null) {
            val handFwd = qRotate(handTouchQuat, Vector3(0f, 0f, -1f))
            val qSwing = shortestArcQuat(handFwd, activeRayDir)
            val aimPinchQuat = qNormalize(qMul(qSwing, handTouchQuat))
            val rawPinchQuat = qNormalize(qMul(aimPinchQuat, qTipConj))
            val toPalm = Vector3(
                palmPos.x - activeRayOrigin.x,
                palmPos.y - activeRayOrigin.y,
                palmPos.z - activeRayOrigin.z,
            )
            val projT = ((toPalm.x * activeRayDir.x + toPalm.y * activeRayDir.y + toPalm.z * activeRayDir.z) + PINCH_TIP_FWD_OFFSET_M)
                .coerceIn(0.10f, 0.90f)
            val aimPinchPos = Vector3(
                activeRayOrigin.x + activeRayDir.x * projT,
                activeRayOrigin.y + activeRayDir.y * projT,
                activeRayOrigin.z + activeRayDir.z * projT,
            )
            val tipLocalInRaw = if (side == 0) TIP_ORIGIN_LEFT else TIP_ORIGIN_RIGHT
            val tipOffWorld = qRotate(rawPinchQuat, tipLocalInRaw)
            val rawPinchPos = Vector3(
                aimPinchPos.x - tipOffWorld.x,
                aimPinchPos.y - tipOffWorld.y,
                aimPinchPos.z - tipOffWorld.z,
            )
            outRawPos = lerpVec3(rawPos1to1, rawPinchPos, smAimBlend)
            outRawQuat = qSlerp(rawQuat1to1, rawPinchQuat, smAimBlend)
        }

        val aimSuppressBlend = if (!blockIndex && !nonIndexActive) smAimBlend else 0f
        val outThumbTuck = thumbTuckDeg
        val outThumbOppose = thumbOpposeDeg
        val outThumbCurl1 = thumbCurl1Deg
        val outThumbCurl2 = thumbCurl2Deg
        val outIdxMcp = idxMcp
        val outIdxPip = idxPip
        val outIdxDip = idxDip
        val outMidMcp = midMcp
        val outMidPip = midPip
        val outMidDip = midDip
        val outRngMcp = rngMcp
        val outRngPip = rngPip
        val outRngDip = rngDip
        val outPnkMcp = pnkMcp
        val outPnkPip = pnkPip
        val outPnkDip = pnkDip
        val outSplay0 = smAngles[16]
        val outSplay1 = smAngles[17]
        val outSplay2 = smAngles[18]
        val outSplay3 = smAngles[19]

        // Clean controller triggers/grips driven by pinch and real finger curl (suppress accidental grabs while pointing or using non-index gestures).
        val triggerVal: Float
        val gripVal: Float
        val outStickX: Float
        val outStickY: Float
        var buttonsMask = BTN_TOUCH_VALID
        val leftRingHolding = (side == 0) && !effectiveSuppressClicks && (leftRingHoldStartMs != 0L)
        if (effectiveSuppressClicks) {
            triggerVal = 0f
            gripVal = 0f
            outStickX = 0f
            outStickY = 0f
            buttonsMask = BTN_TOUCH_VALID or BTN_THUMB_TOUCH
        } else if (leftPinkyStep.quickMenuPulseActive) {
            triggerVal = 0f
            gripVal = 0f
            outStickX = 0f
            outStickY = 0f
            buttonsMask = buttonsMask or BTN_B or BTN_THUMB_TOUCH
        } else if (nonIndexActive) {
            triggerVal = 0f
            gripVal = 0f
            when (activeGesture) {
                FingerGesture.MIDDLE_STICK -> {
                    outStickX = smStickX.coerceIn(-1f, 1f)
                    outStickY = smStickY.coerceIn(-1f, 1f)
                    buttonsMask = buttonsMask or BTN_THUMB_TOUCH
                }
                FingerGesture.RING_A -> {
                    outStickX = 0f
                    outStickY = 0f
                    buttonsMask = buttonsMask or BTN_A or BTN_THUMB_TOUCH
                }
                FingerGesture.PINKY_B -> {
                    outStickX = 0f
                    outStickY = 0f
                    buttonsMask = buttonsMask or BTN_B or BTN_THUMB_TOUCH
                }
                FingerGesture.NONE -> {
                    outStickX = 0f
                    outStickY = 0f
                }
            }
        } else if (leftRingHolding || leftPinkyStep.holding) {
            triggerVal = 0f
            gripVal = 0f
            outStickX = 0f
            outStickY = 0f
            buttonsMask = buttonsMask or BTN_THUMB_TOUCH
        } else {
            outStickX = 0f
            outStickY = 0f
            val rawTriggerVal = if (effectiveIsPinching) 1.0f else ((idxMcp + idxPip - 55f) / 110f).coerceIn(0f, 0.65f)
            triggerVal = if (effectiveIsPinching) 1.0f else lerpF(rawTriggerVal, 0f, aimSuppressBlend)
            val rawGripVal = if (!isGripHeld && nowMs < gripReleaseCooldownUntilMs) {
                0f
            } else {
                computeAnalogGripVal(isGripHeld, midMcp + midPip, rngMcp + rngPip, pnkMcp + pnkPip)
            }
            gripVal = if (isGripHeld || handAimMode == MonitorControlPrefs.PCVR_HAND_AIM_PINCH_RAY) {
                rawGripVal
            } else {
                lerpF(rawGripVal, 0f, aimSuppressBlend)
            }
            if (!blockIndex) {
                if (effectiveIsPinching) {
                    buttonsMask = buttonsMask or BTN_TRIGGER_CLICK or BTN_TRIGGER_TOUCH
                } else if (triggerVal > 0.15f) {
                    buttonsMask = buttonsMask or BTN_TRIGGER_TOUCH
                }
            }
            if (isGripHeld || gripVal > 0.75f) {
                buttonsMask = buttonsMask or BTN_GRIP_CLICK or BTN_GRIP_TOUCH
            } else if (gripVal > 0.15f) {
                buttonsMask = buttonsMask or BTN_GRIP_TOUCH
            }
            if (outThumbTuck > 18f || effectiveIsPinching) {
                buttonsMask = buttonsMask or BTN_THUMB_TOUCH
            }
        }

        val vrRaw = transformPose(Pose(outRawPos, outRawQuat))
        val suppressPoseForMiddleStick =
            (activeGesture == FingerGesture.MIDDLE_STICK) || (nowMs < middleStickReleaseGraceUntilMs && !isPinching)
        if (suppressPoseForMiddleStick) {
            // Keep stick/turn axes and stickGuideState active, while marking ONLY this operating hand
            // POSE_INVALID with neutral fingers so the avatar does not hold a pinched hand mid-air.
            lastTrackedUptimeMs = 0L
            restBlend = 0f
            System.arraycopy(REST_ANGLES, 0, lastSentAngles, 0, 20)
            if (!wasPoseInvalid) {
                wasPoseInvalid = true
                Log.i(TAG, "hand side=$side middleStick->POSE_INVALID")
            }
            val out = ByteBuffer.allocate(PAYLOAD_BYTES).order(ByteOrder.LITTLE_ENDIAN)
            out.put(side.toByte())
            out.put(0.toByte()) // valid = false for this operating hand only
            out.putShort((FLAG_RAW_POSE or FLAG_FINGER_ANGLES).toShort())
            out.putFloat(vrRaw.translation.x); out.putFloat(vrRaw.translation.y); out.putFloat(vrRaw.translation.z)
            out.putFloat(vrRaw.rotation.x); out.putFloat(vrRaw.rotation.y); out.putFloat(vrRaw.rotation.z); out.putFloat(vrRaw.rotation.w)
            out.putFloat(vrRaw.translation.x); out.putFloat(vrRaw.translation.y); out.putFloat(vrRaw.translation.z)
            out.putFloat(vrRaw.rotation.x); out.putFloat(vrRaw.rotation.y); out.putFloat(vrRaw.rotation.z); out.putFloat(vrRaw.rotation.w)
            out.putFloat(0f) // triggerVal
            out.putFloat(0f) // gripVal
            out.putFloat(outStickX)
            out.putFloat(outStickY)
            out.putInt(BTN_TOUCH_VALID or BTN_THUMB_TOUCH)
            out.putFloat(0.0f) // handConfidence
            writeFingerAngles(
                out = out,
                thumbTuckDeg = REST_ANGLES[0],
                thumbOpposeDeg = REST_ANGLES[1],
                thumbCurl1Deg = REST_ANGLES[2],
                thumbCurl2Deg = REST_ANGLES[3],
                idxMcp = REST_ANGLES[4],
                idxPip = REST_ANGLES[5],
                idxDip = REST_ANGLES[6],
                midMcp = REST_ANGLES[7],
                midPip = REST_ANGLES[8],
                midDip = REST_ANGLES[9],
                rngMcp = REST_ANGLES[10],
                rngPip = REST_ANGLES[11],
                rngDip = REST_ANGLES[12],
                pnkMcp = REST_ANGLES[13],
                pnkPip = REST_ANGLES[14],
                pnkDip = REST_ANGLES[15],
                splay0 = REST_ANGLES[16],
                splay1 = REST_ANGLES[17],
                splay2 = REST_ANGLES[18],
                splay3 = REST_ANGLES[19],
            )
            return out.array()
        }
        val finalPos: Vector3
        val finalQuat: Quaternion
        if (restBlend > 0.001f && vrHmdPose != null) {
            restBlend = (restBlend - REST_RECOVER_STEP).coerceAtLeast(0f)
            val restPose = computeRestPoseInVr(vrHmdPose)
            finalPos = lerpVec3(vrRaw.translation, restPose.translation, restBlend)
            finalQuat = qSlerp(vrRaw.rotation, restPose.rotation, restBlend)
        } else {
            restBlend = 0f
            finalPos = vrRaw.translation
            finalQuat = vrRaw.rotation
        }
        lastTrackedVrPos = vrRaw.translation
        lastTrackedVrQuat = vrRaw.rotation
        lastTrackedUptimeMs = nowMs
        if (wasPoseInvalid) {
            wasPoseInvalid = false
            Log.i(TAG, "hand side=$side POSE_INVALID->TRACKED")
        }
        lastSentAngles[0] = outThumbTuck; lastSentAngles[1] = outThumbOppose
        lastSentAngles[2] = outThumbCurl1; lastSentAngles[3] = outThumbCurl2
        lastSentAngles[4] = outIdxMcp; lastSentAngles[5] = outIdxPip; lastSentAngles[6] = outIdxDip
        lastSentAngles[7] = outMidMcp; lastSentAngles[8] = outMidPip; lastSentAngles[9] = outMidDip
        lastSentAngles[10] = outRngMcp; lastSentAngles[11] = outRngPip; lastSentAngles[12] = outRngDip
        lastSentAngles[13] = outPnkMcp; lastSentAngles[14] = outPnkPip; lastSentAngles[15] = outPnkDip
        lastSentAngles[16] = outSplay0; lastSentAngles[17] = outSplay1
        lastSentAngles[18] = outSplay2; lastSentAngles[19] = outSplay3

        if (nowMs - lastDiagLogMs >= DIAG_LOG_INTERVAL_MS) {
            lastDiagLogMs = nowMs
            val rollDeg = Math.toDegrees(atan2(-radialDir.x.toDouble(), radialDir.y.toDouble())).roundToInt()
            val rayAge = if (rayOverride != null) (nowMs - rayOverride.uptimeMs) else -1L
            val rayInfo = if (rayOverride != null) {
                val rVr = transformPose(rayOverride.percAimPose)
                val rDirVr = normalizeOrNull(qRotate(rVr.rotation, Vector3(0f, 0f, -1f)))
                val rawDirVr = normalizeOrNull(qRotate(vrRaw.rotation, Vector3(0f, 0f, -1f)))
                val rP = rDirVr?.let { Math.toDegrees(kotlin.math.asin(it.y.coerceIn(-1f, 1f).toDouble())).roundToInt() } ?: 0
                val rawP = rawDirVr?.let { Math.toDegrees(kotlin.math.asin(it.y.coerceIn(-1f, 1f).toDouble())).roundToInt() } ?: 0
                " rP=$rP rawP=$rawP"
            } else {
                ""
            }
            Log.i(
                TAG,
                "hand side=$side mode=$handAimMode gest=$activeGesture sx=${"%.2f".format(outStickX)} sy=${"%.2f".format(outStickY)} " +
                    "turn=${Math.toDegrees(smoothTurnRadPerSec.toDouble()).roundToInt()}dps " +
                    "blend=${"%.2f".format(smAimBlend)} " +
                    "ease=${"%.2f".format(prePinchThresh.postureEase)} effS=${(prePinchThresh.startM * 1000f).toInt()} " +
                    "useRay=${if (useSystemRay) 1 else 0} sup=${if (suppressClicks) 1 else 0} age=$rayAge$rayInfo " +
                    "itMm=${(indexThumbDist * 1000f).toInt()} " +
                    "m/r/p=${(middleThumbDist * 1000f).toInt()}/${(ringPinchDist * 1000f).toInt()}/${(pinkyPinchDist * 1000f).toInt()} roll=$rollDeg " +
                    "th=${outThumbTuck.roundToInt()}/${outThumbOppose.roundToInt()}/${outThumbCurl1.roundToInt()}/${outThumbCurl2.roundToInt()} " +
                    "idx=${outIdxMcp.roundToInt()}/${outIdxPip.roundToInt()} " +
                    "mid=${outMidMcp.roundToInt()}/${outMidPip.roundToInt()} " +
                    "rng=${outRngMcp.roundToInt()}/${outRngPip.roundToInt()} " +
                    "pnk=${outPnkMcp.roundToInt()}/${outPnkPip.roundToInt()}"
            )
        }

        val payloadFlags = FLAG_RAW_POSE or FLAG_FINGER_ANGLES or (if (useSystemRay) FLAG_SYSTEM_RAY_ACTIVE else 0)

        val out = ByteBuffer.allocate(PAYLOAD_BYTES).order(ByteOrder.LITTLE_ENDIAN)
        out.put(side.toByte())
        out.put(1.toByte()) // valid
        out.putShort(payloadFlags.toShort())

        // aimPose[7] (holds final /pose/raw when FLAG_RAW_POSE is set)
        out.putFloat(finalPos.x); out.putFloat(finalPos.y); out.putFloat(finalPos.z)
        out.putFloat(finalQuat.x); out.putFloat(finalQuat.y); out.putFloat(finalQuat.z); out.putFloat(finalQuat.w)

        // gripPose[7] mirrors aimPose
        out.putFloat(finalPos.x); out.putFloat(finalPos.y); out.putFloat(finalPos.z)
        out.putFloat(finalQuat.x); out.putFloat(finalQuat.y); out.putFloat(finalQuat.z); out.putFloat(finalQuat.w)

        out.putFloat(triggerVal)
        out.putFloat(gripVal)
        out.putFloat(outStickX) // thumbstick x
        out.putFloat(outStickY) // thumbstick y
        out.putInt(buttonsMask)
        out.putFloat(1.0f) // handConfidence
        writeFingerAngles(
            out = out,
            thumbTuckDeg = outThumbTuck,
            thumbOpposeDeg = outThumbOppose,
            thumbCurl1Deg = outThumbCurl1,
            thumbCurl2Deg = outThumbCurl2,
            idxMcp = outIdxMcp,
            idxPip = outIdxPip,
            idxDip = outIdxDip,
            midMcp = outMidMcp,
            midPip = outMidPip,
            midDip = outMidDip,
            rngMcp = outRngMcp,
            rngPip = outRngPip,
            rngDip = outRngDip,
            pnkMcp = outPnkMcp,
            pnkPip = outPnkPip,
            pnkDip = outPnkDip,
            splay0 = outSplay0,
            splay1 = outSplay1,
            splay2 = outSplay2,
            splay3 = outSplay3,
        )
        // Remaining 264 bytes stay zeroed.
        return out.array()
    }

    private fun lerpF(a: Float, b: Float, t: Float): Float = a + (b - a) * t

    // Pack 20 finger angles (int16 tenths of a degree) into bones[0..3] (48 bytes), matching vr_unpack_finger_angles.
    private fun writeFingerAngles(
        out: ByteBuffer,
        thumbTuckDeg: Float,
        thumbOpposeDeg: Float,
        thumbCurl1Deg: Float,
        thumbCurl2Deg: Float,
        idxMcp: Float,
        idxPip: Float,
        idxDip: Float,
        midMcp: Float,
        midPip: Float,
        midDip: Float,
        rngMcp: Float,
        rngPip: Float,
        rngDip: Float,
        pnkMcp: Float,
        pnkPip: Float,
        pnkDip: Float,
        splay0: Float,
        splay1: Float,
        splay2: Float,
        splay3: Float,
    ) {
        fun encDeg(deg: Float): Short =
            if (deg.isFinite()) (deg * 10f).roundToInt().coerceIn(-32767, 32767).toShort() else 0
        // bones[0]: posMm={thTuck, thOpp, thC1}, quatXyz={thC2, sp0, sp1}
        out.putShort(encDeg(thumbTuckDeg))
        out.putShort(encDeg(thumbOpposeDeg))
        out.putShort(encDeg(thumbCurl1Deg))
        out.putShort(encDeg(thumbCurl2Deg))
        out.putShort(encDeg(splay0))
        out.putShort(encDeg(splay1))
        // bones[1]: posMm={idx0..2}, quatXyz={mid0..2}
        out.putShort(encDeg(idxMcp)); out.putShort(encDeg(idxPip)); out.putShort(encDeg(idxDip))
        out.putShort(encDeg(midMcp)); out.putShort(encDeg(midPip)); out.putShort(encDeg(midDip))
        // bones[2]: posMm={rng0..2}, quatXyz={pnk0..2}
        out.putShort(encDeg(rngMcp)); out.putShort(encDeg(rngPip)); out.putShort(encDeg(rngDip))
        out.putShort(encDeg(pnkMcp)); out.putShort(encDeg(pnkPip)); out.putShort(encDeg(pnkDip))
        // bones[3]: posMm={sp2, sp3, 0}, quatXyz={0, 0, 0}
        out.putShort(encDeg(splay2))
        out.putShort(encDeg(splay3))
        out.putShort(0); out.putShort(0); out.putShort(0); out.putShort(0)
    }

    private fun qNormalize(q: Quaternion): Quaternion {
        val len = sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w)
        if (!len.isFinite() || len < 1e-6f) return Quaternion.Identity
        val inv = 1f / len
        return Quaternion(q.x * inv, q.y * inv, q.z * inv, q.w * inv)
    }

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

    private fun normalizeOrNull(v: Vector3): Vector3? {
        val len = sqrt(v.x * v.x + v.y * v.y + v.z * v.z)
        if (!len.isFinite() || len < 1e-5f) return null
        val inv = 1f / len
        return Vector3(v.x * inv, v.y * inv, v.z * inv)
    }

    private fun sub(a: Vector3, b: Vector3): Vector3 = Vector3(a.x - b.x, a.y - b.y, a.z - b.z)

    private fun dot(a: Vector3, b: Vector3): Float = a.x * b.x + a.y * b.y + a.z * b.z

    private fun acosDeg(a: Vector3, b: Vector3): Float =
        Math.toDegrees(acos(dot(a, b).coerceIn(-1f, 1f).toDouble())).toFloat()

    private fun signedBendDeg(u: Vector3, v: Vector3, hinge: Vector3): Float {
        val sinPart = dot(cross(u, v), hinge)
        val cosPart = dot(u, v)
        return Math.toDegrees(atan2(sinPart.toDouble(), cosPart.toDouble())).toFloat()
    }

    private fun cross(a: Vector3, b: Vector3): Vector3 = Vector3(
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    )

    private fun qMul(a: Quaternion, b: Quaternion): Quaternion = Quaternion(
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    )

    private fun lerpVec3(a: Vector3, b: Vector3, t: Float): Vector3 = Vector3(
        a.x + (b.x - a.x) * t,
        a.y + (b.y - a.y) * t,
        a.z + (b.z - a.z) * t,
    )

    private fun shortestArcQuat(fromRaw: Vector3, toRaw: Vector3): Quaternion {
        val f = normalizeOrNull(fromRaw) ?: return Quaternion.Identity
        val t = normalizeOrNull(toRaw) ?: return Quaternion.Identity
        val dot = (f.x * t.x + f.y * t.y + f.z * t.z).coerceIn(-1f, 1f)
        if (dot >= 0.9999f) return Quaternion.Identity
        if (dot <= -0.9999f) {
            val ortho = if (abs(f.x) < 0.9f) Vector3(1f, 0f, 0f) else Vector3(0f, 1f, 0f)
            val axis = normalizeOrNull(cross(f, ortho)) ?: Vector3(0f, 1f, 0f)
            return Quaternion(axis.x, axis.y, axis.z, 0f)
        }
        val c = cross(f, t)
        return qNormalize(Quaternion(c.x, c.y, c.z, 1f + dot))
    }

    private fun qSlerp(aRaw: Quaternion, bRaw: Quaternion, tRaw: Float): Quaternion {
        val t = tRaw.coerceIn(0f, 1f)
        val a = qNormalize(aRaw)
        var b = qNormalize(bRaw)
        var dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w
        if (dot < 0f) {
            dot = -dot
            b = Quaternion(-b.x, -b.y, -b.z, -b.w)
        }
        if (dot > 0.9995f) {
            return qNormalize(
                Quaternion(
                    a.x + (b.x - a.x) * t,
                    a.y + (b.y - a.y) * t,
                    a.z + (b.z - a.z) * t,
                    a.w + (b.w - a.w) * t,
                )
            )
        }
        val theta = acos(dot.coerceIn(-1f, 1f))
        val sinTheta = sin(theta)
        if (!sinTheta.isFinite() || sinTheta < 1e-6f) return a
        val wa = sin((1f - t) * theta) / sinTheta
        val wb = sin(t * theta) / sinTheta
        return qNormalize(
            Quaternion(
                a.x * wa + b.x * wb,
                a.y * wa + b.y * wb,
                a.z * wa + b.z * wb,
                a.w * wa + b.w * wb,
            )
        )
    }

    private fun angleBetweenDeg(aRaw: Vector3, bRaw: Vector3): Float {
        val a = normalizeOrNull(aRaw) ?: return -1f
        val b = normalizeOrNull(bRaw) ?: return -1f
        val dot = (a.x * b.x + a.y * b.y + a.z * b.z).coerceIn(-1f, 1f)
        return Math.toDegrees(acos(dot.toDouble())).toFloat()
    }

    private fun buildAnatomicalHandTouchQuat(
        wristPos: Vector3,
        indexProximal: Vector3?,
        middleProximal: Vector3?,
        littleProximal: Vector3?,
    ): Quaternion? {
        if (indexProximal == null || middleProximal == null || littleProximal == null) return null
        val distal = normalizeOrNull(
            Vector3(
                middleProximal.x - wristPos.x,
                middleProximal.y - wristPos.y,
                middleProximal.z - wristPos.z,
            )
        ) ?: return null
        val vIdx = Vector3(
            indexProximal.x - wristPos.x,
            indexProximal.y - wristPos.y,
            indexProximal.z - wristPos.z,
        )
        val vLit = Vector3(
            littleProximal.x - wristPos.x,
            littleProximal.y - wristPos.y,
            littleProximal.z - wristPos.z,
        )
        // Matches anatomical palm normal convention in FullSpacePalmGestureDetector.
        val palmNormal = normalizeOrNull(if (side == 0) cross(vLit, vIdx) else cross(vIdx, vLit)) ?: return null
        val zAxis = Vector3(-distal.x, -distal.y, -distal.z)
        val rawX = if (side == 0) palmNormal else Vector3(-palmNormal.x, -palmNormal.y, -palmNormal.z)
        val dotXZ = rawX.x * zAxis.x + rawX.y * zAxis.y + rawX.z * zAxis.z
        val xAxis = normalizeOrNull(
            Vector3(
                rawX.x - zAxis.x * dotXZ,
                rawX.y - zAxis.y * dotXZ,
                rawX.z - zAxis.z * dotXZ,
            )
        ) ?: return null
        val yAxis = cross(zAxis, xAxis)
        return basisToQuat(xAxis, yAxis, zAxis)
    }

    private fun lookRotationWithUp(fwdRaw: Vector3): Quaternion {
        val fwd = normalizeOrNull(fwdRaw) ?: return Quaternion.Identity
        val zAxis = Vector3(-fwd.x, -fwd.y, -fwd.z)
        val finalUp = if (abs(fwd.y) < 0.96f) Vector3(0f, 1f, 0f) else Vector3(0f, 0f, -1f)
        val xAxis = normalizeOrNull(cross(finalUp, zAxis)) ?: return Quaternion.Identity
        val yAxis = cross(zAxis, xAxis)
        return basisToQuat(xAxis, yAxis, zAxis)
    }

    private fun basisToQuat(xAxis: Vector3, yAxis: Vector3, zAxis: Vector3): Quaternion {
        val m00 = xAxis.x; val m01 = yAxis.x; val m02 = zAxis.x
        val m10 = xAxis.y; val m11 = yAxis.y; val m12 = zAxis.y
        val m20 = xAxis.z; val m21 = yAxis.z; val m22 = zAxis.z
        val tr = m00 + m11 + m22
        val qx: Float; val qy: Float; val qz: Float; val qw: Float
        if (tr > 0f) {
            val s = 2f * sqrt(tr + 1f)
            qw = 0.25f * s
            qx = (m21 - m12) / s
            qy = (m02 - m20) / s
            qz = (m10 - m01) / s
        } else if (m00 > m11 && m00 > m22) {
            val s = 2f * sqrt(1f + m00 - m11 - m22)
            qw = (m21 - m12) / s
            qx = 0.25f * s
            qy = (m01 + m10) / s
            qz = (m02 + m20) / s
        } else if (m11 > m22) {
            val s = 2f * sqrt(1f + m11 - m00 - m22)
            qw = (m02 - m20) / s
            qx = (m01 + m10) / s
            qy = 0.25f * s
            qz = (m12 + m21) / s
        } else {
            val s = 2f * sqrt(1f + m22 - m00 - m11)
            qw = (m10 - m01) / s
            qx = (m02 + m20) / s
            qy = (m12 + m21) / s
            qz = 0.25f * s
        }
        return qNormalize(Quaternion(qx, qy, qz, qw))
    }

    private fun readPos(buf: java.nio.FloatBuffer, jointOrdinal: Int): Vector3? {
        val base = jointOrdinal * FLOATS_PER_JOINT
        if (base + 7 > buf.limit()) return null
        val x = buf.get(base + 4); val y = buf.get(base + 5); val z = buf.get(base + 6)
        if (!x.isFinite() || !y.isFinite() || !z.isFinite()) return null
        return Vector3(x, y, z)
    }

    private fun readQuat(buf: java.nio.FloatBuffer, jointOrdinal: Int): Quaternion? {
        val base = jointOrdinal * FLOATS_PER_JOINT
        if (base + 4 > buf.limit()) return null
        val x = buf.get(base + 0); val y = buf.get(base + 1); val z = buf.get(base + 2); val w = buf.get(base + 3)
        if (!x.isFinite() || !y.isFinite() || !z.isFinite() || !w.isFinite()) return null
        val len = sqrt(x * x + y * y + z * z + w * w)
        if (len < 1e-6f) return Quaternion.Identity
        val inv = 1f / len
        return Quaternion(x * inv, y * inv, z * inv, w * inv)
    }

    private fun dist(a: Vector3, b: Vector3): Float {
        val dx = a.x - b.x; val dy = a.y - b.y; val dz = a.z - b.z
        return sqrt(dx * dx + dy * dy + dz * dz)
    }

    private fun pointToSegmentDist(p: Vector3, a: Vector3, b: Vector3): Float {
        val abx = b.x - a.x
        val aby = b.y - a.y
        val abz = b.z - a.z
        val abLenSq = abx * abx + aby * aby + abz * abz
        if (abLenSq < 1e-8f) return dist(p, a)
        val t = (((p.x - a.x) * abx + (p.y - a.y) * aby + (p.z - a.z) * abz) / abLenSq).coerceIn(0f, 1f)
        val cx = a.x + abx * t
        val cy = a.y + aby * t
        val cz = a.z + abz * t
        val dx = p.x - cx
        val dy = p.y - cy
        val dz = p.z - cz
        return sqrt(dx * dx + dy * dy + dz * dz)
    }

    companion object {
        private const val TAG = "Desk2XR-VrHand"
        private const val DIAG_LOG_INTERVAL_MS = 3000L
        const val PAYLOAD_BYTES = 396
        private const val BONE_COUNT = 26
        private const val FLOATS_PER_JOINT = 7
        private const val MIN_FLOATS = BONE_COUNT * FLOATS_PER_JOINT

        fun readPalmPercPos(state: Hand.State?): Vector3? {
            if (state == null || state.trackingState != TrackingState.TRACKING) return null
            val buf = state.handJointsBuffer
            if (buf.limit() < MIN_FLOATS) return null
            val base = JOINT_PALM * FLOATS_PER_JOINT
            val x = buf.get(base + 4)
            val y = buf.get(base + 5)
            val z = buf.get(base + 6)
            if (!x.isFinite() || !y.isFinite() || !z.isFinite()) return null
            return Vector3(x, y, z)
        }

        private const val BTN_TRIGGER_CLICK = 1 shl 0
        private const val BTN_GRIP_CLICK = 1 shl 1
        private const val BTN_THUMBSTICK_CLICK = 1 shl 2
        private const val BTN_A = 1 shl 3
        private const val BTN_B = 1 shl 4
        private const val BTN_TRIGGER_TOUCH = 1 shl 7
        private const val BTN_GRIP_TOUCH = 1 shl 8
        private const val BTN_THUMB_TOUCH = 1 shl 9
        private const val BTN_TOUCH_VALID = 1 shl 10

        private const val STICK_ENGAGE_M = 0.025f
        private const val STICK_RELEASE_M = 0.038f
        private const val RING_ENGAGE_M = 0.028f
        private const val RING_FALLBACK_M = 0.034f
        private const val RING_RELEASE_M = 0.042f
        private const val LEFT_RING_HOLD_MS = 300L
        private const val LEFT_RING_HOLD_OCCLUSION_GRACE_MS = 120L
        private const val LEFT_RING_MIN_ACTIVE_HOLD_MS = 140L
        private const val LEFT_RING_ACTIVE_RELEASE_M = 0.048f
        private const val LEFT_RING_FAST_RELEASE_M = 0.068f
        private const val LEFT_RING_ACTIVE_RELEASE_DEBOUNCE_MS = 140L
        private const val LEFT_RING_ACTIVE_OCCLUSION_GRACE_MS = 280L
        private const val PINKY_ENGAGE_M = 0.038f
        private const val PINKY_FALLBACK_M = 0.048f
        private const val PINKY_RELEASE_M = 0.052f
        private const val MIN_BTN_HOLD_MS = 110L
        private const val NON_INDEX_MIN_INDEX_SEP_M = 0.032f
        private const val NON_INDEX_INDEX_MARGIN_M = 0.008f
        private const val NON_INDEX_MAX_INDEX_CURL_DEG = 95f
        private const val GESTURE_DEBOUNCE_FRAMES = 2
        private const val STICK_LEFT_DEADZONE_M = 0.014f
        private const val STICK_LEFT_MAX_M = 0.076f
        private const val TURN_DEADZONE_M = 0.010f
        private const val TURN_MAX_M = 0.093f
        private const val TURN_MAX_RAD_PER_SEC = 2.443461f // 140 deg/sec
        private const val TURN_EMA_ALPHA = 0.35f
        private const val STICK_RIGHT_Y_DEADZONE_M = 0.022f
        private const val STICK_RIGHT_MAX_M = 0.073f
        private const val RIGHT_Y_SUPPRESS_RATIO = 1.6f
        private const val STICK_RESPONSE_EXP = 1.35
        private const val STICK_EMA_ALPHA = 0.45f

        private const val FLAG_SYSTEM_RAY_ACTIVE = 1 shl 1
        private const val FLAG_RAW_POSE = 1 shl 2
        private const val FLAG_FINGER_ANGLES = 1 shl 3

        private const val SQRT_HALF = 0.70710678f
        private val ROTZ_N90 = Quaternion(0f, 0f, -SQRT_HALF, SQRT_HALF)
        private val ROTZ_P90 = Quaternion(0f, 0f, SQRT_HALF, SQRT_HALF)
        // Bracketed +53 deg X wrist offset (+-5 deg Y yaw) for 1:1 hand pose,
        // and Valve Knuckles +40 deg X (+-5 deg Y yaw) tip offset for pinch-ray alignment.
        private val Q_HAND_CONJ_LEFT  = Quaternion(0.44577313f,  0.03903649f,  0.01946288f, 0.89408258f)
        private val Q_HAND_CONJ_RIGHT = Quaternion(0.44577313f, -0.03903649f, -0.01946288f, 0.89408258f)
        private val Q_TIP_CONJ_LEFT   = Quaternion(0.34169462f,  0.04098882f,  0.01491871f, 0.93879824f)
        private val Q_TIP_CONJ_RIGHT  = Quaternion(0.34169462f, -0.04098882f, -0.01491871f, 0.93879824f)
        private val HAND_ORIGIN_LEFT  = Vector3(-0.015f, -0.015f, 0.130f)
        private val HAND_ORIGIN_RIGHT = Vector3( 0.015f, -0.015f, 0.130f)
        private val TIP_ORIGIN_LEFT   = Vector3( 0.006f, -0.015f, 0.020f)
        private val TIP_ORIGIN_RIGHT  = Vector3(-0.006f, -0.015f, 0.020f)
        private val REST_SPLAY_DEG    = floatArrayOf(8f, 0f, -6f, -14f)
        // Index-pointing beam pose used while pinch-aim ray alignment is blended in (+Y splay aligns index with UI beam).
        private const val POINT_THUMB_TUCK_DEG = 26f
        private const val POINT_THUMB_OPPOSE_DEG = 20f
        private const val POINT_THUMB_CURL1_DEG = 22f
        private const val POINT_THUMB_CURL2_DEG = 18f
        private const val POINT_INDEX_SPLAY_DEG = 10f
        private const val POINT_MID_MCP_DEG = 68f
        private const val POINT_MID_PIP_DEG = 78f
        private const val POINT_MID_DIP_DEG = 55f
        private const val POINT_RNG_MCP_DEG = 72f
        private const val POINT_RNG_PIP_DEG = 80f
        private const val POINT_RNG_DIP_DEG = 58f
        private const val POINT_PNK_MCP_DEG = 72f
        private const val POINT_PNK_PIP_DEG = 78f
        private const val POINT_PNK_DIP_DEG = 55f

        private const val GESTURE_EMA_ALPHA = 0.45f
        private const val ANGLE_EMA_ALPHA = 0.55f
        private const val PINCH_TIP_FWD_OFFSET_M = 0.085f
        private const val SYSTEM_RAY_MAX_AGE_MS = 8000L
        private const val SYSTEM_RAY_ONLY_MAX_AGE_MS = 250L
        private const val HAND_LOST_HOLD_MS = 120L
        private const val HAND_LOST_RELAX_END_MS = 260L
        private const val HAND_LOST_GRACE_MS = 380L
        private const val HAND_LOST_LOWER_MS = 450L
        private const val HAND_LOST_CLICK_CLEAR_MS = 120L
        private const val MIDDLE_STICK_RELEASE_GRACE_MS = 200L
        private const val REST_RECOVER_STEP = 0.14f
        private val REST_ANGLES = floatArrayOf(
            16f, 14f, 14f, 12f,
            14f, 18f, 12f,
            18f, 22f, 14f,
            22f, 26f, 16f,
            24f, 28f, 18f,
            0f, 0f, 0f, 0f,
        )
        internal data class PrePinchThresholds(
            val postureEase: Float,
            val startM: Float,
            val fullM: Float,
            val releaseM: Float,
        )

        private const val GRIP_ENGAGE_CURL_DEG = 86f
        private const val GRIP_RELEASE_CURL_DEG = 64f
        private const val GRIP_RELEASE_MIN_FINGER_DEG = 38f
        private const val GRIP_THROW_FAST_SPEED_MPS = 0.85f
        private const val GRIP_THROW_RELEASE_CURL_DEG = 78f
        private const val GRIP_THROW_OPEN_DELTA_DEG = 18f
        private const val GRIP_THROW_RELEASE_MIN_FINGER_DEG = 48f
        private const val GRIP_RELEASE_COOLDOWN_MS = 140L
        private const val RAW_GRIP_MIN_FINGER_DEG = 45f
        private const val GRIP_FINGER_MIN_MID_DEG = 72f
        private const val GRIP_FINGER_MIN_RNG_DEG = 72f
        private const val GRIP_FINGER_MIN_PNK_DEG = 65f
        private const val GRIP_ENGAGE_FRAMES = 2
        private const val GRIP_OCCLUSION_GRACE_MS = 450L
        private const val GRIP_PINCH_ENGAGE_M = 0.024f
        private const val GRIP_PINCH_RELEASE_M = 0.032f
        internal const val LEFT_PINKY_DANCE_LOCK_HOLD_MS = 550L
        internal const val LEFT_PINKY_OCCLUSION_GRACE_MS = 140L
        internal const val LEFT_PINKY_QUICK_MENU_PULSE_MS = 130L
        private const val LEFT_PINKY_FAST_RELEASE_M = 0.068f
        private const val RIGHT_ACTION_MENU_HOLD_MS = 380L
        private const val RIGHT_ACTION_MENU_IDLE_TIMEOUT_MS = 8000L

        internal data class LeftPinkyStepResult(
            val danceLockToggled: Boolean = false,
            val holding: Boolean = false,
            val quickMenuPulseActive: Boolean = false,
        )

        internal class LeftPinkyDanceLockTracker {
            private var debounceFrames = 0
            private var pressStartMs = 0L
            private var lastSeenMs = 0L
            private var latched = false
            private var quickMenuPulseUntilMs = 0L

            val isHolding: Boolean get() = pressStartMs != 0L

            fun isPulseActive(nowMs: Long): Boolean = nowMs < quickMenuPulseUntilMs

            fun reset() {
                debounceFrames = 0
                pressStartMs = 0L
                lastSeenMs = 0L
                latched = false
                quickMenuPulseUntilMs = 0L
            }

            fun onUntracked(nowMs: Long) {
                if (pressStartMs != 0L && (nowMs - lastSeenMs) > LEFT_PINKY_OCCLUSION_GRACE_MS) {
                    debounceFrames = 0
                    pressStartMs = 0L
                    lastSeenMs = 0L
                    latched = false
                }
            }

            fun step(
                nowMs: Long,
                pinkyCand: Boolean,
                pinkyStillHeld: Boolean,
                clearlyOpened: Boolean,
                suppressAll: Boolean,
                danceLockActive: Boolean,
                effectiveGenericProfile: Boolean,
            ): LeftPinkyStepResult {
                if (suppressAll) {
                    reset()
                    return LeftPinkyStepResult()
                }
                if (danceLockActive) {
                    quickMenuPulseUntilMs = 0L
                }
                if (effectiveGenericProfile && !danceLockActive) {
                    debounceFrames = 0
                    pressStartMs = 0L
                    lastSeenMs = 0L
                    latched = false
                    return LeftPinkyStepResult(quickMenuPulseActive = nowMs < quickMenuPulseUntilMs)
                }
                var toggled = false
                if (pressStartMs == 0L) {
                    if (pinkyCand) {
                        debounceFrames++
                        if (debounceFrames >= GESTURE_DEBOUNCE_FRAMES) {
                            pressStartMs = nowMs
                            lastSeenMs = nowMs
                            latched = false
                        }
                    } else {
                        debounceFrames = 0
                    }
                } else {
                    if (pinkyStillHeld) {
                        lastSeenMs = nowMs
                        if (!latched && (nowMs - pressStartMs) >= LEFT_PINKY_DANCE_LOCK_HOLD_MS) {
                            latched = true
                            toggled = true
                        }
                    } else {
                        val keepAlive = !clearlyOpened && (nowMs - lastSeenMs) <= LEFT_PINKY_OCCLUSION_GRACE_MS
                        if (!keepAlive) {
                            if (!latched && !danceLockActive && !effectiveGenericProfile) {
                                quickMenuPulseUntilMs = nowMs + LEFT_PINKY_QUICK_MENU_PULSE_MS
                            }
                            debounceFrames = 0
                            pressStartMs = 0L
                            lastSeenMs = 0L
                            latched = false
                        }
                    }
                }
                return LeftPinkyStepResult(
                    danceLockToggled = toggled,
                    holding = pressStartMs != 0L,
                    quickMenuPulseActive = !danceLockActive && nowMs < quickMenuPulseUntilMs,
                )
            }
        }

        internal fun shouldUseLeftRingHoldDelay(side: Int, effectiveGenericProfile: Boolean): Boolean =
            (side == 0) && !effectiveGenericProfile

        internal fun shouldUseDirectRingGesture(side: Int, effectiveGenericProfile: Boolean): Boolean =
            (side == 1) || effectiveGenericProfile

        internal fun shouldArmRightActionMenu(
            side: Int,
            effectiveGenericProfile: Boolean,
            heldMs: Long,
        ): Boolean = (side == 1) && !effectiveGenericProfile && heldMs >= RIGHT_ACTION_MENU_HOLD_MS

        internal fun computeAnalogGripVal(
            isGripHeld: Boolean,
            midCurlDeg: Float,
            rngCurlDeg: Float,
            pnkCurlDeg: Float,
        ): Float {
            if (isGripHeld) return 1.0f
            if (minOf(midCurlDeg, rngCurlDeg, pnkCurlDeg) < RAW_GRIP_MIN_FINGER_DEG) return 0f
            val avg = (midCurlDeg + rngCurlDeg + pnkCurlDeg) / 3f
            return if (avg > 55f) {
                ((avg - 40f) / 45f).coerceIn(0f, 1f)
            } else {
                0f
            }
        }

        internal fun evaluateGripHysteresis(
            wasHeld: Boolean,
            midCurlDeg: Float,
            rngCurlDeg: Float,
            pnkCurlDeg: Float,
            rawMidCurlDeg: Float = midCurlDeg,
            rawRngCurlDeg: Float = rngCurlDeg,
            rawPnkCurlDeg: Float = pnkCurlDeg,
            handSpeedMps: Float = 0f,
            peakHoldAvgCurlDeg: Float = 0f,
        ): Boolean {
            val avg = (midCurlDeg + rngCurlDeg + pnkCurlDeg) / 3f
            val minFinger = minOf(midCurlDeg, rngCurlDeg, pnkCurlDeg)
            if (wasHeld) {
                val baseHeld = avg >= GRIP_RELEASE_CURL_DEG && minFinger >= GRIP_RELEASE_MIN_FINGER_DEG
                if (!baseHeld) return false
                if (handSpeedMps >= GRIP_THROW_FAST_SPEED_MPS) {
                    val rawAvg = (rawMidCurlDeg + rawRngCurlDeg + rawPnkCurlDeg) / 3f
                    val rawMin = minOf(rawMidCurlDeg, rawRngCurlDeg, rawPnkCurlDeg)
                    val fastAvgOpen = rawAvg < GRIP_THROW_RELEASE_CURL_DEG &&
                        (peakHoldAvgCurlDeg <= 0f || (peakHoldAvgCurlDeg - rawAvg) >= GRIP_THROW_OPEN_DELTA_DEG)
                    val fastFingerOpen = rawMin < GRIP_THROW_RELEASE_MIN_FINGER_DEG
                    if (fastAvgOpen || fastFingerOpen) return false
                }
                return true
            }
            return midCurlDeg >= GRIP_FINGER_MIN_MID_DEG &&
                rngCurlDeg >= GRIP_FINGER_MIN_RNG_DEG &&
                pnkCurlDeg >= GRIP_FINGER_MIN_PNK_DEG &&
                avg >= GRIP_ENGAGE_CURL_DEG
        }

        internal fun computePrePinchThresholds(idxCurlDeg: Float, avgLower3CurlDeg: Float): PrePinchThresholds {
            val idxC = idxCurlDeg.coerceIn(0f, 180f)
            val l3C = avgLower3CurlDeg.coerceIn(0f, 180f)
            val lower3Norm = (l3C / 160f).coerceIn(0f, 1f)
            // High only when middle-ring-pinky are extended straight (OK-sign pointing pinch).
            // Suppress loosening whenever lower 3 fingers are curled toward a Grip so holding objects
            // never gets stolen by pre-pinch ray alignment.
            val lower3Straight = ((0.30f - lower3Norm) / 0.22f).coerceIn(0f, 1f)
            val gripSuppress = ((82f - l3C) / 18f).coerceIn(0f, 1f)
            val phaseFactor = ((abs(l3C - idxC) - 16f) / 34f).coerceIn(0f, 1f)
            val postureEase = (phaseFactor * (0.45f + 0.55f * lower3Straight) * gripSuppress).coerceIn(0f, 1f)
            return PrePinchThresholds(
                postureEase = postureEase,
                startM = PRE_PINCH_START_STRICT_M + (PRE_PINCH_START_LOOSE_M - PRE_PINCH_START_STRICT_M) * postureEase,
                fullM = PRE_PINCH_FULL_STRICT_M + (PRE_PINCH_FULL_LOOSE_M - PRE_PINCH_FULL_STRICT_M) * postureEase,
                releaseM = PRE_PINCH_RELEASE_STRICT_M + (PRE_PINCH_RELEASE_LOOSE_M - PRE_PINCH_RELEASE_STRICT_M) * postureEase,
            )
        }

        internal fun computeWantsSystemPointerRay(
            handAimMode: Int,
            indexPrePinchDistM: Float,
            prePinchStartM: Float,
            isPinching: Boolean,
            prePinchHoldActive: Boolean,
            isClenchedFistOrThumb: Boolean,
            blocked: Boolean,
        ): Boolean {
            if (blocked || handAimMode == MonitorControlPrefs.PCVR_HAND_AIM_REAL_1TO1) return false
            if (handAimMode == MonitorControlPrefs.PCVR_HAND_AIM_PINCH_RAY) return true
            if (isPinching || prePinchHoldActive) return true
            if (isClenchedFistOrThumb) return false
            return indexPrePinchDistM.isFinite() && indexPrePinchDistM < (prePinchStartM + SURFACE_RAY_PREARM_EXTRA_M)
        }

        internal const val SURFACE_RAY_PREARM_EXTRA_M = 0.024f
        private const val PRE_PINCH_START_STRICT_M = 0.034f
        private const val PRE_PINCH_START_LOOSE_M = 0.082f
        private const val PRE_PINCH_FULL_STRICT_M = 0.023f
        private const val PRE_PINCH_FULL_LOOSE_M = 0.040f
        private const val PRE_PINCH_RELEASE_STRICT_M = 0.044f
        private const val PRE_PINCH_RELEASE_LOOSE_M = 0.096f
        private const val PRE_PINCH_HOLD_MS = 260L
        private const val AIM_BLEND_ENGAGE_ALPHA = 0.28f
        private const val AIM_BLEND_RELEASE_ALPHA = 0.16f

        private val JOINT_PALM = HandJointType.PALM.ordinal
        private val JOINT_WRIST = HandJointType.WRIST.ordinal
        private val JOINT_THUMB_METACARPAL = HandJointType.THUMB_METACARPAL.ordinal
        private val JOINT_THUMB_PROXIMAL = HandJointType.THUMB_PROXIMAL.ordinal
        private val JOINT_THUMB_DISTAL = HandJointType.THUMB_DISTAL.ordinal
        private val JOINT_THUMB_TIP = HandJointType.THUMB_TIP.ordinal
        private val JOINT_INDEX_PROXIMAL = HandJointType.INDEX_PROXIMAL.ordinal
        private val JOINT_MIDDLE_PROXIMAL = HandJointType.MIDDLE_PROXIMAL.ordinal
        private val JOINT_LITTLE_PROXIMAL = HandJointType.LITTLE_PROXIMAL.ordinal
        private val JOINT_INDEX_TIP = HandJointType.INDEX_TIP.ordinal
        private val JOINT_MIDDLE_TIP = HandJointType.MIDDLE_TIP.ordinal
        private val JOINT_RING_TIP = HandJointType.RING_TIP.ordinal
        private val JOINT_LITTLE_TIP = HandJointType.LITTLE_TIP.ordinal

        private val FINGER_META_JOINTS = intArrayOf(
            HandJointType.INDEX_METACARPAL.ordinal,
            HandJointType.MIDDLE_METACARPAL.ordinal,
            HandJointType.RING_METACARPAL.ordinal,
            HandJointType.LITTLE_METACARPAL.ordinal,
        )
        private val FINGER_PROX_JOINTS = intArrayOf(
            HandJointType.INDEX_PROXIMAL.ordinal,
            HandJointType.MIDDLE_PROXIMAL.ordinal,
            HandJointType.RING_PROXIMAL.ordinal,
            HandJointType.LITTLE_PROXIMAL.ordinal,
        )
        private val FINGER_INT_JOINTS = intArrayOf(
            HandJointType.INDEX_INTERMEDIATE.ordinal,
            HandJointType.MIDDLE_INTERMEDIATE.ordinal,
            HandJointType.RING_INTERMEDIATE.ordinal,
            HandJointType.LITTLE_INTERMEDIATE.ordinal,
        )
        private val FINGER_DIST_JOINTS = intArrayOf(
            HandJointType.INDEX_DISTAL.ordinal,
            HandJointType.MIDDLE_DISTAL.ordinal,
            HandJointType.RING_DISTAL.ordinal,
            HandJointType.LITTLE_DISTAL.ordinal,
        )
        private val FINGER_TIP_JOINTS = intArrayOf(
            HandJointType.INDEX_TIP.ordinal,
            HandJointType.MIDDLE_TIP.ordinal,
            HandJointType.RING_TIP.ordinal,
            HandJointType.LITTLE_TIP.ordinal,
        )
    }
}
