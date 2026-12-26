package com.k_root.desk2xr

import androidx.xr.arcore.Hand
import androidx.xr.arcore.HandJointType
import androidx.xr.arcore.TrackingState
import java.nio.FloatBuffer
import kotlin.math.sqrt

/**
 * Zero-allocation per-hand detector for Full Space finger-pinch gestures:
 * - Index extended + thumb-middle pinch -> right-click
 * - Index extended + thumb-ring pinch -> toggle native Soft KB
 * Reads pose translations directly from [Hand.State.handJointsBuffer]
 * (`[qx, qy, qz, qw, tx, ty, tz]` per joint in meters).
 */
internal class FullSpaceHandGestureDetector {
    enum class GestureAction {
        NONE,
        MIDDLE_PINCH_RIGHT_CLICK,
        RING_PINCH_SOFT_KB,
    }

    private var hasSeenMiddleOpen = false
    private var middleLatched = false
    private var middleConsecutiveFrames = 0
    private var lastMiddleFireUptimeMs = 0L

    private var hasSeenRingOpen = false
    private var ringLatched = false
    private var ringConsecutiveFrames = 0
    private var lastRingFireUptimeMs = 0L

    private var trackingLostSinceUptimeMs = 0L

    fun reset() {
        hasSeenMiddleOpen = false
        middleLatched = false
        middleConsecutiveFrames = 0
        hasSeenRingOpen = false
        ringLatched = false
        ringConsecutiveFrames = 0
        trackingLostSinceUptimeMs = 0L
    }

    fun onHandState(state: Hand.State, nowUptimeMs: Long): Boolean =
        onHandStateAction(state, nowUptimeMs) == GestureAction.MIDDLE_PINCH_RIGHT_CLICK

