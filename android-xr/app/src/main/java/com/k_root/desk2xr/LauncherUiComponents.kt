package com.k_root.desk2xr

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.text.TextUtils
import android.util.TypedValue
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewConfiguration
import android.widget.Button
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import kotlin.math.abs
import kotlin.math.roundToInt

internal enum class TabTransportKind { NONE, USB, WIFI }

internal object LauncherTabColors {
    const val TAB_DECK_BG = "#1E2026"
    const val TAB_DECK_BORDER = "#383C47"
    const val TAB_ACTIVE_BORDER = "#4A505E"
    const val TAB_INACTIVE_BG = "#15171C"
    const val TAB_INACTIVE_BORDER = "#282B33"
    const val HOST_READY_ICON_HEX = "#767C86"
    const val HOST_READY_TEXT_HEX = "#848A94"
    const val HOST_CONNECTED_INACTIVE_TEXT_HEX = "#C8D0DC"
}

internal fun Context.dpPx(v: Int): Int = TypedValue.applyDimension(
    TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics
).toInt()

internal fun Context.applyPillButtonStyle(
    btn: Button,
    bgHex: String,
    fgColor: Int,
    cornerDp: Int = 10,
    strokeHex: String? = null
) {
    btn.setTextColor(fgColor)
    btn.background = GradientDrawable().apply {
        setColor(Color.parseColor(bgHex))
        cornerRadius = dpPx(cornerDp).toFloat()
        if (strokeHex != null) {
            setStroke(dpPx(1), Color.parseColor(strokeHex))
        }
    }
}

internal fun Context.buildPillButton(
    label: String,
    bgHex: String,
    fgColor: Int = Color.parseColor(MonochromeTokens.TEXT_PRIMARY),
    cornerDp: Int = 10,
    strokeHex: String? = null,
    onClick: () -> Unit
): Button = Button(this).apply {
    text = label
    textSize = 13f
    isAllCaps = false
    setPadding(dpPx(13), dpPx(8), dpPx(13), dpPx(8))
    minimumHeight = dpPx(38)
    minHeight = dpPx(38)
    applyPillButtonStyle(this, bgHex, fgColor, cornerDp, strokeHex)
    setOnClickListener { onClick() }
}

internal fun Context.buildHorizontalSpacer(widthDp: Int): View = View(this).apply {
    layoutParams = LinearLayout.LayoutParams(dpPx(widthDp), 1)
}

internal fun drawSpeakerVector(
    canvas: Canvas,
    cx: Float,
    cy: Float,
    boxSize: Float,
    color: Int,
    active: Boolean,
    p: Paint,
) {
    val u = boxSize * 0.48f
    p.color = color
    p.style = Paint.Style.FILL
    val cone = Path().apply {
        moveTo(cx - u * 0.85f, cy - u * 0.28f)
        lineTo(cx - u * 0.42f, cy - u * 0.28f)
        lineTo(cx + u * 0.08f, cy - u * 0.68f)
        lineTo(cx + u * 0.08f, cy + u * 0.68f)
        lineTo(cx - u * 0.42f, cy + u * 0.28f)
        lineTo(cx - u * 0.85f, cy + u * 0.28f)
        close()
    }
    canvas.drawPath(cone, p)

    p.style = Paint.Style.STROKE
    p.strokeWidth = (boxSize * 0.095f).coerceAtLeast(1.8f)
    p.strokeCap = Paint.Cap.ROUND
    if (active) {
        val r1 = u * 0.42f
        canvas.drawArc(
            RectF(cx + u * 0.05f - r1, cy - r1, cx + u * 0.05f + r1, cy + r1),
            -45f, 90f, false, p
        )
        val r2 = u * 0.78f
        canvas.drawArc(
            RectF(cx + u * 0.05f - r2, cy - r2, cx + u * 0.05f + r2, cy + r2),
            -48f, 96f, false, p
        )
    } else {
        val xL = cx + u * 0.34f
        val xR = cx + u * 0.82f
        val yT = cy - u * 0.24f
        val yB = cy + u * 0.24f
        canvas.drawLine(xL, yT, xR, yB, p)
        canvas.drawLine(xR, yT, xL, yB, p)
    }
}

internal fun drawMicVector(
    canvas: Canvas,
    cx: Float,
    cy: Float,
    boxSize: Float,
    color: Int,
    active: Boolean,
    p: Paint,
) {
    val u = boxSize * 0.48f
    val sw = (boxSize * 0.09f).coerceAtLeast(1.8f)
    p.color = color
    p.style = Paint.Style.FILL
    val capW = u * 0.32f
    val capTop = cy - u * 0.78f
    val capBot = cy + u * 0.14f
    canvas.drawRoundRect(RectF(cx - capW, capTop, cx + capW, capBot), capW, capW, p)

    p.style = Paint.Style.STROKE
    p.strokeWidth = sw
    p.strokeCap = Paint.Cap.ROUND
    val arcR = u * 0.56f
    canvas.drawArc(
        RectF(cx - arcR, cy - u * 0.36f, cx + arcR, cy + u * 0.48f),
        0f, 180f, false, p
    )
    canvas.drawLine(cx, cy + u * 0.48f, cx, cy + u * 0.80f, p)
    canvas.drawLine(cx - u * 0.34f, cy + u * 0.80f, cx + u * 0.34f, cy + u * 0.80f, p)

    if (!active) {
        p.strokeWidth = sw * 1.15f
        canvas.drawLine(cx - u * 0.76f, cy + u * 0.66f, cx + u * 0.76f, cy - u * 0.66f, p)
    }
}

internal class AudioIconButtonView(
    context: Context,
    private val isMic: Boolean,
    private val hasActiveVolume: () -> Boolean = { true },
) : View(context) {
    var iconActive: Boolean = false
        set(value) {
            if (field != value) {
                field = value
                invalidate()
            }
        }
    var activeOnOtherHost: Boolean = false
        set(value) {
            if (field != value) {
                field = value
                invalidate()
            }
        }
    private var hovered: Boolean = false

    private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
    }
    private val iconPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        strokeJoin = Paint.Join.ROUND
        strokeCap = Paint.Cap.ROUND
    }

    init {
        isClickable = true
        isFocusable = true
    }

    override fun onHoverChanged(hovered: Boolean) {
        super.onHoverChanged(hovered)
        if (this.hovered != hovered) {
            this.hovered = hovered
            invalidate()
        }
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width.toFloat()
        val h = height.toFloat()
        if (w <= 0f || h <= 0f) return
        val corner = context.dpPx(10).toFloat()
        val rect = RectF(context.dpPx(1).toFloat(), context.dpPx(1).toFloat(), w - context.dpPx(1), h - context.dpPx(1))

        val effectiveActive = iconActive && hasActiveVolume()
        val fgColor: Int
        when {
            effectiveActive && activeOnOtherHost -> {
                bgPaint.color = Color.parseColor(if (hovered) "#2F323A" else MonochromeTokens.SURFACE_CONTAINER_HIGH)
                borderPaint.color = Color.parseColor(MonochromeTokens.ACCENT_LIGHT)
                borderPaint.strokeWidth = context.dpPx(1).toFloat() * 1.5f
                fgColor = Color.parseColor(MonochromeTokens.TEXT_PRIMARY)
            }
            effectiveActive -> {
                bgPaint.color = Color.parseColor(if (hovered) "#F2F4F8" else MonochromeTokens.ACCENT_LIGHT)
                borderPaint.color = Color.TRANSPARENT
                borderPaint.strokeWidth = 0f
                fgColor = Color.parseColor(MonochromeTokens.ON_ACCENT_DARK)
            }
            else -> {
                bgPaint.color = Color.parseColor(if (hovered) "#2F323A" else MonochromeTokens.SURFACE_CONTAINER_HIGH)
                borderPaint.color = Color.parseColor(if (hovered) "#525763" else MonochromeTokens.BORDER_SUBTLE)
                borderPaint.strokeWidth = context.dpPx(1).toFloat()
                fgColor = Color.parseColor(if (hovered) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.TEXT_SECONDARY)
            }
        }
        bgPaint.style = Paint.Style.FILL
        canvas.drawRoundRect(rect, corner, corner, bgPaint)
        if (borderPaint.strokeWidth > 0f) {
            canvas.drawRoundRect(rect, corner, corner, borderPaint)
        }

        val box = minOf(w, h) * 0.56f
        val cx = w * 0.5f
        val cy = h * 0.5f
        if (isMic) {
            drawMicVector(canvas, cx, cy, box, fgColor, effectiveActive, iconPaint)
        } else {
            drawSpeakerVector(
                canvas, cx, cy, box, fgColor,
                active = effectiveActive,
                p = iconPaint
            )
        }
    }
}

