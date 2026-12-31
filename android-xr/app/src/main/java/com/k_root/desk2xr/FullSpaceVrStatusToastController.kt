package com.k_root.desk2xr

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.os.SystemClock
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

/**
 * Lightweight, non-interactive spatial HUD pill toast shown briefly in front of the user's gaze
 * (e.g. "Dance Lock Mode: ON" / "Dance Lock Mode: OFF") and auto-hidden after fade-out.
 * Never steals input focus and never attaches an InteractableComponent so hand rays pass straight through.
 */
internal class FullSpaceVrStatusToastController(
    private val context: Context,
) {
    private val view = StatusToastView(context)
    private var entity: PanelEntity? = null
    private var visible = false
    private var activeText: String = ""
    private var activeAccentOn: Boolean = false
    private var startMs: Long = 0L
    private var durationMs: Long = DEFAULT_DURATION_MS
    private var lastPosePos: Vector3? = null
    private var lastPoseRot: Quaternion? = null

    fun show(
        text: String,
        accentOn: Boolean,
        durationMs: Long = DEFAULT_DURATION_MS,
        nowMs: Long = SystemClock.uptimeMillis(),
    ) {
        activeText = text
        activeAccentOn = accentOn
        this.startMs = nowMs
        this.durationMs = durationMs.coerceAtLeast(300L)
        view.updateState(text, accentOn, computeToastAlpha(0L, this.durationMs))
    }

    fun isActive(nowMs: Long = SystemClock.uptimeMillis()): Boolean =
        startMs != 0L && (nowMs - startMs) in 0L until durationMs

    /**
     * Updates pose and fade alpha. Returns true while still active, false once faded out and hidden.
     */
    fun update(
        session: Session,
        headPoseAct: Pose?,
        nowMs: Long = SystemClock.uptimeMillis(),
    ): Boolean {
        if (startMs == 0L) {
            hide()
            return false
        }
        val elapsed = nowMs - startMs
        if (elapsed >= durationMs) {
            hide()
            return false
        }
        val alpha = computeToastAlpha(elapsed, durationMs)
        val actRealScale = runCatching {
            @Suppress("DEPRECATION")
            session.scene.activitySpace.getScale(Space.REAL_WORLD)
        }.getOrDefault(1f).takeIf { it.isFinite() && it in 0.15f..3.0f } ?: 1f

        val targetPose = headPoseAct?.let { computeTargetPose(it, actRealScale) }
        val initPose = targetPose ?: lastPosePos?.let { p ->
            lastPoseRot?.let { r -> Pose(p, r) }
        } ?: Pose.Identity
        val ent = ensureEntity(session, initPose) ?: return true

        view.updateState(activeText, activeAccentOn, alpha)
        runCatching {
            ent.size = FloatSize2d(PANEL_REAL_W_M / actRealScale, PANEL_REAL_H_M / actRealScale)
        }
        if (targetPose != null) {
            val prevPos = lastPosePos
            val prevRot = lastPoseRot
            val finalPose = if (visible && prevPos != null && prevRot != null) {
                Pose(
                    FullSpaceGeometry.lerpVec(prevPos, targetPose.translation, POSE_SMOOTH_ALPHA),
                    FullSpaceGeometry.slerpQuat(prevRot, targetPose.rotation, POSE_SMOOTH_ALPHA),
                )
            } else {
                targetPose
            }
            lastPosePos = finalPose.translation
            lastPoseRot = finalPose.rotation
            runCatching { ent.setPose(finalPose, Space.ACTIVITY) }
        }
        if (!visible) {
            runCatching { ent.setEnabled(true) }
            visible = true
        }
        return true
    }

    fun hide() {
        startMs = 0L
        lastPosePos = null
        lastPoseRot = null
        if (visible || entity != null) {
            visible = false
            runCatching { entity?.setEnabled(false) }
        }
    }

    fun dispose() {
        startMs = 0L
        visible = false
        lastPosePos = null
        lastPoseRot = null
        val ent = entity
        entity = null
        if (ent != null) {
            runCatching {
                ent.setEnabled(false)
                ent.parent = null
            }
            @Suppress("DEPRECATION")
            runCatching { ent.dispose() }
        }
    }

    private fun computeTargetPose(headPoseAct: Pose, actRealScale: Float): Pose {
        val fwd = headPoseAct.rotation * Vector3(0f, 0f, -1f)
        val up = headPoseAct.rotation * Vector3(0f, 1f, 0f)
        val dist = TOAST_DIST_M / actRealScale
        val drop = TOAST_DROP_M / actRealScale
        val pos = Vector3(
            headPoseAct.translation.x + fwd.x * dist - up.x * drop,
            headPoseAct.translation.y + fwd.y * dist - up.y * drop,
            headPoseAct.translation.z + fwd.z * dist - up.z * drop,
        )
        return Pose(pos, headPoseAct.rotation)
    }

    private fun ensureEntity(session: Session, initPose: Pose): PanelEntity? {
        entity?.let { return it }
        return try {
            val created = PanelEntity.create(
                session = session,
                view = view,
                pixelDimensions = IntSize2d(PANEL_PX_W, PANEL_PX_H),
                name = "desk2xr_vr_status_toast",
                pose = initPose,
                parent = session.scene.activitySpace,
            )
            created.cornerRadius = 0f
            runCatching { created.setScale(1f, Space.ACTIVITY) }
            runCatching { created.setEnabled(false) }
            entity = created
            created
        } catch (_: Throwable) {
            null
        }
    }

    private class StatusToastView(context: Context) : View(context) {
        private var label: String = ""
        private var accentOn: Boolean = false
        private var alphaFrac: Float = 0f

        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
        }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeWidth = 3.0f
        }
        private val dotPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
        }
        private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            textAlign = Paint.Align.CENTER
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
        }
        private val pillRect = RectF()

        init {
            setBackgroundColor(Color.TRANSPARENT)
            isClickable = false
            isFocusable = false
            isFocusableInTouchMode = false
        }

        fun updateState(text: String, accentOn: Boolean, alphaFrac: Float) {
            this.label = text
            this.accentOn = accentOn
            this.alphaFrac = alphaFrac.coerceIn(0f, 1f)
            invalidate()
        }

        override fun onDraw(canvas: Canvas) {
            if (label.isEmpty() || alphaFrac <= 0.004f) return
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 8f || h <= 8f) return

            val baseTextSize = 36f
            textPaint.textSize = baseTextSize
            val maxTextW = w - 132f
            val measured = textPaint.measureText(label)
            if (measured > maxTextW && measured > 0f) {
                textPaint.textSize = (baseTextSize * (maxTextW / measured)).coerceAtLeast(18f)
            }
            val finalTextW = textPaint.measureText(label)
            val pillW = (finalTextW + 104f).coerceIn(220f, w - 16f)
            val pillH = 78f
            val left = (w - pillW) * 0.5f
            val top = (h - pillH) * 0.5f
            val radius = pillH * 0.5f
            pillRect.set(left, top, left + pillW, top + pillH)

            val bgAlpha = (0xD8 * alphaFrac).toInt().coerceIn(0, 255)
            val borderAlpha = (0xE8 * alphaFrac).toInt().coerceIn(0, 255)
            val dotAlpha = (0xFF * alphaFrac).toInt().coerceIn(0, 255)
            val textAlpha = (0xFF * alphaFrac).toInt().coerceIn(0, 255)

            bgPaint.color = (bgAlpha shl 24) or 0x111827
            borderPaint.color = (borderAlpha shl 24) or (if (accentOn) 0x38BDF8 else 0x94A3B8)
            dotPaint.color = (dotAlpha shl 24) or (if (accentOn) 0x38BDF8 else 0x64748B)
            textPaint.color = (textAlpha shl 24) or 0xF8FAFC

            canvas.drawRoundRect(pillRect, radius, radius, bgPaint)
            canvas.drawRoundRect(pillRect, radius, radius, borderPaint)

            val dotR = 9f
            val dotCx = left + 34f
            val dotCy = top + pillH * 0.5f
            canvas.drawCircle(dotCx, dotCy, dotR, dotPaint)

            val fm = textPaint.fontMetrics
            val textBaseline = dotCy - (fm.ascent + fm.descent) * 0.5f
            canvas.drawText(label, left + pillW * 0.5f + 12f, textBaseline, textPaint)
        }
    }

    companion object {
        internal const val DEFAULT_DURATION_MS = 1400L
        private const val FADE_IN_MS = 120L
        private const val FADE_OUT_MS = 260L
        private const val PANEL_PX_W = 640
        private const val PANEL_PX_H = 128
        private const val PANEL_REAL_W_M = 0.42f
        private const val PANEL_REAL_H_M = 0.084f
        private const val TOAST_DIST_M = 1.20f
        private const val TOAST_DROP_M = 0.14f
        private const val POSE_SMOOTH_ALPHA = 0.18f

        internal fun computeToastAlpha(elapsedMs: Long, durationMs: Long): Float {
            if (durationMs <= 0L || elapsedMs < 0L || elapsedMs >= durationMs) return 0f
            val fadeIn = (elapsedMs.toFloat() / FADE_IN_MS.toFloat()).coerceIn(0f, 1f)
            val remaining = durationMs - elapsedMs
            val fadeOut = (remaining.toFloat() / FADE_OUT_MS.toFloat()).coerceIn(0f, 1f)
            return minOf(fadeIn, fadeOut)
        }
    }
}