    fun onHandStateAction(state: Hand.State, nowUptimeMs: Long): GestureAction {
        if (state.trackingState != TrackingState.TRACKING) {
            middleConsecutiveFrames = 0
            ringConsecutiveFrames = 0
            if (trackingLostSinceUptimeMs == 0L) {
                trackingLostSinceUptimeMs = nowUptimeMs
            } else if (nowUptimeMs - trackingLostSinceUptimeMs > TRACKING_LOSS_RESET_MS) {
                middleLatched = false
                hasSeenMiddleOpen = false
                ringLatched = false
                hasSeenRingOpen = false
            }
            return GestureAction.NONE
        }
        trackingLostSinceUptimeMs = 0L

        val buf = state.handJointsBuffer
        if (buf.limit() < MIN_BUFFER_FLOATS) {
            middleConsecutiveFrames = 0
            ringConsecutiveFrames = 0
            return GestureAction.NONE
        }

        val wristX: Float; val wristY: Float; val wristZ: Float
        val thumbX: Float; val thumbY: Float; val thumbZ: Float
        val idxMetaX: Float; val idxMetaY: Float; val idxMetaZ: Float
        val idxProxX: Float; val idxProxY: Float; val idxProxZ: Float
        val idxInterX: Float; val idxInterY: Float; val idxInterZ: Float
        val idxDistX: Float; val idxDistY: Float; val idxDistZ: Float
        val idxTipX: Float; val idxTipY: Float; val idxTipZ: Float
        val midTipX: Float; val midTipY: Float; val midTipZ: Float
        val ringTipX: Float; val ringTipY: Float; val ringTipZ: Float
        try {
            wristX = readX(buf, OFF_WRIST); wristY = readY(buf, OFF_WRIST); wristZ = readZ(buf, OFF_WRIST)
            thumbX = readX(buf, OFF_THUMB_TIP); thumbY = readY(buf, OFF_THUMB_TIP); thumbZ = readZ(buf, OFF_THUMB_TIP)
            idxMetaX = readX(buf, OFF_INDEX_METACARPAL); idxMetaY = readY(buf, OFF_INDEX_METACARPAL); idxMetaZ = readZ(buf, OFF_INDEX_METACARPAL)
            idxProxX = readX(buf, OFF_INDEX_PROXIMAL); idxProxY = readY(buf, OFF_INDEX_PROXIMAL); idxProxZ = readZ(buf, OFF_INDEX_PROXIMAL)
            idxInterX = readX(buf, OFF_INDEX_INTERMEDIATE); idxInterY = readY(buf, OFF_INDEX_INTERMEDIATE); idxInterZ = readZ(buf, OFF_INDEX_INTERMEDIATE)
            idxDistX = readX(buf, OFF_INDEX_DISTAL); idxDistY = readY(buf, OFF_INDEX_DISTAL); idxDistZ = readZ(buf, OFF_INDEX_DISTAL)
            idxTipX = readX(buf, OFF_INDEX_TIP); idxTipY = readY(buf, OFF_INDEX_TIP); idxTipZ = readZ(buf, OFF_INDEX_TIP)
            midTipX = readX(buf, OFF_MIDDLE_TIP); midTipY = readY(buf, OFF_MIDDLE_TIP); midTipZ = readZ(buf, OFF_MIDDLE_TIP)
            ringTipX = readX(buf, OFF_RING_TIP); ringTipY = readY(buf, OFF_RING_TIP); ringTipZ = readZ(buf, OFF_RING_TIP)
        } catch (_: RuntimeException) {
            middleConsecutiveFrames = 0
            ringConsecutiveFrames = 0
            return GestureAction.NONE
        }

        if (!wristX.isFinite() || !wristY.isFinite() || !wristZ.isFinite() ||
            !thumbX.isFinite() || !thumbY.isFinite() || !thumbZ.isFinite() ||
            !idxMetaX.isFinite() || !idxMetaY.isFinite() || !idxMetaZ.isFinite() ||
            !idxProxX.isFinite() || !idxProxY.isFinite() || !idxProxZ.isFinite() ||
            !idxInterX.isFinite() || !idxInterY.isFinite() || !idxInterZ.isFinite() ||
            !idxDistX.isFinite() || !idxDistY.isFinite() || !idxDistZ.isFinite() ||
            !idxTipX.isFinite() || !idxTipY.isFinite() || !idxTipZ.isFinite() ||
            !midTipX.isFinite() || !midTipY.isFinite() || !midTipZ.isFinite() ||
            !ringTipX.isFinite() || !ringTipY.isFinite() || !ringTipZ.isFinite()
        ) {
            middleConsecutiveFrames = 0
            ringConsecutiveFrames = 0
            return GestureAction.NONE
        }

        val indexBoneLen =
            dist(idxProxX, idxProxY, idxProxZ, idxInterX, idxInterY, idxInterZ) +
                dist(idxInterX, idxInterY, idxInterZ, idxDistX, idxDistY, idxDistZ) +
                dist(idxDistX, idxDistY, idxDistZ, idxTipX, idxTipY, idxTipZ)
        if (indexBoneLen !in MIN_INDEX_BONE_LEN_M..MAX_INDEX_BONE_LEN_M) {
            middleConsecutiveFrames = 0
            ringConsecutiveFrames = 0
            return GestureAction.NONE
        }

        val middleThumbDist = dist(midTipX, midTipY, midTipZ, thumbX, thumbY, thumbZ)
        val ringThumbDist = dist(ringTipX, ringTipY, ringTipZ, thumbX, thumbY, thumbZ)
        val indexThumbDist = dist(idxTipX, idxTipY, idxTipZ, thumbX, thumbY, thumbZ)

        if (middleThumbDist >= OPEN_RELEASE_DIST_M) {
            hasSeenMiddleOpen = true
            middleLatched = false
            middleConsecutiveFrames = 0
        }
        if (ringThumbDist >= OPEN_RELEASE_DIST_M) {
            hasSeenRingOpen = true
            ringLatched = false
            ringConsecutiveFrames = 0
        }

        val indexSpan = dist(idxProxX, idxProxY, idxProxZ, idxTipX, idxTipY, idxTipZ)
        val straightRatio = indexSpan / indexBoneLen

        val metaVx = idxProxX - idxMetaX
        val metaVy = idxProxY - idxMetaY
        val metaVz = idxProxZ - idxMetaZ
        val fingerVx = idxTipX - idxProxX
        val fingerVy = idxTipY - idxProxY
        val fingerVz = idxTipZ - idxProxZ
        val metaLen = vecLen(metaVx, metaVy, metaVz)
        val fingerLen = vecLen(fingerVx, fingerVy, fingerVz)
        val cosMcp = if (metaLen > 1e-5f && fingerLen > 1e-5f) {
            (metaVx * fingerVx + metaVy * fingerVy + metaVz * fingerVz) / (metaLen * fingerLen)
        } else {
            -1f
        }

        val idxWristDist = dist(idxTipX, idxTipY, idxTipZ, wristX, wristY, wristZ)
        val midWristDist = dist(midTipX, midTipY, midTipZ, wristX, wristY, wristZ)
        val minIndexThumbSep = maxOf(MIN_INDEX_THUMB_SEP_M, 0.52f * indexBoneLen)

        val indexExtendedOk =
            straightRatio >= MIN_INDEX_STRAIGHT_RATIO &&
                cosMcp >= MIN_MCP_ALIGNMENT_COS &&
                idxWristDist >= midWristDist + MIN_INDEX_REACH_ADVANTAGE_M &&
                indexThumbDist >= minIndexThumbSep

        // 1. Index extended + middle pinch -> right click
        if (!middleLatched && hasSeenMiddleOpen && indexExtendedOk && middleThumbDist <= PINCH_CLOSE_DIST_M) {
            middleConsecutiveFrames++
            if (middleConsecutiveFrames >= REQUIRED_CONSECUTIVE_FRAMES &&
                (nowUptimeMs - lastMiddleFireUptimeMs) >= FIRE_COOLDOWN_MS
            ) {
                middleLatched = true
                middleConsecutiveFrames = 0
                lastMiddleFireUptimeMs = nowUptimeMs
                return GestureAction.MIDDLE_PINCH_RIGHT_CLICK
            }
        } else {
            middleConsecutiveFrames = 0
        }

        // 2. Index extended + ring pinch (middle open) -> toggle native Soft KB
        val ringIndexOk =
            straightRatio >= MIN_INDEX_STRAIGHT_RATIO &&
                cosMcp >= MIN_MCP_ALIGNMENT_COS &&
                indexThumbDist >= minIndexThumbSep &&
                middleThumbDist >= OPEN_RELEASE_DIST_M
        if (!ringLatched && hasSeenRingOpen && ringIndexOk && ringThumbDist <= PINCH_CLOSE_DIST_M) {
            ringConsecutiveFrames++
            if (ringConsecutiveFrames >= REQUIRED_CONSECUTIVE_FRAMES &&
                (nowUptimeMs - lastRingFireUptimeMs) >= RING_FIRE_COOLDOWN_MS
            ) {
                ringLatched = true
                ringConsecutiveFrames = 0
                lastRingFireUptimeMs = nowUptimeMs
                return GestureAction.RING_PINCH_SOFT_KB
            }
        } else {
            ringConsecutiveFrames = 0
        }

        return GestureAction.NONE
    }