/**
 * Shared monochrome value slider bar with optional unity/default reference notch ("--------|---"),
 * supporting both touch/pointer drag and mouse-wheel hover scrolling.
 */
internal open class ValueSliderBarView(
    context: Context,
    minVal: Int = 0,
    maxVal: Int = 200,
    stepVal: Int = 5,
    refVal: Int? = 100,
    var onValueChanged: (newValue: Int, persist: Boolean) -> Unit = { _, _ -> },
) : View(context) {
    var minValue: Int = minVal
        set(v) {
            field = v
            if (maxValue <= field) maxValue = field + 1
            value = value.coerceIn(field, maxValue)
            invalidate()
        }
    var maxValue: Int = maxOf(maxVal, minVal + 1)
        set(v) {
            field = maxOf(v, minValue + 1)
            value = value.coerceIn(minValue, field)
            invalidate()
        }
    var stepValue: Int = stepVal.coerceAtLeast(1)
        set(v) {
            field = v.coerceAtLeast(1)
        }
    var referenceValue: Int? = refVal
        set(v) {
            if (field != v) {
                field = v
                invalidate()
            }
        }
    var value: Int = (refVal ?: minVal).coerceIn(minValue, maxValue)
        set(v) {
            val c = v.coerceIn(minValue, maxValue)
            if (field != c) {
                field = c
                invalidate()
            }
        }
    var highlighted: Boolean = true
        set(v) {
            if (field != v) {
                field = v
                invalidate()
            }
        }
    var onUserInteraction: (() -> Unit)? = null
    var consumeOwnWheel: Boolean = true
    var meterLevelProvider: (() -> Float)? = null
        set(v) {
            field = v
            if (v == null) {
                smoothedMeter = 0f
                removeCallbacks(meterTickRunnable)
                meterAnimScheduled = false
            } else {
                scheduleNextMeterTick()
            }
            invalidate()
        }

    private var smoothedMeter: Float = 0f
    private var meterAnimScheduled: Boolean = false
    private val meterTickRunnable = object : Runnable {
        override fun run() {
            meterAnimScheduled = false
            if (meterLevelProvider != null && isAttachedToWindow && isShown && visibility == VISIBLE) {
                invalidate()
                scheduleNextMeterTick()
            }
        }
    }

    private fun scheduleNextMeterTick() {
        if (!meterAnimScheduled && meterLevelProvider != null && isAttachedToWindow && isShown && visibility == VISIBLE) {
            meterAnimScheduled = true
            postOnAnimation(meterTickRunnable)
        }
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        scheduleNextMeterTick()
    }

    override fun onDetachedFromWindow() {
        removeCallbacks(meterTickRunnable)
        meterAnimScheduled = false
        super.onDetachedFromWindow()
    }

    override fun onVisibilityChanged(changedView: View, visibility: Int) {
        super.onVisibilityChanged(changedView, visibility)
        if (visibility == VISIBLE) {
            scheduleNextMeterTick()
        } else {
            removeCallbacks(meterTickRunnable)
            meterAnimScheduled = false
        }
    }

    private val trackPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val thinActivePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val tickPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val thumbPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val thumbRingPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = context.dpPx(1).toFloat() * 1.4f
    }

    fun stepByWheelDelta(scrollDelta: Float): Int? {
        if (!isEnabled || scrollDelta == 0f || !scrollDelta.isFinite()) return null
        val dir = if (scrollDelta > 0f) 1 else -1
        val aligned = ((value.toFloat() / stepValue.toFloat()).roundToInt() * stepValue)
        var next = (aligned + dir * stepValue).coerceIn(minValue, maxValue)
        if (next == value && ((dir > 0 && value < maxValue) || (dir < 0 && value > minValue))) {
            next = (value + dir * stepValue).coerceIn(minValue, maxValue)
        }
        onUserInteraction?.invoke()
        if (next != value) {
            value = next
            onValueChanged(next, true)
        }
        return value
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width.toFloat()
        val h = height.toFloat()
        if (w <= context.dpPx(20) || h <= 0f) return
        val pad = context.dpPx(8).toFloat()
        val usableW = (w - pad * 2f).coerceAtLeast(1f)
        val cy = h * 0.5f
        val span = (maxValue - minValue).coerceAtLeast(1).toFloat()
        val frac = ((value - minValue).toFloat() / span).coerceIn(0f, 1f)
        val thumbX = pad + usableW * frac
        val meterFn = meterLevelProvider

        if (meterFn != null) {
            // Windows 11 Sound Settings style dual-weight waveform ratio bar:
            // - Left active portion (0 .. value * liveLevel): thick bold bright bar ("太字部分")
            // - Right active portion (value * liveLevel .. value): thin muted bar ("細字部分")
            // - Beyond thumb (value .. max): thin dark inactive track
            val targetLvl = meterFn.invoke().coerceIn(0f, 1f)
            smoothedMeter = if (targetLvl >= smoothedMeter) {
                smoothedMeter * 0.40f + targetLvl * 0.60f
            } else {
                smoothedMeter * 0.84f + targetLvl * 0.16f
            }
            if (smoothedMeter < 0.004f) smoothedMeter = 0f

            val thinH = (context.dpPx(4).toFloat() * 0.86f).coerceAtLeast(2.5f)
            val thinHalf = thinH * 0.5f
            trackPaint.color = Color.parseColor("#23262F")
            canvas.drawRoundRect(RectF(pad, cy - thinHalf, w - pad, cy + thinHalf), thinHalf, thinHalf, trackPaint)

            if (thumbX > pad + 1f) {
                thinActivePaint.color = Color.parseColor(if (highlighted) "#6E778A" else "#555C6B")
                canvas.drawRoundRect(RectF(pad, cy - thinHalf, thumbX, cy + thinHalf), thinHalf, thinHalf, thinActivePaint)

                val activeSpan = (thumbX - pad).coerceAtLeast(0f)
                val waveX = pad + activeSpan * smoothedMeter
                if (waveX > pad + 1.2f) {
                    val boldH = (context.dpPx(9).toFloat() * 0.95f).coerceAtLeast(thinH * 2.1f)
                    val boldHalf = boldH * 0.5f
                    fillPaint.color = Color.parseColor(MonochromeTokens.ACCENT_LIGHT)
                    canvas.drawRoundRect(RectF(pad, cy - boldHalf, waveX, cy + boldHalf), boldHalf, boldHalf, fillPaint)
                }
            }
            scheduleNextMeterTick()
        } else {
            val trackH = context.dpPx(6).toFloat()
            val halfH = trackH * 0.5f
            trackPaint.color = Color.parseColor("#2A2D35")
            canvas.drawRoundRect(RectF(pad, cy - halfH, w - pad, cy + halfH), halfH, halfH, trackPaint)

            fillPaint.color = Color.parseColor(if (highlighted) MonochromeTokens.ACCENT_LIGHT else "#9CA3AF")
            if (thumbX > pad + 1f) {
                canvas.drawRoundRect(RectF(pad, cy - halfH, thumbX, cy + halfH), halfH, halfH, fillPaint)
            }
        }

        val ref = referenceValue
        if (ref != null && ref in minValue..maxValue) {
            val refFrac = ((ref - minValue).toFloat() / span).coerceIn(0f, 1f)
            val refX = pad + usableW * refFrac
            tickPaint.color = Color.parseColor("#8A93A6")
            canvas.drawRoundRect(
                RectF(refX - context.dpPx(1), cy - context.dpPx(7), refX + context.dpPx(1), cy + context.dpPx(7)),
                context.dpPx(1).toFloat(),
                context.dpPx(1).toFloat(),
                tickPaint
            )
        }

        val r = context.dpPx(7).toFloat()
        thumbPaint.color = Color.parseColor(MonochromeTokens.TEXT_PRIMARY)
        thumbRingPaint.color = Color.parseColor(MonochromeTokens.BG_PAGE_OPAQUE)
        canvas.drawCircle(thumbX, cy, r, thumbPaint)
        canvas.drawCircle(thumbX, cy, r, thumbRingPaint)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (!isEnabled) return false
        val pad = context.dpPx(8).toFloat()
        val usableW = (width.toFloat() - pad * 2f).coerceAtLeast(1f)
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                parent?.requestDisallowInterceptTouchEvent(true)
                onUserInteraction?.invoke()
                updateFromX(event.x, pad, usableW, persist = false)
                return true
            }
            MotionEvent.ACTION_MOVE -> {
                onUserInteraction?.invoke()
                updateFromX(event.x, pad, usableW, persist = false)
                return true
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                onUserInteraction?.invoke()
                updateFromX(event.x, pad, usableW, persist = true)
                parent?.requestDisallowInterceptTouchEvent(false)
                return true
            }
        }
        return super.onTouchEvent(event)
    }

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        if (consumeOwnWheel && isEnabled && event.actionMasked == MotionEvent.ACTION_SCROLL) {
            val vScroll = event.getAxisValue(MotionEvent.AXIS_VSCROLL)
            val hScroll = event.getAxisValue(MotionEvent.AXIS_HSCROLL)
            val delta = if (vScroll != 0f) vScroll else hScroll
            if (stepByWheelDelta(delta) != null) {
                return true
            }
        }
        return super.onGenericMotionEvent(event)
    }

    private fun updateFromX(x: Float, pad: Float, usableW: Float, persist: Boolean) {
        val rawFrac = ((x - pad) / usableW).coerceIn(0f, 1f)
        val span = (maxValue - minValue).coerceAtLeast(1)
        var rawVal = minValue + (rawFrac * span.toFloat()).roundToInt()
        val snapTol = maxOf(stepValue, (span * 0.018f).roundToInt())
        val ref = referenceValue
        if (ref != null && abs(rawVal - ref) <= snapTol) {
            rawVal = ref
        } else if (stepValue > 1) {
            rawVal = ((rawVal.toFloat() / stepValue.toFloat()).roundToInt() * stepValue)
        }
        val clamped = rawVal.coerceIn(minValue, maxValue)
        value = clamped
        onValueChanged(clamped, persist)
    }
}

