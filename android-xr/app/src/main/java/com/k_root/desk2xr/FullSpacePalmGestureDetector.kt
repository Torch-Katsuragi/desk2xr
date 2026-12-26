package com.k_root.desk2xr

import androidx.xr.arcore.Hand
import androidx.xr.arcore.HandJointType
import androidx.xr.arcore.HandSide
import androidx.xr.arcore.TrackingState
import androidx.xr.runtime.math.Pose
import java.nio.FloatBuffer
import kotlin.math.abs
import kotlin.math.roundToInt
import kotlin.math.sqrt

/**
 * Zero-allocation detector for Full Space secondary-hand customizable palm-inward bar (1–7 slots).
 *
 * - Center button (offset k = 0) anchors at the 3D midpoint of INDEX_TIP and THUMB_TIP on pinch start.
 * - Bar pose locks in 3D space (world-locked) during pinch; sliding >= 0.7cm expands all configured slots.
 * - Horizontal overshoot clamps focus onto the outermost available slot (-leftCount / +rightCount).
 * - Moving vertically off the bar (|v| > 6.4cm, reenter <= 4.8cm) hides the cursor reversibly.
 * - Slot selection freezes as soon as fingers start separating (>= 2.9cm) so release cannot bounce.
 *
 * All coordinates are evaluated directly in PerceptionSpace.
 */
internal class FullSpacePalmGestureDetector {
    enum class PalmState {
        IDLE,
        ARMED,
        PINCHING,
        COOLDOWN,
    }

    var state: PalmState = PalmState.IDLE
        private set
    var selectedOffsetK: Int = NO_SLOT
        private set
    var barExpanded: Boolean = false
        private set

    // Live 3D midpoint of INDEX_TIP and THUMB_TIP (for ARMED tracking)
    var hasValidPinchMid: Boolean = false
        private set
    var pinchMidX: Float = 0f
        private set
    var pinchMidY: Float = 0f
        private set
    var pinchMidZ: Float = 0f
        private set

    // World-locked bar basis captured on ARMED -> PINCHING transition (immutable during pinch)
    var hasLockedBar: Boolean = false
        private set
    var barPosX: Float = 0f
        private set
    var barPosY: Float = 0f
        private set
    var barPosZ: Float = 0f
        private set
    var barRightX: Float = 1f
        private set
    var barRightY: Float = 0f
        private set
    var barRightZ: Float = 0f
        private set
    var barUpX: Float = 0f
        private set
    var barUpY: Float = 1f
        private set
    var barUpZ: Float = 0f
        private set
    var barFwdX: Float = 0f
        private set
    var barFwdY: Float = 0f
        private set
    var barFwdZ: Float = 1f
        private set

    // Diagnostics
    var lastPalmDot: Float = 0f
        private set
    var lastFovDot: Float = 0f
        private set
    var lastHeadPalmDist: Float = 0f
        private set
    var lastQuatAgreement: Float = 0f
        private set
    var lastU: Float = 0f
        private set
    var lastV: Float = 0f
        private set

    var lastFiredAction: PalmBarAction? = null
        private set
    var lastFiredUptimeMs: Long = 0L
        private set

    private var hasSeenIndexOpen: Boolean = false
    private var armCandidateSinceMs: Long = 0L
    private var unarmConsecutiveFrames: Int = 0
    private var palmAwayFrames: Int = 0
    private var wasVertOff: Boolean = false
    private var pinchStartConsecutiveFrames: Int = 0
    private var pinchReleaseConsecutiveFrames: Int = 0
    private var trackingLostSinceMs: Long = 0L
    private var cooldownStartedMs: Long = 0L

    fun reset() {
        state = PalmState.IDLE
        selectedOffsetK = 0
        barExpanded = false
        hasValidPinchMid = false
        pinchMidX = 0f; pinchMidY = 0f; pinchMidZ = 0f
        hasLockedBar = false
        lastPalmDot = 0f
        lastFovDot = 0f
        lastHeadPalmDist = 0f
        lastQuatAgreement = 0f
        lastU = 0f
        lastV = 0f
        hasSeenIndexOpen = false
        armCandidateSinceMs = 0L
        unarmConsecutiveFrames = 0
        palmAwayFrames = 0
        wasVertOff = false
        pinchStartConsecutiveFrames = 0
        pinchReleaseConsecutiveFrames = 0
        trackingLostSinceMs = 0L
        cooldownStartedMs = 0L
    }

    fun isActiveOrRecent(nowUptimeMs: Long, graceMs: Long = 260L): Boolean {
        if (state == PalmState.ARMED || state == PalmState.PINCHING) {
            return true
        }
        return lastFiredUptimeMs > 0L && (nowUptimeMs - lastFiredUptimeMs) in 0L..graceMs
    }

