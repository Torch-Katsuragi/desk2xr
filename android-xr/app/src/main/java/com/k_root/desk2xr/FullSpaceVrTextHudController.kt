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
 * Zero-collision, non-interactive gaze-following HUD for F2 VR text input when Surface's
 * shared PC keyboard (PcKeyboardBridge) is active. Never attaches InteractableComponent so
 * hand rays and pinches pass straight through to VRChat without ever losing IME focus.
 */
internal class FullSpaceVrTextHudController(
    context: Context,
) {
    private val view = TextHudView(context)
    private var entity: PanelEntity? = null
    private var visible = false
    private var isJa = false
    private var lastPosePos: Vector3? = null
    private var lastPoseRot: Quaternion? = null
    private var statusClearAtMs: Long = 0L

    fun show(isJa: Boolean) {
        this.isJa = isJa
        statusClearAtMs = 0L
        view.updateState(isJa = isJa, committed = "", cursor = 0, composing = "", statusBadge = "")
    }

    fun updateContent(
        committed: String,
        cursor: Int,
        composing: String,
        statusBadge: String? = null,
        nowMs: Long = SystemClock.uptimeMillis(),
    ) {
        val nextBadge = if (statusBadge != null) {
            statusClearAtMs = if (statusBadge.isNotEmpty()) nowMs + STATUS_FLASH_MS else 0L
            statusBadge
        } else {
            if (statusClearAtMs != 0L && nowMs >= statusClearAtMs) {
                statusClearAtMs = 0L
                ""
            } else {
                view.statusBadge
            }
        }
        view.updateState(isJa = isJa, committed = committed, cursor = cursor, composing = composing, statusBadge = nextBadge)
    }

    fun flashStatus(statusBadge: String, nowMs: Long = SystemClock.uptimeMillis()) {
        statusClearAtMs = if (statusBadge.isNotEmpty()) nowMs + STATUS_FLASH_MS else 0L
        view.updateStatusOnly(statusBadge)
    }

    fun isVisible(): Boolean = visible

    fun updatePose(
        session: Session,
        headPoseAct: Pose?,
        nowMs: Long = SystemClock.uptimeMillis(),
    ): Boolean {
        if (statusClearAtMs != 0L && nowMs >= statusClearAtMs) {
            statusClearAtMs = 0L
            view.updateStatusOnly("")
        }
        val actRealScale = runCatching {
            @Suppress("DEPRECATION")
            session.scene.activitySpace.getScale(Space.REAL_WORLD)
        }.getOrDefault(1f).takeIf { it.isFinite() && it in 0.15f..3.0f } ?: 1f

        val targetPose = headPoseAct?.let { computeTargetPose(it, actRealScale) }
        val initPose = targetPose ?: lastPosePos?.let { p ->
            lastPoseRot?.let { r -> Pose(p, r) }
        } ?: Pose.Identity
        val ent = ensureEntity(session, initPose) ?: return true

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
        statusClearAtMs = 0L
        lastPosePos = null
        lastPoseRot = null
        if (visible || entity != null) {
            visible = false
            runCatching { entity?.setEnabled(false) }
        }
    }

    fun dispose() {
        statusClearAtMs = 0L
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
        val dist = HUD_DIST_M / actRealScale
        val drop = HUD_DROP_M / actRealScale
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
                name = "desk2xr_vr_text_hud",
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

    private class TextHudView(context: Context) : View(context) {
        private var isJa: Boolean = false
        private var committed: String = ""
        private var cursor: Int = 0
        private var composing: String = ""
        var statusBadge: String = ""
            private set

        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeWidth = 2.5f
        }
        private val dotPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val labelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            textSize = 22f
        }
        private val hintPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            typeface = Typeface.create("sans-serif", Typeface.NORMAL)
            textSize = 19f
        }
        private val bodyPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            typeface = Typeface.create("sans-serif", Typeface.NORMAL)
            textSize = 32f
        }
        private val underlinePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeWidth = 3f
            color = Color.parseColor("#38BDF8")
        }
        private val caretPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeWidth = 3f
            color = Color.parseColor("#38BDF8")
        }
        private val cardRect = RectF()

        init {
            setBackgroundColor(Color.TRANSPARENT)
            isClickable = false
            isFocusable = false
            isFocusableInTouchMode = false
        }

        fun updateState(isJa: Boolean, committed: String, cursor: Int, composing: String, statusBadge: String) {
            this.isJa = isJa
            this.committed = committed
            this.cursor = cursor.coerceIn(0, committed.length)
            this.composing = composing
            this.statusBadge = statusBadge
            invalidate()
        }

        fun updateStatusOnly(statusBadge: String) {
            if (this.statusBadge == statusBadge) return
            this.statusBadge = statusBadge
            invalidate()
        }

        override fun onDraw(canvas: Canvas) {
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 16f || h <= 16f) return

            if (committed.isEmpty() && composing.isEmpty()) {
                drawIdlePill(canvas, w, h)
            } else {
                drawExpandedCard(canvas, w, h)
            }
        }

        private fun drawIdlePill(canvas: Canvas, w: Float, h: Float) {
            val title = if (isJa) "F2 入力中" else "F2 Type"
            val rightText = if (statusBadge.isNotEmpty()) {
                statusBadge
            } else if (isJa) {
                "⌫: VR削除 / Enter: 確定"
            } else {
                "⌫: del VR / Enter: VR Enter"
            }
            labelPaint.textSize = 23f
            hintPaint.textSize = 20f
            val titleW = labelPaint.measureText(title)
            val rightW = hintPaint.measureText(rightText)
            val pillW = (titleW + rightW + 96f).coerceIn(320f, w - 24f)
            val pillH = 62f
            val left = (w - pillW) * 0.5f
            val top = h - pillH - 12f
            cardRect.set(left, top, left + pillW, top + pillH)

            bgPaint.color = Color.parseColor("#C80E131D")
            borderPaint.color = Color.parseColor("#8838BDF8")
            dotPaint.color = Color.parseColor("#38BDF8")
            labelPaint.color = Color.parseColor("#F8FAFC")
            hintPaint.color = if (statusBadge.isNotEmpty()) {
                Color.parseColor("#38BDF8")
            } else {
                Color.parseColor("#94A3B8")
            }

            canvas.drawRoundRect(cardRect, pillH * 0.5f, pillH * 0.5f, bgPaint)
            canvas.drawRoundRect(cardRect, pillH * 0.5f, pillH * 0.5f, borderPaint)

            val cy = top + pillH * 0.5f
            canvas.drawCircle(left + 28f, cy, 7f, dotPaint)

            val lfm = labelPaint.fontMetrics
            canvas.drawText(title, left + 46f, cy - (lfm.ascent + lfm.descent) * 0.5f, labelPaint)

            val hfm = hintPaint.fontMetrics
            canvas.drawText(rightText, left + 46f + titleW + 22f, cy - (hfm.ascent + hfm.descent) * 0.5f, hintPaint)
        }

        private fun drawExpandedCard(canvas: Canvas, w: Float, h: Float) {
            val padX = 24f
            val left = 12f
            val right = w - 12f
            val top = 12f
            val bottom = h - 12f
            cardRect.set(left, top, right, bottom)

            bgPaint.color = Color.parseColor("#E20E131D")
            borderPaint.color = Color.parseColor("#B038BDF8")
            dotPaint.color = Color.parseColor("#38BDF8")
            canvas.drawRoundRect(cardRect, 24f, 24f, bgPaint)
            canvas.drawRoundRect(cardRect, 24f, 24f, borderPaint)

            // Header row
            val headerY = top + 34f
            canvas.drawCircle(left + padX + 6f, headerY - 7f, 6.5f, dotPaint)
            labelPaint.textSize = 21f
            labelPaint.color = Color.parseColor("#E2E8F0")
            val headerTitle = if (isJa) "F2 入力" else "F2 Input"
            canvas.drawText(headerTitle, left + padX + 22f, headerY, labelPaint)

            val rightHint = if (statusBadge.isNotEmpty()) {
                statusBadge
            } else if (composing.isNotEmpty()) {
                if (isJa) "変換中..." else "Composing..."
            } else if (isJa) {
                "Enter で VR へ送信"
            } else {
                "Enter to send to VR"
            }
            hintPaint.textSize = 19f
            hintPaint.color = if (statusBadge.isNotEmpty() || composing.isNotEmpty()) {
                Color.parseColor("#38BDF8")
            } else {
                Color.parseColor("#94A3B8")
            }
            val rhW = hintPaint.measureText(rightHint)
            canvas.drawText(rightHint, right - padX - rhW, headerY, hintPaint)

            // Text line (clipped with horizontal scroll tracking the caret)
            val textLeft = left + padX
            val textRight = right - padX
            val availW = (textRight - textLeft).coerceAtLeast(100f)
            val singleCommitted = committed.replace('\n', '↵').replace('\r', ' ')
            val singleComposing = composing.replace('\n', '↵').replace('\r', ' ')
            val safeCursor = cursor.coerceIn(0, singleCommitted.length)
            val before = singleCommitted.substring(0, safeCursor)
            val after = singleCommitted.substring(safeCursor)

            bodyPaint.textSize = 32f
            val beforeW = bodyPaint.measureText(before)
            val compW = bodyPaint.measureText(singleComposing)
            val caretXUnscrolled = beforeW + compW
            val scrollX = (caretXUnscrolled - availW + 24f).coerceAtLeast(0f)

            val textTop = top + 52f
            val textBottom = bottom - 34f
            val bfm = bodyPaint.fontMetrics
            val baseline = (textTop + textBottom) * 0.5f - (bfm.ascent + bfm.descent) * 0.5f

            canvas.save()
            canvas.clipRect(textLeft - 2f, textTop, textRight + 2f, textBottom + 6f)
            var x = textLeft - scrollX
            if (before.isNotEmpty()) {
                bodyPaint.color = Color.parseColor("#F8FAFC")
                canvas.drawText(before, x, baseline, bodyPaint)
                x += beforeW
            }
            if (singleComposing.isNotEmpty()) {
                bodyPaint.color = Color.parseColor("#BAE6FD")
                canvas.drawText(singleComposing, x, baseline, bodyPaint)
                val ulY = baseline + 6f
                canvas.drawLine(x, ulY, x + compW, ulY, underlinePaint)
                x += compW
            }
            // Caret
            canvas.drawLine(x, baseline + bfm.ascent + 2f, x, baseline + bfm.descent - 2f, caretPaint)
            if (after.isNotEmpty()) {
                bodyPaint.color = Color.parseColor("#F8FAFC")
                canvas.drawText(after, x + 2f, baseline, bodyPaint)
            }
            canvas.restore()

            // Bottom subtle hint
            if (safeCursor == 0 && singleComposing.isEmpty()) {
                hintPaint.textSize = 18f
                hintPaint.color = Color.parseColor("#94A3B8")
                val bottomHint = if (isJa) "左端⌫: VR削除 / Esc: クリア" else "Start ⌫: del VR / Esc: clear"
                canvas.drawText(bottomHint, left + padX, bottom - 14f, hintPaint)
            }
        }
    }

    companion object {
        private const val PANEL_PX_W = 860
        private const val PANEL_PX_H = 190
        private const val PANEL_REAL_W_M = 0.62f
        private const val PANEL_REAL_H_M = 0.137f
        private const val HUD_DIST_M = 1.05f
        private const val HUD_DROP_M = 0.21f
        private const val POSE_SMOOTH_ALPHA = 0.16f
        private const val STATUS_FLASH_MS = 1600L
    }
}