internal class VolumeBarView(
    context: Context,
    onVolumeChanged: (pct: Int, persist: Boolean) -> Unit,
) : ValueSliderBarView(
    context = context,
    minVal = 0,
    maxVal = 200,
    stepVal = 5,
    refVal = 100,
    onValueChanged = onVolumeChanged,
) {
    var percent: Int
        get() = value
        set(v) {
            value = v
        }
    init {
        highlighted = false
    }
}

/**
 * Reusable "[Label + Value]  [ValueSliderBarView]" horizontal bar row used in both the temporary
 * hover-wheel floating HUD and inline Settings rows; only the left label/value changes per setting.
 */
internal class QuickValueBarRow(
    context: Context,
    barWidthDp: Int = 200,
) : LinearLayout(context) {
    val labelView: TextView
    val valueView: TextView
    val sliderBar: ValueSliderBarView
    private var formatter: (Int) -> String = { "${it}%" }

    init {
        orientation = HORIZONTAL
        gravity = Gravity.CENTER_VERTICAL

        labelView = TextView(context).apply {
            textSize = 13.5f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
            isSingleLine = true
            layoutParams = LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT)
        }

        valueView = TextView(context).apply {
            textSize = 13.5f
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(Color.parseColor(MonochromeTokens.ACCENT_LIGHT))
            gravity = Gravity.END
            isSingleLine = true
            minWidth = context.dpPx(56)
            setPadding(context.dpPx(8), context.dpPx(2), context.dpPx(10), context.dpPx(2))
            layoutParams = LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT)
        }

        sliderBar = ValueSliderBarView(context).apply {
            highlighted = true
            layoutParams = LayoutParams(context.dpPx(barWidthDp), context.dpPx(30))
        }

        valueView.setOnClickListener {
            val ref = sliderBar.referenceValue ?: return@setOnClickListener
            if (sliderBar.isEnabled && ref in sliderBar.minValue..sliderBar.maxValue) {
                sliderBar.onUserInteraction?.invoke()
                sliderBar.value = ref
                valueView.text = formatter(ref)
                sliderBar.onValueChanged(ref, true)
            }
        }

        addView(labelView)
        addView(valueView)
        addView(sliderBar)
    }

    fun configure(
        label: String,
        minVal: Int,
        maxVal: Int,
        stepVal: Int,
        refVal: Int?,
        currentVal: Int,
        meterProvider: (() -> Float)? = null,
        formatValue: (Int) -> String = { "${it}%" },
        onChanged: (newVal: Int, persist: Boolean) -> Unit,
    ) {
        formatter = formatValue
        labelView.text = label
        sliderBar.minValue = minVal
        sliderBar.maxValue = maxVal
        sliderBar.stepValue = stepVal
        sliderBar.referenceValue = refVal
        sliderBar.value = currentVal
        sliderBar.meterLevelProvider = meterProvider
        valueView.text = formatValue(sliderBar.value)
        sliderBar.onValueChanged = { nv, persist ->
            valueView.text = formatter(nv)
            onChanged(nv, persist)
        }
    }
}

/**
 * Temporary floating HUD pill ("[Setting Label  100%] [--------|---] | ↔ Drag / Wheel") that appears
 * immediately when hovering or pinching bound quick-action buttons, supports wheel + horizontal button drag
 * (hand-gesture friendly!), and renders live Windows 11-style thick/thin waveform bars for Speaker & Mic.
 */