    private companion object {
        const val FLOATS_PER_POSE = 7
        const val POS_X_OFFSET = 4
        const val POS_Y_OFFSET = 5
        const val POS_Z_OFFSET = 6

        val OFF_WRIST = HandJointType.WRIST.ordinal * FLOATS_PER_POSE
        val OFF_THUMB_TIP = HandJointType.THUMB_TIP.ordinal * FLOATS_PER_POSE
        val OFF_INDEX_METACARPAL = HandJointType.INDEX_METACARPAL.ordinal * FLOATS_PER_POSE
        val OFF_INDEX_PROXIMAL = HandJointType.INDEX_PROXIMAL.ordinal * FLOATS_PER_POSE
        val OFF_INDEX_INTERMEDIATE = HandJointType.INDEX_INTERMEDIATE.ordinal * FLOATS_PER_POSE
        val OFF_INDEX_DISTAL = HandJointType.INDEX_DISTAL.ordinal * FLOATS_PER_POSE
        val OFF_INDEX_TIP = HandJointType.INDEX_TIP.ordinal * FLOATS_PER_POSE
        val OFF_MIDDLE_TIP = HandJointType.MIDDLE_TIP.ordinal * FLOATS_PER_POSE
        val OFF_RING_TIP = HandJointType.RING_TIP.ordinal * FLOATS_PER_POSE

        val MIN_BUFFER_FLOATS = (HandJointType.RING_TIP.ordinal + 1) * FLOATS_PER_POSE

        const val MIN_INDEX_BONE_LEN_M = 0.040f
        const val MAX_INDEX_BONE_LEN_M = 0.140f
        const val OPEN_RELEASE_DIST_M = 0.033f
        const val PINCH_CLOSE_DIST_M = 0.022f
        const val MIN_INDEX_STRAIGHT_RATIO = 0.88f
        const val MIN_MCP_ALIGNMENT_COS = 0.68f
        const val MIN_INDEX_REACH_ADVANTAGE_M = 0.014f
        const val MIN_INDEX_THUMB_SEP_M = 0.040f
        const val REQUIRED_CONSECUTIVE_FRAMES = 2
        const val FIRE_COOLDOWN_MS = 280L
        const val RING_FIRE_COOLDOWN_MS = 450L
        const val TRACKING_LOSS_RESET_MS = 180L

        fun readX(buf: FloatBuffer, base: Int): Float = buf.get(base + POS_X_OFFSET)
        fun readY(buf: FloatBuffer, base: Int): Float = buf.get(base + POS_Y_OFFSET)
        fun readZ(buf: FloatBuffer, base: Int): Float = buf.get(base + POS_Z_OFFSET)

        fun vecLen(x: Float, y: Float, z: Float): Float = sqrt(x * x + y * y + z * z)

        fun dist(ax: Float, ay: Float, az: Float, bx: Float, by: Float, bz: Float): Float {
            val dx = ax - bx
            val dy = ay - by
            val dz = az - bz
            return sqrt(dx * dx + dy * dy + dz * dz)
        }
    }
}