    fun onHandState(
        handState: Hand.State,
        headPosePerc: Pose?,
        handSide: HandSide,
        layout: PalmBarLayout,
        nowUptimeMs: Long,
    ): PalmBarAction? {
        if (handState.trackingState != TrackingState.TRACKING || headPosePerc == null) {
            handleTrackingLost(nowUptimeMs)
            return null
        }
        val ht = headPosePerc.translation
        val hr = headPosePerc.rotation
        if (!isFinite(ht.x, ht.y, ht.z) || !isFinite(hr.x, hr.y, hr.z) || !hr.w.isFinite()) {
            handleTrackingLost(nowUptimeMs)
            return null
        }
        if (vecLen(ht.x, ht.y, ht.z) < 1e-4f && abs(hr.w - 1f) < 1e-5f) {
            handleTrackingLost(nowUptimeMs)
            return null
        }
        val buf = handState.handJointsBuffer
        if (buf.limit() < MIN_BUFFER_FLOATS) {
            handleTrackingLost(nowUptimeMs)
            return null
        }

        val palmQx: Float; val palmQy: Float; val palmQz: Float; val palmQw: Float
        val pX: Float; val pY: Float; val pZ: Float
        val wX: Float; val wY: Float; val wZ: Float
        val tX: Float; val tY: Float; val tZ: Float
        val ipX: Float; val ipY: Float; val ipZ: Float
        val itX: Float; val itY: Float; val itZ: Float
        val lpX: Float; val lpY: Float; val lpZ: Float
        try {
            palmQx = buf.get(OFF_PALM + 0)
            palmQy = buf.get(OFF_PALM + 1)
            palmQz = buf.get(OFF_PALM + 2)
            palmQw = buf.get(OFF_PALM + 3)
            pX = readX(buf, OFF_PALM); pY = readY(buf, OFF_PALM); pZ = readZ(buf, OFF_PALM)
            wX = readX(buf, OFF_WRIST); wY = readY(buf, OFF_WRIST); wZ = readZ(buf, OFF_WRIST)
            tX = readX(buf, OFF_THUMB_TIP); tY = readY(buf, OFF_THUMB_TIP); tZ = readZ(buf, OFF_THUMB_TIP)
            ipX = readX(buf, OFF_INDEX_PROXIMAL); ipY = readY(buf, OFF_INDEX_PROXIMAL); ipZ = readZ(buf, OFF_INDEX_PROXIMAL)
            itX = readX(buf, OFF_INDEX_TIP); itY = readY(buf, OFF_INDEX_TIP); itZ = readZ(buf, OFF_INDEX_TIP)
            lpX = readX(buf, OFF_LITTLE_PROXIMAL); lpY = readY(buf, OFF_LITTLE_PROXIMAL); lpZ = readZ(buf, OFF_LITTLE_PROXIMAL)
        } catch (_: RuntimeException) {
            handleTrackingLost(nowUptimeMs)
            return null
        }

        if (!isFinite(pX, pY, pZ) || !isFinite(wX, wY, wZ) || !isFinite(tX, tY, tZ) ||
            !isFinite(ipX, ipY, ipZ) || !isFinite(itX, itY, itZ) || !isFinite(lpX, lpY, lpZ) ||
            !isFinite(palmQx, palmQy, palmQz) || !palmQw.isFinite()
        ) {
            handleTrackingLost(nowUptimeMs)
            return null
        }

        val qx = hr.x; val qy = hr.y; val qz = hr.z; val qw = hr.w
        val hfX = -2f * (qx * qz + qw * qy)
        val hfY = -2f * (qy * qz - qw * qx)
        val hfZ = -(1f - 2f * (qx * qx + qy * qy))
        val hrtX = 1f - 2f * (qy * qy + qz * qz)
        val hrtY = 2f * (qx * qy + qw * qz)
        val hrtZ = 2f * (qx * qz - qw * qy)
        val huX = 2f * (qx * qy - qw * qz)
        val huY = 1f - 2f * (qx * qx + qz * qz)
        val huZ = 2f * (qy * qz + qw * qx)

        val firedK = evaluateRaw(
            palmQx = palmQx, palmQy = palmQy, palmQz = palmQz, palmQw = palmQw,
            pX = pX, pY = pY, pZ = pZ,
            wX = wX, wY = wY, wZ = wZ,
            tX = tX, tY = tY, tZ = tZ,
            ipX = ipX, ipY = ipY, ipZ = ipZ,
            itX = itX, itY = itY, itZ = itZ,
            lpX = lpX, lpY = lpY, lpZ = lpZ,
            headPosX = ht.x, headPosY = ht.y, headPosZ = ht.z,
            headFwdX = hfX, headFwdY = hfY, headFwdZ = hfZ,
            headRightX = hrtX, headRightY = hrtY, headRightZ = hrtZ,
            headUpX = huX, headUpY = huY, headUpZ = huZ,
            handSide = handSide,
            leftCount = layout.leftCount,
            rightCount = layout.rightCount,
            nowUptimeMs = nowUptimeMs,
        )
        if (firedK == NO_SLOT) return null
        val act = layout.slots.getOrNull(layout.centerIndex + firedK) ?: return null
        lastFiredAction = act
        lastFiredUptimeMs = nowUptimeMs
        return act
    }

