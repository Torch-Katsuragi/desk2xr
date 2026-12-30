package com.k_root.desk2xr

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.DashPathEffect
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
import android.view.ViewConfiguration

import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.roundToInt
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

object MonitorLayoutSolver {
    private data class RectI(
        val id: String,
        val w: Int,
        val h: Int,
        var x: Int,
        var y: Int,
        val isPrimary: Boolean
    )

    private fun overlaps(ax: Int, ay: Int, aw: Int, ah: Int, bx: Int, by: Int, bw: Int, bh: Int): Boolean =
        maxOf(ax, bx) < minOf(ax + aw, bx + bw) && maxOf(ay, by) < minOf(ay + ah, by + bh)

    private fun minSharedEdge(lenA: Int, lenB: Int): Int =
        maxOf(1, minOf(64, minOf(lenA, lenB) / 4))

    private fun touches(ax: Int, ay: Int, aw: Int, ah: Int, bx: Int, by: Int, bw: Int, bh: Int): Boolean {
        if (ax + aw == bx || bx + bw == ax) {
            if (minOf(ay + ah, by + bh) - maxOf(ay, by) >= minSharedEdge(ah, bh)) return true
        }
        if (ay + ah == by || by + bh == ay) {
            if (minOf(ax + aw, bx + bw) - maxOf(ax, bx) >= minSharedEdge(aw, bw)) return true
        }
        return false
    }

    private fun snapToPlaced(
        w: Int, h: Int, rawX: Int, rawY: Int,
        placed: List<RectI>, useAlignMagnet: Boolean
    ): Pair<Int, Int> {
        if (placed.isEmpty()) return rawX to rawY
        val alignThresh = if (useAlignMagnet) minOf(140, minOf(w, h) / 5) else 0

        var bestX = rawX
        var bestY = rawY
        var bestDist2 = Long.MAX_VALUE
        var hasBest = false

        fun consider(cx: Int, cy: Int) {
            for (p in placed) {
                if (overlaps(cx, cy, w, h, p.x, p.y, p.w, p.h)) return
            }
            var touchesAny = false
            for (p in placed) {
                if (touches(cx, cy, w, h, p.x, p.y, p.w, p.h)) {
                    touchesAny = true
                    break
                }
            }
            if (!touchesAny) return
            val dx = (cx - rawX).toLong()
            val dy = (cy - rawY).toLong()
            val d2 = dx * dx + dy * dy
            if (!hasBest || d2 < bestDist2) {
                hasBest = true
                bestX = cx
                bestY = cy
                bestDist2 = d2
            }
        }

        for (b in placed) {
            val minOvY = minSharedEdge(h, b.h)
            val yMin = b.y - h + minOvY
            val yMax = b.y + b.h - minOvY
            if (yMin <= yMax) {
                var magnetY = rawY.coerceIn(yMin, yMax)
                if (alignThresh > 0) {
                    val anchors = intArrayOf(b.y, b.y + b.h - h, b.y + (b.h - h) / 2)
                    for (ay in anchors) {
                        if (ay in yMin..yMax && abs(rawY - ay) <= alignThresh) {
                            magnetY = ay
                            break
                        }
                    }
                }
                val yCands = ArrayList<Int>(4 + placed.size * 4)
                yCands.add(magnetY)
                yCands.add(b.y)
                yCands.add(b.y + b.h - h)
                yCands.add(b.y + (b.h - h) / 2)
                for (c in placed) {
                    yCands.add(c.y - h)
                    yCands.add(c.y + c.h)
                    yCands.add(c.y)
                    yCands.add(c.y + c.h - h)
                }
                for (cy in yCands) {
                    if (cy in yMin..yMax) {
                        consider(b.x - w, cy)
                        consider(b.x + b.w, cy)
                    }
                }
            }

            val minOvX = minSharedEdge(w, b.w)
            val xMin = b.x - w + minOvX
            val xMax = b.x + b.w - minOvX
            if (xMin <= xMax) {
                var magnetX = rawX.coerceIn(xMin, xMax)
                if (alignThresh > 0) {
                    val anchors = intArrayOf(b.x, b.x + b.w - w, b.x + (b.w - w) / 2)
                    for (ax in anchors) {
                        if (ax in xMin..xMax && abs(rawX - ax) <= alignThresh) {
                            magnetX = ax
                            break
                        }
                    }
                }
                val xCands = ArrayList<Int>(4 + placed.size * 4)
                xCands.add(magnetX)
                xCands.add(b.x)
                xCands.add(b.x + b.w - w)
                xCands.add(b.x + (b.w - w) / 2)
                for (c in placed) {
                    xCands.add(c.x - w)
                    xCands.add(c.x + c.w)
                    xCands.add(c.x)
                    xCands.add(c.x + c.w - w)
                }
                for (cx in xCands) {
                    if (cx in xMin..xMax) {
                        consider(cx, b.y - h)
                        consider(cx, b.y + b.h)
                    }
                }
            }
        }

        if (hasBest) return bestX to bestY
        var maxRight = placed[0].x + placed[0].w
        var refY = placed[0].y
        for (p in placed) {
            if (p.x + p.w > maxRight) {
                maxRight = p.x + p.w
                refY = p.y
            }
        }
        return maxRight to refY
    }