internal class QuickAdjustHudOverlay(
    context: Context,
    barWidthDp: Int = 200,
    bottomMarginDp: Int = 12,
    showGuide: Boolean = true,
) : FrameLayout(context) {
    private val hudStack: LinearLayout
    private val hintPill: LinearLayout
    private val hintLabelView: TextView
    private val pillCard: LinearLayout
    val barRow: QuickValueBarRow
    private val guideView: TextView
    private val hideRunnable = Runnable { fadeOut() }
    private var activeSettingKey: String = ""
    private var hoveredTarget: View? = null
    private var isHudHovered: Boolean = false
    private var isTargetDragging: Boolean = false
    private var isBarDragging: Boolean = false
    var onInteraction: (() -> Unit)? = null

    init {
        visibility = GONE
        alpha = 0f
        clipChildren = false
        clipToPadding = false

        hudStack = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
            clipChildren = false
            clipToPadding = false
            layoutParams = LayoutParams(
                LayoutParams.WRAP_CONTENT,
                LayoutParams.WRAP_CONTENT,
                Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL
            ).apply {
                bottomMargin = context.dpPx(bottomMarginDp)
                leftMargin = context.dpPx(16)
                rightMargin = context.dpPx(16)
            }
        }

        hintPill = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            isClickable = false
            isFocusable = false
            visibility = GONE
            setPadding(context.dpPx(14), context.dpPx(6), context.dpPx(14), context.dpPx(6))
            elevation = context.dpPx(14).toFloat()
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#F416181E"))
                cornerRadius = context.dpPx(14).toFloat()
                setStroke(context.dpPx(1), Color.parseColor("#454B59"))
            }
            layoutParams = LinearLayout.LayoutParams(
                LayoutParams.WRAP_CONTENT,
                LayoutParams.WRAP_CONTENT,
            ).apply {
                bottomMargin = context.dpPx(6)
            }
        }

        hintLabelView = TextView(context).apply {
            textSize = 12f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
            isSingleLine = true
            ellipsize = TextUtils.TruncateAt.END
            maxWidth = context.dpPx(560)
        }
        hintPill.addView(hintLabelView)

        pillCard = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            isClickable = true
            setPadding(context.dpPx(18), context.dpPx(8), context.dpPx(16), context.dpPx(8))
            elevation = context.dpPx(14).toFloat()
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#F416181E"))
                cornerRadius = context.dpPx(18).toFloat()
                setStroke(context.dpPx(1), Color.parseColor("#454B59"))
            }
            layoutParams = LinearLayout.LayoutParams(
                LayoutParams.WRAP_CONTENT,
                LayoutParams.WRAP_CONTENT,
            )
        }

        barRow = QuickValueBarRow(context, barWidthDp = barWidthDp)
        barRow.sliderBar.onUserInteraction = {
            onInteraction?.invoke()
            cancelAutoHide()
            scheduleAutoHideIfIdle(1400L)
        }

        val sep = View(context).apply {
            setBackgroundColor(Color.parseColor("#343844"))
            visibility = if (showGuide) VISIBLE else GONE
            layoutParams = LinearLayout.LayoutParams(context.dpPx(1), context.dpPx(16)).apply {
                leftMargin = context.dpPx(10)
                rightMargin = context.dpPx(10)
            }
        }

        guideView = TextView(context).apply {
            text = AppI18n.s(context).quickAdjustGuideHint
            textSize = 11.5f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            isSingleLine = true
            visibility = if (showGuide) VISIBLE else GONE
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
        }

        pillCard.setOnGenericMotionListener { _, ev ->
            when (ev.actionMasked) {
                MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                    isHudHovered = true
                    onInteraction?.invoke()
                    cancelAutoHide()
                }
                MotionEvent.ACTION_HOVER_EXIT -> {
                    isHudHovered = false
                    scheduleAutoHideIfIdle(900L)
                }
            }
            false
        }

        pillCard.addView(barRow)
        pillCard.addView(sep)
        pillCard.addView(guideView)
        hudStack.addView(hintPill)
        hudStack.addView(pillCard)
        addView(hudStack)
    }

    fun hideImmediately() {
        animate().cancel()
        removeCallbacks(hideRunnable)
        hoveredTarget = null
        isHudHovered = false
        isTargetDragging = false
        isBarDragging = false
        barRow.sliderBar.meterLevelProvider = null
        hintPill.visibility = GONE
        pillCard.visibility = VISIBLE
        pillCard.isClickable = true
        activeSettingKey = ""
        visibility = GONE
        alpha = 0f
    }

    private fun cancelAutoHide() {
        removeCallbacks(hideRunnable)
    }

    private fun scheduleAutoHideIfIdle(delayMs: Long = 1150L) {
        removeCallbacks(hideRunnable)
        if (hoveredTarget == null && !isHudHovered && !isTargetDragging && !isBarDragging) {
            postDelayed(hideRunnable, delayMs)
        }
    }

    private fun fadeOut() {
        if (hoveredTarget != null || isHudHovered || isTargetDragging || isBarDragging) {
            return
        }
        animate().cancel()
        animate()
            .alpha(0f)
            .setDuration(170L)
            .withEndAction {
                if (hoveredTarget == null && !isHudHovered && !isTargetDragging) {
                    visibility = GONE
                    hintPill.visibility = GONE
                    pillCard.visibility = VISIBLE
                    pillCard.isClickable = true
                    barRow.sliderBar.meterLevelProvider = null
                    activeSettingKey = ""
                }
            }
            .start()
    }

    fun showHintOnly(
        hintKey: String,
        hintText: String,
        keepOpenWhileHovered: Boolean = true,
    ) {
        if (hintText.isBlank()) return
        activeSettingKey = hintKey
        barRow.sliderBar.meterLevelProvider = null
        hintLabelView.text = hintText
        hintPill.visibility = VISIBLE
        pillCard.visibility = INVISIBLE
        pillCard.isClickable = false
        animate().cancel()
        if (visibility != VISIBLE) {
            visibility = VISIBLE
            alpha = 0f
        }
        animate().alpha(1f).setDuration(100L).start()
        if (keepOpenWhileHovered) {
            cancelAutoHide()
        } else {
            scheduleAutoHideIfIdle(900L)
        }
    }

    fun showOrUpdate(
        settingKey: String,
        label: String,
        minVal: Int,
        maxVal: Int,
        stepVal: Int,
        refVal: Int?,
        currentVal: Int,
        meterProvider: (() -> Float)? = null,
        formatValue: (Int) -> String = { "${it}%" },
        hintText: String? = null,
        keepOpenWhileHovered: Boolean = false,
        onInteractiveChange: (newVal: Int, persist: Boolean) -> Unit,
    ) {
        activeSettingKey = settingKey
        guideView.text = AppI18n.s(context).quickAdjustGuideHint
        if (!hintText.isNullOrBlank()) {
            hintLabelView.text = hintText
            hintPill.visibility = VISIBLE
        } else {
            hintPill.visibility = GONE
        }
        pillCard.visibility = VISIBLE
        pillCard.isClickable = true
        barRow.configure(
            label = label,
            minVal = minVal,
            maxVal = maxVal,
            stepVal = stepVal,
            refVal = refVal,
            currentVal = currentVal,
            meterProvider = meterProvider,
            formatValue = formatValue,
            onChanged = { nv, persist ->
                isBarDragging = !persist
                if (persist) {
                    scheduleAutoHideIfIdle(1300L)
                } else {
                    cancelAutoHide()
                }
                onInteractiveChange(nv, persist)
            }
        )
        animate().cancel()
        if (visibility != VISIBLE) {
            visibility = VISIBLE
            alpha = 0f
        }
        animate().alpha(1f).setDuration(100L).start()
        if (keepOpenWhileHovered) {
            cancelAutoHide()
        } else {
            scheduleAutoHideIfIdle(1300L)
        }
    }

    fun bindQuickHint(
        targetView: View,
        hintKey: (MotionEvent?) -> String,
        hintProvider: (MotionEvent?) -> String,
    ) {
        targetView.setOnGenericMotionListener { _, ev ->
            when (ev.actionMasked) {
                MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                    val keyNow = hintKey(ev)
                    val txt = hintProvider(ev)
                    hoveredTarget = targetView
                    onInteraction?.invoke()
                    if (txt.isNotBlank()) {
                        if (visibility != VISIBLE || activeSettingKey != keyNow ||
                            pillCard.visibility == VISIBLE || hintLabelView.text?.toString() != txt
                        ) {
                            showHintOnly(keyNow, txt, keepOpenWhileHovered = true)
                        } else {
                            cancelAutoHide()
                        }
                    }
                    false
                }
                MotionEvent.ACTION_HOVER_EXIT -> {
                    if (hoveredTarget === targetView) {
                        hoveredTarget = null
                    }
                    scheduleAutoHideIfIdle(420L)
                    false
                }
                else -> false
            }
        }
    }

    @SuppressLint("ClickableViewAccessibility")
    fun bindQuickControl(
        targetView: View,
        settingKey: (MotionEvent?) -> String,
        labelProvider: (MotionEvent?) -> String,
        minProvider: (MotionEvent?) -> Int,
        maxProvider: (MotionEvent?) -> Int,
        stepProvider: (MotionEvent?) -> Int = { 5 },
        refProvider: (MotionEvent?) -> Int? = { 100 },
        meterProvider: ((MotionEvent?) -> (() -> Float)?)? = null,
        formatValue: (Int) -> String = { "${it}%" },
        hintProvider: ((MotionEvent?) -> String)? = null,
        getCurrentValue: (MotionEvent?) -> Int,
        onApplyValue: (MotionEvent?, Int, Boolean) -> Unit,
    ) {
        fun presentForEvent(ev: MotionEvent?, curValOverride: Int? = null, keepOpen: Boolean = false) {
            val minV = minProvider(ev)
            val maxV = maxOf(maxProvider(ev), minV + 1)
            val stepV = stepProvider(ev).coerceAtLeast(1)
            val refV = refProvider(ev)
            val curV = (curValOverride ?: getCurrentValue(ev)).coerceIn(minV, maxV)
            showOrUpdate(
                settingKey = settingKey(ev),
                label = labelProvider(ev),
                minVal = minV,
                maxVal = maxV,
                stepVal = stepV,
                refVal = refV,
                currentVal = curV,
                meterProvider = meterProvider?.invoke(ev),
                formatValue = formatValue,
                hintText = hintProvider?.invoke(ev),
                keepOpenWhileHovered = keepOpen,
                onInteractiveChange = { nv, persist -> onApplyValue(ev, nv, persist) }
            )
        }

        targetView.setOnGenericMotionListener { _, ev ->
            when (ev.actionMasked) {
                MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                    val keyNow = settingKey(ev)
                    if (!targetView.isEnabled) {
                        val disabledHint = hintProvider?.invoke(ev).orEmpty()
                        if (disabledHint.isNotBlank()) {
                            hoveredTarget = targetView
                            onInteraction?.invoke()
                            if (visibility != VISIBLE || activeSettingKey != keyNow ||
                                pillCard.visibility == VISIBLE || hintLabelView.text?.toString() != disabledHint
                            ) {
                                showHintOnly(keyNow, disabledHint, keepOpenWhileHovered = true)
                            } else {
                                cancelAutoHide()
                            }
                        }
                        return@setOnGenericMotionListener false
                    }
                    val wasHoveredHere = (hoveredTarget === targetView)
                    hoveredTarget = targetView
                    onInteraction?.invoke()
                    val nextHint = hintProvider?.invoke(ev)
                    val hintChanged = !nextHint.isNullOrBlank() && hintLabelView.text?.toString() != nextHint
                    if (!wasHoveredHere || visibility != VISIBLE || activeSettingKey != keyNow ||
                        pillCard.visibility != VISIBLE || hintChanged
                    ) {
                        presentForEvent(ev, keepOpen = true)
                    } else {
                        cancelAutoHide()
                    }
                    false
                }
                MotionEvent.ACTION_HOVER_EXIT -> {
                    if (hoveredTarget === targetView) {
                        hoveredTarget = null
                    }
                    scheduleAutoHideIfIdle(if (pillCard.visibility == VISIBLE) 900L else 420L)
                    false
                }
                MotionEvent.ACTION_SCROLL -> {
                    if (!targetView.isEnabled) return@setOnGenericMotionListener false
                    val vScroll = ev.getAxisValue(MotionEvent.AXIS_VSCROLL)
                    val hScroll = ev.getAxisValue(MotionEvent.AXIS_HSCROLL)
                    val rawDelta = if (vScroll != 0f) vScroll else hScroll
                    if (rawDelta == 0f || !rawDelta.isFinite()) return@setOnGenericMotionListener false

                    onInteraction?.invoke()
                    val minV = minProvider(ev)
                    val maxV = maxOf(maxProvider(ev), minV + 1)
                    val stepV = stepProvider(ev).coerceAtLeast(1)
                    val curV = getCurrentValue(ev).coerceIn(minV, maxV)
                    val dir = if (rawDelta > 0f) 1 else -1
                    val aligned = ((curV.toFloat() / stepV.toFloat()).roundToInt() * stepV)
                    var nextV = (aligned + dir * stepV).coerceIn(minV, maxV)
                    if (nextV == curV && ((dir > 0 && curV < maxV) || (dir < 0 && curV > minV))) {
                        nextV = (curV + dir * stepV).coerceIn(minV, maxV)
                    }
                    onApplyValue(ev, nextV, true)
                    presentForEvent(ev, curValOverride = nextV, keepOpen = hoveredTarget === targetView)
                    true
                }
                else -> false
            }
        }

        val touchSlop = ViewConfiguration.get(context).scaledTouchSlop.coerceAtLeast(context.dpPx(8))
        val fullDragSpanPx = context.dpPx(220).toFloat().coerceAtLeast(1f)
        var downRawX = 0f
        var downRawY = 0f
        var dragStartVal = 0
        var lastScrubVal = 0
        var isScrubbing = false

        targetView.setOnTouchListener { v, ev ->
            when (ev.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    if (!v.isEnabled) return@setOnTouchListener false
                    onInteraction?.invoke()
                    downRawX = ev.rawX
                    downRawY = ev.rawY
                    dragStartVal = getCurrentValue(ev)
                    lastScrubVal = dragStartVal
                    isScrubbing = false
                    isTargetDragging = false
                    v.parent?.requestDisallowInterceptTouchEvent(true)
                    presentForEvent(ev, curValOverride = dragStartVal, keepOpen = true)
                    false
                }
                MotionEvent.ACTION_MOVE -> {
                    val dx = ev.rawX - downRawX
                    val dy = ev.rawY - downRawY
                    if (!isScrubbing && abs(dx) >= touchSlop && abs(dx) >= abs(dy) * 0.8f) {
                        isScrubbing = true
                        isTargetDragging = true
                        v.cancelLongPress()
                        v.isPressed = false
                        v.parent?.requestDisallowInterceptTouchEvent(true)
                    }
                    if (isScrubbing) {
                        val minV = minProvider(ev)
                        val maxV = maxOf(maxProvider(ev), minV + 1)
                        val stepV = stepProvider(ev).coerceAtLeast(1)
                        val refV = refProvider(ev)
                        val span = (maxV - minV).coerceAtLeast(1)
                        var rawNext = dragStartVal + ((dx / fullDragSpanPx) * span.toFloat()).roundToInt()
                        val snapTol = maxOf(stepV, (span * 0.018f).roundToInt())
                        if (refV != null && abs(rawNext - refV) <= snapTol) {
                            rawNext = refV
                        } else if (stepV > 1) {
                            rawNext = ((rawNext.toFloat() / stepV.toFloat()).roundToInt() * stepV)
                        }
                        val nextV = rawNext.coerceIn(minV, maxV)
                        if (nextV != lastScrubVal) {
                            lastScrubVal = nextV
                            onApplyValue(ev, nextV, false)
                        }
                        presentForEvent(ev, curValOverride = nextV, keepOpen = true)
                        return@setOnTouchListener true
                    }
                    false
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    if (isScrubbing) {
                        isScrubbing = false
                        isTargetDragging = false
                        v.isPressed = false
                        v.parent?.requestDisallowInterceptTouchEvent(false)
                        onApplyValue(ev, lastScrubVal, true)
                        presentForEvent(ev, curValOverride = lastScrubVal, keepOpen = hoveredTarget === targetView)
                        scheduleAutoHideIfIdle(1250L)
                        return@setOnTouchListener true
                    }
                    isTargetDragging = false
                    v.parent?.requestDisallowInterceptTouchEvent(false)
                    v.post {
                        if (visibility == VISIBLE) {
                            presentForEvent(null, keepOpen = hoveredTarget === targetView)
                        }
                        scheduleAutoHideIfIdle(1150L)
                    }
                    false
                }
                else -> false
            }
        }
    }
}

