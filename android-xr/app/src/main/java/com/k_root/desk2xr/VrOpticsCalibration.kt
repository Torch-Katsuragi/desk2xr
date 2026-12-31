package com.k_root.desk2xr

import android.util.Log
import androidx.xr.arcore.RenderViewpoint
import androidx.xr.runtime.Session
import androidx.xr.runtime.math.Vector3
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan
import kotlin.math.atan2
import kotlin.math.sqrt
import kotlin.math.tan

internal data class VrDeviceOptics(
    val valid: Boolean = false,
    val tanHalfH: Float = 0.0f,
    val tanUp: Float = 0.0f,
    val tanDown: Float = 0.0f,
    val ipdMeters: Float = VrOpticsCalibration.DEFAULT_IPD_M,
    val overscanScale: Float = VrOpticsCalibration.ATW_OVERSCAN_SCALE,
    val horizontalFovDeg: Float = 0.0f,
    val verticalFovDeg: Float = 0.0f,
) {
    val isNarrowFov: Boolean
        get() = valid && verticalFovDeg < VrOpticsCalibration.NARROW_FOV_VERTICAL_THRESHOLD_DEG
}

internal data class VrViewportPlan(
    val renderOptics: VrDeviceOptics,
    val hudFitScale: Float,
    val maxYawPlayRad: Float,
    val maxPitchPlayRad: Float,
    val pushFrameActive: Boolean,
) {
    val maxYawPlayDeg: Float get() = maxYawPlayRad * (180.0 / PI).toFloat()
    val maxPitchPlayDeg: Float get() = maxPitchPlayRad * (180.0 / PI).toFloat()
}

internal object VrOpticsCalibration {
    private const val TAG = "Desk2XR-VrOptics"
    const val ATW_OVERSCAN_SCALE = 1.08f
    const val DIRECT_OVERSCAN_SCALE = 1.12f
    const val NARROW_FOV_VERTICAL_THRESHOLD_DEG = 55.0f
    const val PUSH_FRAME_MIN_H_DEG = 74.0f
    const val PUSH_FRAME_MIN_V_DEG = 56.0f
    const val PUSH_FRAME_ATW_H_DEG = 3.5f
    const val PUSH_FRAME_ATW_V_DEG = 3.2f
    const val FULL_HUD_WIDE_TARGET_V_DEG = 52.0f
    const val DEFAULT_IPD_M = 0.063f
    private const val DEFAULT_DIAGONAL_FOV_DEG = 70.0
    private const val DEFAULT_EYE_ASPECT = 1.6f
    private const val RAD_TO_DEG = (180.0 / PI).toFloat()
    private const val DEG_TO_RAD = (PI / 180.0).toFloat()

    fun fallbackDefault(): VrDeviceOptics = VrDeviceOptics(
        valid = false,
        overscanScale = ATW_OVERSCAN_SCALE,
        ipdMeters = DEFAULT_IPD_M,
    )

