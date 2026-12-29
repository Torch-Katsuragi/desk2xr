package com.k_root.desk2xr

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Shader
import android.view.View
import androidx.xr.runtime.Session
import androidx.xr.runtime.math.FloatSize2d
import androidx.xr.runtime.math.IntSize2d
import androidx.xr.runtime.math.Pose
import androidx.xr.runtime.math.Quaternion
import androidx.xr.runtime.math.Vector3
import androidx.xr.scenecore.PanelEntity
import androidx.xr.scenecore.Space
import androidx.xr.scenecore.scene
import kotlin.math.abs
import kotlin.math.asin
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin
import kotlin.math.sqrt
import kotlin.math.tanh

/**
 * Renders 1:1 physical-scale 3D stretched elastic-orb guides at the user's hands
 * while dragging virtual VR thumbsticks via middle-finger pinch.
 * - Left hand (side 0): horizontal XZ move/strafe disc (gently tilted up when raised near eye level)
 * - Right hand (side 1): vertical XY smooth-turn range rail (with optional vertical stick cross-tick)
 */
internal class FullSpaceVrStickGuideController(
    private val context: Context,
) {
    private class GuideSlot(
        val side: Int,
        val entityName: String,
        val view: StickGuideView,
        var entity: PanelEntity? = null,
        var visible: Boolean = false,
    )

    private val leftSlot = GuideSlot(0, "desk2xr_vr_stick_guide_L", StickGuideView(context))
    private val rightSlot = GuideSlot(1, "desk2xr_vr_stick_guide_R", StickGuideView(context))

    fun hasAnyVisible(): Boolean = leftSlot.visible || rightSlot.visible

    fun update(
        session: Session,
        headPosePerc: Pose?,
        leftState: FullSpaceVrHandInputMapper.StickGuideState?,
        rightState: FullSpaceVrHandInputMapper.StickGuideState?,
    ) {
        val actRealScale = runCatching {
            @Suppress("DEPRECATION")
            session.scene.activitySpace.getScale(Space.REAL_WORLD)
        }.getOrDefault(1f).takeIf { it.isFinite() && it in 0.15f..3.0f } ?: 1f
        val sizeUnits = PANEL_REAL_SIZE_M / actRealScale
        updateSlot(session, headPosePerc, leftSlot, leftState, sizeUnits)
        updateSlot(session, headPosePerc, rightSlot, rightState, sizeUnits)
    }

    fun hideAll() {
        hideSlot(leftSlot)
        hideSlot(rightSlot)
    }

    fun dispose() {
        disposeSlot(leftSlot)
        disposeSlot(rightSlot)
    }

    private fun updateSlot(
        session: Session,
        headPosePerc: Pose?,
        slot: GuideSlot,
        state: FullSpaceVrHandInputMapper.StickGuideState?,
        sizeUnits: Float,
    ) {
        if (state == null || !state.active) {
            hideSlot(slot)
            return
        }
        val actPose = computePanelActivityPose(session, state, headPosePerc) ?: run {
            hideSlot(slot)
            return
        }
        val ent = ensureEntity(session, slot, actPose) ?: return
        slot.view.updateState(state)
        runCatching {
            ent.size = FloatSize2d(sizeUnits, sizeUnits)
            ent.setPose(actPose, Space.ACTIVITY)
        }
        if (!slot.visible) {
            runCatching { ent.setEnabled(true) }
            slot.visible = true
        }
    }

    private fun hideSlot(slot: GuideSlot) {
        if (!slot.visible) return
        slot.visible = false
        runCatching { slot.entity?.setEnabled(false) }
    }

    private fun disposeSlot(slot: GuideSlot) {
        slot.visible = false
        val ent = slot.entity
        slot.entity = null
        if (ent != null) {
            runCatching {
                ent.setEnabled(false)
                ent.parent = null
            }
            @Suppress("DEPRECATION")
            runCatching { ent.dispose() }
        }
    }

    private fun ensureEntity(
        session: Session,
        slot: GuideSlot,
        initPose: Pose,
    ): PanelEntity? {
        slot.entity?.let { return it }
        return try {
            val created = PanelEntity.create(
                session = session,
                view = slot.view,
                pixelDimensions = IntSize2d(PANEL_PX, PANEL_PX),
                name = slot.entityName,
                pose = initPose,
                parent = session.scene.activitySpace,
            )
            created.cornerRadius = 0f
            runCatching { created.setScale(1f, Space.ACTIVITY) }
            runCatching { created.setEnabled(false) }
            slot.entity = created
            created
        } catch (_: Throwable) {
            null
        }
    }

    private fun computePanelActivityPose(
        session: Session,
        state: FullSpaceVrHandInputMapper.StickGuideState,
        headPosePerc: Pose?,
    ): Pose? {
        val right = FullSpaceGeometry.normalizeVec(state.anchorRight) ?: Vector3(1f, 0f, 0f)
        val fwd = FullSpaceGeometry.normalizeVec(state.anchorFwd) ?: Vector3(0f, 0f, -1f)
        val up = Vector3(0f, 1f, 0f)

        val xAxis: Vector3
        val yAxis: Vector3
        val zAxis: Vector3
        if (state.side == 0) {
            xAxis = right
            val toHead = headPosePerc?.let { FullSpaceGeometry.normalizeVec(it.translation - state.anchorPercPos) }
            val tiltRad = if (toHead != null) {
                val elevRad = asin(toHead.y.coerceIn(-1f, 1f))
                if (elevRad < MIN_VIEW_ELEV_RAD) {
                    (MIN_VIEW_ELEV_RAD - elevRad).coerceIn(0f, MAX_TILT_RAD)
                } else {
                    0f
                }
            } else {
                0f
            }
            if (tiltRad > 0.001f) {
                val c = cos(tiltRad)
                val s = sin(tiltRad)
                yAxis = FullSpaceGeometry.normalizeVec(Vector3(fwd.x * c + up.x * s, fwd.y * c + up.y * s, fwd.z * c + up.z * s)) ?: fwd
                zAxis = FullSpaceGeometry.normalizeVec(Vector3(-fwd.x * s + up.x * c, -fwd.y * s + up.y * c, -fwd.z * s + up.z * c)) ?: up
            } else {
                yAxis = fwd
                zAxis = up
            }
        } else {
            xAxis = right
            yAxis = up
            zAxis = Vector3(-fwd.x, -fwd.y, -fwd.z)
        }

        val rot = quatFromBasis(xAxis, yAxis, zAxis)
        return try {
            session.scene.perceptionSpace
                .getScenePoseFromPerceptionPose(Pose(state.anchorPercPos, rot))
                .transformPoseTo(Pose.Identity, session.scene.activitySpace)
        } catch (_: Throwable) {
            null
        }
    }

    private fun quatFromBasis(x: Vector3, y: Vector3, z: Vector3): Quaternion {
        val m00 = x.x; val m01 = y.x; val m02 = z.x
        val m10 = x.y; val m11 = y.y; val m12 = z.y
        val m20 = x.z; val m21 = y.z; val m22 = z.z
        val trace = m00 + m11 + m22
        return when {
            trace > 0f -> {
                val s = sqrt(trace + 1f) * 2f
                Quaternion((m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25f * s)
            }
            m00 > m11 && m00 > m22 -> {
                val s = sqrt(1f + m00 - m11 - m22) * 2f
                Quaternion(0.25f * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s)
            }
            m11 > m22 -> {
                val s = sqrt(1f + m11 - m00 - m22) * 2f
                Quaternion((m01 + m10) / s, 0.25f * s, (m12 + m21) / s, (m02 - m20) / s)
            }
            else -> {
                val s = sqrt(1f + m22 - m00 - m11) * 2f
                Quaternion((m02 + m20) / s, (m12 + m21) / s, 0.25f * s, (m10 - m01) / s)
            }
        }
    }

    private class StickGuideView(context: Context) : View(context) {
        private var state: FullSpaceVrHandInputMapper.StickGuideState = FullSpaceVrHandInputMapper.StickGuideState.INACTIVE
        private var lastActive = false
        private var lastDx = 0f
        private var lastDy = 0f
        private var lastIntensity = 0f

        private val refStrokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeCap = Paint.Cap.ROUND
        }
        private val deadzonePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeWidth = 1.3f
            color = 0x4CE2E8F0
        }
        private val activeArcPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeCap = Paint.Cap.ROUND
        }
        private val haloPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeJoin = Paint.Join.ROUND
            strokeCap = Paint.Cap.ROUND
            color = 0x8C0B0C0E.toInt()
        }
        private val blobFillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
        }
        private val blobRimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeJoin = Paint.Join.ROUND
            strokeCap = Paint.Cap.ROUND
            strokeWidth = 1.8f
        }
        private val pinPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
            color = 0xB8FFFFFF.toInt()
        }
        private val corePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
        }
        private val chevronPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeCap = Paint.Cap.ROUND
            strokeJoin = Paint.Join.ROUND
            strokeWidth = 2.0f
            color = 0xF0FFFFFF.toInt()
        }
        private val peakRingPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeWidth = 1.6f
            color = 0xCC7DD3FC.toInt()
        }

        private val blobPath = Path()
        private val chevronPath = Path()
        private val ovalA = RectF()
        private val ovalK = RectF()
        private val outerOval = RectF()

        init {
            setBackgroundColor(Color.TRANSPARENT)
            isClickable = false
            isFocusable = false
        }

        fun updateState(next: FullSpaceVrHandInputMapper.StickGuideState) {
            state = next
            val changed = next.active != lastActive ||
                abs(next.rawDxM - lastDx) > 0.0004f ||
                abs(next.rawDyM - lastDy) > 0.0004f ||
                abs(next.intensity - lastIntensity) > 0.004f
            if (changed) {
                lastActive = next.active
                lastDx = next.rawDxM
                lastDy = next.rawDyM
                lastIntensity = next.intensity
                invalidate()
            }
        }

        override fun onDraw(canvas: Canvas) {
            val st = state
            if (!st.active) return
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 0f || h <= 0f) return
            val cx = w * 0.5f
            val cy = h * 0.5f
            val intensity = st.intensity.coerceIn(0f, 1f)

            val dispX: Float
            val dispY: Float
            val maxRefM: Float
            if (st.side == 0) {
                maxRefM = st.maxRadiusXM.coerceAtLeast(0.02f)
                val r = hypot(st.rawDxM, st.rawDyM)
                if (r > maxRefM && r > 1e-5f) {
                    val over = maxRefM + OVERSCROLL_M * tanh(((r - maxRefM) / OVERSCROLL_SCALE_M).toDouble()).toFloat()
                    dispX = (st.rawDxM / r) * over
                    dispY = (st.rawDyM / r) * over
                } else {
                    dispX = st.rawDxM
                    dispY = st.rawDyM
                }
            } else {
                val maxRx = st.maxRadiusXM.coerceAtLeast(0.02f)
                val maxRy = st.maxRadiusYM.coerceAtLeast(0.02f)
                maxRefM = maxRx
                dispX = clampWithOverscroll(st.rawDxM, maxRx)
                val effectiveDy = if (abs(st.outY) < 0.01f && abs(st.rawDxM) > st.deadzoneXM) {
                    st.rawDyM * 0.20f
                } else {
                    st.rawDyM
                }
                dispY = clampWithOverscroll(effectiveDy, maxRy)
            }

            val kx = cx + dispX * PX_PER_METER
            val ky = cy - dispY * PX_PER_METER
            val dxPx = kx - cx
            val dyPx = ky - cy
            val d = hypot(dxPx, dyPx)
            val ux = if (d >= 1e-3f) dxPx / d else 1f
            val uy = if (d >= 1e-3f) dyPx / d else 0f
            val maxRefPx = maxRefM * PX_PER_METER
            val deadPx = st.deadzoneXM * PX_PER_METER

            // Layer 1: Reference guides (outer circle/rail + deadzone ring)
            if (st.side == 0) {
                val ringAlpha = lerpF(0.24f, 0.43f, intensity)
                refStrokePaint.strokeWidth = 1.6f
                refStrokePaint.color = blendArgb(0x00E2E8F0, 0x00E0F2FE, intensity) or ((ringAlpha * 255f).toInt() shl 24)
                canvas.drawCircle(cx, cy, maxRefPx, refStrokePaint)

                // 4 cardinal ticks (6 px)
                val tIn = maxRefPx - 6f
                val tOut = maxRefPx
                canvas.drawLine(cx, cy - tOut, cx, cy - tIn, refStrokePaint)
                canvas.drawLine(cx, cy + tIn, cx, cy + tOut, refStrokePaint)
                canvas.drawLine(cx - tOut, cy, cx - tIn, cy, refStrokePaint)
                canvas.drawLine(cx + tIn, cy, cx + tOut, cy, refStrokePaint)

                if (intensity > 0.05f && d >= 2f) {
                    val dirDeg = Math.toDegrees(atan2(uy.toDouble(), ux.toDouble())).toFloat()
                    val sweep = lerpF(28f, 64f, intensity)
                    outerOval.set(cx - maxRefPx, cy - maxRefPx, cx + maxRefPx, cy + maxRefPx)
                    activeArcPaint.strokeWidth = 2.6f
                    activeArcPaint.color = withAlpha(0x38BDF8, lerpF(0.45f, 0.92f, intensity))
                    canvas.drawArc(outerOval, dirDeg - sweep * 0.5f, sweep, false, activeArcPaint)
                }
            } else {
                val maxRxPx = st.maxRadiusXM * PX_PER_METER
                refStrokePaint.strokeWidth = 2.0f
                refStrokePaint.color = withAlpha(0xE2E8F0, lerpF(0.26f, 0.44f, intensity))
                canvas.drawLine(cx - maxRxPx, cy, cx + maxRxPx, cy, refStrokePaint)
                canvas.drawLine(cx - maxRxPx, cy - 8f, cx - maxRxPx, cy + 8f, refStrokePaint)
                canvas.drawLine(cx + maxRxPx, cy - 8f, cx + maxRxPx, cy + 8f, refStrokePaint)

                if (abs(st.outX) > 0.02f) {
                    val railEndX = (cx + dispX * PX_PER_METER).coerceIn(cx - maxRxPx, cx + maxRxPx)
                    activeArcPaint.strokeWidth = 3.2f
                    activeArcPaint.color = withAlpha(0x38BDF8, lerpF(0.45f, 0.95f, abs(st.outX)))
                    canvas.drawLine(cx, cy, railEndX, cy, activeArcPaint)
                }
                if (abs(st.outY) > 0.02f) {
                    val maxRyPx = st.maxRadiusYM * PX_PER_METER
                    refStrokePaint.strokeWidth = 1.6f
                    refStrokePaint.color = withAlpha(0xE2E8F0, 0.28f)
                    canvas.drawLine(cx, cy - maxRyPx, cx, cy + maxRyPx, refStrokePaint)
                    canvas.drawLine(cx - 5f, cy - maxRyPx, cx + 5f, cy - maxRyPx, refStrokePaint)
                    canvas.drawLine(cx - 5f, cy + maxRyPx, cx + 5f, cy + maxRyPx, refStrokePaint)
                }
            }
            canvas.drawCircle(cx, cy, deadPx, deadzonePaint)

            // Layer 2: Stretched elastic orb / metaball teardrop
            val stretchFrac = (d / (maxRefPx * 0.75f)).coerceIn(0f, 1f)
            val rA = lerpF(14f, 9f, stretchFrac)
            val rK = lerpF(14f, 20f, intensity)

            val anchorColorRgb: Int
            val knobColorRgb: Int
            if (intensity <= 0.01f) {
                anchorColorRgb = 0xCBD5E1
                knobColorRgb = 0xF1F5F9
            } else {
                anchorColorRgb = blendRgb(0xCBD5E1, 0x38BDF8, intensity)
                knobColorRgb = blendRgb(0x38BDF8, 0xE0F2FE, intensity)
            }
            val anchorFill = withAlpha(anchorColorRgb, lerpF(0.32f, 0.42f, intensity))
            val knobFill = withAlpha(knobColorRgb, lerpF(0.46f, 0.84f, intensity))
            blobRimPaint.color = withAlpha(0xF8FAFC, lerpF(0.78f, 0.95f, intensity))

            if (d < 2f) {
                haloPaint.strokeWidth = 3.0f
                blobFillPaint.shader = null
                blobFillPaint.color = knobFill
                canvas.drawCircle(cx, cy, rK, haloPaint)
                canvas.drawCircle(cx, cy, rK, blobFillPaint)
                canvas.drawCircle(cx, cy, rK, blobRimPaint)
            } else {
                val nx = -uy
                val ny = ux
                val angleDeg = Math.toDegrees(atan2(uy.toDouble(), ux.toDouble())).toFloat()
                val neckPinch = (d / (rA + rK)).coerceIn(0f, 1f)
                val minR = minOf(rA, rK)
                val wMid = lerpF(minR, minR * 0.30f, neckPinch * (0.45f + 0.55f * stretchFrac))
                val mx = cx + dxPx * 0.45f
                val my = cy + dyPx * 0.45f

                val a1x = cx + nx * rA
                val a1y = cy + ny * rA
                val a2x = cx - nx * rA
                val a2y = cy - ny * rA
                val k1x = kx + nx * rK
                val k1y = ky + ny * rK
                val k2x = kx - nx * rK
                val k2y = ky - ny * rK

                ovalK.set(kx - rK, ky - rK, kx + rK, ky + rK)
                ovalA.set(cx - rA, cy - rA, cx + rA, cy + rA)

                blobPath.reset()
                blobPath.moveTo(a1x, a1y)
                blobPath.quadTo(mx + nx * wMid, my + ny * wMid, k1x, k1y)
                blobPath.arcTo(ovalK, angleDeg + 90f, -180f, false)
                blobPath.quadTo(mx - nx * wMid, my - ny * wMid, a2x, a2y)
                blobPath.arcTo(ovalA, angleDeg - 90f, -180f, false)
                blobPath.close()

                haloPaint.strokeWidth = 3.2f
                canvas.drawPath(blobPath, haloPaint)

                blobFillPaint.shader = LinearGradient(
                    cx, cy, kx, ky,
                    anchorFill, knobFill,
                    Shader.TileMode.CLAMP,
                )
                canvas.drawPath(blobPath, blobFillPaint)
                blobFillPaint.shader = null

                canvas.drawPath(blobPath, blobRimPaint)
            }

            // Layer 3: Anchor pin, pulled knob core, direction chevron, and max-speed ring
            canvas.drawCircle(cx, cy, 4.2f, pinPaint)
            corePaint.color = withAlpha(0xFFFFFF, lerpF(0.55f, 0.98f, intensity))
            canvas.drawCircle(kx, ky, rK * 0.44f, corePaint)

            if (intensity > 0.04f && d >= 4f) {
                val nx = -uy
                val ny = ux
                val tipX = kx + ux * (rK * 0.80f)
                val tipY = ky + uy * (rK * 0.80f)
                val backX = kx + ux * (rK * 0.44f)
                val backY = ky + uy * (rK * 0.44f)
                val wing = rK * 0.24f
                chevronPath.reset()
                chevronPath.moveTo(backX + nx * wing, backY + ny * wing)
                chevronPath.lineTo(tipX, tipY)
                chevronPath.lineTo(backX - nx * wing, backY - ny * wing)
                canvas.drawPath(chevronPath, chevronPaint)
            }

            if (intensity >= 0.96f) {
                canvas.drawCircle(kx, ky, rK + 4.5f, peakRingPaint)
            }
        }

        private fun clampWithOverscroll(v: Float, maxAbs: Float): Float {
            val av = abs(v)
            if (av <= maxAbs) return v
            val over = maxAbs + OVERSCROLL_M * tanh(((av - maxAbs) / OVERSCROLL_SCALE_M).toDouble()).toFloat()
            return if (v >= 0f) over else -over
        }

        private fun lerpF(a: Float, b: Float, t: Float): Float = a + (b - a) * t.coerceIn(0f, 1f)

        private fun blendRgb(c0: Int, c1: Int, t: Float): Int {
            val f = t.coerceIn(0f, 1f)
            val r = (((c0 shr 16) and 0xFF) + (((c1 shr 16) and 0xFF) - ((c0 shr 16) and 0xFF)) * f).toInt()
            val g = (((c0 shr 8) and 0xFF) + (((c1 shr 8) and 0xFF) - ((c0 shr 8) and 0xFF)) * f).toInt()
            val b = ((c0 and 0xFF) + ((c1 and 0xFF) - (c0 and 0xFF)) * f).toInt()
            return (r shl 16) or (g shl 8) or b
        }

        private fun blendArgb(c0: Int, c1: Int, t: Float): Int = blendRgb(c0, c1, t)

        private fun withAlpha(rgb: Int, alphaFrac: Float): Int {
            val a = (alphaFrac.coerceIn(0f, 1f) * 255f).toInt()
            return (a shl 24) or (rgb and 0x00FFFFFF)
        }
    }

    companion object {
        private const val PANEL_REAL_SIZE_M = 0.28f
        private const val PANEL_PX = 336
        private const val PX_PER_METER = PANEL_PX / PANEL_REAL_SIZE_M
        private const val MIN_VIEW_ELEV_RAD = 0.59341195f // 34 deg
        private const val MAX_TILT_RAD = 1.3613569f // 78 deg
        private const val OVERSCROLL_M = 0.012f
        private const val OVERSCROLL_SCALE_M = 0.030f
    }
}
