package com.k_root.desk2xr

import androidx.xr.runtime.math.Pose
import androidx.xr.runtime.math.Quaternion
import androidx.xr.runtime.math.Vector3
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.math.abs
import kotlin.math.acos
import kotlin.math.atan
import kotlin.math.cos
import kotlin.math.sin
import kotlin.math.tan

class FullSpaceVrAtwAndOpticsTest {
    private fun yawQuat(deg: Float): Quaternion {
        val half = Math.toRadians(deg.toDouble()).toFloat() * 0.5f
        return Quaternion(0f, sin(half), 0f, cos(half))
    }

    private fun angleDeg(a: Quaternion, b: Quaternion): Double {
        val dot = abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w).coerceIn(0f, 1f).toDouble()
        return Math.toDegrees(2.0 * acos(dot))
    }

    @Test
    fun resolvePerceptionPoseFromHistory_exactSeqHitReturnsExactPose() {
        val perc1 = Pose(Vector3(0f, 1.5f, 0f), yawQuat(10f))
        val vr1 = yawQuat(10f)
        val liveHead = Vector3(0.25f, 1.42f, -0.10f)
        val history = arrayOfNulls<FullSpaceVrPoseBridge.PoseHistorySample>(4)
        history[0] = FullSpaceVrPoseBridge.PoseHistorySample(
            poseSeq = 42,
            percPose = perc1,
            vrQuat = vr1,
            epoch = null,
        )

        val resolved = FullSpaceVrPoseBridge.resolvePerceptionPoseFromHistory(
            vrPos = Vector3(0f, 1.58f, 0f),
            vrQuat = vr1,
            targetSeq = 42,
            history = history,
            latestSentPercPose = Pose(Vector3.Zero, yawQuat(0f)),
            latestVrQuat = yawQuat(25f),
            liveHeadPos = liveHead,
        )

        assertNotNull(resolved)
        assertEquals(liveHead.x, resolved!!.translation.x, 1e-4f)
        assertEquals(liveHead.y, resolved.translation.y, 1e-4f)
        assertEquals(liveHead.z, resolved.translation.z, 1e-4f)
        assertTrue("Expected < 0.05 deg error, got ${angleDeg(perc1.rotation, resolved.rotation)}", angleDeg(perc1.rotation, resolved.rotation) < 0.05)
    }

    @Test
    fun resolvePerceptionPoseFromHistory_delayedLegacyFrameMatchesVrQuatAcrossFpsYaw() {
        // Physical head stayed at 0 deg while fpsYawRad turned +15 deg between sample 10 and sample 11.
        val liveHead = Vector3(0.1f, 1.55f, 0.2f)
        val physZero = Pose(Vector3.Zero, yawQuat(0f))
        val history = arrayOfNulls<FullSpaceVrPoseBridge.PoseHistorySample>(8)
        history[0] = FullSpaceVrPoseBridge.PoseHistorySample(
            poseSeq = 10,
            percPose = physZero,
            vrQuat = yawQuat(0f),
            epoch = null,
        )
        history[1] = FullSpaceVrPoseBridge.PoseHistorySample(
            poseSeq = 11,
            percPose = physZero,
            vrQuat = yawQuat(15f),
            epoch = null,
        )

        // Legacy/unwarped frame arrives tagged with seq 11 but actually rendered at 0 deg.
        val resolved = FullSpaceVrPoseBridge.resolvePerceptionPoseFromHistory(
            vrPos = Vector3(0f, 1.58f, 0f),
            vrQuat = yawQuat(0f),
            targetSeq = 11,
            history = history,
            latestSentPercPose = physZero,
            latestVrQuat = yawQuat(15f),
            liveHeadPos = liveHead,
        )

        assertNotNull(resolved)
        val err = angleDeg(yawQuat(0f), resolved!!.rotation)
        assertTrue("Expected < 0.1 deg physical lock error, got $err", err < 0.1)
    }

    @Test
    fun resolvePerceptionPoseFromHistory_rejectsNonFiniteInputs() {
        val history = arrayOfNulls<FullSpaceVrPoseBridge.PoseHistorySample>(2)
        val fallback = Pose(Vector3.Zero, Quaternion.Identity)
        assertNull(
            FullSpaceVrPoseBridge.resolvePerceptionPoseFromHistory(
                vrPos = Vector3(Float.NaN, 0f, 0f),
                vrQuat = Quaternion.Identity,
                targetSeq = 1,
                history = history,
                latestSentPercPose = fallback,
                latestVrQuat = Quaternion.Identity,
                liveHeadPos = Vector3.Zero,
            ),
        )
        assertNull(
            FullSpaceVrPoseBridge.resolvePerceptionPoseFromHistory(
                vrPos = Vector3(0f, Float.POSITIVE_INFINITY, 0f),
                vrQuat = Quaternion.Identity,
                targetSeq = 1,
                history = history,
                latestSentPercPose = fallback,
                latestVrQuat = Quaternion.Identity,
                liveHeadPos = Vector3.Zero,
            ),
        )
        assertNull(
            FullSpaceVrPoseBridge.resolvePerceptionPoseFromHistory(
                vrPos = Vector3.Zero,
                vrQuat = Quaternion(Float.NaN, 0f, 0f, 1f),
                targetSeq = 1,
                history = history,
                latestSentPercPose = fallback,
                latestVrQuat = Quaternion.Identity,
                liveHeadPos = Vector3.Zero,
            ),
        )
    }

    @Test
    fun resolveViewportPlan_pushFramePreservesWideAtwLeadingEdgeMarginOnAura() {
        val halfHRad = Math.toRadians(59.5 * 0.5)
        val halfVRad = Math.toRadians(36.5 * 0.5)
        val aura = VrDeviceOptics(
            valid = true,
            tanHalfH = tan(halfHRad).toFloat(),
            tanUp = tan(halfVRad).toFloat(),
            tanDown = tan(halfVRad).toFloat(),
            ipdMeters = 0.063f,
            overscanScale = VrOpticsCalibration.ATW_OVERSCAN_SCALE,
            horizontalFovDeg = 59.5f,
            verticalFovDeg = 36.5f,
        )
        val plan = VrOpticsCalibration.resolveViewportPlan(aura, MonitorControlPrefs.PCVR_FOV_FIT_PUSH_FRAME)
        assertTrue(plan.pushFrameActive)
        assertEquals(1.00f, plan.hudFitScale, 1e-4f)
        assertTrue("Expected yaw play >= 3.0 deg, got ${plan.maxYawPlayDeg}", plan.maxYawPlayDeg >= 3.0f)

        val marginH = (plan.renderOptics.horizontalFovDeg * 0.5f) - (59.5f * 0.5f) - plan.maxYawPlayDeg
        val bigHalfV = Math.toDegrees(atan(plan.renderOptics.tanUp.toDouble())).toFloat()
        val marginV = bigHalfV - (36.5f * 0.5f) - plan.maxPitchPlayDeg
        assertTrue("Expected horizontal ATW margin >= 5.45 deg, got $marginH", marginH >= 5.45f)
        assertTrue("Expected vertical ATW margin >= 4.45 deg, got $marginV", marginV >= 4.45f)
    }

    @Test
    fun shouldAttachSurfaceInteractable_onlyWhenPanelsVisibleOrPinchRayMode() {
        assertEquals(false, FullSpaceVrSurfaceController.shouldAttachSurfaceInteractable(false, MonitorControlPrefs.PCVR_HAND_AIM_PRE_PINCH, false))
        assertEquals(true, FullSpaceVrSurfaceController.shouldAttachSurfaceInteractable(false, MonitorControlPrefs.PCVR_HAND_AIM_PRE_PINCH, true))
        assertEquals(false, FullSpaceVrSurfaceController.shouldAttachSurfaceInteractable(false, MonitorControlPrefs.PCVR_HAND_AIM_REAL_1TO1, false))
        assertEquals(false, FullSpaceVrSurfaceController.shouldAttachSurfaceInteractable(false, MonitorControlPrefs.PCVR_HAND_AIM_REAL_1TO1, true))
        assertEquals(true, FullSpaceVrSurfaceController.shouldAttachSurfaceInteractable(false, MonitorControlPrefs.PCVR_HAND_AIM_PINCH_RAY, false))
        assertEquals(true, FullSpaceVrSurfaceController.shouldAttachSurfaceInteractable(false, MonitorControlPrefs.PCVR_HAND_AIM_PINCH_RAY, true))
        assertEquals(true, FullSpaceVrSurfaceController.shouldAttachSurfaceInteractable(true, MonitorControlPrefs.PCVR_HAND_AIM_PRE_PINCH, false))
        assertEquals(true, FullSpaceVrSurfaceController.shouldAttachSurfaceInteractable(true, MonitorControlPrefs.PCVR_HAND_AIM_REAL_1TO1, false))
        assertEquals(true, FullSpaceVrSurfaceController.shouldAttachSurfaceInteractable(true, MonitorControlPrefs.PCVR_HAND_AIM_PINCH_RAY, false))
    }

    @Test
    fun surfaceRayDemandTracker_engagesImmediatelyHoldsAcrossReleaseAndDropsOnSuppress() {
        val tracker = FullSpaceVrPoseBridge.Companion.SurfaceRayDemandTracker(releaseHoldMs = 2200L)
        assertEquals(false, tracker.active)
        assertEquals(false, tracker.step(1000L, rawDemand = false, immediateDrop = false))
        // Instant engage on first pre-pinch frame
        assertEquals(true, tracker.step(1000L, rawDemand = true, immediateDrop = false))
        assertEquals(true, tracker.active)
        // Re-trigger extends hold deadline
        assertEquals(false, tracker.step(2000L, rawDemand = true, immediateDrop = false))
        // Hold remains active up to deadline - 1ms
        assertEquals(false, tracker.step(4199L, rawDemand = false, immediateDrop = false))
        assertEquals(true, tracker.active)
        // Releases at deadline
        assertEquals(true, tracker.step(4200L, rawDemand = false, immediateDrop = false))
        assertEquals(false, tracker.active)
        // Immediate drop overrides hold
        assertEquals(true, tracker.step(5000L, rawDemand = true, immediateDrop = false))
        assertEquals(true, tracker.step(5100L, rawDemand = true, immediateDrop = true))
        assertEquals(false, tracker.active)
    }
}