    fun readFromSession(session: Session): VrDeviceOptics? {
        return try {
            val leftVp = runCatching { RenderViewpoint.left(session) }.getOrNull() ?: return null
            val rightVp = runCatching { RenderViewpoint.right(session) }.getOrNull()
            val leftState = leftVp.state.value
            val rightState = rightVp?.state?.value
            val fov = leftState.fieldOfView

            val rawL = fov.angleLeft
            val rawR = fov.angleRight
            val rawU = fov.angleUp
            val rawD = fov.angleDown
            if (!rawL.isFinite() || !rawR.isFinite() || !rawU.isFinite() || !rawD.isFinite()) {
                return null
            }

            // Support both signed OpenXR convention (angleLeft < angleRight, angleDown < angleUp)
            // and unsigned positive-magnitude values safely.
            val totalHRad = if (rawL < 0f && rawR > 0f) {
                rawR - rawL
            } else {
                abs(rawL) + abs(rawR)
            }
            val upRad = abs(rawU)
            val downRad = abs(rawD)
            val totalVRad = if (rawD < 0f && rawU > 0f) {
                rawU - rawD
            } else {
                upRad + downRad
            }
            if (totalHRad < 0.25f || totalHRad > 2.8f || totalVRad < 0.20f || totalVRad > 2.8f) {
                return null
            }
            if (upRad < 0.05f || downRad < 0.05f) {
                return null
            }

            // Fold any physical optical pitch offset reported by RenderViewpoint.localPose.rotation
            // into vertical FOV tangents so tilted wave-guide optics align straight ahead.
            val leftFwd = leftState.localPose.rotation * Vector3(0f, 0f, -1f)
            val leftPitch = atan2(leftFwd.y, -leftFwd.z)
            val rawPitchRad = if (rightState != null) {
                val rightFwd = rightState.localPose.rotation * Vector3(0f, 0f, -1f)
                val rightPitch = atan2(rightFwd.y, -rightFwd.z)
                if (leftPitch.isFinite() && rightPitch.isFinite()) (leftPitch + rightPitch) * 0.5f else leftPitch
            } else {
                leftPitch
            }
            val eyePitchRad = if (rawPitchRad.isFinite()) rawPitchRad.coerceIn(-0.25f, 0.25f) else 0f

            val halfHRad = (totalHRad * 0.5f).coerceIn(0.15f, 1.02f)
            val effUpRad = (upRad + eyePitchRad).coerceIn(0.15f, 1.05f)
            val effDownRad = (downRad - eyePitchRad).coerceIn(0.15f, 1.05f)

            val tanHalfH = tan(halfHRad).coerceIn(0.15f, 1.60f)
            val tanUp = tan(effUpRad).coerceIn(0.15f, 1.60f)
            val tanDown = tan(effDownRad).coerceIn(0.15f, 1.60f)

            val ipdM = if (rightState != null) {
                val lp = leftState.localPose.translation
                val rp = rightState.localPose.translation
                val dx = rp.x - lp.x
                val dy = rp.y - lp.y
                val dz = rp.z - lp.z
                val d = sqrt(dx * dx + dy * dy + dz * dz)
                if (d.isFinite() && d in 0.045f..0.085f) d else DEFAULT_IPD_M
            } else {
                DEFAULT_IPD_M
            }

            val hDeg = (2f * atan(tanHalfH)) * RAD_TO_DEG
            val vDeg = (atan(tanUp) + atan(tanDown)) * RAD_TO_DEG
            val optics = VrDeviceOptics(
                valid = true,
                tanHalfH = tanHalfH,
                tanUp = tanUp,
                tanDown = tanDown,
                ipdMeters = ipdM,
                overscanScale = ATW_OVERSCAN_SCALE,
                horizontalFovDeg = hDeg,
                verticalFovDeg = vDeg,
            )
            Log.i(
                TAG,
                "Detected optics: ${"%.1f".format(hDeg)}x${"%.1f".format(vDeg)}deg " +
                    "eyePitch=${"%.2f".format(eyePitchRad * RAD_TO_DEG)}deg " +
                    "tanH=${"%.4f".format(tanHalfH)} tanU=${"%.4f".format(tanUp)} tanD=${"%.4f".format(tanDown)} " +
                    "ipd=${"%.1f".format(ipdM * 1000f)}mm narrow=${optics.isNarrowFov}",
            )
            optics
        } catch (t: Throwable) {
            Log.w(TAG, "RenderViewpoint unavailable: ${t.message}")
            null
        }
    }

