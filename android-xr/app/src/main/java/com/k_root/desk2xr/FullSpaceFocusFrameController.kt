package com.k_root.desk2xr

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.os.SystemClock
import android.view.Choreographer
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
import kotlin.math.pow
import kotlin.math.sin

/**
 * Renders a crisp opaque pure-white 3D flying focus frame in Full Space that smoothly
 * morphs position, tilt/rotation, width, height, corner radius, and border thickness from
 * the previously focused panel to the newly focused panel (with mid-flight redirection).
 *
 * Uses a fixed 1024x1024 / 1.0x1.0 PanelEntity scaled strictly via GPU setScale() to avoid
 * per-frame SceneCore View relayouts and aspect distortion during flight.
 */
internal class FullSpaceFocusFrameController(
    private val context: Context,
) {
    data class FrameSnap(
        val pos: Vector3,
        val rot: Quaternion,
        val widthAct: Float,
        val heightAct: Float,
        val cornerAct: Float,
        val borderAct: Float,
    )

    private val view = FocusFrameCanvasView(context)
    private var entity: PanelEntity? = null
    private var visible = false
    private var choreoRunning = false
    private var pendingHideFrame = false
    private var animStartUptimeMs = 0L
    private var fromSnap: FrameSnap? = null
    private var currentSnap: FrameSnap? = null
    private var endSnapProvider: (() -> FrameSnap?)? = null
    private var onArrivedCallback: (() -> Unit)? = null

    var isAnimating: Boolean = false
        private set

    private val frameCallback = object : Choreographer.FrameCallback {
        override fun doFrame(frameTimeNanos: Long) {
            if (pendingHideFrame) {
                pendingHideFrame = false
                choreoRunning = false
                hideImmediate()
                return
            }
            if (!choreoRunning || !isAnimating) return
            val from = fromSnap
            val endSnap = endSnapProvider?.invoke()
            if (from == null || endSnap == null) {
                finishImmediately()
                return
            }

            val elapsedMs = (SystemClock.uptimeMillis() - animStartUptimeMs).coerceAtLeast(0L)
            val p = (elapsedMs.toFloat() / DURATION_MS.toFloat()).coerceIn(0f, 1f)
            val e = easeInOutCubic(p)

            val rot = FullSpaceGeometry.slerpQuat(from.rot, endSnap.rot, e)
            val curNormal = rot * Vector3(0f, 0f, 1f)
            val chordDist = (endSnap.pos - from.pos).length
            val arcForward = sin(p * Math.PI).toFloat() * minOf(0.09f, chordDist * 0.14f)
            val basePos = FullSpaceGeometry.lerpVec(from.pos, endSnap.pos, e)
            val posePos = basePos + curNormal * (0.008f + arcForward)

            val w = from.widthAct + (endSnap.widthAct - from.widthAct) * e
            val h = from.heightAct + (endSnap.heightAct - from.heightAct) * e
            val corner = from.cornerAct + (endSnap.cornerAct - from.cornerAct) * e
            val border = from.borderAct + (endSnap.borderAct - from.borderAct) * e

            currentSnap = FrameSnap(basePos, rot, w, h, corner, border)
            applyFrame(posePos, rot, w, h, corner, border)

            if (p >= 1f) {
                // Keep flying frame visible for 1 overlapping frame while resting bezel turns on (zero blink)
                isAnimating = false
                val cb = onArrivedCallback
                onArrivedCallback = null
                endSnapProvider = null
                fromSnap = null
                currentSnap = null
                cb?.invoke()
                pendingHideFrame = true
                Choreographer.getInstance().postFrameCallback(this)
            } else {
                Choreographer.getInstance().postFrameCallback(this)
            }
        }
    }

    fun launch(
        session: Session,
        startSnap: FrameSnap?,
        endSnapProvider: () -> FrameSnap?,
        onArrived: () -> Unit,
    ) {
        val effectiveStart = if (isAnimating && currentSnap != null) currentSnap else startSnap
        if (effectiveStart == null) {
            onArrived()
            return
        }
        val initialEnd = endSnapProvider()
        if (initialEnd == null) {
            onArrived()
            return
        }

        val ent = ensureEntity(session, Pose(effectiveStart.pos, effectiveStart.rot)) ?: run {
            onArrived()
            return
        }

        pendingHideFrame = false
        fromSnap = effectiveStart
        currentSnap = effectiveStart
        this.endSnapProvider = endSnapProvider
        this.onArrivedCallback = onArrived
        isAnimating = true
        animStartUptimeMs = SystemClock.uptimeMillis()

        val initNormal = effectiveStart.rot * Vector3(0f, 0f, 1f)
        applyFrame(
            effectiveStart.pos + initNormal * 0.008f,
            effectiveStart.rot,
            effectiveStart.widthAct,
            effectiveStart.heightAct,
            effectiveStart.cornerAct,
            effectiveStart.borderAct,
        )
        if (!visible) {
            runCatching { ent.setEnabled(true) }
            visible = true
        }
        if (!choreoRunning) {
            choreoRunning = true
            Choreographer.getInstance().postFrameCallback(frameCallback)
        }
    }

    fun hide() {
        stopChoreographer()
        isAnimating = false
        pendingHideFrame = false
        fromSnap = null
        currentSnap = null
        endSnapProvider = null
        onArrivedCallback = null
        hideImmediate()
    }

    fun dispose() {
        hide()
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

    private fun easeInOutCubic(p: Float): Float =
        if (p < 0.5f) {
            4f * p * p * p
        } else {
            1f - (-2f * p + 2f).pow(3f) * 0.5f
        }

    private fun finishImmediately() {
        stopChoreographer()
        isAnimating = false
        pendingHideFrame = false
        val cb = onArrivedCallback
        onArrivedCallback = null
        endSnapProvider = null
        fromSnap = null
        currentSnap = null
        cb?.invoke()
        hideImmediate()
    }

    private fun hideImmediate() {
        if (!visible) return
        visible = false
        view.clear()
        runCatching { entity?.setEnabled(false) }
    }

    private fun stopChoreographer() {
        if (choreoRunning) {
            choreoRunning = false
            Choreographer.getInstance().removeFrameCallback(frameCallback)
        }
    }

    private fun applyFrame(
        pos: Vector3,
        rot: Quaternion,
        w: Float,
        h: Float,
        corner: Float,
        border: Float,
    ) {
        val ent = entity ?: return
        val safeW = w.coerceAtLeast(0.05f)
        val safeH = h.coerceAtLeast(0.05f)
        val boxMax = (maxOf(safeW, safeH) * BOX_SAFETY_FACTOR).coerceAtLeast(0.1f)
        view.updateGeometry(boxMax, safeW, safeH, corner, border)
        runCatching {
            ent.setScale(boxMax, Space.ACTIVITY)
            ent.setPose(Pose(pos, rot), Space.ACTIVITY)
        }
    }

    private fun ensureEntity(session: Session, initPose: Pose): PanelEntity? {
        entity?.let { return it }
        return try {
            val created = PanelEntity.create(
                session = session,
                view = view,
                pixelDimensions = IntSize2d(PANEL_PX, PANEL_PX),
                name = "desk2xr_focus_frame",
                pose = initPose,
                parent = session.scene.activitySpace,
            )
            created.size = FloatSize2d(1.0f, 1.0f)
            created.cornerRadius = 0f
            runCatching { created.setScale(1f, Space.ACTIVITY) }
            runCatching { created.setEnabled(false) }
            entity = created
            created
        } catch (_: Throwable) {
            null
        }
    }

    private class FocusFrameCanvasView(context: Context) : View(context) {
        private var active = false
        private var curBoxMax = 1f
        private var curW = 1f
        private var curH = 1f
        private var curCorner = 0.03f
        private var curBorder = 0.008f

        private val whitePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
            color = Color.argb(128, 255, 255, 255)
        }
        private val ringPath = Path().apply { fillType = Path.FillType.EVEN_ODD }
        private val outerRect = RectF()
        private val innerRect = RectF()

        init {
            setBackgroundColor(Color.TRANSPARENT)
            isClickable = false
            isFocusable = false
        }

        fun updateGeometry(boxMax: Float, w: Float, h: Float, corner: Float, border: Float) {
            curBoxMax = boxMax.coerceAtLeast(0.1f)
            curW = w.coerceAtLeast(0.01f)
            curH = h.coerceAtLeast(0.01f)
            curCorner = corner.coerceAtLeast(0f)
            curBorder = border.coerceAtLeast(0.0005f)
            active = true
            invalidate()
        }

        fun clear() {
            active = false
            invalidate()
        }

        override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
            super.onSizeChanged(w, h, oldw, oldh)
            if (active) invalidate()
        }

        override fun onDraw(canvas: Canvas) {
            if (!active) return
            val bw = width.toFloat()
            val bh = height.toFloat()
            if (bw <= 4f || bh <= 4f) return

            val pxPerUnitX = bw / curBoxMax
            val pxPerUnitY = bh / curBoxMax
            val drawW = (curW * pxPerUnitX).coerceIn(4f, bw)
            val drawH = (curH * pxPerUnitY).coerceIn(4f, bh)
            val left = (bw - drawW) * 0.5f
            val top = (bh - drawH) * 0.5f
            val right = left + drawW
            val bottom = top + drawH

            val borderPxX = (curBorder * pxPerUnitX).coerceIn(2f, drawW * 0.25f)
            val borderPxY = (curBorder * pxPerUnitY).coerceIn(2f, drawH * 0.25f)

            val maxR = minOf(drawW, drawH) * 0.48f
            val rxOuter = (curCorner * pxPerUnitX).coerceAtMost(maxR)
            val ryOuter = (curCorner * pxPerUnitY).coerceAtMost(maxR)

            outerRect.set(left, top, right, bottom)
            innerRect.set(
                left + borderPxX,
                top + borderPxY,
                right - borderPxX,
                bottom - borderPxY,
            )

            ringPath.reset()
            ringPath.addRoundRect(outerRect, rxOuter, ryOuter, Path.Direction.CW)
            ringPath.addRoundRect(
                innerRect,
                (rxOuter - borderPxX).coerceAtLeast(0f),
                (ryOuter - borderPxY).coerceAtLeast(0f),
                Path.Direction.CW,
            )
            canvas.drawPath(ringPath, whitePaint)
        }
    }

    companion object {
        private const val PANEL_PX = 1024
        private const val DURATION_MS = 580L
        private const val BOX_SAFETY_FACTOR = 1.04f
    }
}