internal fun makeReloadCircleButton(context: Context, desc: String, onClick: () -> Unit): View =
    object : View(context) {
        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#17191F")
            style = Paint.Style.FILL
        }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#2C303A")
            style = Paint.Style.STROKE
            strokeWidth = context.dpPx(1).toFloat()
        }
        private val iconPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#CBD5E1")
            style = Paint.Style.STROKE
            strokeWidth = context.dpPx(1.7f.roundToInt()).coerceAtLeast(3).toFloat() * 0.7f
            strokeCap = Paint.Cap.ROUND
            strokeJoin = Paint.Join.ROUND
        }
        private val arrowPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#CBD5E1")
            style = Paint.Style.FILL
        }
        private val arcRect = RectF()
        private val arrowPath = Path()

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 0f || h <= 0f) return
            val cx = w * 0.5f
            val cy = h * 0.5f
            val rad = minOf(w, h) * 0.46f
            canvas.drawCircle(cx, cy, rad, bgPaint)
            canvas.drawCircle(cx, cy, rad, borderPaint)

            val rIcon = minOf(w, h) * 0.24f
            arcRect.set(cx - rIcon, cy - rIcon, cx + rIcon, cy + rIcon)
            iconPaint.strokeWidth = rIcon * 0.25f
            canvas.drawArc(arcRect, -40f, 285f, false, iconPaint)

            val tipRad = Math.toRadians(-38.0)
            val tx = cx + (kotlin.math.cos(tipRad) * rIcon).toFloat()
            val ty = cy + (kotlin.math.sin(tipRad) * rIcon).toFloat()
            val aw = rIcon * 0.46f
            arrowPath.reset()
            arrowPath.moveTo(tx + aw * 0.25f, ty + aw * 0.35f)
            arrowPath.lineTo(tx - aw * 0.65f, ty + aw * 0.10f)
            arrowPath.lineTo(tx + aw * 0.15f, ty - aw * 0.72f)
            arrowPath.close()
            canvas.drawPath(arrowPath, arrowPaint)
        }
    }.apply {
        contentDescription = desc
        isClickable = true
        isFocusable = true
        setOnClickListener { onClick() }
    }

