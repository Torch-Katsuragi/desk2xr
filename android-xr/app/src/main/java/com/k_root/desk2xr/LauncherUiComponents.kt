package com.k_root.desk2xr

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.util.TypedValue
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.widget.Button
import android.widget.LinearLayout
import android.widget.TextView
import kotlin.math.roundToInt

internal enum class TabTransportKind { NONE, USB, WIFI }

internal object LauncherTabColors {
    const val TAB_DECK_BG = "#1E2026"
    const val TAB_DECK_BORDER = "#383C47"
    const val TAB_ACTIVE_BORDER = "#4A505E"
    const val TAB_INACTIVE_BG = "#15171C"
    const val TAB_INACTIVE_BORDER = "#282B33"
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

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width.toFloat()
        val h = height.toFloat()
        if (w <= 0f || h <= 0f) return
        val corner = context.dpPx(10).toFloat()
        val rect = RectF(context.dpPx(1).toFloat(), context.dpPx(1).toFloat(), w - context.dpPx(1), h - context.dpPx(1))

        val fgColor: Int
        when {
            iconActive && activeOnOtherHost -> {
                bgPaint.color = Color.parseColor(MonochromeTokens.SURFACE_CONTAINER_HIGH)
                borderPaint.color = Color.parseColor(MonochromeTokens.ACCENT_LIGHT)
                borderPaint.strokeWidth = context.dpPx(1).toFloat() * 1.5f
                fgColor = Color.parseColor(MonochromeTokens.TEXT_PRIMARY)
            }
            iconActive -> {
                bgPaint.color = Color.parseColor(MonochromeTokens.ACCENT_LIGHT)
                borderPaint.color = Color.TRANSPARENT
                borderPaint.strokeWidth = 0f
                fgColor = Color.parseColor(MonochromeTokens.ON_ACCENT_DARK)
            }
            else -> {
                bgPaint.color = Color.parseColor(MonochromeTokens.SURFACE_CONTAINER_HIGH)
                borderPaint.color = Color.parseColor(MonochromeTokens.BORDER_SUBTLE)
                borderPaint.strokeWidth = context.dpPx(1).toFloat()
                fgColor = Color.parseColor(MonochromeTokens.TEXT_SECONDARY)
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
            drawMicVector(canvas, cx, cy, box, fgColor, iconActive, iconPaint)
        } else {
            drawSpeakerVector(
                canvas, cx, cy, box, fgColor,
                active = iconActive && hasActiveVolume(),
                p = iconPaint
            )
        }
    }
}

