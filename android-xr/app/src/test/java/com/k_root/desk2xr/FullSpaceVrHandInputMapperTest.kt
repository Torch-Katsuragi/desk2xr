package com.k_root.desk2xr

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class FullSpaceVrHandInputMapperTest {
    @Test
    fun prePinchThresholds_stayStrictWhenLowerThreeCurledForGrip() {
        val gripPosture = FullSpaceVrHandInputMapper.computePrePinchThresholds(
            idxCurlDeg = 20f,
            avgLower3CurlDeg = 120f,
        )
        assertEquals(0f, gripPosture.postureEase, 1e-4f)
        assertEquals(0.034f, gripPosture.startM, 1e-4f)
    }

    @Test
    fun prePinchThresholds_stillLoosenForOkSignPointing() {
        val okSign = FullSpaceVrHandInputMapper.computePrePinchThresholds(
            idxCurlDeg = 70f,
            avgLower3CurlDeg = 8f,
        )
        assertTrue("Expected loosened OK-sign postureEase > 0.5, got ${okSign.postureEase}", okSign.postureEase > 0.5f)
        assertTrue("Expected loosened startM > 0.055m, got ${okSign.startM}", okSign.startM > 0.055f)
    }

    @Test
    fun evaluateGripHysteresis_engagesHoldsReleasesAndRejectsSingleFinger() {
        // Engage requires all 3 lower fingers curled >= per-finger minimums and avg >= 86 deg
        assertTrue(FullSpaceVrHandInputMapper.evaluateGripHysteresis(false, 95f, 95f, 90f))
        assertFalse(FullSpaceVrHandInputMapper.evaluateGripHysteresis(false, 80f, 80f, 80f))
        // Pinky-only curl (e.g. menu pinch) must NOT engage grip
        assertFalse(FullSpaceVrHandInputMapper.evaluateGripHysteresis(false, 25f, 40f, 150f))
        // Ring-only curl (e.g. mic/jump pinch) must NOT engage grip
        assertFalse(FullSpaceVrHandInputMapper.evaluateGripHysteresis(false, 25f, 150f, 60f))
        // Once held, hysteresis keeps grip until avg drops below 64 deg
        assertTrue(FullSpaceVrHandInputMapper.evaluateGripHysteresis(true, 70f, 70f, 65f))
        assertFalse(FullSpaceVrHandInputMapper.evaluateGripHysteresis(true, 55f, 55f, 50f))
        // Peace sign (middle straight) and rock-on (pinky straight) must NOT engage or leak analog grip
        assertFalse(FullSpaceVrHandInputMapper.evaluateGripHysteresis(false, 0f, 160f, 160f))
        assertEquals(0f, FullSpaceVrHandInputMapper.computeAnalogGripVal(false, 0f, 160f, 160f), 1e-4f)
        assertFalse(FullSpaceVrHandInputMapper.evaluateGripHysteresis(false, 160f, 160f, 0f))
        assertEquals(0f, FullSpaceVrHandInputMapper.computeAnalogGripVal(false, 160f, 160f, 0f), 1e-4f)
        // Releasing a single finger while held drops grip even if average remains high
        assertFalse(FullSpaceVrHandInputMapper.evaluateGripHysteresis(true, 10f, 150f, 150f))
        // Curled lower three fingers still produce analog grip value
        assertTrue(FullSpaceVrHandInputMapper.computeAnalogGripVal(false, 70f, 70f, 70f) > 0.5f)
        assertEquals(1.0f, FullSpaceVrHandInputMapper.computeAnalogGripVal(true, 0f, 0f, 0f), 1e-4f)
    }

    @Test
    fun evaluateGripHysteresis_fastThrowReleasesEarlyWithoutDroppingClenchedOrSlowHold() {
        // Fast swing opening from 110 deg peak to 74 deg avg releases immediately before EMA falls below 64 deg
        assertFalse(
            FullSpaceVrHandInputMapper.evaluateGripHysteresis(
                wasHeld = true,
                midCurlDeg = 92f,
                rngCurlDeg = 90f,
                pnkCurlDeg = 88f,
                rawMidCurlDeg = 74f,
                rawRngCurlDeg = 74f,
                rawPnkCurlDeg = 74f,
                handSpeedMps = 1.5f,
                peakHoldAvgCurlDeg = 110f,
            ),
        )
        // Clenched fist swung fast (rawAvg=110 deg at 3.0 m/s) stays held
        assertTrue(
            FullSpaceVrHandInputMapper.evaluateGripHysteresis(
                wasHeld = true,
                midCurlDeg = 110f,
                rngCurlDeg = 110f,
                pnkCurlDeg = 110f,
                rawMidCurlDeg = 110f,
                rawRngCurlDeg = 110f,
                rawPnkCurlDeg = 110f,
                handSpeedMps = 3.0f,
                peakHoldAvgCurlDeg = 110f,
            ),
        )
        // Slow hand (0.2 m/s) at 74 deg stays held under normal hysteresis
        assertTrue(
            FullSpaceVrHandInputMapper.evaluateGripHysteresis(
                wasHeld = true,
                midCurlDeg = 92f,
                rngCurlDeg = 90f,
                pnkCurlDeg = 88f,
                rawMidCurlDeg = 74f,
                rawRngCurlDeg = 74f,
                rawPnkCurlDeg = 74f,
                handSpeedMps = 0.2f,
                peakHoldAvgCurlDeg = 110f,
            ),
        )
    }

    @Test
    fun leftPinkyDanceLockTracker_shortPressEmitsQuickMenuPulseOnRelease() {
        val t = FullSpaceVrHandInputMapper.Companion.LeftPinkyDanceLockTracker()
        // 2-frame debounce starts hold at t=1016
        assertFalse(t.step(1000L, true, true, false, false, false, false).holding)
        val s1 = t.step(1016L, true, true, false, false, false, false)
        assertTrue(s1.holding)
        assertFalse(s1.quickMenuPulseActive)
        assertFalse(s1.danceLockToggled)
        // Still holding below 550ms -> no BTN_B, no toggle
        val s2 = t.step(1300L, true, true, false, false, false, false)
        assertTrue(s2.holding)
        assertFalse(s2.quickMenuPulseActive)
        assertFalse(s2.danceLockToggled)
        // Release clearly before 550ms -> fires Quick Menu pulse
        val s3 = t.step(1320L, false, false, true, false, false, false)
        assertFalse(s3.holding)
        assertTrue(s3.quickMenuPulseActive)
        assertFalse(s3.danceLockToggled)
        // Pulse remains active within 130ms then expires
        assertTrue(t.step(1400L, false, false, true, false, false, false).quickMenuPulseActive)
        assertFalse(t.step(1460L, false, false, true, false, false, false).quickMenuPulseActive)
    }

    @Test
    fun leftPinkyDanceLockTracker_longHoldTogglesOnceAndNeverSendsQuickMenu() {
        val t = FullSpaceVrHandInputMapper.Companion.LeftPinkyDanceLockTracker()
        t.step(2000L, true, true, false, false, false, false)
        t.step(2016L, true, true, false, false, false, false)
        // Occlusion gap <= 140ms preserves timer
        assertTrue(t.step(2100L, false, false, false, false, false, false).holding)
        assertTrue(t.step(2200L, true, true, false, false, false, false).holding)
        // Cross 550ms -> toggles once and latches
        val fire = t.step(2570L, true, true, false, false, false, false)
        assertTrue(fire.danceLockToggled)
        assertFalse(fire.quickMenuPulseActive)
        // Staying held does not re-fire
        assertFalse(t.step(2800L, true, true, false, false, false, false).danceLockToggled)
        // Releasing after toggle never emits Quick Menu BTN_B
        val rel = t.step(2850L, false, false, true, false, false, false)
        assertFalse(rel.holding)
        assertFalse(rel.quickMenuPulseActive)
        assertFalse(rel.danceLockToggled)
    }

    @Test
    fun leftPinkyDanceLockTracker_unlocksInDanceLockAndGenericProfileAndCancelsOnSuppress() {
        val t = FullSpaceVrHandInputMapper.Companion.LeftPinkyDanceLockTracker()
        // Dance Lock ON in Generic profile: long hold still unlocks, short release never emits BTN_B
        t.step(3000L, true, true, false, false, danceLockActive = true, effectiveGenericProfile = true)
        t.step(3016L, true, true, false, false, danceLockActive = true, effectiveGenericProfile = true)
        val shortRel = t.step(3200L, false, false, true, false, danceLockActive = true, effectiveGenericProfile = true)
        assertFalse(shortRel.quickMenuPulseActive)
        assertFalse(shortRel.danceLockToggled)

        t.step(4000L, true, true, false, false, danceLockActive = true, effectiveGenericProfile = true)
        t.step(4016L, true, true, false, false, danceLockActive = true, effectiveGenericProfile = true)
        val unlock = t.step(4600L, true, true, false, false, danceLockActive = true, effectiveGenericProfile = true)
        assertTrue(unlock.danceLockToggled)
        assertFalse(unlock.quickMenuPulseActive)

        // suppressAll cancels cleanly without firing Quick Menu or toggle
        val s = FullSpaceVrHandInputMapper.Companion.LeftPinkyDanceLockTracker()
        s.step(5000L, true, true, false, false, false, false)
        s.step(5016L, true, true, false, false, false, false)
        val sup = s.step(5200L, true, true, false, suppressAll = true, danceLockActive = false, effectiveGenericProfile = false)
        assertFalse(sup.holding)
        assertFalse(sup.quickMenuPulseActive)
        assertFalse(sup.danceLockToggled)
    }

    @Test
    fun genericProfile_leftRingIsImmediateAndRightPinkySkipsActionMenu() {
        assertTrue(FullSpaceVrHandInputMapper.shouldUseLeftRingHoldDelay(0, false))
        assertFalse(FullSpaceVrHandInputMapper.shouldUseLeftRingHoldDelay(0, true))
        assertFalse(FullSpaceVrHandInputMapper.shouldUseLeftRingHoldDelay(1, false))

        assertFalse(FullSpaceVrHandInputMapper.shouldUseDirectRingGesture(0, false))
        assertTrue(FullSpaceVrHandInputMapper.shouldUseDirectRingGesture(0, true))
        assertTrue(FullSpaceVrHandInputMapper.shouldUseDirectRingGesture(1, false))

        assertTrue(FullSpaceVrHandInputMapper.shouldArmRightActionMenu(1, false, 400L))
        assertFalse(FullSpaceVrHandInputMapper.shouldArmRightActionMenu(1, false, 200L))
        assertFalse(FullSpaceVrHandInputMapper.shouldArmRightActionMenu(1, true, 1000L))
        assertFalse(FullSpaceVrHandInputMapper.shouldArmRightActionMenu(0, false, 1000L))
    }

    @Test
    fun vrStatusToast_alphaFadesInHoldsFadesOutAndHides() {
        assertEquals(0f, FullSpaceVrStatusToastController.computeToastAlpha(-1L, 1400L), 1e-4f)
        val fadeIn = FullSpaceVrStatusToastController.computeToastAlpha(60L, 1400L)
        assertTrue("Expected 0 < fadeIn < 1, got $fadeIn", fadeIn > 0f && fadeIn < 1f)
        assertEquals(1f, FullSpaceVrStatusToastController.computeToastAlpha(500L, 1400L), 1e-4f)
        val fadeOut = FullSpaceVrStatusToastController.computeToastAlpha(1270L, 1400L)
        assertTrue("Expected 0 < fadeOut < 1, got $fadeOut", fadeOut > 0f && fadeOut < 1f)
        assertEquals(0f, FullSpaceVrStatusToastController.computeToastAlpha(1400L, 1400L), 1e-4f)
    }

    @Test
    fun computeWantsSystemPointerRay_preArmsAheadOfStartAndRejectsRelaxedGripFistAndReal1to1() {
        val startM = 0.055f
        val extraM = FullSpaceVrHandInputMapper.SURFACE_RAY_PREARM_EXTRA_M
        // Relaxed open hand beyond startM + extraM stays false
        assertFalse(
            FullSpaceVrHandInputMapper.computeWantsSystemPointerRay(
                handAimMode = MonitorControlPrefs.PCVR_HAND_AIM_PRE_PINCH,
                indexPrePinchDistM = startM + extraM + 0.005f,
                prePinchStartM = startM,
                isPinching = false,
                prePinchHoldActive = false,
                isClenchedFistOrThumb = false,
                blocked = false,
            ),
        )
        // OK-sign pre-arm inside startM + extraM triggers true ahead of actual pre-pinch blend
        assertTrue(
            FullSpaceVrHandInputMapper.computeWantsSystemPointerRay(
                handAimMode = MonitorControlPrefs.PCVR_HAND_AIM_PRE_PINCH,
                indexPrePinchDistM = startM + extraM - 0.005f,
                prePinchStartM = startM,
                isPinching = false,
                prePinchHoldActive = false,
                isClenchedFistOrThumb = false,
                blocked = false,
            ),
        )
        // Clenched fist / grip posture stays false unless already pinching or in hold window
        assertFalse(
            FullSpaceVrHandInputMapper.computeWantsSystemPointerRay(
                handAimMode = MonitorControlPrefs.PCVR_HAND_AIM_PRE_PINCH,
                indexPrePinchDistM = 0.020f,
                prePinchStartM = startM,
                isPinching = false,
                prePinchHoldActive = false,
                isClenchedFistOrThumb = true,
                blocked = false,
            ),
        )
        // REAL_1TO1 always false even when pinching
        assertFalse(
            FullSpaceVrHandInputMapper.computeWantsSystemPointerRay(
                handAimMode = MonitorControlPrefs.PCVR_HAND_AIM_REAL_1TO1,
                indexPrePinchDistM = 0.010f,
                prePinchStartM = startM,
                isPinching = true,
                prePinchHoldActive = true,
                isClenchedFistOrThumb = false,
                blocked = false,
            ),
        )
        // Blocked stays false even in PINCH_RAY mode
        assertFalse(
            FullSpaceVrHandInputMapper.computeWantsSystemPointerRay(
                handAimMode = MonitorControlPrefs.PCVR_HAND_AIM_PINCH_RAY,
                indexPrePinchDistM = 0.010f,
                prePinchStartM = startM,
                isPinching = true,
                prePinchHoldActive = true,
                isClenchedFistOrThumb = false,
                blocked = true,
            ),
        )
        // PINCH_RAY returns true when unblocked
        assertTrue(
            FullSpaceVrHandInputMapper.computeWantsSystemPointerRay(
                handAimMode = MonitorControlPrefs.PCVR_HAND_AIM_PINCH_RAY,
                indexPrePinchDistM = 0.150f,
                prePinchStartM = startM,
                isPinching = false,
                prePinchHoldActive = false,
                isClenchedFistOrThumb = true,
                blocked = false,
            ),
        )
    }
}