internal fun drawTabTransportGlyph(
    canvas: Canvas,
    w: Float,
    h: Float,
    kind: TabTransportKind,
    strokePaint: Paint,
    fillPaint: Paint,
    arcRect: RectF,
    plugRect: RectF,
    cornerRadiusPx: Float,
) {
    if (w <= 0f || h <= 0f) return
    val cx = w * 0.5f
    when (kind) {
        TabTransportKind.USB -> {
            val pxOffset = w * 0.14f
            canvas.drawLine(cx - pxOffset, h * 0.10f, cx - pxOffset, h * 0.31f, strokePaint)
            canvas.drawLine(cx + pxOffset, h * 0.10f, cx + pxOffset, h * 0.31f, strokePaint)
            plugRect.set(cx - w * 0.28f, h * 0.31f, cx + w * 0.28f, h * 0.66f)
            canvas.drawRoundRect(plugRect, cornerRadiusPx, cornerRadiusPx, strokePaint)
            canvas.drawLine(cx, h * 0.66f, cx, h * 0.92f, strokePaint)
        }
        TabTransportKind.WIFI -> {
            val baseY = h * 0.79f
            canvas.drawCircle(cx, baseY, w * 0.095f, fillPaint)
            val r1 = w * 0.26f
            arcRect.set(cx - r1, baseY - r1, cx + r1, baseY + r1)
            canvas.drawArc(arcRect, -135f, 90f, false, strokePaint)
            val r2 = w * 0.44f
            arcRect.set(cx - r2, baseY - r2, cx + r2, baseY + r2)
            canvas.drawArc(arcRect, -135f, 90f, false, strokePaint)
        }
        TabTransportKind.NONE -> {}
    }
}

internal fun drawVrVisorGlyph(
    canvas: Canvas,
    w: Float,
    h: Float,
    fillPaint: Paint,
    strokePaint: Paint,
    visorPath: Path,
) {
    if (w <= 0f || h <= 0f) return
    val u = minOf(w, h) / 48f
    val ox = (w - 48f * u) * 0.5f
    val oy = (h - 48f * u) * 0.5f

    // Minimalist side strap tabs
    canvas.drawRoundRect(
        RectF(ox + 3f * u, oy + 19.5f * u, ox + 6.5f * u, oy + 28.5f * u),
        1.6f * u, 1.6f * u, fillPaint
    )
    canvas.drawRoundRect(
        RectF(ox + 41.5f * u, oy + 19.5f * u, ox + 45f * u, oy + 28.5f * u),
        1.6f * u, 1.6f * u, fillPaint
    )

    // Clean hollow XR visor outline with nose-bridge arch (no inner dots or cutouts)
    visorPath.reset()
    visorPath.moveTo(ox + 13.5f * u, oy + 14f * u)
    visorPath.lineTo(ox + 34.5f * u, oy + 14f * u)
    visorPath.quadTo(ox + 40f * u, oy + 14f * u, ox + 40f * u, oy + 19.5f * u)
    visorPath.lineTo(ox + 40f * u, oy + 28.5f * u)
    visorPath.quadTo(ox + 40f * u, oy + 34f * u, ox + 34.5f * u, oy + 34f * u)
    visorPath.lineTo(ox + 29.5f * u, oy + 34f * u)
    visorPath.cubicTo(
        ox + 27.0f * u, oy + 34f * u,
        ox + 25.8f * u, oy + 28.5f * u,
        ox + 24f * u, oy + 28.5f * u
    )
    visorPath.cubicTo(
        ox + 22.2f * u, oy + 28.5f * u,
        ox + 21.0f * u, oy + 34f * u,
        ox + 18.5f * u, oy + 34f * u
    )
    visorPath.lineTo(ox + 13.5f * u, oy + 34f * u)
    visorPath.quadTo(ox + 8f * u, oy + 34f * u, ox + 8f * u, oy + 28.5f * u)
    visorPath.lineTo(ox + 8f * u, oy + 19.5f * u)
    visorPath.quadTo(ox + 8f * u, oy + 14f * u, ox + 13.5f * u, oy + 14f * u)
    visorPath.close()

    strokePaint.strokeWidth = maxOf(1.35f, 3.2f * u)
    canvas.drawPath(visorPath, strokePaint)
}

internal class TabTransportIconView(
    context: Context,
    initialKind: TabTransportKind = TabTransportKind.WIFI,
    initialColor: Int = Color.parseColor(LauncherTabColors.HOST_READY_ICON_HEX),
) : View(context) {
    var transportKind: TabTransportKind = initialKind
        set(value) {
            if (field != value) {
                field = value
                invalidate()
            }
        }
    var iconColor: Int = initialColor
        set(value) {
            if (field != value) {
                field = value
                strokePaint.color = value
                fillPaint.color = value
                invalidate()
            }
        }

    private val strokeW = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, 1.5f, resources.displayMetrics
    )
    private val cornerR = context.dpPx(2).toFloat()
    private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = initialColor
        style = Paint.Style.STROKE
        strokeWidth = strokeW
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = initialColor
        style = Paint.Style.FILL
    }
    private val arcRect = RectF()
    private val plugRect = RectF()

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        drawTabTransportGlyph(
            canvas, width.toFloat(), height.toFloat(),
            transportKind, strokePaint, fillPaint, arcRect, plugRect, cornerR
        )
    }
}