internal class VolumeBarView(
    context: Context,
    private val onVolumeChanged: (pct: Int, persist: Boolean) -> Unit,
) : View(context) {
    var percent: Int = 100
        set(value) {
            val c = value.coerceIn(0, 200)
            if (field != c) {
                field = c
                invalidate()
            }
        }
    var highlighted: Boolean = false
        set(value) {
            if (field != value) {
                field = value
                invalidate()
            }
        }

    private val trackPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val tickPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val thumbPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val thumbRingPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = context.dpPx(1).toFloat() * 1.4f
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width.toFloat()
        val h = height.toFloat()
        if (w <= context.dpPx(20) || h <= 0f) return
        val pad = context.dpPx(8).toFloat()
        val usableW = (w - pad * 2f).coerceAtLeast(1f)
        val cy = h * 0.5f
        val trackH = context.dpPx(6).toFloat()
        val halfH = trackH * 0.5f

        trackPaint.color = Color.parseColor("#2A2D35")
        canvas.drawRoundRect(RectF(pad, cy - halfH, w - pad, cy + halfH), halfH, halfH, trackPaint)

        // 100% unity reference notch at center
        val midX = pad + usableW * 0.5f
        tickPaint.color = Color.parseColor("#6B7280")
        canvas.drawRoundRect(
            RectF(midX - context.dpPx(1), cy - context.dpPx(6), midX + context.dpPx(1), cy + context.dpPx(6)),
            context.dpPx(1).toFloat(),
            context.dpPx(1).toFloat(),
            tickPaint
        )

        val frac = (percent / 200f).coerceIn(0f, 1f)
        val thumbX = pad + usableW * frac
        fillPaint.color = Color.parseColor(if (highlighted) MonochromeTokens.ACCENT_LIGHT else "#9CA3AF")
        if (thumbX > pad + 1f) {
            canvas.drawRoundRect(RectF(pad, cy - halfH, thumbX, cy + halfH), halfH, halfH, fillPaint)
        }

        val r = context.dpPx(7).toFloat()
        thumbPaint.color = Color.parseColor(MonochromeTokens.TEXT_PRIMARY)
        thumbRingPaint.color = Color.parseColor(MonochromeTokens.BG_PAGE_OPAQUE)
        canvas.drawCircle(thumbX, cy, r, thumbPaint)
        canvas.drawCircle(thumbX, cy, r, thumbRingPaint)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        val pad = context.dpPx(8).toFloat()
        val usableW = (width.toFloat() - pad * 2f).coerceAtLeast(1f)
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                parent?.requestDisallowInterceptTouchEvent(true)
                updateFromX(event.x, pad, usableW, persist = false)
                return true
            }
            MotionEvent.ACTION_MOVE -> {
                updateFromX(event.x, pad, usableW, persist = false)
                return true
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                updateFromX(event.x, pad, usableW, persist = true)
                parent?.requestDisallowInterceptTouchEvent(false)
                return true
            }
        }
        return super.onTouchEvent(event)
    }

    private fun updateFromX(x: Float, pad: Float, usableW: Float, persist: Boolean) {
        val rawFrac = ((x - pad) / usableW).coerceIn(0f, 1f)
        var pct = (rawFrac * 200f).roundToInt()
        if (kotlin.math.abs(pct - 100) <= 3) pct = 100
        percent = pct
        onVolumeChanged(pct, persist)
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

internal fun createTabTransportIconView(context: Context, kind: TabTransportKind, colorHex: String): View =
    object : View(context) {
        private val strokeW = TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_DIP, 1.5f, resources.displayMetrics
        )
        private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor(colorHex)
            style = Paint.Style.STROKE
            strokeWidth = strokeW
            strokeCap = Paint.Cap.ROUND
            strokeJoin = Paint.Join.ROUND
        }
        private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor(colorHex)
            style = Paint.Style.FILL
        }
        private val arcRect = RectF()
        private val plugRect = RectF()

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val w = width.toFloat()
            val h = height.toFloat()
            if (w <= 0f || h <= 0f) return
            val cx = w * 0.5f
            when (kind) {
                TabTransportKind.USB -> {
                    val pxOffset = w * 0.14f
                    canvas.drawLine(cx - pxOffset, h * 0.10f, cx - pxOffset, h * 0.31f, strokePaint)
                    canvas.drawLine(cx + pxOffset, h * 0.10f, cx + pxOffset, h * 0.31f, strokePaint)
                    plugRect.set(cx - w * 0.28f, h * 0.31f, cx + w * 0.28f, h * 0.66f)
                    val r = context.dpPx(2).toFloat()
                    canvas.drawRoundRect(plugRect, r, r, strokePaint)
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
    }.apply {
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
    onDisconnect: (() -> Unit)? = null,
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
        val rightPad = if (onDisconnect != null) context.dpPx(10) else context.dpPx(15)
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

    if (transportKind != TabTransportKind.NONE) {
        container.addView(createTabTransportIconView(context, transportKind, iconColorHex))
    }

    container.addView(TextView(context).apply {
        text = labelText
        textSize = 13f
        setTypeface(null, if (isActive) Typeface.BOLD else Typeface.NORMAL)
        setTextColor(
            Color.parseColor(
                if (isActive) "#F8FAFC" else MonochromeTokens.TEXT_SECONDARY
            )
        )
        maxLines = 1
    })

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