    /**
     * Resolves the active viewport plan for the connected headset and user-selected mode:
     * - Wide-FOV HMDs (>= 55 deg vertical) always use Direct 1.00x with 1.08x ATW overscan.
     * - Push-Frame (default on narrow-FOV OST glasses): renders a larger Big Frame (>= 74x56 deg)
     *   at exact 1.00x true angular scale (zero fisheye, 1.000 VOR gain) with play margin so
     *   glancing/turning slightly brings head-locked PCVR UI cleanly into view.
     * - Direct 1.00x: zero distortion, zero play, 1.12x physical overscan (UI edges clip).
     * - Full HUD Fit: static wide-angle optical zoom (~1.48x on AURA) showing all HUD with fisheye.
     */
    fun resolveViewportPlan(rawOptics: VrDeviceOptics, fovFitMode: Int): VrViewportPlan {
        if (rawOptics.valid && !rawOptics.isNarrowFov) {
            return VrViewportPlan(
                renderOptics = rawOptics.copy(overscanScale = ATW_OVERSCAN_SCALE),
                hudFitScale = 1.00f,
                maxYawPlayRad = 0f,
                maxPitchPlayRad = 0f,
                pushFrameActive = false,
            )
        }
        if (!rawOptics.valid) {
            return when (fovFitMode) {
                MonitorControlPrefs.PCVR_FOV_FIT_WIDE_FISHEYE -> {
                    val devTanHalfV = tan(20.0f * DEG_TO_RAD).coerceAtLeast(0.15f)
                    val targetTan = tan(FULL_HUD_WIDE_TARGET_V_DEG * 0.5f * DEG_TO_RAD)
                    val fit = (targetTan / devTanHalfV).coerceIn(1.00f, 1.65f)
                    VrViewportPlan(
                        renderOptics = rawOptics.copy(overscanScale = ATW_OVERSCAN_SCALE),
                        hudFitScale = fit,
                        maxYawPlayRad = 0f,
                        maxPitchPlayRad = 0f,
                        pushFrameActive = false,
                    )
                }
                MonitorControlPrefs.PCVR_FOV_FIT_DIRECT_100 -> VrViewportPlan(
                    renderOptics = rawOptics.copy(overscanScale = DIRECT_OVERSCAN_SCALE),
                    hudFitScale = 1.00f,
                    maxYawPlayRad = 0f,
                    maxPitchPlayRad = 0f,
                    pushFrameActive = false,
                )
                else -> VrViewportPlan(
                    renderOptics = rawOptics.copy(overscanScale = ATW_OVERSCAN_SCALE),
                    hudFitScale = 1.00f,
                    maxYawPlayRad = 0f,
                    maxPitchPlayRad = 0f,
                    pushFrameActive = false,
                )
            }
        }
        return when (fovFitMode) {
            MonitorControlPrefs.PCVR_FOV_FIT_DIRECT_100 -> VrViewportPlan(
                renderOptics = rawOptics.copy(overscanScale = DIRECT_OVERSCAN_SCALE),
                hudFitScale = 1.00f,
                maxYawPlayRad = 0f,
                maxPitchPlayRad = 0f,
                pushFrameActive = false,
            )
            MonitorControlPrefs.PCVR_FOV_FIT_WIDE_FISHEYE -> {
                val devHalfVRad = Math.toRadians((rawOptics.verticalFovDeg * 0.5).toDouble()).toFloat()
                val devTanHalfV = tan(devHalfVRad).coerceAtLeast(0.15f)
                val targetTan = tan(FULL_HUD_WIDE_TARGET_V_DEG * 0.5f * DEG_TO_RAD)
                val fitScale = (targetTan / devTanHalfV).coerceIn(1.00f, 1.65f)
                VrViewportPlan(
                    renderOptics = rawOptics.copy(overscanScale = ATW_OVERSCAN_SCALE),
                    hudFitScale = fitScale,
                    maxYawPlayRad = 0f,
                    maxPitchPlayRad = 0f,
                    pushFrameActive = false,
                )
            }
            else -> {
                val devHalfH = atan(rawOptics.tanHalfH)
                val devUp = atan(rawOptics.tanUp)
                val devDown = atan(rawOptics.tanDown)
                val biasV = ((devUp - devDown) * 0.5f).coerceIn(-0.08f, 0.08f)
                val bigHalfH = maxOf(devHalfH * ATW_OVERSCAN_SCALE, PUSH_FRAME_MIN_H_DEG * 0.5f * DEG_TO_RAD)
                    .coerceAtMost(1.02f)
                val bigUp = maxOf(devUp * ATW_OVERSCAN_SCALE, PUSH_FRAME_MIN_V_DEG * 0.5f * DEG_TO_RAD + biasV)
                    .coerceAtMost(1.05f)
                val bigDown = maxOf(devDown * ATW_OVERSCAN_SCALE, PUSH_FRAME_MIN_V_DEG * 0.5f * DEG_TO_RAD - biasV)
                    .coerceAtMost(1.05f)
                val bigOptics = rawOptics.copy(
                    valid = true,
                    tanHalfH = tan(bigHalfH),
                    tanUp = tan(bigUp),
                    tanDown = tan(bigDown),
                    overscanScale = 1.00f,
                    horizontalFovDeg = (2f * bigHalfH) * RAD_TO_DEG,
                    verticalFovDeg = (bigUp + bigDown) * RAD_TO_DEG,
                )
                val maxYawPlay = (bigHalfH - devHalfH - PUSH_FRAME_ATW_H_DEG * DEG_TO_RAD)
                    .coerceIn(0f, 10.0f * DEG_TO_RAD)
                val maxPitchPlay = (minOf(bigUp - devUp, bigDown - devDown) - PUSH_FRAME_ATW_V_DEG * DEG_TO_RAD)
                    .coerceIn(0f, 12.0f * DEG_TO_RAD)
                VrViewportPlan(
                    renderOptics = bigOptics,
                    hudFitScale = 1.00f,
                    maxYawPlayRad = maxYawPlay,
                    maxPitchPlayRad = maxPitchPlay,
                    pushFrameActive = (maxYawPlay > 0.005f || maxPitchPlay > 0.005f),
                )
            }
        }
    }

    fun resolveEffectiveHudFitScale(optics: VrDeviceOptics, fovFitMode: Int): Float =
        resolveViewportPlan(optics, fovFitMode).hudFitScale

    /**
     * Returns (quadWidthM, quadHeightM, quadOffsetYM) at quadDistM matching the device's
     * physical visible FOV with the tight ATW overscan margin.
     */
    fun computeQuadMeters(optics: VrDeviceOptics, quadDistM: Float = 6.0f): Triple<Float, Float, Float> {
        val os = optics.overscanScale.coerceIn(1.00f, 1.25f)
        if (optics.valid &&
            optics.tanHalfH in 0.15f..1.65f &&
            optics.tanUp in 0.15f..1.65f &&
            optics.tanDown in 0.15f..1.65f
        ) {
            val halfW = quadDistM * optics.tanHalfH * os
            val topY = quadDistM * optics.tanUp * os
            val botY = -quadDistM * optics.tanDown * os
            val h = (topY - botY).coerceAtLeast(0.5f)
            val offY = (topY + botY) * 0.5f
            return Triple(halfW * 2f, h, offY)
        }
        val halfDiagRad = Math.toRadians(DEFAULT_DIAGONAL_FOV_DEG * 0.5)
        val tanHalfDiag = tan(halfDiagRad).toFloat() * os
        val denom = sqrt(DEFAULT_EYE_ASPECT * DEFAULT_EYE_ASPECT + 1f)
        val halfW = quadDistM * tanHalfDiag * (DEFAULT_EYE_ASPECT / denom)
        val halfH = quadDistM * tanHalfDiag * (1f / denom)
        return Triple(halfW * 2f, halfH * 2f, 0f)
    }
}
