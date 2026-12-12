package com.k_root.kokage_desk

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Typeface
import android.text.TextPaint
import android.text.TextUtils
import android.util.TypedValue
import android.view.GestureDetector
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View

import kotlin.math.cos
import kotlin.math.sin

object GearIconDrawer {
    fun draw(canvas: Canvas, cx: Float, cy: Float, outerR: Float, color: Int) {
        val toothPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            this.color = color
            style = Paint.Style.STROKE
            strokeWidth = (outerR * 0.34f).coerceAtLeast(1.5f)
            strokeCap = Paint.Cap.BUTT
        }
        val ringPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            this.color = color
            style = Paint.Style.STROKE
            strokeWidth = (outerR * 0.28f).coerceAtLeast(1.5f)
        }
        val innerR = outerR * 0.68f
        for (i in 0 until 8) {
            val rad = Math.toRadians(i * 45.0)
            val cosA = cos(rad).toFloat()
            val sinA = sin(rad).toFloat()
            canvas.drawLine(
                cx + cosA * innerR,
                cy + sinA * innerR,
                cx + cosA * outerR,
                cy + sinA * outerR,
                toothPaint
            )
        }
        canvas.drawCircle(cx, cy, outerR * 0.58f, ringPaint)
    }
}

class DisplayCanvasView(context: Context) : View(context) {

    private data class MonitorBox(
        val monitor: MonitorItem,
        val rect: RectF,
        val gearDrawRect: RectF,
        val gearHitRect: RectF
    )

    private var monitors: List<MonitorItem> = emptyList()
    private var openIds: Set<String> = emptySet()
    private val thumbnails = HashMap<String, Bitmap>()
    private var boxes: List<MonitorBox> = emptyList()

    var activeGearMonitorId: String? = null
        set(value) {
            if (field != value) {
                field = value
                invalidate()
            }
        }

    var onMonitorTap: ((MonitorItem) -> Unit)? = null
    var onMonitorGearTap: ((MonitorItem) -> Unit)? = null
    var onOutsideGearTap: (() -> Unit)? = null
    var onVirtualMonitorLongPress: ((MonitorItem) -> Unit)? = null
    var onBoxesUpdated: ((Map<String, RectF>) -> Unit)? = null