    fun solveDragPreview(
        baseMonitors: List<MonitorItem>,
        draggedId: String,
        rawDeskX: Int,
        rawDeskY: Int
    ): Map<String, Pair<Int, Int>> {
        if (baseMonitors.isEmpty()) return emptyMap()
        if (baseMonitors.size == 1) return mapOf(baseMonitors[0].id to (0 to 0))

        val statics = baseMonitors
            .filter { it.id != draggedId }
            .sortedByDescending { it.isPrimary }
            .map { RectI(it.id, it.width, it.height, it.x, it.y, it.isPrimary) }
        val draggedItem = baseMonitors.firstOrNull { it.id == draggedId }
            ?: return baseMonitors.associate { it.id to (it.x to it.y) }

        val placed = ArrayList<RectI>(baseMonitors.size)
        if (statics.isNotEmpty()) {
            val used = BooleanArray(statics.size)
            used[0] = true
            placed.add(statics[0])
            while (placed.size < statics.size) {
                var added = true
                while (added) {
                    added = false
                    for (i in statics.indices) {
                        if (used[i]) continue
                        val c = statics[i]
                        var ov = false
                        var tch = false
                        for (p in placed) {
                            if (overlaps(c.x, c.y, c.w, c.h, p.x, p.y, p.w, p.h)) {
                                ov = true
                                break
                            }
                            if (touches(c.x, c.y, c.w, c.h, p.x, p.y, p.w, p.h)) {
                                tch = true
                            }
                        }
                        if (!ov && tch) {
                            used[i] = true
                            placed.add(c)
                            added = true
                        }
                    }
                }
                if (placed.size >= statics.size) break
                var bestIdx = -1
                var bestPos = 0 to 0
                var bestD2 = Long.MAX_VALUE
                for (i in statics.indices) {
                    if (used[i]) continue
                    val c = statics[i]
                    val sp = snapToPlaced(c.w, c.h, c.x, c.y, placed, useAlignMagnet = false)
                    val dx = (sp.first - c.x).toLong()
                    val dy = (sp.second - c.y).toLong()
                    val d2 = dx * dx + dy * dy
                    if (bestIdx < 0 || d2 < bestD2) {
                        bestIdx = i
                        bestPos = sp
                        bestD2 = d2
                    }
                }
                if (bestIdx < 0) break
                used[bestIdx] = true
                statics[bestIdx].x = bestPos.first
                statics[bestIdx].y = bestPos.second
                placed.add(statics[bestIdx])
            }
        }

        val (dxSnap, dySnap) = snapToPlaced(
            draggedItem.width, draggedItem.height, rawDeskX, rawDeskY,
            placed, useAlignMagnet = true
        )
        val out = LinkedHashMap<String, Pair<Int, Int>>(baseMonitors.size)
        for (p in placed) {
            out[p.id] = p.x to p.y
        }
        out[draggedItem.id] = dxSnap to dySnap
        return out
    }