internal class VrVisorIconView(
    context: Context,
    initialColor: Int,
) : View(context) {
    var iconColor: Int = initialColor
        set(value) {
            if (field != value) {
                field = value
                fillPaint.color = value
                strokePaint.color = value
                invalidate()
            }
        }

    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = initialColor
        style = Paint.Style.FILL
    }
    private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = initialColor
        style = Paint.Style.STROKE
        strokeJoin = Paint.Join.ROUND
        strokeCap = Paint.Cap.ROUND
    }
    private val visorPath = Path()

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        drawVrVisorGlyph(
            canvas, width.toFloat(), height.toFloat(),
            fillPaint, strokePaint, visorPath
        )
    }
}

internal fun createControlCenterTabIconView(context: Context, colorInt: Int): View =
    object : View(context) {
        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 0f || h <= 0f) return
            LauncherControlCenterView.drawSlidersGlyph(
                canvas,
                w * 0.5f,
                h * 0.5f,
                minOf(w, h) * 0.44f,
                colorInt,
                colorInt,
            )
        }
    }.apply {
        layoutParams = LinearLayout.LayoutParams(context.dpPx(15), context.dpPx(15)).apply {
            rightMargin = context.dpPx(7)
        }
    }

internal fun createTabTransportIconView(context: Context, kind: TabTransportKind, colorHex: String): View =
    TabTransportIconView(context, kind, Color.parseColor(colorHex)).apply {
        layoutParams = LinearLayout.LayoutParams(context.dpPx(15), context.dpPx(15)).apply {
            rightMargin = context.dpPx(7)
        }
    }