    internal fun evaluateRaw(
        palmQx: Float, palmQy: Float, palmQz: Float, palmQw: Float,
        pX: Float, pY: Float, pZ: Float,
        wX: Float, wY: Float, wZ: Float,
        tX: Float, tY: Float, tZ: Float,
        ipX: Float, ipY: Float, ipZ: Float,
        itX: Float, itY: Float, itZ: Float,
        lpX: Float, lpY: Float, lpZ: Float,
        headPosX: Float, headPosY: Float, headPosZ: Float,
        headFwdX: Float, headFwdY: Float, headFwdZ: Float,
        headRightX: Float, headRightY: Float, headRightZ: Float,
        headUpX: Float, headUpY: Float, headUpZ: Float,
        handSide: HandSide,
        leftCount: Int,
        rightCount: Int,
        nowUptimeMs: Long,
    ): Int {
        trackingLostSinceMs = 0L

        val midX = (itX + tX) * 0.5f
        val midY = (itY + tY) * 0.5f
        val midZ = (itZ + tZ) * 0.5f
        hasValidPinchMid = true
        pinchMidX = midX
        pinchMidY = midY
        pinchMidZ = midZ

        // Runtime-independent anatomical palm normal (OpenXR right-handed coordinates)
        val vIdxX = ipX - wX; val vIdxY = ipY - wY; val vIdxZ = ipZ - wZ
        val vLitX = lpX - wX; val vLitY = lpY - wY; val vLitZ = lpZ - wZ
        val rawNx: Float
        val rawNy: Float
        val rawNz: Float
        if (handSide == HandSide.LEFT) {
            rawNx = vLitY * vIdxZ - vLitZ * vIdxY
            rawNy = vLitZ * vIdxX - vLitX * vIdxZ
            rawNz = vLitX * vIdxY - vLitY * vIdxX
        } else {
            rawNx = vIdxY * vLitZ - vIdxZ * vLitY
            rawNy = vIdxZ * vLitX - vIdxX * vLitZ
            rawNz = vIdxX * vLitY - vIdxY * vLitX
        }
        val nLen = vecLen(rawNx, rawNy, rawNz)
        if (nLen < 1e-5f) {
            handleTrackingLost(nowUptimeMs)
            return NO_SLOT
        }
        val pnX = rawNx / nLen
        val pnY = rawNy / nLen
        val pnZ = rawNz / nLen

        // Diagnostic comparison against PALM joint quaternion local -Y axis
        val qNegYx = 2f * palmQw * palmQz - 2f * palmQx * palmQy
        val qNegYy = -1f + 2f * (palmQx * palmQx + palmQz * palmQz)
        val qNegYz = -2f * palmQw * palmQx - 2f * palmQy * palmQz
        val qNegYLen = vecLen(qNegYx, qNegYy, qNegYz)
        lastQuatAgreement = if (qNegYLen > 1e-5f) {
            (pnX * qNegYx + pnY * qNegYy + pnZ * qNegYz) / qNegYLen
        } else {
            0f
        }

        val toHeadX = headPosX - pX
        val toHeadY = headPosY - pY
        val toHeadZ = headPosZ - pZ
        val headPalmDist = vecLen(toHeadX, toHeadY, toHeadZ)
        if (headPalmDist < 1e-4f) {
            handleTrackingLost(nowUptimeMs)
            return NO_SLOT
        }
        val invDist = 1f / headPalmDist
        val thNx = toHeadX * invDist
        val thNy = toHeadY * invDist
        val thNz = toHeadZ * invDist

        val palmDot = pnX * thNx + pnY * thNy + pnZ * thNz
        val hfLen = vecLen(headFwdX, headFwdY, headFwdZ).coerceAtLeast(1e-5f)
        val fovDot = -((headFwdX * thNx + headFwdY * thNy + headFwdZ * thNz) / hfLen)
        val indexThumbDist = dist(itX, itY, itZ, tX, tY, tZ)

        lastPalmDot = palmDot
        lastFovDot = fovDot
        lastHeadPalmDist = headPalmDist

        val armCond = palmDot >= ARM_PALM_DOT_MIN &&
            fovDot >= ARM_FOV_DOT_MIN &&
            headPalmDist in ARM_DIST_MIN_M..ARM_DIST_MAX_M
        val stayArmCond = palmDot >= UNARM_PALM_DOT_MIN &&
            fovDot >= UNARM_FOV_DOT_MIN &&
            headPalmDist in (ARM_DIST_MIN_M - 0.04f)..(ARM_DIST_MAX_M + 0.08f)

        when (state) {
            PalmState.COOLDOWN -> {
                if (nowUptimeMs - cooldownStartedMs >= COOLDOWN_MS) {
                    state = PalmState.IDLE
                    selectedOffsetK = 0
                    barExpanded = false
                    hasLockedBar = false
                    hasSeenIndexOpen = false
                    armCandidateSinceMs = 0L
                    pinchStartConsecutiveFrames = 0
                    pinchReleaseConsecutiveFrames = 0
                    unarmConsecutiveFrames = 0
                    palmAwayFrames = 0
                    wasVertOff = false
                }
                return NO_SLOT
            }

            PalmState.IDLE -> {
                selectedOffsetK = 0
                barExpanded = false
                hasLockedBar = false
                lastU = 0f
                lastV = 0f
                if (!armCond) {
                    armCandidateSinceMs = 0L
                    hasSeenIndexOpen = false
                    return NO_SLOT
                }
                if (indexThumbDist >= INDEX_OPEN_DIST_M) {
                    hasSeenIndexOpen = true
                }
                if (!hasSeenIndexOpen) {
                    armCandidateSinceMs = 0L
                    return NO_SLOT
                }
                if (armCandidateSinceMs == 0L) {
                    armCandidateSinceMs = nowUptimeMs
                } else if (nowUptimeMs - armCandidateSinceMs >= ARM_HOLD_MS) {
                    state = PalmState.ARMED
                    selectedOffsetK = 0
                    barExpanded = false
                    unarmConsecutiveFrames = 0
                    pinchStartConsecutiveFrames = 0
                    pinchReleaseConsecutiveFrames = 0
                    palmAwayFrames = 0
                    wasVertOff = false
                }
                return NO_SLOT
            }

            PalmState.ARMED -> {
                selectedOffsetK = 0
                barExpanded = false
                if (indexThumbDist <= PINCH_CLOSE_DIST_M) {
                    unarmConsecutiveFrames = 0
                    pinchStartConsecutiveFrames++
                    if (pinchStartConsecutiveFrames >= PINCH_START_FRAMES) {
                        state = PalmState.PINCHING
                        pinchStartConsecutiveFrames = 0
                        pinchReleaseConsecutiveFrames = 0
                        palmAwayFrames = 0
                        wasVertOff = false
                        barExpanded = false
                        selectedOffsetK = 0

                        // Lock bar anchor and viewer-facing basis at pinch midpoint
                        barPosX = midX
                        barPosY = midY
                        barPosZ = midZ
                        val zRawX = headPosX - midX
                        val zRawY = headPosY - midY
                        val zRawZ = headPosZ - midZ
                        val zLen = vecLen(zRawX, zRawY, zRawZ).coerceAtLeast(1e-5f)
                        val zx = zRawX / zLen
                        val zy = zRawY / zLen
                        val zz = zRawZ / zLen
                        barFwdX = zx; barFwdY = zy; barFwdZ = zz

                        var rx = headUpY * zz - headUpZ * zy
                        var ry = headUpZ * zx - headUpX * zz
                        var rz = headUpX * zy - headUpY * zx
                        var rLen = vecLen(rx, ry, rz)
                        if (rLen < 1e-4f) {
                            rx = headRightX; ry = headRightY; rz = headRightZ
                            rLen = vecLen(rx, ry, rz).coerceAtLeast(1e-5f)
                        }
                        barRightX = rx / rLen
                        barRightY = ry / rLen
                        barRightZ = rz / rLen

                        val ux = zy * barRightZ - zz * barRightY
                        val uy = zz * barRightX - zx * barRightZ
                        val uz = zx * barRightY - zy * barRightX
                        val uLen = vecLen(ux, uy, uz).coerceAtLeast(1e-5f)
                        barUpX = ux / uLen
                        barUpY = uy / uLen
                        barUpZ = uz / uLen

                        hasLockedBar = true
                        lastU = 0f
                        lastV = 0f
                    }
                    return NO_SLOT
                } else {
                    pinchStartConsecutiveFrames = 0
                }

                if (!stayArmCond) {
                    unarmConsecutiveFrames++
                    if (unarmConsecutiveFrames >= UNARM_FRAMES) {
                        state = PalmState.IDLE
                        armCandidateSinceMs = 0L
                        unarmConsecutiveFrames = 0
                        hasSeenIndexOpen = false
                    }
                } else {
                    unarmConsecutiveFrames = 0
                }
                return NO_SLOT
            }

            PalmState.PINCHING -> {
                val dx = midX - barPosX
                val dy = midY - barPosY
                val dz = midZ - barPosZ
                val u = dx * barRightX + dy * barRightY + dz * barRightZ
                val v = dx * barUpX + dy * barUpY + dz * barUpZ
                lastU = u
                lastV = v

                val kMin = -leftCount.coerceAtLeast(0)
                val kMax = rightCount.coerceAtLeast(0)
                val hasMulti = (kMin < 0 || kMax > 0)

                // Once fingers start separating, freeze selection so release motion cannot misfire
                val separating = indexThumbDist >= PINCH_FREEZE_SLOT_DIST_M
                if (!separating) {
                    if (hasMulti && !barExpanded && abs(u) >= EXPAND_BAR_X_M) {
                        barExpanded = true
                    }

                    // Reversible vertical off-bar cancel (|v| > 6.4cm, reenter <= 4.8cm)
                    val absV = abs(v)
                    if (wasVertOff) {
                        if (absV <= VERT_CANCEL_REENTER_M) wasVertOff = false
                    } else {
                        if (absV > VERT_CANCEL_EXIT_M) wasVertOff = true
                    }

                    val palmAway = if (palmDot < PALM_AWAY_CANCEL_DOT) {
                        palmAwayFrames++
                        palmAwayFrames >= PALM_AWAY_FRAMES
                    } else {
                        palmAwayFrames = 0
                        false
                    }

                    if (wasVertOff || palmAway) {
                        selectedOffsetK = NO_SLOT
                    } else if (!hasMulti) {
                        selectedOffsetK = 0
                    } else if (selectedOffsetK == NO_SLOT) {
                        selectedOffsetK = (u / SLOT_SPACING_M).roundToInt().coerceIn(kMin, kMax)
                    } else {
                        var k = selectedOffsetK.coerceIn(kMin, kMax)
                        while (k < kMax && u >= (k + 0.5f) * SLOT_SPACING_M + SLOT_HYST_M) k++
                        while (k > kMin && u <= (k - 0.5f) * SLOT_SPACING_M - SLOT_HYST_M) k--
                        selectedOffsetK = k.coerceIn(kMin, kMax)
                    }
                }

                // Release triggers whichever button has focus (NO_SLOT = cancel)
                if (indexThumbDist >= PINCH_RELEASE_DIST_M) {
                    pinchReleaseConsecutiveFrames++
                    if (pinchReleaseConsecutiveFrames >= PINCH_RELEASE_FRAMES) {
                        val fired = selectedOffsetK
                        pinchReleaseConsecutiveFrames = 0
                        state = PalmState.COOLDOWN
                        cooldownStartedMs = nowUptimeMs
                        return fired
                    }
                } else {
                    pinchReleaseConsecutiveFrames = 0
                }
                return NO_SLOT
            }
        }
    }

