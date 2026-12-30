package com.k_root.desk2xr

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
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
import kotlin.math.roundToInt
import kotlin.math.sqrt

internal data class PalmHudDynamicState(
    val launcherVisibleInFront: Boolean,
    val speakerOn: Boolean,
    val micOn: Boolean,
    val monitorsStashed: Boolean,
    val followActive: Boolean,
    val controlCenterOpen: Boolean = false,
    val vrActive: Boolean = false,
)

/**
 * World-locked 1:1 physical customizable palm-gesture bar (1–7 slots) for Full Space OST displays.
 * - Center slot (k = 0) always sits at the exact horizontal center of the PanelEntity so asymmetric
 *   layouts keep exact 2.45cm physical hit alignment.
 * - Dynamically recreates the PanelEntity only when layout.maxWing (1/2/3) changes.
 */
internal class FullSpacePalmHudController(
    private val context: Context,
) {
    private val density = context.resources.displayMetrics.density.coerceAtLeast(1f)
    private fun dp(v: Float): Int = (v * density).roundToInt()

    private val hudView = PalmHudView(context)
    private var entity: PanelEntity? = null
    private var entityMaxWing = -1
    private var visible = false
    private var lockedBarPoseAct: Pose? = null
    private var flashUntilUptimeMs = 0L
    private var flashAction: PalmBarAction? = null
    private var lastPosePos: Vector3? = null
    private var lastPoseRot: Quaternion? = null

    fun notifyFired(action: PalmBarAction?, nowUptimeMs: Long) {
        if (action == null) return
        flashAction = action
        flashUntilUptimeMs = nowUptimeMs + FLASH_DURATION_MS
    }

    fun update(
        session: Session,
        detector: FullSpacePalmGestureDetector,
        headPosePerc: Pose?,
        layout: PalmBarLayout,
        dyn: PalmHudDynamicState,
        nowUptimeMs: Long,
    ) {
        val state = detector.state
        val isFlashing = nowUptimeMs < flashUntilUptimeMs && flashAction != null
        val showArmed = state == FullSpacePalmGestureDetector.PalmState.ARMED && detector.hasValidPinchMid && headPosePerc != null
        val showPinching = state == FullSpacePalmGestureDetector.PalmState.PINCHING && detector.hasLockedBar
        val showFlash = isFlashing && (lockedBarPoseAct != null || (detector.hasLockedBar && headPosePerc != null))
        if (!showArmed && !showPinching && !showFlash) {
            hide()
            return
        }

        val maxWing = layout.maxWing.coerceIn(1, PalmBarLayout.MAX_WING)
        val panelRealW = realWidthForMaxWing(maxWing)
        val panelDpW = (panelRealW * DP_PER_METER)

        val initPose = when {
            showPinching || showFlash -> lockedBarPoseAct ?: computeLockedBarActivityPose(session, detector)
            else -> headPosePerc?.let { computeArmedActivityPose(session, detector, it) }
        } ?: Pose.Identity

        val ent = ensureEntity(session, maxWing, dp(panelDpW), dp(HUD_H_DP), initPose) ?: return
        val strings = AppI18n.handGestureSettings(context)
        hudView.updateState(
            palmState = state,
            barExpanded = detector.barExpanded,
            selectedOffsetK = detector.selectedOffsetK,
            layout = layout,
            panelRealW = panelRealW,
            dyn = dyn,
            flashing = isFlashing,
            flashAction = flashAction,
            strings = strings,
        )

        val actRealScale = runCatching {
            @Suppress("DEPRECATION")
            session.scene.activitySpace.getScale(Space.REAL_WORLD)
        }.getOrDefault(1f).takeIf { it.isFinite() && it in 0.15f..3.0f } ?: 1f
        runCatching {
            ent.size = FloatSize2d(panelRealW / actRealScale, HUD_REAL_H_M / actRealScale)
        }

        if (showPinching || showFlash) {
            if (lockedBarPoseAct == null) {
                val locked = computeLockedBarActivityPose(session, detector)
                if (locked != null) {
                    lockedBarPoseAct = locked
                    lastPosePos = locked.translation
                    lastPoseRot = locked.rotation
                    runCatching { ent.setPose(locked, Space.ACTIVITY) }
                }
            }
        } else if (headPosePerc != null) {
            lockedBarPoseAct = null
            val targetPoseAct = computeArmedActivityPose(session, detector, headPosePerc)
            if (targetPoseAct != null) {
                val prevPos = lastPosePos
                val prevRot = lastPoseRot
                val finalPose = if (visible && prevPos != null && prevRot != null) {
                    Pose(
                        FullSpaceGeometry.lerpVec(prevPos, targetPoseAct.translation, POSE_SMOOTH_ALPHA),
                        FullSpaceGeometry.slerpQuat(prevRot, targetPoseAct.rotation, POSE_SMOOTH_ALPHA),
                    )
                } else {
                    targetPoseAct
                }
                lastPosePos = finalPose.translation
                lastPoseRot = finalPose.rotation
                runCatching { ent.setPose(finalPose, Space.ACTIVITY) }
            }
        }

        if (!visible) {
            runCatching { ent.setEnabled(true) }
            visible = true
        }
    }

    fun hide() {
        if (!visible && entity == null && lockedBarPoseAct == null) return
        visible = false
        lockedBarPoseAct = null
        lastPosePos = null
        lastPoseRot = null
        runCatching { entity?.setEnabled(false) }
    }

    fun dispose() {
        visible = false
        lockedBarPoseAct = null
        lastPosePos = null
        lastPoseRot = null
        flashUntilUptimeMs = 0L
        flashAction = null
        entityMaxWing = -1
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

    private fun ensureEntity(
        session: Session,
        maxWing: Int,
        pxW: Int,
        pxH: Int,
        initPose: Pose,
    ): PanelEntity? {
        val cur = entity
        if (cur != null && entityMaxWing == maxWing) return cur
        if (cur != null) {
            runCatching {
                cur.setEnabled(false)
                cur.parent = null
            }
            @Suppress("DEPRECATION")
            runCatching { cur.dispose() }
            entity = null
            entityMaxWing = -1
            visible = false
        }
        return try {
            val created = PanelEntity.create(
                session = session,
                view = hudView,
                pixelDimensions = IntSize2d(pxW, pxH),
                name = "desk2xr_palm_hud",
                pose = initPose,
                parent = session.scene.activitySpace,
            )
            created.cornerRadius = 0f
            runCatching { created.setScale(1f, Space.ACTIVITY) }
            runCatching { created.setEnabled(false) }
            entity = created
            entityMaxWing = maxWing
            created
        } catch (_: Throwable) {
            null
        }
    }

    private fun computeArmedActivityPose(
        session: Session,
        detector: FullSpacePalmGestureDetector,
        headPosePerc: Pose,
    ): Pose? {
        val midPos = Vector3(detector.pinchMidX, detector.pinchMidY, detector.pinchMidZ)
        val toHead = FullSpaceGeometry.normalizeVec(headPosePerc.translation - midPos) ?: return null
        val headUpRaw = FullSpaceGeometry.normalizeVec(headPosePerc.rotation * Vector3(0f, 1f, 0f))
            ?: Vector3(0f, 1f, 0f)
        var xAxis = FullSpaceGeometry.normalizeVec(FullSpaceGeometry.crossVec(headUpRaw, toHead))
        if (xAxis == null) {
            xAxis = FullSpaceGeometry.normalizeVec(headPosePerc.rotation * Vector3(1f, 0f, 0f))
                ?: Vector3(1f, 0f, 0f)
        }
        val yAxis = FullSpaceGeometry.normalizeVec(FullSpaceGeometry.crossVec(toHead, xAxis)) ?: headUpRaw
        val rot = quatFromBasis(xAxis, yAxis, toHead)
        return try {
            session.scene.perceptionSpace
                .getScenePoseFromPerceptionPose(Pose(midPos, rot))
                .transformPoseTo(Pose.Identity, session.scene.activitySpace)
        } catch (_: Throwable) {
            null
        }
    }

    private fun computeLockedBarActivityPose(
        session: Session,
        detector: FullSpacePalmGestureDetector,
    ): Pose? {
        if (!detector.hasLockedBar) return null
        val pos = Vector3(detector.barPosX, detector.barPosY, detector.barPosZ)
        val xAxis = Vector3(detector.barRightX, detector.barRightY, detector.barRightZ)
        val yAxis = Vector3(detector.barUpX, detector.barUpY, detector.barUpZ)
        val zAxis = Vector3(detector.barFwdX, detector.barFwdY, detector.barFwdZ)
        val rot = quatFromBasis(xAxis, yAxis, zAxis)
        return try {
            session.scene.perceptionSpace
                .getScenePoseFromPerceptionPose(Pose(pos, rot))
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

    private class PalmHudView(context: Context) : View(context) {
        private var palmState = FullSpacePalmGestureDetector.PalmState.IDLE
        private var barExpanded = false
        private var selectedOffsetK = 0
        private var layout = PalmBarLayout.DEFAULT
        private var panelRealW = realWidthForMaxWing(2)
        private var dyn = PalmHudDynamicState(false, false, false, false, false)
        private var flashing = false
        private var flashAction: PalmBarAction? = null
        private var strings = HandGestureSettingsStrings()

        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
            color = COLOR_CAPSULE_BG
        }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            color = COLOR_CAPSULE_BORDER
        }
        private val cursorFillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
            color = COLOR_CURSOR_FILL
        }
        private val cursorStrokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            color = COLOR_CURSOR_BORDER
        }
        private val dotPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
            color = COLOR_ACTIVE_DOT
        }
        private val glyphStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeCap = Paint.Cap.ROUND
            strokeJoin = Paint.Join.ROUND
        }
        private val glyphFill = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
        }
        private val labelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_TEXT
            textAlign = Paint.Align.CENTER
            typeface = Typeface.create(Typeface.DEFAULT, Typeface.NORMAL)
        }
        private val rect = RectF()
        private val path = Path()

        init {
            setBackgroundColor(Color.TRANSPARENT)
            isClickable = false
            isFocusable = false
        }

        fun updateState(
            palmState: FullSpacePalmGestureDetector.PalmState,
            barExpanded: Boolean,
            selectedOffsetK: Int,
            layout: PalmBarLayout,
            panelRealW: Float,
            dyn: PalmHudDynamicState,
            flashing: Boolean,
            flashAction: PalmBarAction?,
            strings: HandGestureSettingsStrings,
        ) {
            this.palmState = palmState
            this.barExpanded = barExpanded
            this.selectedOffsetK = selectedOffsetK
            this.layout = layout
            this.panelRealW = panelRealW
            this.dyn = dyn
            this.flashing = flashing
            this.flashAction = flashAction
            this.strings = strings
            invalidate()
        }

        override fun onDraw(canvas: Canvas) {
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 4f || h <= 4f) return
            val cx = w * 0.5f
            val cy = h * 0.5f
            val pxPerMeter = w / panelRealW
            val slotSpacingPx = FullSpacePalmGestureDetector.SLOT_SPACING_M * pxPerMeter
            val capH = 0.025f * pxPerMeter
            val cursorR = 0.0106f * pxPerMeter
            val iconSize = 0.0112f * pxPerMeter
            borderPaint.strokeWidth = (0.00055f * pxPerMeter).coerceAtLeast(1f)
            cursorStrokePaint.strokeWidth = (0.00055f * pxPerMeter).coerceAtLeast(1f)
            labelPaint.textSize = 0.0066f * pxPerMeter

            val showExpanded = barExpanded &&
                (layout.slots.size > 1) &&
                !(palmState == FullSpacePalmGestureDetector.PalmState.ARMED && !flashing)

            if (!showExpanded) {
                val r = 0.0125f * pxPerMeter
                bgPaint.color = COLOR_CAPSULE_BG
                canvas.drawCircle(cx, cy, r, bgPaint)
                canvas.drawCircle(cx, cy, r, borderPaint)
                val activeCenter = (palmState == FullSpacePalmGestureDetector.PalmState.PINCHING && selectedOffsetK == 0) ||
                    (flashing && flashAction == layout.centerAction)
                val isNone = palmState == FullSpacePalmGestureDetector.PalmState.PINCHING &&
                    selectedOffsetK == FullSpacePalmGestureDetector.NO_SLOT && !flashing
                if (activeCenter) {
                    canvas.drawCircle(cx, cy, cursorR, cursorFillPaint)
                    canvas.drawCircle(cx, cy, cursorR, cursorStrokePaint)
                }
                val iconCol = when {
                    activeCenter -> COLOR_ICON_ACTIVE
                    isNone -> COLOR_ICON_DIM
                    else -> COLOR_ICON_IDLE
                }
                drawActionGlyph(canvas, layout.centerAction, cx, cy, iconSize, iconCol, cursorR, pxPerMeter)
                return
            }

            // World-locked expanded bar (capture capTop locally because icon draws reuse rect)
            val halfPad = 0.0125f * pxPerMeter
            val capLeft = cx - layout.leftCount * slotSpacingPx - halfPad
            val capRight = cx + layout.rightCount * slotSpacingPx + halfPad
            val capTop = cy - capH * 0.5f
            val capBottom = cy + capH * 0.5f
            rect.set(capLeft, capTop, capRight, capBottom)
            bgPaint.color = COLOR_CAPSULE_BG
            canvas.drawRoundRect(rect, capH * 0.5f, capH * 0.5f, bgPaint)
            canvas.drawRoundRect(rect, capH * 0.5f, capH * 0.5f, borderPaint)

            val activeIdx = if (flashing) {
                layout.slots.indexOf(flashAction)
            } else if (selectedOffsetK == FullSpacePalmGestureDetector.NO_SLOT) {
                -1
            } else {
                layout.centerIndex + selectedOffsetK
            }
            val anySelected = activeIdx in layout.slots.indices

            for (i in layout.slots.indices) {
                val action = layout.slots[i]
                val bx = cx + (i - layout.centerIndex) * slotSpacingPx
                val isSel = (i == activeIdx)
                if (isSel) {
                    canvas.drawCircle(bx, cy, cursorR, cursorFillPaint)
                    canvas.drawCircle(bx, cy, cursorR, cursorStrokePaint)
                }
                val iconCol = when {
                    isSel -> COLOR_ICON_ACTIVE
                    !anySelected -> COLOR_ICON_DIM
                    else -> COLOR_ICON_IDLE
                }
                drawActionGlyph(canvas, action, bx, cy, iconSize, iconCol, cursorR, pxPerMeter)
            }

            if (anySelected) {
                val caption = captionForAction(layout.slots[activeIdx])
                if (caption.isNotEmpty()) {
                    val baseSize = 0.0066f * pxPerMeter
                    val maxWidth = w * 0.94f
                    labelPaint.textSize = baseSize
                    val measured = labelPaint.measureText(caption)
                    if (measured > maxWidth && measured > 0f) {
                        labelPaint.textSize = (baseSize * (maxWidth / measured)).coerceAtLeast(0.0040f * pxPerMeter)
                    }
                    canvas.drawText(caption, (capLeft + capRight) * 0.5f, capTop - 0.0032f * pxPerMeter, labelPaint)
                }
            }
        }

        private fun captionForAction(action: PalmBarAction): String = when (action) {
            PalmBarAction.LAUNCHER_TOGGLE -> if (dyn.launcherVisibleInFront) strings.palmHudHide else strings.palmHudHome
            PalmBarAction.PRESETS -> strings.palmHudPresets
            PalmBarAction.START_MENU -> strings.palmHudStart
            PalmBarAction.STASH_ALL_MONITORS -> if (dyn.monitorsStashed) strings.palmHudRestoreMonitors else strings.palmHudStashMonitors
            PalmBarAction.SPEAKER_MUTE -> if (dyn.speakerOn) strings.palmHudMute else strings.palmHudUnmute
            PalmBarAction.VR_TOGGLE -> if (dyn.vrActive) strings.palmHudExitVr else strings.palmHudEnterVr
            PalmBarAction.MIC_MUTE -> if (dyn.micOn) strings.palmHudMicOff else strings.palmHudMicOn
            PalmBarAction.FOLLOW_TOGGLE -> strings.palmHudFollow
            PalmBarAction.HOME_SPACE -> strings.palmHudHomeSpace
            PalmBarAction.SOFT_KB -> strings.palmHudKeyboard
            PalmBarAction.CONTROL_CENTER -> strings.palmHudControlCenter
        }

        private fun drawActionGlyph(
            canvas: Canvas,
            action: PalmBarAction,
            cx: Float,
            cy: Float,
            s: Float,
            color: Int,
            cursorR: Float,
            pxPerMeter: Float,
        ) {
            when (action) {
                PalmBarAction.LAUNCHER_TOGGLE -> drawHomeGlyph(canvas, cx, cy, s, color, hideMode = dyn.launcherVisibleInFront)
                PalmBarAction.PRESETS -> drawPresetsGlyph(canvas, cx, cy, s, color)
                PalmBarAction.START_MENU -> drawStartMenuGlyph(canvas, cx, cy, s, color)
                PalmBarAction.STASH_ALL_MONITORS -> {
                    drawStashMonitorsGlyph(canvas, cx, cy, s, color, restoreMode = dyn.monitorsStashed)
                    if (dyn.monitorsStashed) drawActiveDot(canvas, cx, cy, cursorR, pxPerMeter)
                }
                PalmBarAction.SPEAKER_MUTE -> {
                    drawSpeakerGlyph(canvas, cx, cy, s, color, muted = !dyn.speakerOn)
                    if (!dyn.speakerOn) drawActiveDot(canvas, cx, cy, cursorR, pxPerMeter)
                }
                PalmBarAction.VR_TOGGLE -> {
                    drawVrVisorGlyph(canvas, cx, cy, s, color)
                    if (dyn.vrActive) drawActiveDot(canvas, cx, cy, cursorR, pxPerMeter)
                }
                PalmBarAction.MIC_MUTE -> drawMicGlyph(canvas, cx, cy, s, color, muted = !dyn.micOn)
                PalmBarAction.FOLLOW_TOGGLE -> {
                    drawFollowGlyph(canvas, cx, cy, s, color)
                    if (dyn.followActive) drawActiveDot(canvas, cx, cy, cursorR, pxPerMeter)
                }
                PalmBarAction.HOME_SPACE -> drawSwapGlyph(canvas, cx, cy, s, color)
                PalmBarAction.SOFT_KB -> drawKeyboardGlyph(canvas, cx, cy, s, color)
                PalmBarAction.CONTROL_CENTER -> {
                    drawControlCenterGlyph(canvas, cx, cy, s, color)
                    if (dyn.controlCenterOpen) drawActiveDot(canvas, cx, cy, cursorR, pxPerMeter)
                }
            }
        }

        private fun drawActiveDot(canvas: Canvas, cx: Float, cy: Float, cursorR: Float, pxPerMeter: Float) {
            canvas.drawCircle(cx, cy + cursorR * 0.72f, (0.0014f * pxPerMeter).coerceAtLeast(1.5f), dotPaint)
        }

        private fun drawHomeGlyph(canvas: Canvas, cx: Float, cy: Float, s: Float, color: Int, hideMode: Boolean) {
            glyphStroke.color = color
            glyphStroke.strokeWidth = (s * 0.12f).coerceAtLeast(1.6f)
            if (hideMode) {
                val h = s * 0.36f
                canvas.drawLine(cx - h, cy, cx + h, cy, glyphStroke)
                return
            }
            path.reset()
            path.moveTo(cx - s * 0.42f, cy - s * 0.02f)
            path.lineTo(cx, cy - s * 0.38f)
            path.lineTo(cx + s * 0.42f, cy - s * 0.02f)
            canvas.drawPath(path, glyphStroke)
            path.reset()
            path.moveTo(cx - s * 0.30f, cy - s * 0.05f)
            path.lineTo(cx - s * 0.30f, cy + s * 0.36f)
            path.lineTo(cx + s * 0.30f, cy + s * 0.36f)
            path.lineTo(cx + s * 0.30f, cy - s * 0.05f)
            canvas.drawPath(path, glyphStroke)
        }

        private fun drawPresetsGlyph(canvas: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
            glyphStroke.color = color
            glyphStroke.strokeWidth = (s * 0.105f).coerceAtLeast(1.5f)
            val gap = s * 0.09f
            val tile = s * 0.32f
            val r = s * 0.06f
            rect.set(cx - gap - tile, cy - gap - tile, cx - gap, cy - gap)
            canvas.drawRoundRect(rect, r, r, glyphStroke)
            rect.set(cx + gap, cy - gap - tile, cx + gap + tile, cy - gap)
            canvas.drawRoundRect(rect, r, r, glyphStroke)
            rect.set(cx - gap - tile, cy + gap, cx - gap, cy + gap + tile)
            canvas.drawRoundRect(rect, r, r, glyphStroke)
            rect.set(cx + gap, cy + gap, cx + gap + tile, cy + gap + tile)
            canvas.drawRoundRect(rect, r, r, glyphStroke)
        }

        private fun drawStartMenuGlyph(canvas: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
            glyphFill.color = color
            val gap = s * 0.065f
            val tile = s * 0.31f
            val r = s * 0.03f
            rect.set(cx - gap - tile, cy - gap - tile, cx - gap, cy - gap)
            canvas.drawRoundRect(rect, r, r, glyphFill)
            rect.set(cx + gap, cy - gap - tile, cx + gap + tile, cy - gap)
            canvas.drawRoundRect(rect, r, r, glyphFill)
            rect.set(cx - gap - tile, cy + gap, cx - gap, cy + gap + tile)
            canvas.drawRoundRect(rect, r, r, glyphFill)
            rect.set(cx + gap, cy + gap, cx + gap + tile, cy + gap + tile)
            canvas.drawRoundRect(rect, r, r, glyphFill)
        }

        private fun drawStashMonitorsGlyph(canvas: Canvas, cx: Float, cy: Float, s: Float, color: Int, restoreMode: Boolean) {
            val rx = s * 0.48f
            val ry = s * 0.30f
            val sw = (s * 0.095f).coerceAtLeast(1.5f)
            glyphStroke.color = color
            glyphStroke.strokeWidth = sw
            glyphFill.color = color
            path.reset()
            path.moveTo(cx - rx, cy)
            path.quadTo(cx, cy - ry * 2f, cx + rx, cy)
            path.quadTo(cx, cy + ry * 2f, cx - rx, cy)
            path.close()
            canvas.drawPath(path, glyphStroke)
            canvas.drawCircle(cx, cy, s * 0.145f, glyphFill)
            if (restoreMode) {
                glyphStroke.strokeWidth = sw * 1.15f
                canvas.drawLine(cx - s * 0.42f, cy + s * 0.38f, cx + s * 0.42f, cy - s * 0.38f, glyphStroke)
            }
        }

        private fun drawSpeakerGlyph(canvas: Canvas, cx: Float, cy: Float, s: Float, color: Int, muted: Boolean) {
            glyphStroke.color = color
            glyphFill.color = color
            glyphStroke.strokeWidth = (s * 0.10f).coerceAtLeast(1.5f)
            path.reset()
            path.moveTo(cx - s * 0.38f, cy - s * 0.14f)
            path.lineTo(cx - s * 0.18f, cy - s * 0.14f)
            path.lineTo(cx + s * 0.04f, cy - s * 0.33f)
            path.lineTo(cx + s * 0.04f, cy + s * 0.33f)
            path.lineTo(cx - s * 0.18f, cy + s * 0.14f)
            path.lineTo(cx - s * 0.38f, cy + s * 0.14f)
            path.close()
            canvas.drawPath(path, glyphFill)
            if (muted) {
                canvas.drawLine(cx + s * 0.16f, cy - s * 0.14f, cx + s * 0.40f, cy + s * 0.14f, glyphStroke)
                canvas.drawLine(cx + s * 0.40f, cy - s * 0.14f, cx + s * 0.16f, cy + s * 0.14f, glyphStroke)
            } else {
                val r1 = s * 0.20f
                rect.set(cx + s * 0.02f - r1, cy - r1, cx + s * 0.02f + r1, cy + r1)
                canvas.drawArc(rect, -55f, 110f, false, glyphStroke)
                val r2 = s * 0.35f
                rect.set(cx + s * 0.02f - r2, cy - r2, cx + s * 0.02f + r2, cy + r2)
                canvas.drawArc(rect, -55f, 110f, false, glyphStroke)
            }
        }

        private fun drawVrVisorGlyph(canvas: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
            glyphStroke.color = color
            glyphStroke.strokeWidth = (s * 0.10f).coerceAtLeast(1.5f)
            val hw = s * 0.46f
            val hh = s * 0.27f
            val l = cx - hw
            val r = cx + hw
            val t = cy - hh
            val b = cy + hh
            val cr = s * 0.11f
            val nw = s * 0.14f
            val nh = s * 0.13f
            path.reset()
            path.moveTo(l + cr, t)
            path.lineTo(r - cr, t)
            path.quadTo(r, t, r, t + cr)
            path.lineTo(r, b - cr)
            path.quadTo(r, b, r - cr, b)
            path.lineTo(cx + nw, b)
            path.quadTo(cx, b - nh * 1.9f, cx - nw, b)
            path.lineTo(l + cr, b)
            path.quadTo(l, b, l, b - cr)
            path.lineTo(l, t + cr)
            path.quadTo(l, t, l + cr, t)
            path.close()
            canvas.drawPath(path, glyphStroke)
        }

        private fun drawMicGlyph(canvas: Canvas, cx: Float, cy: Float, s: Float, color: Int, muted: Boolean) {
            glyphStroke.color = color
            glyphFill.color = color
            glyphStroke.strokeWidth = (s * 0.10f).coerceAtLeast(1.5f)
            val mw = s * 0.26f
            rect.set(cx - mw * 0.5f, cy - s * 0.38f, cx + mw * 0.5f, cy + s * 0.06f)
            canvas.drawRoundRect(rect, mw * 0.5f, mw * 0.5f, glyphStroke)
            rect.set(cx - s * 0.27f, cy - s * 0.18f, cx + s * 0.27f, cy + s * 0.20f)
            canvas.drawArc(rect, 0f, 180f, false, glyphStroke)
            canvas.drawLine(cx, cy + s * 0.20f, cx, cy + s * 0.38f, glyphStroke)
            canvas.drawLine(cx - s * 0.16f, cy + s * 0.38f, cx + s * 0.16f, cy + s * 0.38f, glyphStroke)
            if (muted) {
                canvas.drawLine(cx - s * 0.34f, cy - s * 0.34f, cx + s * 0.34f, cy + s * 0.34f, glyphStroke)
            }
        }

        private fun drawKeyboardGlyph(canvas: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
            glyphStroke.color = color
            glyphStroke.strokeWidth = (s * 0.10f).coerceAtLeast(1.5f)
            glyphFill.color = color
            rect.set(cx - s * 0.46f, cy - s * 0.28f, cx + s * 0.46f, cy + s * 0.28f)
            canvas.drawRoundRect(rect, s * 0.08f, s * 0.08f, glyphStroke)
            val dr = (s * 0.05f).coerceAtLeast(1.2f)
            for (rx in floatArrayOf(-0.26f, -0.09f, 0.09f, 0.26f)) {
                canvas.drawCircle(cx + s * rx, cy - s * 0.09f, dr, glyphFill)
                canvas.drawCircle(cx + s * rx, cy + s * 0.04f, dr, glyphFill)
            }
            canvas.drawLine(cx - s * 0.19f, cy + s * 0.17f, cx + s * 0.19f, cy + s * 0.17f, glyphStroke)
        }

        private fun drawControlCenterGlyph(canvas: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
            glyphStroke.color = color
            glyphStroke.strokeWidth = (s * 0.10f).coerceAtLeast(1.5f)
            glyphFill.color = color
            val hw = s * 0.40f
            val kr = (s * 0.10f).coerceAtLeast(2.0f)
            val rows = floatArrayOf(-0.24f, 0f, 0.24f)
            val knobs = floatArrayOf(-0.14f, 0.16f, -0.04f)
            for (i in rows.indices) {
                val ry = cy + s * rows[i]
                val kx = cx + s * knobs[i]
                canvas.drawLine(cx - hw, ry, cx + hw, ry, glyphStroke)
                canvas.drawCircle(kx, ry, kr, glyphFill)
            }
        }

        private fun drawFollowGlyph(canvas: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
            glyphStroke.color = color
            glyphStroke.strokeWidth = (s * 0.10f).coerceAtLeast(1.5f)
            glyphFill.color = color
            val bx = s * 0.36f
            val by = s * 0.32f
            val leg = s * 0.16f
            canvas.drawLine(cx - bx, cy - by + leg, cx - bx, cy - by, glyphStroke)
            canvas.drawLine(cx - bx, cy - by, cx - bx + leg, cy - by, glyphStroke)
            canvas.drawLine(cx + bx - leg, cy - by, cx + bx, cy - by, glyphStroke)
            canvas.drawLine(cx + bx, cy - by, cx + bx, cy - by + leg, glyphStroke)
            rect.set(cx - s * 0.20f, cy - s * 0.14f, cx + s * 0.08f, cy + s * 0.08f)
            canvas.drawRoundRect(rect, s * 0.04f, s * 0.04f, glyphFill)
            canvas.drawCircle(cx + s * 0.22f, cy + s * 0.12f, s * 0.10f, glyphFill)
        }

        private fun drawSwapGlyph(canvas: Canvas, cx: Float, cy: Float, s: Float, color: Int) {
            glyphStroke.color = color
            glyphStroke.strokeWidth = (s * 0.105f).coerceAtLeast(1.5f)
            canvas.save()
            canvas.rotate(-45f, cx, cy)
            val sh = s * 0.32f
            val hl = s * 0.14f
            canvas.drawLine(cx - sh, cy, cx + sh, cy, glyphStroke)
            canvas.drawLine(cx - sh, cy, cx - sh + hl, cy - hl, glyphStroke)
            canvas.drawLine(cx - sh, cy, cx - sh + hl, cy + hl, glyphStroke)
            canvas.drawLine(cx + sh, cy, cx + sh - hl, cy - hl, glyphStroke)
            canvas.drawLine(cx + sh, cy, cx + sh - hl, cy + hl, glyphStroke)
            canvas.restore()
        }
    }

    private companion object {
        const val DP_PER_METER = 4000f
        const val HUD_H_DP = 192f
        const val HUD_REAL_H_M = 0.048f
        const val POSE_SMOOTH_ALPHA = 0.35f
        const val FLASH_DURATION_MS = 180L

        fun realWidthForMaxWing(maxWing: Int): Float =
            (2f * maxWing.coerceIn(1, PalmBarLayout.MAX_WING) * FullSpacePalmGestureDetector.SLOT_SPACING_M) + 0.039f

        val COLOR_CAPSULE_BG = Color.parseColor("#CC1E2228")
        val COLOR_CAPSULE_BORDER = Color.parseColor("#30FFFFFF")
        val COLOR_CURSOR_FILL = Color.parseColor("#A88AB4F8")
        val COLOR_CURSOR_BORDER = Color.parseColor("#38FFFFFF")
        val COLOR_ACTIVE_DOT = Color.parseColor("#FF8AB4F8")
        val COLOR_ICON_ACTIVE = Color.parseColor("#FFFFFFFF")
        val COLOR_ICON_IDLE = Color.parseColor("#EEF2F3F9")
        val COLOR_ICON_DIM = Color.parseColor("#78F2F3F9")
        val COLOR_TEXT = Color.parseColor("#FFF2F3F9")
    }
}