    fun normalizeToPrimary(
        baseMonitors: List<MonitorItem>,
        coordsMap: Map<String, Pair<Int, Int>>
    ): List<MonitorPositionSpec> {
        val anchor = baseMonitors.firstOrNull { it.isPrimary } ?: baseMonitors.firstOrNull() ?: return emptyList()
        val (px, py) = coordsMap[anchor.id] ?: (anchor.x to anchor.y)
        return baseMonitors.map { m ->
            val (mx, my) = coordsMap[m.id] ?: (m.x to m.y)
            MonitorPositionSpec(m.id, mx - px, my - py)
        }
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
    private var hostAccentColor: Int = Color.parseColor("#3B82F6")
    private val thumbnails = HashMap<String, Bitmap>()
    private var boxes: List<MonitorBox> = emptyList()

    var activeGearMonitorId: String? = null
        set(value) {
            if (field != value) {
                field = value
                invalidate()
            }
        }
    var drawOuterFrame: Boolean = false
        set(value) {
            if (field != value) {
                field = value
                invalidate()
            }
        }

    var onMonitorTap: ((MonitorItem) -> Unit)? = null
    var onMonitorGearTap: ((MonitorItem) -> Unit)? = null
    var onOutsideGearTap: (() -> Unit)? = null
    var onMonitorLayoutChanged: ((List<MonitorPositionSpec>) -> Unit)? = null
    var onBoxesUpdated: ((Map<String, RectF>) -> Unit)? = null

    fun getThumbnail(id: String): Bitmap? = thumbnails[id]?.takeIf { !it.isRecycled }

    private var dragCandidate: MonitorBox? = null
    private var isDragging = false
    private var downX = 0f
    private var downY = 0f
    private var dragScale = 1f
    private var dragMinX = 0f
    private var dragMinY = 0f
    private var dragOffsetX = 0f
    private var dragOffsetY = 0f
    private var dragGap = 0f
    private var dragBaseMonitors: List<MonitorItem> = emptyList()
    private var dragSolvedMap: Map<String, Pair<Int, Int>> = emptyMap()
    private val dragFloatingRect = RectF()
    private val dragSnappedRect = RectF()
    private val touchSlopPx = maxOf(
        ViewConfiguration.get(context).scaledTouchSlop.toFloat(),
        TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, 12f, resources.displayMetrics)
    )