    private fun handleTrackingLost(nowUptimeMs: Long) {
        pinchStartConsecutiveFrames = 0
        if (trackingLostSinceMs == 0L) {
            trackingLostSinceMs = nowUptimeMs
        } else if (nowUptimeMs - trackingLostSinceMs > TRACKING_LOSS_RESET_MS) {
            state = PalmState.IDLE
            selectedOffsetK = 0
            barExpanded = false
            hasValidPinchMid = false
            hasLockedBar = false
            hasSeenIndexOpen = false
            armCandidateSinceMs = 0L
            unarmConsecutiveFrames = 0
            palmAwayFrames = 0
            wasVertOff = false
            pinchReleaseConsecutiveFrames = 0
        }
    }

    companion object {
        const val NO_SLOT = Int.MIN_VALUE

        // Shared with FullSpacePalmHudController for 1:1 physical alignment
        internal const val SLOT_SPACING_M = 0.0245f
        private const val EXPAND_BAR_X_M = 0.007f
        private const val SLOT_HYST_M = 0.0015f
        private const val VERT_CANCEL_EXIT_M = 0.064f
        private const val VERT_CANCEL_REENTER_M = 0.048f
        private const val PALM_AWAY_CANCEL_DOT = 0.20f
        private const val PALM_AWAY_FRAMES = 5

        private const val FLOATS_PER_POSE = 7
        private const val POS_X_OFFSET = 4
        private const val POS_Y_OFFSET = 5
        private const val POS_Z_OFFSET = 6

        private val OFF_PALM = HandJointType.PALM.ordinal * FLOATS_PER_POSE
        private val OFF_WRIST = HandJointType.WRIST.ordinal * FLOATS_PER_POSE
        private val OFF_THUMB_TIP = HandJointType.THUMB_TIP.ordinal * FLOATS_PER_POSE
        private val OFF_INDEX_PROXIMAL = HandJointType.INDEX_PROXIMAL.ordinal * FLOATS_PER_POSE
        private val OFF_INDEX_TIP = HandJointType.INDEX_TIP.ordinal * FLOATS_PER_POSE
        private val OFF_LITTLE_PROXIMAL = HandJointType.LITTLE_PROXIMAL.ordinal * FLOATS_PER_POSE

        private val MIN_BUFFER_FLOATS = (HandJointType.LITTLE_PROXIMAL.ordinal + 1) * FLOATS_PER_POSE

        private const val ARM_PALM_DOT_MIN = 0.66f
        private const val UNARM_PALM_DOT_MIN = 0.45f
        private const val ARM_FOV_DOT_MIN = 0.50f
        private const val UNARM_FOV_DOT_MIN = 0.35f
        private const val ARM_DIST_MIN_M = 0.16f
        private const val ARM_DIST_MAX_M = 0.78f
        private const val ARM_HOLD_MS = 110L
        private const val UNARM_FRAMES = 3

        private const val INDEX_OPEN_DIST_M = 0.035f
        private const val PINCH_CLOSE_DIST_M = 0.024f
        private const val PINCH_FREEZE_SLOT_DIST_M = 0.029f
        private const val PINCH_RELEASE_DIST_M = 0.036f
        private const val PINCH_START_FRAMES = 2
        private const val PINCH_RELEASE_FRAMES = 2

        private const val COOLDOWN_MS = 380L
        private const val TRACKING_LOSS_RESET_MS = 180L

        private fun readX(buf: FloatBuffer, base: Int): Float = buf.get(base + POS_X_OFFSET)
        private fun readY(buf: FloatBuffer, base: Int): Float = buf.get(base + POS_Y_OFFSET)
        private fun readZ(buf: FloatBuffer, base: Int): Float = buf.get(base + POS_Z_OFFSET)

        private fun isFinite(x: Float, y: Float, z: Float): Boolean =
            x.isFinite() && y.isFinite() && z.isFinite()

        private fun vecLen(x: Float, y: Float, z: Float): Float = sqrt(x * x + y * y + z * z)

        private fun dist(ax: Float, ay: Float, az: Float, bx: Float, by: Float, bz: Float): Float {
            val dx = ax - bx
            val dy = ay - by
            val dz = az - bz
            return sqrt(dx * dx + dy * dy + dz * dz)
        }

        /**
         * Pure-math self-test executed on ART runtime for N-button world-locked bar & state machine.
         */
        fun runSelfTest(): String {
            fun feed(
                det: FullSpacePalmGestureDetector,
                side: HandSide,
                dx: Float,
                dy: Float,
                dz: Float,
                pinchDist: Float,
                flipPalmBack: Boolean,
                leftCount: Int,
                rightCount: Int,
                nowMs: Long,
            ): Int {
                val pX = 0f + dx
                val pY = 0f + dy
                val pZ = -0.40f + dz
                val wX = pX
                val wY = pY - 0.06f
                val wZ = pZ
                val sign = if (side == HandSide.LEFT) -1f else 1f
                val flip = if (flipPalmBack) -1f else 1f
                val ipX = pX + flip * sign * 0.03f
                val ipY = pY + 0.03f
                val ipZ = pZ
                val lpX = pX - flip * sign * 0.03f
                val lpY = pY + 0.03f
                val lpZ = pZ
                val tX = pX
                val tY = pY + 0.04f
                val tZ = pZ + 0.01f
                val itX = tX
                val itY = tY + pinchDist
                val itZ = tZ
                return det.evaluateRaw(
                    palmQx = 0f, palmQy = 0f, palmQz = 0f, palmQw = 1f,
                    pX = pX, pY = pY, pZ = pZ,
                    wX = wX, wY = wY, wZ = wZ,
                    tX = tX, tY = tY, tZ = tZ,
                    ipX = ipX, ipY = ipY, ipZ = ipZ,
                    itX = itX, itY = itY, itZ = itZ,
                    lpX = lpX, lpY = lpY, lpZ = lpZ,
                    headPosX = 0f, headPosY = 0f, headPosZ = 0f,
                    headFwdX = 0f, headFwdY = 0f, headFwdZ = -1f,
                    headRightX = 1f, headRightY = 0f, headRightZ = 0f,
                    headUpX = 0f, headUpY = 1f, headUpZ = 0f,
                    handSide = side,
                    leftCount = leftCount,
                    rightCount = rightCount,
                    nowUptimeMs = nowMs,
                )
            }

            fun armAndPinch(det: FullSpacePalmGestureDetector, side: HandSide, l: Int, r: Int, startMs: Long): Long {
                var t = startMs
                feed(det, side, 0f, 0f, 0f, 0.055f, false, l, r, t); t += 60L
                feed(det, side, 0f, 0f, 0f, 0.055f, false, l, r, t); t += 70L
                feed(det, side, 0f, 0f, 0f, 0.055f, false, l, r, t); t += 30L
                feed(det, side, 0f, 0f, 0f, 0.015f, false, l, r, t); t += 30L
                feed(det, side, 0f, 0f, 0f, 0.015f, false, l, r, t); t += 30L
                return t
            }

            // 1. Anatomical palm normal for both LEFT and RIGHT (upright + 90-deg rolled)
            run {
                val dL = FullSpacePalmGestureDetector()
                feed(dL, HandSide.LEFT, 0f, 0f, 0f, 0.055f, false, 2, 2, 100L)
                if (dL.lastPalmDot < 0.95f) return "FAIL: left palmDot=${dL.lastPalmDot}"
                val dR = FullSpacePalmGestureDetector()
                feed(dR, HandSide.RIGHT, 0f, 0f, 0f, 0.055f, false, 2, 2, 100L)
                if (dR.lastPalmDot < 0.95f) return "FAIL: right palmDot=${dR.lastPalmDot}"
                val dRoll = FullSpacePalmGestureDetector()
                dRoll.evaluateRaw(
                    0f, 0f, 0f, 1f,
                    0f, 0f, -0.40f,
                    0.06f, 0f, -0.40f,
                    0f, 0f, -0.35f,
                    -0.03f, -0.03f, -0.40f,
                    -0.03f, 0.02f, -0.40f,
                    -0.03f, 0.03f, -0.40f,
                    0f, 0f, 0f,
                    0f, 0f, -1f,
                    1f, 0f, 0f,
                    0f, 1f, 0f,
                    HandSide.LEFT, 2, 2, 100L,
                )
                if (dRoll.lastPalmDot < 0.95f) return "FAIL: rolled left palmDot=${dRoll.lastPalmDot}"
            }

            // 2. IDLE -> ARMED -> PINCHING -> release center (0) -> COOLDOWN
            run {
                val d = FullSpacePalmGestureDetector()
                var t = armAndPinch(d, HandSide.LEFT, 2, 2, 1000L)
                if (d.state != PalmState.PINCHING || !d.hasLockedBar) return "FAIL: case2 state=${d.state}"
                if (d.barExpanded) return "FAIL: case2 bar should start collapsed"
                val a1 = feed(d, HandSide.LEFT, 0f, 0f, 0f, 0.055f, false, 2, 2, t); t += 30L
                val a2 = feed(d, HandSide.LEFT, 0f, 0f, 0f, 0.055f, false, 2, 2, t)
                if (a1 != NO_SLOT || a2 != 0 || d.state != PalmState.COOLDOWN) {
                    return "FAIL: case2 release a1=$a1 a2=$a2 state=${d.state}"
                }
            }

            // 3. Holding center for 2000ms never auto-fires; release fires 0
            run {
                val d = FullSpacePalmGestureDetector()
                var t = armAndPinch(d, HandSide.LEFT, 2, 2, 2000L)
                for (i in 0..9) {
                    t += 200L
                    val a = feed(d, HandSide.LEFT, 0f, 0f, 0f, 0.015f, false, 2, 2, t)
                    if (a != NO_SLOT || d.state != PalmState.PINCHING) {
                        return "FAIL: case3 premature fire a=$a state=${d.state}"
                    }
                }
                feed(d, HandSide.LEFT, 0f, 0f, 0f, 0.055f, false, 2, 2, t); t += 30L
                val rel = feed(d, HandSide.LEFT, 0f, 0f, 0f, 0.055f, false, 2, 2, t)
                if (rel != 0) return "FAIL: case3 rel=$rel"
            }

            // 4. 5-button (-2..+2) stepping & ±12cm clamp, asymmetric (-2..+1), and 1-button (0..0) no expand
            run {
                val d = FullSpacePalmGestureDetector()
                var t = armAndPinch(d, HandSide.LEFT, 2, 2, 5000L)
                feed(d, HandSide.LEFT, 0.009f, 0f, 0f, 0.015f, false, 2, 2, t); t += 30L
                if (!d.barExpanded || d.selectedOffsetK != 0) return "FAIL: case4 expand=${d.barExpanded} k=${d.selectedOffsetK}"
                feed(d, HandSide.LEFT, 0.025f, 0f, 0f, 0.015f, false, 2, 2, t); t += 30L
                if (d.selectedOffsetK != 1) return "FAIL: case4 +1 k=${d.selectedOffsetK}"
                val holdR = feed(d, HandSide.LEFT, 0.12f, 0f, 0f, 0.015f, false, 2, 2, t); t += 30L
                if (holdR != NO_SLOT || d.selectedOffsetK != 2) return "FAIL: case4 clamp +2 hold=$holdR k=${d.selectedOffsetK}"
                feed(d, HandSide.LEFT, 0.12f, 0f, 0f, 0.055f, false, 2, 2, t); t += 30L
                if (feed(d, HandSide.LEFT, 0.12f, 0f, 0f, 0.055f, false, 2, 2, t) != 2) return "FAIL: case4 fire +2"

                val dAsym = FullSpacePalmGestureDetector()
                t = armAndPinch(dAsym, HandSide.LEFT, 2, 1, 6000L)
                feed(dAsym, HandSide.LEFT, -0.12f, 0f, 0f, 0.015f, false, 2, 1, t); t += 30L
                if (dAsym.selectedOffsetK != -2) return "FAIL: case4 asym -2 k=${dAsym.selectedOffsetK}"
                feed(dAsym, HandSide.LEFT, 0.12f, 0f, 0f, 0.015f, false, 2, 1, t); t += 30L
                if (dAsym.selectedOffsetK != 1) return "FAIL: case4 asym +1 k=${dAsym.selectedOffsetK}"

                val dOne = FullSpacePalmGestureDetector()
                t = armAndPinch(dOne, HandSide.LEFT, 0, 0, 7000L)
                feed(dOne, HandSide.LEFT, 0.05f, 0f, 0f, 0.015f, false, 0, 0, t); t += 30L
                if (dOne.barExpanded || dOne.selectedOffsetK != 0) return "FAIL: case4 single exp=${dOne.barExpanded} k=${dOne.selectedOffsetK}"
            }

            // 5. Vertical coordinate cancel (|v| > 6.4cm hides reversibly, <= 4.8cm restores, release stays NO_SLOT)
            run {
                val d = FullSpacePalmGestureDetector()
                var t = armAndPinch(d, HandSide.LEFT, 2, 2, 8000L)
                feed(d, HandSide.LEFT, 0.060f, 0.056f, 0f, 0.015f, false, 2, 2, t); t += 30L
                if (d.selectedOffsetK != 2) return "FAIL: case5 inside band k=${d.selectedOffsetK}"
                feed(d, HandSide.LEFT, 0.060f, 0.072f, 0f, 0.015f, false, 2, 2, t); t += 30L
                if (d.selectedOffsetK != NO_SLOT) return "FAIL: case5 above exit k=${d.selectedOffsetK}"
                feed(d, HandSide.LEFT, 0.060f, 0.040f, 0f, 0.015f, false, 2, 2, t); t += 30L
                if (d.selectedOffsetK != 2) return "FAIL: case5 reenter band k=${d.selectedOffsetK}"
                feed(d, HandSide.LEFT, 0.060f, -0.072f, 0f, 0.015f, false, 2, 2, t); t += 30L
                if (d.selectedOffsetK != NO_SLOT) return "FAIL: case5 below exit k=${d.selectedOffsetK}"
                feed(d, HandSide.LEFT, 0.060f, -0.072f, 0f, 0.055f, false, 2, 2, t); t += 30L
                if (feed(d, HandSide.LEFT, 0.060f, -0.072f, 0f, 0.055f, false, 2, 2, t) != NO_SLOT) {
                    return "FAIL: case5 cancel fired"
                }
            }

            // 6. Back-of-hand facing viewer never arms
            run {
                val d = FullSpacePalmGestureDetector()
                var t = 9000L
                for (i in 0..8) {
                    feed(d, HandSide.LEFT, 0f, 0f, 0f, 0.055f, true, 2, 2, t)
                    t += 50L
                }
                if (d.state != PalmState.IDLE) return "FAIL: case6 back-of-hand state=${d.state}"
            }

            // 7. Already-pinched hand brought up never arms until opened
            run {
                val d = FullSpacePalmGestureDetector()
                var t = 10000L
                for (i in 0..8) {
                    val act = feed(d, HandSide.LEFT, 0f, 0f, 0f, 0.015f, false, 2, 2, t)
                    if (act != NO_SLOT || d.state != PalmState.IDLE) {
                        return "FAIL: case7 pre-pinched state=${d.state} act=$act"
                    }
                    t += 50L
                }
            }

            return "PASS [palm_gesture] 7/7"
        }
    }
}