internal fun createBrowserTabView(
    context: Context,
    labelText: String,
    transportKind: TabTransportKind,
    iconColorHex: String,
    isActive: Boolean,
    isClickableTab: Boolean,
    isConnected: Boolean = isActive,
    leadingIconView: View? = null,
    onDisconnect: (() -> Unit)? = null,
    onGroupMove: (() -> Unit)? = null,
    isGroupMoveActive: Boolean = false,
    groupMoveDesc: String = "",
    onClick: () -> Unit
): View {
    val flarePx = context.dpPx(6).toFloat()
    val topRadiusPx = context.dpPx(if (isActive) 10 else 8).toFloat()
    val tabStrokePx = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP,
        if (isActive) 1.1f else 1.0f,
        context.resources.displayMetrics
    )
    val tabInsetX = context.dpPx(2).toFloat()

    var closeBtnRef: View? = null
    var closeBtnHovered = false

    val container = object : LinearLayout(context) {
        private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor(if (isActive) LauncherTabColors.TAB_DECK_BG else LauncherTabColors.TAB_INACTIVE_BG)
            style = Paint.Style.FILL
        }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor(if (isActive) LauncherTabColors.TAB_ACTIVE_BORDER else LauncherTabColors.TAB_INACTIVE_BORDER)
            style = Paint.Style.STROKE
            strokeWidth = tabStrokePx
        }
        private val fillPath = Path()
        private val strokePath = Path()

        override fun dispatchGenericMotionEvent(ev: MotionEvent): Boolean {
            val cb = closeBtnRef
            if (cb != null && onDisconnect != null) {
                when (ev.actionMasked) {
                    MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                        if (cb.alpha != 1f) {
                            cb.alpha = 1f
                            cb.isClickable = true
                        }
                        val overClose = ev.x >= cb.left - context.dpPx(2) && ev.x <= cb.right + context.dpPx(4) &&
                            ev.y >= cb.top - context.dpPx(4) && ev.y <= cb.bottom + context.dpPx(4)
                        if (overClose != closeBtnHovered) {
                            closeBtnHovered = overClose
                            cb.invalidate()
                        }
                    }
                    MotionEvent.ACTION_HOVER_EXIT -> {
                        val outside = ev.x < 0f || ev.x >= width.toFloat() || ev.y < 0f || ev.y >= height.toFloat()
                        if (outside) {
                            cb.alpha = 0f
                            cb.isClickable = false
                            if (closeBtnHovered) {
                                closeBtnHovered = false
                                cb.invalidate()
                            }
                        }
                    }
                }
            }
            return super.dispatchGenericMotionEvent(ev)
        }

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= flarePx * 2f + 4f || h <= 4f) return

            if (isActive) {
                val f = flarePx
                val tr = topRadiusPx.coerceAtMost((w - f * 2f) * 0.35f)
                val topY = tabStrokePx * 0.55f
                val botY = h

                fillPath.reset()
                fillPath.moveTo(0f, botY)
                fillPath.quadTo(f, botY, f, botY - f)
                fillPath.lineTo(f, topY + tr)
                fillPath.quadTo(f, topY, f + tr, topY)
                fillPath.lineTo(w - f - tr, topY)
                fillPath.quadTo(w - f, topY, w - f, topY + tr)
                fillPath.lineTo(w - f, botY - f)
                fillPath.quadTo(w - f, botY, w, botY)
                fillPath.close()
                canvas.drawPath(fillPath, fillPaint)

                strokePath.reset()
                strokePath.moveTo(0f, botY - tabStrokePx * 0.4f)
                strokePath.quadTo(f, botY - tabStrokePx * 0.4f, f, botY - f)
                strokePath.lineTo(f, topY + tr)
                strokePath.quadTo(f, topY, f + tr, topY)
                strokePath.lineTo(w - f - tr, topY)
                strokePath.quadTo(w - f, topY, w - f, topY + tr)
                strokePath.lineTo(w - f, botY - f)
                strokePath.quadTo(w - f, botY - tabStrokePx * 0.4f, w, botY - tabStrokePx * 0.4f)
                canvas.drawPath(strokePath, borderPaint)
            } else {
                val l = tabInsetX
                val r = w - tabInsetX
                val topY = context.dpPx(4).toFloat()
                val botY = h - tabStrokePx
                val tr = topRadiusPx.coerceAtMost((r - l) * 0.35f)

                fillPath.reset()
                fillPath.moveTo(l, botY)
                fillPath.lineTo(l, topY + tr)
                fillPath.quadTo(l, topY, l + tr, topY)
                fillPath.lineTo(r - tr, topY)
                fillPath.quadTo(r, topY, r, topY + tr)
                fillPath.lineTo(r, botY)
                fillPath.close()
                canvas.drawPath(fillPath, fillPaint)

                strokePath.reset()
                strokePath.moveTo(l, botY)
                strokePath.lineTo(l, topY + tr)
                strokePath.quadTo(l, topY, l + tr, topY)
                strokePath.lineTo(r - tr, topY)
                strokePath.quadTo(r, topY, r, topY + tr)
                strokePath.lineTo(r, botY)
                canvas.drawPath(strokePath, borderPaint)
            }
        }
    }.apply {
        orientation = LinearLayout.HORIZONTAL
        gravity = Gravity.CENTER_VERTICAL
        setWillNotDraw(false)
        minimumHeight = context.dpPx(38)
        val topPad = context.dpPx(if (isActive) 8 else 10)
        val botPad = context.dpPx(if (isActive) 8 else 7)
        val rightPad = if (onDisconnect != null || onGroupMove != null) context.dpPx(10) else context.dpPx(15)
        setPadding(context.dpPx(15), topPad, rightPad, botPad)
        layoutParams = LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        )
        if (isClickableTab) {
            isClickable = true
            isFocusable = true
            setOnClickListener { onClick() }
        }
    }

    if (leadingIconView != null) {
        container.addView(leadingIconView)
    } else if (transportKind != TabTransportKind.NONE) {
        container.addView(createTabTransportIconView(context, transportKind, iconColorHex))
    }

    container.addView(TextView(context).apply {
        text = labelText
        textSize = 13f
        setTypeface(null, if (isActive) Typeface.BOLD else Typeface.NORMAL)
        setTextColor(
            Color.parseColor(
                when {
                    isActive -> "#F8FAFC"
                    isConnected -> LauncherTabColors.HOST_CONNECTED_INACTIVE_TEXT_HEX
                    else -> LauncherTabColors.HOST_READY_TEXT_HEX
                }
            )
        )
        maxLines = 1
    })

    if (onGroupMove != null) {
        val accentInt = try { Color.parseColor(iconColorHex) } catch (_: Exception) { Color.parseColor("#9ECAFF") }
        var moveHovered = false
        val moveBtn = object : View(context) {
            private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                style = Paint.Style.FILL
            }
            private val arrowPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                style = Paint.Style.STROKE
                strokeWidth = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, 1.6f, resources.displayMetrics)
                strokeCap = Paint.Cap.ROUND
                strokeJoin = Paint.Join.ROUND
            }
            override fun onDraw(canvas: Canvas) {
                super.onDraw(canvas)
                val w = width.toFloat()
                val h = height.toFloat()
                if (w <= 0f || h <= 0f) return
                val cx = w * 0.5f
                val cy = h * 0.5f
                val r = minOf(w, h) * 0.44f
                when {
                    isGroupMoveActive -> {
                        bgPaint.color = accentInt
                        canvas.drawRoundRect(RectF(cx - r, cy - r, cx + r, cy + r), r * 0.55f, r * 0.55f, bgPaint)
                        arrowPaint.color = Color.parseColor("#0B0D12")
                    }
                    moveHovered -> {
                        bgPaint.color = Color.parseColor("#389ECAFF")
                        canvas.drawRoundRect(RectF(cx - r, cy - r, cx + r, cy + r), r * 0.55f, r * 0.55f, bgPaint)
                        arrowPaint.color = Color.WHITE
                    }
                    else -> {
                        bgPaint.color = Color.parseColor("#22FFFFFF")
                        canvas.drawRoundRect(RectF(cx - r, cy - r, cx + r, cy + r), r * 0.55f, r * 0.55f, bgPaint)
                        arrowPaint.color = Color.parseColor(if (isActive) "#E2E8F0" else "#94A3B8")
                    }
                }
                val arm = minOf(w, h) * 0.28f
                val head = arm * 0.38f
                // Horizontal + vertical cross
                canvas.drawLine(cx - arm, cy, cx + arm, cy, arrowPaint)
                canvas.drawLine(cx, cy - arm, cx, cy + arm, arrowPaint)
                // Arrowheads
                canvas.drawLine(cx - arm + head, cy - head, cx - arm, cy, arrowPaint)
                canvas.drawLine(cx - arm + head, cy + head, cx - arm, cy, arrowPaint)
                canvas.drawLine(cx + arm - head, cy - head, cx + arm, cy, arrowPaint)
                canvas.drawLine(cx + arm - head, cy + head, cx + arm, cy, arrowPaint)
                canvas.drawLine(cx - head, cy - arm + head, cx, cy - arm, arrowPaint)
                canvas.drawLine(cx + head, cy - arm + head, cx, cy - arm, arrowPaint)
                canvas.drawLine(cx - head, cy + arm - head, cx, cy + arm, arrowPaint)
                canvas.drawLine(cx + head, cy + arm - head, cx, cy + arm, arrowPaint)
            }
        }.apply {
            isClickable = true
            isFocusable = true
            contentDescription = groupMoveDesc.ifEmpty { "Move all monitors" }
            layoutParams = LinearLayout.LayoutParams(context.dpPx(24), context.dpPx(24)).apply {
                leftMargin = context.dpPx(6)
            }
            setOnHoverListener { _, ev ->
                val over = ev.actionMasked == MotionEvent.ACTION_HOVER_ENTER || ev.actionMasked == MotionEvent.ACTION_HOVER_MOVE
                if (over != moveHovered) {
                    moveHovered = over
                    invalidate()
                }
                false
            }
            setOnClickListener {
                onGroupMove.invoke()
            }
        }
        container.addView(moveBtn)
    }

    if (onDisconnect != null) {
        val closeBtn = object : View(context) {
            private val circlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor("#33FFFFFF")
                style = Paint.Style.FILL
            }
            private val xPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor(if (isActive) "#CBD5E1" else "#94A3B8")
                style = Paint.Style.STROKE
                strokeWidth = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, 1.6f, resources.displayMetrics)
                strokeCap = Paint.Cap.ROUND
            }
            override fun onDraw(canvas: Canvas) {
                super.onDraw(canvas)
                val w = width.toFloat()
                val h = height.toFloat()
                if (w <= 0f || h <= 0f) return
                val cx = w * 0.5f
                val cy = h * 0.5f
                if (closeBtnHovered) {
                    canvas.drawCircle(cx, cy, minOf(w, h) * 0.44f, circlePaint)
                }
                val arm = minOf(w, h) * 0.22f
                xPaint.color = Color.parseColor(
                    if (closeBtnHovered) "#FFFFFF" else if (isActive) "#CBD5E1" else "#94A3B8"
                )
                canvas.drawLine(cx - arm, cy - arm, cx + arm, cy + arm, xPaint)
                canvas.drawLine(cx - arm, cy + arm, cx + arm, cy - arm, xPaint)
            }
        }.apply {
            alpha = 0f
            isClickable = false
            isFocusable = false
            contentDescription = "Disconnect"
            layoutParams = LinearLayout.LayoutParams(context.dpPx(20), context.dpPx(20)).apply {
                leftMargin = context.dpPx(6)
            }
            setOnClickListener {
                onDisconnect.invoke()
            }
        }
        closeBtnRef = closeBtn
        container.addView(closeBtn)
    }
    return container
}

internal fun createPlusTabButton(
    context: Context,
    desc: String,
    onTap: () -> Unit,
    onLongPress: () -> Unit
): View = object : View(context) {
    private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#181B22")
        style = Paint.Style.FILL
    }
    private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#2E323C")
        style = Paint.Style.STROKE
        strokeWidth = context.dpPx(1).toFloat()
    }
    private val plusPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#E2E8F0")
        style = Paint.Style.STROKE
        strokeWidth = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, 1.8f, resources.displayMetrics)
        strokeCap = Paint.Cap.ROUND
    }
    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width.toFloat()
        val h = height.toFloat()
        if (w <= 0f || h <= 0f) return
        val cx = w * 0.5f
        val cy = h * 0.5f
        val rad = minOf(w, h) * 0.45f
        canvas.drawCircle(cx, cy, rad, bgPaint)
        canvas.drawCircle(cx, cy, rad, borderPaint)
        val arm = minOf(w, h) * 0.21f
        canvas.drawLine(cx - arm, cy, cx + arm, cy, plusPaint)
        canvas.drawLine(cx, cy - arm, cx, cy + arm, plusPaint)
    }
}.apply {
    contentDescription = desc
    isClickable = true
    isFocusable = true
    layoutParams = LinearLayout.LayoutParams(context.dpPx(30), context.dpPx(30)).apply {
        leftMargin = context.dpPx(4)
        bottomMargin = context.dpPx(4)
    }
    setOnClickListener { onTap() }
    setOnLongClickListener {
        onLongPress()
        true
    }
}