    private fun dp(v: Float): Float = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v, resources.displayMetrics
    )

    private fun sp(v: Float): Float = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_SP, v, resources.displayMetrics
    )

    private val stageBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#16171A")
        style = Paint.Style.FILL
    }
    private val stageBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#2A2C30")
        style = Paint.Style.STROKE
        strokeWidth = dp(1.2f)
    }
    private val thumbPlaceholderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#1E2024")
        style = Paint.Style.FILL
    }
    private val bmpPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    private val dimVeilPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#780B0C0E")
        style = Paint.Style.FILL
    }
    private val tapOverlayBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#880B0C0E")
        style = Paint.Style.FILL
    }
    private val tapOverlayBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#38FFFFFF")
        style = Paint.Style.STROKE
        strokeWidth = dp(1f)
    }
    private val tapOverlayTextPaint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#F1F3F4")
        textSize = sp(13f)
        typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
        textAlign = Paint.Align.CENTER
    }
    private val resBadgeBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#CC111214")
        style = Paint.Style.FILL
    }
    private val resBadgeBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#38FFFFFF")
        style = Paint.Style.STROKE
        strokeWidth = dp(0.9f)
    }
    private val resBadgeTextPaint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#E8EAED")
        textSize = sp(10.5f)
        typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
        textAlign = Paint.Align.CENTER
    }
    private val mainBadgeBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
    }
    private val mainBadgeTextPaint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#111214")
        textSize = sp(9.5f)
        typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
        textAlign = Paint.Align.CENTER
    }
    private val glowPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = dp(6.5f)
    }
    private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
    }
    private val cardVirtualDash = DashPathEffect(floatArrayOf(dp(8.5f), dp(5.5f)), 0f)
    private val legendVirtualDash = DashPathEffect(floatArrayOf(dp(3.4f), dp(2.4f)), 0f)
    private val legendTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#9AA0A6")
        textSize = sp(11f)
    }
    private val legendStrokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = dp(1.8f)
    }

    private fun withAlpha(color: Int, alpha: Int): Int = Color.argb(
        alpha.coerceIn(0, 255),
        Color.red(color),
        Color.green(color),
        Color.blue(color)
    )
    private val emptyTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#6E737B")
        textSize = sp(14f)
        textAlign = Paint.Align.CENTER
    }
    private val gearBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#D916171A")
        style = Paint.Style.FILL
    }
    private val gearActiveBgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#E2E4E9")
        style = Paint.Style.FILL
    }
    private val gearBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#44474C")
        style = Paint.Style.STROKE
        strokeWidth = dp(1.1f)
    }
    private val snapSlotFillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#2E38BDF8")
        style = Paint.Style.FILL
    }
    private val snapSlotBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#E638BDF8")
        style = Paint.Style.STROKE
        strokeWidth = dp(2.2f)
        pathEffect = DashPathEffect(floatArrayOf(dp(8f), dp(5f)), 0f)
    }
    private val dragShadowPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#88000000")
        style = Paint.Style.FILL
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
            if (isDragging) return
            for (i in boxes.indices.reversed()) {
                val b = boxes[i]
                if (b.gearHitRect.contains(e.x, e.y)) {
                    dragCandidate = null
                    isDragging = false
                    performHapticFeedback(HapticFeedbackConstants.LONG_PRESS)
                    onMonitorGearTap?.invoke(b.monitor)
                    return
                }
            }
            val hit = findHit(e.x, e.y) ?: return
            dragCandidate = null
            isDragging = false
            performHapticFeedback(HapticFeedbackConstants.LONG_PRESS)
            onMonitorGearTap?.invoke(hit.monitor)
        }
    })

    fun setState(newMonitors: List<MonitorItem>, newOpenIds: Set<String>, accentColor: Int = hostAccentColor) {
        openIds = newOpenIds
        hostAccentColor = accentColor
        if (isDragging) {
            invalidate()
            return
        }
        for (m in newMonitors) {
            val bmp = thumbnails[m.id]
            if (bmp != null && m.width > 0 && m.height > 0 && bmp.width > 0 && bmp.height > 0) {
                val mr = m.width.toFloat() / m.height.toFloat()
                val br = bmp.width.toFloat() / bmp.height.toFloat()
                if (kotlin.math.abs(mr / br - 1f) > 0.12f) {
                    thumbnails.remove(m.id)
                }
            }
        }
        monitors = newMonitors
        computeRects()
        invalidate()
    }

    fun setHostAccentColor(accentColor: Int) {
        if (hostAccentColor != accentColor) {
            hostAccentColor = accentColor
            invalidate()
        }
    }

    fun updateThumbnails(updated: Map<String, Bitmap>) {
        thumbnails.putAll(updated)
        invalidate()
    }

    fun replaceThumbnails(updated: Map<String, Bitmap>) {
        thumbnails.clear()
        for ((id, bmp) in updated) {
            if (!bmp.isRecycled) {
                thumbnails[id] = bmp
            }
        }
        invalidate()
    }

    fun clearThumbnails() {
        if (thumbnails.isNotEmpty()) {
            thumbnails.clear()
            invalidate()
        }
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        computeRects()
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                isDragging = false
                dragCandidate = null
                if (activeGearMonitorId == null && monitors.size >= 2 && dragScale > 0f) {
                    val onGear = boxes.any { it.gearHitRect.contains(event.x, event.y) }
                    if (!onGear) {
                        val hit = findHit(event.x, event.y)
                        if (hit != null) {
                            dragCandidate = hit
                            downX = event.x
                            downY = event.y
                            dragBaseMonitors = monitors.toList()
                        }
                    }
                }
            }
            MotionEvent.ACTION_MOVE -> {
                val cand = dragCandidate
                if (cand != null) {
                    val dxView = event.x - downX
                    val dyView = event.y - downY
                    if (!isDragging && hypot(dxView, dyView) > touchSlopPx) {
                        isDragging = true
                        parent?.requestDisallowInterceptTouchEvent(true)
                        val cancelEv = MotionEvent.obtain(event).apply { action = MotionEvent.ACTION_CANCEL }
                        gestureDetector.onTouchEvent(cancelEv)
                        cancelEv.recycle()
                        performHapticFeedback(HapticFeedbackConstants.LONG_PRESS)
                    }
                    if (isDragging) {
                        val rawDeskX = cand.monitor.x + (dxView / dragScale).roundToInt()
                        val rawDeskY = cand.monitor.y + (dyView / dragScale).roundToInt()
                        dragSolvedMap = MonitorLayoutSolver.solveDragPreview(
                            dragBaseMonitors, cand.monitor.id, rawDeskX, rawDeskY
                        )
                        dragFloatingRect.set(cand.rect)
                        dragFloatingRect.offset(dxView, dyView)
                        val snapped = dragSolvedMap[cand.monitor.id]
                        if (snapped != null) {
                            projectMonitorRect(snapped.first, snapped.second, cand.monitor.width, cand.monitor.height, dragSnappedRect)
                        } else {
                            dragSnappedRect.set(cand.rect)
                        }
                        invalidate()
                        return true
                    }
                }
            }
            MotionEvent.ACTION_UP -> {
                val cand = dragCandidate
                if (isDragging && cand != null) {
                    val specs = MonitorLayoutSolver.normalizeToPrimary(dragBaseMonitors, dragSolvedMap)
                    val baseSpecs = MonitorLayoutSolver.normalizeToPrimary(
                        dragBaseMonitors,
                        dragBaseMonitors.associate { it.id to (it.x to it.y) }
                    )
                    isDragging = false
                    dragCandidate = null
                    parent?.requestDisallowInterceptTouchEvent(false)
                    if (specs != baseSpecs && specs.isNotEmpty()) {
                        performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP)
                        val byId = specs.associateBy { it.id }
                        monitors = dragBaseMonitors.map { m ->
                            val p = byId[m.id]
                            if (p != null) m.copy(x = p.x, y = p.y) else m
                        }
                        computeRects()
                        invalidate()
                        onMonitorLayoutChanged?.invoke(specs)
                    } else {
                        invalidate()
                    }
                    return true
                }
                isDragging = false
                dragCandidate = null
            }
            MotionEvent.ACTION_CANCEL -> {
                if (isDragging) {
                    isDragging = false
                    dragCandidate = null
                    parent?.requestDisallowInterceptTouchEvent(false)
                    computeRects()
                    invalidate()
                } else {
                    dragCandidate = null
                }
            }
        }
        return gestureDetector.onTouchEvent(event) || super.onTouchEvent(event)
    }

    private fun projectMonitorRect(mx: Int, my: Int, mw: Int, mh: Int, out: RectF) {
        val l = dragOffsetX + (mx - dragMinX) * dragScale + dragGap
        val t = dragOffsetY + (my - dragMinY) * dragScale + dragGap
        val r = dragOffsetX + (mx + mw - dragMinX) * dragScale - dragGap
        val b = dragOffsetY + (my + mh - dragMinY) * dragScale - dragGap
        out.set(l, t, maxOf(l + dp(16f), r), maxOf(t + dp(12f), b))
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
        dragScale = scale
        dragMinX = minX
        dragMinY = minY
        dragOffsetX = offsetX
        dragOffsetY = offsetY
        dragGap = gap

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

        if (drawOuterFrame) {
            val stageRect = RectF(dp(1f), dp(1f), w - dp(1f), h - dp(1f))
            val stageRadius = dp(14f)
            canvas.drawRoundRect(stageRect, stageRadius, stageRadius, stageBgPaint)
            canvas.drawRoundRect(stageRect, stageRadius, stageRadius, stageBorderPaint)
        }

        val s = AppI18n.s(context)
        drawLegend(canvas, w, s)

        if (boxes.isEmpty()) {
            canvas.drawText(s.loadingDisplays, w / 2f, h / 2f, emptyTextPaint)
            return
        }

        val cardRadius = dp(10f)
        val clipPath = Path()
        val srcRect = Rect()

        fun drawMonitorCard(m: MonitorItem, r: RectF, gearRect: RectF, showGearAndOverlay: Boolean, isDraggedCard: Boolean) {
            val isActive = m.id in openIds
            if (isDraggedCard) {
                val shadowR = RectF(r).apply { offset(dp(3f), dp(5f)) }
                canvas.drawRoundRect(shadowR, cardRadius, cardRadius, dragShadowPaint)
            } else if (isActive) {
                glowPaint.color = withAlpha(hostAccentColor, 72)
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

            if (!isActive && !isDraggedCard) {
                canvas.drawRect(r, dimVeilPaint)
            }
            canvas.restore()

            if (isDraggedCard) {
                strokePaint.pathEffect = null
                strokePaint.color = Color.parseColor("#F1F3F4")
                strokePaint.strokeWidth = dp(3.0f)
            } else {
                strokePaint.color = if (isActive) hostAccentColor else withAlpha(hostAccentColor, 130)
                strokePaint.strokeWidth = dp(if (isActive) 3.4f else 2.0f)
                strokePaint.pathEffect = if (m.isVirtual) cardVirtualDash else null
            }
            canvas.drawRoundRect(r, cardRadius, cardRadius, strokePaint)
            strokePaint.pathEffect = null

            var mainBadgeRect: RectF? = null
            var leftLimit = r.left + dp(6f)
            if (m.isPrimary && r.width() >= dp(52f) && r.height() >= dp(26f)) {
                mainBadgeRect = drawMainBadge(canvas, r, isActive)
                leftLimit = mainBadgeRect.right + dp(5f)
            }

            var resBadgeRect: RectF? = null
            if (r.width() >= dp(46f) && r.height() >= dp(26f) && m.width > 0 && m.height > 0 &&
                (r.right - dp(6f) - leftLimit) >= dp(44f)
            ) {
                resBadgeRect = drawResolutionBadge(canvas, r, "${m.width}x${m.height}", leftLimit)
            }

            if (showGearAndOverlay && !isActive && r.width() >= dp(52f) && r.height() >= dp(32f)) {
                drawTapToDisplayOverlay(canvas, r, gearRect, mainBadgeRect, resBadgeRect, s.tapToDisplay)
            }

            if (showGearAndOverlay) {
                val gearSelected = (m.id == activeGearMonitorId)
                val gRad = dp(7f)
                canvas.drawRoundRect(gearRect, gRad, gRad, if (gearSelected) gearActiveBgPaint else gearBgPaint)
                canvas.drawRoundRect(gearRect, gRad, gRad, gearBorderPaint)
                val iconR = (minOf(gearRect.width(), gearRect.height()) * 0.30f).coerceAtLeast(dp(4f))
                val iconColor = if (gearSelected) Color.parseColor("#111214") else Color.parseColor("#E8EAED")
                GearIconDrawer.draw(canvas, gearRect.centerX(), gearRect.centerY(), iconR, iconColor)
            }
        }

        val dragged = dragCandidate
        if (isDragging && dragged != null) {
            val tmpRect = RectF()
            val emptyGear = RectF()
            for (box in boxes) {
                val m = box.monitor
                if (m.id == dragged.monitor.id) continue
                val pos = dragSolvedMap[m.id] ?: (m.x to m.y)
                projectMonitorRect(pos.first, pos.second, m.width, m.height, tmpRect)
                drawMonitorCard(m, tmpRect, emptyGear, showGearAndOverlay = false, isDraggedCard = false)
            }
            snapSlotFillPaint.color = withAlpha(hostAccentColor, 46)
            snapSlotBorderPaint.color = withAlpha(hostAccentColor, 230)
            canvas.drawRoundRect(dragSnappedRect, cardRadius, cardRadius, snapSlotFillPaint)
            canvas.drawRoundRect(dragSnappedRect, cardRadius, cardRadius, snapSlotBorderPaint)

            val drawDragRect = RectF(dragFloatingRect)
            val dist = hypot(drawDragRect.centerX() - dragSnappedRect.centerX(), drawDragRect.centerY() - dragSnappedRect.centerY())
            val snapBlendDist = dp(16f)
            if (dist < snapBlendDist) {
                val t = 1f - (dist / snapBlendDist) * 0.5f
                drawDragRect.set(
                    drawDragRect.left + (dragSnappedRect.left - drawDragRect.left) * t,
                    drawDragRect.top + (dragSnappedRect.top - drawDragRect.top) * t,
                    drawDragRect.right + (dragSnappedRect.right - drawDragRect.right) * t,
                    drawDragRect.bottom + (dragSnappedRect.bottom - drawDragRect.bottom) * t
                )
            }
            drawMonitorCard(dragged.monitor, drawDragRect, emptyGear, showGearAndOverlay = false, isDraggedCard = true)
            return
        }

        for (box in boxes) {
            drawMonitorCard(box.monitor, box.rect, box.gearDrawRect, showGearAndOverlay = true, isDraggedCard = false)
        }
    }

    private fun drawMainBadge(canvas: Canvas, r: RectF, isActive: Boolean): RectF {
        val inset = dp(6f)
        val maxBadgeW = (r.width() - inset * 2f).coerceAtLeast(dp(24f))
        var ts = sp(9.5f)
        mainBadgeTextPaint.textSize = ts
        var textW = mainBadgeTextPaint.measureText("MAIN")
        val maxTextW = (maxBadgeW - dp(8f)).coerceAtLeast(dp(14f))
        if (textW > maxTextW && textW > 0f) {
            ts = (ts * (maxTextW / textW)).coerceAtLeast(sp(7.5f))
            mainBadgeTextPaint.textSize = ts
            textW = mainBadgeTextPaint.measureText("MAIN")
        }
        val fm = mainBadgeTextPaint.fontMetrics
        val textH = fm.descent - fm.ascent
        val pillW = (textW + dp(10f)).coerceAtMost(maxBadgeW)
        val pillH = (textH + dp(5f)).coerceAtMost((r.height() - inset * 2f).coerceAtLeast(dp(13f)))
        val pillRect = RectF(
            r.left + inset,
            r.bottom - inset - pillH,
            r.left + inset + pillW,
            r.bottom - inset
        )
        val rad = dp(5f)
        mainBadgeBgPaint.color = if (isActive) hostAccentColor else withAlpha(hostAccentColor, 185)
        canvas.drawRoundRect(pillRect, rad, rad, mainBadgeBgPaint)
        val baseline = pillRect.centerY() - (fm.ascent + fm.descent) * 0.5f
        canvas.drawText("MAIN", pillRect.centerX(), baseline, mainBadgeTextPaint)
        return pillRect
    }

    private fun drawResolutionBadge(canvas: Canvas, r: RectF, rawText: String, leftLimitX: Float): RectF {
        val inset = dp(6f)
        val maxBadgeW = (r.right - inset - leftLimitX).coerceAtLeast(dp(28f))
        val maxTextW = (maxBadgeW - dp(10f)).coerceAtLeast(dp(16f))
        var ts = sp(10.5f)
        resBadgeTextPaint.textSize = ts
        var textW = resBadgeTextPaint.measureText(rawText)
        if (textW > maxTextW && textW > 0f) {
            ts = (ts * (maxTextW / textW)).coerceAtLeast(sp(8f))
            resBadgeTextPaint.textSize = ts
            textW = resBadgeTextPaint.measureText(rawText)
        }
        val label = if (textW > maxTextW) {
            TextUtils.ellipsize(rawText, resBadgeTextPaint, maxTextW, TextUtils.TruncateAt.END).toString()
        } else {
            rawText
        }
        val finalW = resBadgeTextPaint.measureText(label)
        val fm = resBadgeTextPaint.fontMetrics
        val textH = fm.descent - fm.ascent
        val pillW = (finalW + dp(10f)).coerceAtMost(maxBadgeW)
        val pillH = (textH + dp(6f)).coerceAtMost((r.height() - inset * 2f).coerceAtLeast(dp(14f)))
        val pillRect = RectF(
            r.right - inset - pillW,
            r.bottom - inset - pillH,
            r.right - inset,
            r.bottom - inset
        )
        val rad = dp(5f)
        canvas.drawRoundRect(pillRect, rad, rad, resBadgeBgPaint)
        canvas.drawRoundRect(pillRect, rad, rad, resBadgeBorderPaint)
        val baseline = pillRect.centerY() - (fm.ascent + fm.descent) * 0.5f
        canvas.drawText(label, pillRect.centerX(), baseline, resBadgeTextPaint)
        return pillRect
    }

    private fun drawTapToDisplayOverlay(
        canvas: Canvas,
        r: RectF,
        gearRect: RectF,
        mainBadgeRect: RectF?,
        resBadgeRect: RectF?,
        rawLabel: String,
    ) {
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
        val bottomBlockerTop = listOfNotNull(
            mainBadgeRect?.takeIf { pillRight > it.left - dp(2f) && pillLeft < it.right + dp(2f) }?.top,
            resBadgeRect?.takeIf { pillRight > it.left - dp(2f) && pillLeft < it.right + dp(2f) }?.top
        ).minOrNull()
        if (bottomBlockerTop != null && cy + pillH * 0.5f > bottomBlockerTop - dp(3f)) {
            val nudgedUp = bottomBlockerTop - dp(4f) - pillH * 0.5f
            if (nudgedUp - pillH * 0.5f >= gearRect.bottom + dp(2f)) {
                cy = nudgedUp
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
        val swW = dp(14f)
        val swH = dp(9.5f)
        val ySw = yText - swH + dp(1f)

        val hint = s.legendHint
        val virtText = s.legendVirtual
        val physText = s.legendPhysical

        val origSize = legendTextPaint.textSize
        var ts = sp(11f)
        legendTextPaint.textSize = ts
        val fixedSpacing = dp(14f) + dp(12f) + dp(4f) + swW + dp(10f) + dp(4f) + swW + dp(10f)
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
        x -= dp(4f) + swW
        legendStrokePaint.color = hostAccentColor
        legendStrokePaint.pathEffect = legendVirtualDash
        canvas.drawRoundRect(RectF(x, ySw, x + swW, ySw + swH), dp(2.2f), dp(2.2f), legendStrokePaint)

        x -= dp(10f) + physW
        canvas.drawText(physText, x, yText, legendTextPaint)
        x -= dp(4f) + swW
        legendStrokePaint.color = hostAccentColor
        legendStrokePaint.pathEffect = null
        canvas.drawRoundRect(RectF(x, ySw, x + swW, ySw + swH), dp(2.2f), dp(2.2f), legendStrokePaint)
        legendTextPaint.textSize = origSize
    }
}