    private fun dp(v: Float): Float = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v, resources.displayMetrics
    )

    private fun sp(v: Float): Float = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_SP, v, resources.displayMetrics
    )

    private val stageBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#161E2E")
        style = Paint.Style.FILL
    }
    private val stageBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#26334D")
        style = Paint.Style.STROKE
        strokeWidth = dp(1.2f)
    }
    private val thumbPlaceholderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#1E293B")
        style = Paint.Style.FILL
    }
    private val bmpPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    private val dimVeilPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#780B101B")
        style = Paint.Style.FILL
    }
    private val tapOverlayBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#72000000")
        style = Paint.Style.FILL
    }
    private val tapOverlayBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#38FFFFFF")
        style = Paint.Style.STROKE
        strokeWidth = dp(1f)
    }
    private val tapOverlayTextPaint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#E6F8FAFC")
        textSize = sp(13f)
        typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
        textAlign = Paint.Align.CENTER
    }
    private val glowPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = dp(7f)
    }
    private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
    }
    private val legendTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#94A3B8")
        textSize = sp(11f)
    }
    private val legendSwatchPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
    }
    private val emptyTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#64748B")
        textSize = sp(14f)
        textAlign = Paint.Align.CENTER
    }
    private val gearBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#D90F172A")
        style = Paint.Style.FILL
    }
    private val gearBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#64748B")
        style = Paint.Style.STROKE
        strokeWidth = dp(1.2f)
    }

    private val gestureDetector = GestureDetector(context, object : GestureDetector.SimpleOnGestureListener() {
        override fun onDown(e: MotionEvent): Boolean = true

        override fun onSingleTapUp(e: MotionEvent): Boolean {
            for (i in boxes.indices.reversed()) {
                val b = boxes[i]
                if (b.gearHitRect.contains(e.x, e.y)) {
                    performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP)
                    onMonitorGearTap?.invoke(b.monitor)
                    return true
                }
            }
            if (activeGearMonitorId != null) {
                onOutsideGearTap?.invoke()
                return true
            }
            val hit = findHit(e.x, e.y) ?: return false
            onMonitorTap?.invoke(hit.monitor)
            return true
        }

        override fun onLongPress(e: MotionEvent) {
            val hit = findHit(e.x, e.y) ?: return
            if (hit.monitor.isVirtual) {
                performHapticFeedback(HapticFeedbackConstants.LONG_PRESS)
                onVirtualMonitorLongPress?.invoke(hit.monitor)
            }
        }
    })

    fun setState(newMonitors: List<MonitorItem>, newOpenIds: Set<String>) {
        monitors = newMonitors
        openIds = newOpenIds
        computeRects()
        invalidate()
    }

    fun updateThumbnails(updated: Map<String, Bitmap>) {
        thumbnails.putAll(updated)
        invalidate()
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        computeRects()
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        return gestureDetector.onTouchEvent(event) || super.onTouchEvent(event)
    }

    fun getMonitorRect(id: String): RectF? = boxes.firstOrNull { it.monitor.id == id }?.rect

    private fun findHit(x: Float, y: Float): MonitorBox? {
        for (i in boxes.indices.reversed()) {
            if (boxes[i].rect.contains(x, y)) return boxes[i]
        }
        return null
    }

    private fun computeRects() {
        val vw = width.toFloat()
        val vh = height.toFloat()
        if (vw <= 0f || vh <= 0f || monitors.isEmpty()) {
            boxes = emptyList()
            return
        }

        val topLegendH = dp(26f)
        val pad = dp(20f)
        val availW = (vw - pad * 2f).coerceAtLeast(10f)
        val availH = (vh - topLegendH - pad * 2f).coerceAtLeast(10f)

        val minX = monitors.minOf { it.x }.toFloat()
        val minY = monitors.minOf { it.y }.toFloat()
        val maxX = monitors.maxOf { it.x + it.width }.toFloat()
        val maxY = monitors.maxOf { it.y + it.height }.toFloat()
        val spanW = (maxX - minX).coerceAtLeast(1f)
        val spanH = (maxY - minY).coerceAtLeast(1f)

        val scale = minOf(availW / spanW, availH / spanH)
        val drawW = spanW * scale
        val drawH = spanH * scale
        val offsetX = pad + (availW - drawW) / 2f
        val offsetY = topLegendH + pad + (availH - drawH) / 2f
        val gap = dp(3.5f)

        val gearSize = dp(28f)
        val gearInset = dp(6f)
        val gearPad = dp(6f)
        boxes = monitors.map { m ->
            val l = offsetX + (m.x - minX) * scale + gap
            val t = offsetY + (m.y - minY) * scale + gap
            val r = offsetX + (m.x + m.width - minX) * scale - gap
            val b = offsetY + (m.y + m.height - minY) * scale - gap
            val rect = RectF(l, t, maxOf(l + dp(16f), r), maxOf(t + dp(12f), b))
            val gl = (rect.right - gearInset - gearSize).coerceAtLeast(rect.left + dp(2f))
            val gt = rect.top + gearInset
            val gr = (gl + gearSize).coerceAtMost(rect.right - dp(2f))
            val gb = (gt + gearSize).coerceAtMost(rect.bottom - dp(2f))
            val gDraw = RectF(gl, gt, gr, gb)
            val gHit = RectF(gl - gearPad, gt - gearPad, gr + gearPad, gb + gearPad)
            MonitorBox(m, rect, gDraw, gHit)
        }
        onBoxesUpdated?.invoke(boxes.associate { it.monitor.id to RectF(it.rect) })
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width.toFloat()
        val h = height.toFloat()
        if (w <= 0f || h <= 0f) return

        val stageRect = RectF(dp(1f), dp(1f), w - dp(1f), h - dp(1f))
        val stageRadius = dp(14f)
        canvas.drawRoundRect(stageRect, stageRadius, stageRadius, stageBgPaint)
        canvas.drawRoundRect(stageRect, stageRadius, stageRadius, stageBorderPaint)

        val s = AppI18n.s(context)
        drawLegend(canvas, w, s)

        if (boxes.isEmpty()) {
            canvas.drawText(s.loadingDisplays, w / 2f, h / 2f, emptyTextPaint)
            return
        }

        val cardRadius = dp(10f)
        val clipPath = Path()
        val srcRect = Rect()

        for (box in boxes) {
            val m = box.monitor
            val r = box.rect
            val isActive = m.id in openIds

            if (isActive) {
                glowPaint.color = Color.parseColor(if (m.isVirtual) "#4438BDF8" else "#44FBBF24")
                canvas.drawRoundRect(r, cardRadius, cardRadius, glowPaint)
            }

            canvas.save()
            clipPath.reset()
            clipPath.addRoundRect(r, cardRadius, cardRadius, Path.Direction.CW)
            canvas.clipPath(clipPath)

            val bmp = thumbnails[m.id]
            if (bmp != null && !bmp.isRecycled) {
                srcRect.set(0, 0, bmp.width, bmp.height)
                canvas.drawBitmap(bmp, srcRect, r, bmpPaint)
            } else {
                canvas.drawRect(r, thumbPlaceholderPaint)
            }

            if (!isActive) {
                canvas.drawRect(r, dimVeilPaint)
            }
            canvas.restore()

            if (m.isVirtual) {
                strokePaint.color = Color.parseColor(if (isActive) "#38BDF8" else "#1E4E68")
            } else {
                strokePaint.color = Color.parseColor(if (isActive) "#FBBF24" else "#6B4C1B")
            }
            strokePaint.strokeWidth = dp(if (isActive) 3.8f else 1.6f)
            canvas.drawRoundRect(r, cardRadius, cardRadius, strokePaint)

            if (!isActive && m.id != activeGearMonitorId && r.width() >= dp(52f) && r.height() >= dp(32f)) {
                drawTapToDisplayOverlay(canvas, r, box.gearDrawRect, s.tapToDisplay)
            }

            if (m.id != activeGearMonitorId) {
                val g = box.gearDrawRect
                val gRad = dp(7f)
                canvas.drawRoundRect(g, gRad, gRad, gearBgPaint)
                canvas.drawRoundRect(g, gRad, gRad, gearBorderPaint)
                val iconR = (minOf(g.width(), g.height()) * 0.30f).coerceAtLeast(dp(4f))
                GearIconDrawer.draw(canvas, g.centerX(), g.centerY(), iconR, Color.parseColor("#E2E8F0"))
            }
        }
    }

    private fun drawTapToDisplayOverlay(canvas: Canvas, r: RectF, gearRect: RectF, rawLabel: String) {
        val maxPillW = (r.width() - dp(10f)).coerceAtLeast(dp(32f))
        val maxTextW = (maxPillW - dp(20f)).coerceAtLeast(dp(16f))
        var ts = sp(13f)
        tapOverlayTextPaint.textSize = ts
        var textW = tapOverlayTextPaint.measureText(rawLabel)
        if (textW > maxTextW && textW > 0f) {
            ts = (ts * (maxTextW / textW)).coerceAtLeast(sp(9f))
            tapOverlayTextPaint.textSize = ts
            textW = tapOverlayTextPaint.measureText(rawLabel)
        }
        val label = if (textW > maxTextW) {
            TextUtils.ellipsize(rawLabel, tapOverlayTextPaint, maxTextW, TextUtils.TruncateAt.END).toString()
        } else {
            rawLabel
        }
        val finalTextW = tapOverlayTextPaint.measureText(label)
        val fm = tapOverlayTextPaint.fontMetrics
        val textH = fm.descent - fm.ascent
        val pillW = (finalTextW + dp(22f)).coerceAtMost(maxPillW)
        val pillH = (textH + dp(12f)).coerceAtMost((r.height() - dp(8f)).coerceAtLeast(dp(20f)))

        var cy = r.centerY()
        val topIfCentered = cy - pillH * 0.5f
        val pillLeft = r.centerX() - pillW * 0.5f
        val pillRight = r.centerX() + pillW * 0.5f
        if (topIfCentered < gearRect.bottom + dp(2f) && pillRight > gearRect.left - dp(2f) && pillLeft < gearRect.right + dp(2f)) {
            val nudgedCy = (gearRect.bottom + dp(4f) + pillH * 0.5f)
            if (nudgedCy + pillH * 0.5f <= r.bottom - dp(4f)) {
                cy = nudgedCy
            }
        }
        val pillRect = RectF(r.centerX() - pillW * 0.5f, cy - pillH * 0.5f, r.centerX() + pillW * 0.5f, cy + pillH * 0.5f)
        val pillRadius = pillH * 0.5f
        canvas.drawRoundRect(pillRect, pillRadius, pillRadius, tapOverlayBgPaint)
        canvas.drawRoundRect(pillRect, pillRadius, pillRadius, tapOverlayBorderPaint)
        val baseline = cy - (fm.ascent + fm.descent) * 0.5f
        canvas.drawText(label, r.centerX(), baseline, tapOverlayTextPaint)
    }

    private fun drawLegend(canvas: Canvas, viewWidth: Float, s: AppStrings) {
        val yText = dp(18f)
        val swSize = dp(9f)
        val ySw = yText - swSize + dp(1f)

        val hint = s.legendHint
        val virtText = s.legendVirtual
        val physText = s.legendPhysical

        val origSize = legendTextPaint.textSize
        var ts = sp(11f)
        legendTextPaint.textSize = ts
        val fixedSpacing = dp(14f) + dp(12f) + dp(4f) + swSize + dp(10f) + dp(4f) + swSize + dp(10f)
        val totalTextW = legendTextPaint.measureText(hint) + legendTextPaint.measureText(virtText) + legendTextPaint.measureText(physText)
        if (totalTextW + fixedSpacing > viewWidth && totalTextW > 0f) {
            val availForText = (viewWidth - fixedSpacing).coerceAtLeast(dp(40f))
            ts = (ts * (availForText / totalTextW)).coerceAtLeast(sp(8.5f))
            legendTextPaint.textSize = ts
        }

        val hintW = legendTextPaint.measureText(hint)
        val virtW = legendTextPaint.measureText(virtText)
        val physW = legendTextPaint.measureText(physText)

        var x = viewWidth - dp(14f) - hintW
        canvas.drawText(hint, x, yText, legendTextPaint)

        x -= dp(12f) + virtW
        canvas.drawText(virtText, x, yText, legendTextPaint)
        x -= dp(4f) + swSize
        legendSwatchPaint.color = Color.parseColor("#38BDF8")
        canvas.drawRoundRect(RectF(x, ySw, x + swSize, ySw + swSize), dp(2f), dp(2f), legendSwatchPaint)

        x -= dp(10f) + physW
        canvas.drawText(physText, x, yText, legendTextPaint)
        x -= dp(4f) + swSize
        legendSwatchPaint.color = Color.parseColor("#FBBF24")
        canvas.drawRoundRect(RectF(x, ySw, x + swSize, ySw + swSize), dp(2f), dp(2f), legendSwatchPaint)
        legendTextPaint.textSize = origSize
    }
}
