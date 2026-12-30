package com.k_root.desk2xr

import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorFilter
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PixelFormat
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.drawable.Drawable
import android.view.View
import org.json.JSONArray

internal data class OverlayMonitorBox(
    val id: String,
    val x: Int,
    val y: Int,
    val width: Int,
    val height: Int,
)

internal fun parseOverlayMonitorsJson(raw: String?): List<OverlayMonitorBox> {
    if (raw.isNullOrEmpty()) return emptyList()
    return try {
        val arr = JSONArray(raw)
        val list = ArrayList<OverlayMonitorBox>(arr.length())
        for (i in 0 until arr.length()) {
            val o = arr.optJSONObject(i) ?: continue
            val id = o.optString("id", "")
            val w = o.optInt("w", 0)
            val h = o.optInt("h", 0)
            if (id.isNotEmpty() && w > 0 && h > 0) {
                list.add(OverlayMonitorBox(id, o.optInt("x", 0), o.optInt("y", 0), w, h))
            }
        }
        list
    } catch (_: Exception) {
        emptyList()
    }
}

internal class SpatialPanelRimDrawable(
    private val density: Float,
    private val cornerRadiusDp: Float = 32f,
    private val strokeWidthDp: Float = 1.5f,
) : Drawable() {
    private val strokePx = (strokeWidthDp * density).coerceAtLeast(1.25f)
    private val rimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = strokePx
    }
    private val rimRect = RectF()
    private var lastW = -1f
    private var lastH = -1f

    override fun draw(canvas: Canvas) {
        val bw = bounds.width().toFloat()
        val bh = bounds.height().toFloat()
        if (bw <= 2f || bh <= 2f) return
        if (bw != lastW || bh != lastH) {
            lastW = bw
            lastH = bh
            rimPaint.shader = LinearGradient(
                bounds.left.toFloat(),
                bounds.top.toFloat(),
                bounds.right.toFloat(),
                bounds.bottom.toFloat(),
                intArrayOf(
                    Color.argb(210, 244, 246, 250),
                    Color.argb(96, 198, 204, 214),
                    Color.argb(176, 240, 243, 248),
                ),
                floatArrayOf(0f, 0.5f, 1f),
                Shader.TileMode.CLAMP,
            )
        }
        val inset = strokePx * 0.5f
        val r = (cornerRadiusDp * density - inset).coerceAtLeast(2f)
        rimRect.set(
            bounds.left + inset,
            bounds.top + inset,
            bounds.right - inset,
            bounds.bottom - inset,
        )
        canvas.drawRoundRect(rimRect, r, r, rimPaint)
    }

    override fun setAlpha(alpha: Int) {
        rimPaint.alpha = alpha
        invalidateSelf()
    }

    override fun setColorFilter(colorFilter: ColorFilter?) {
        rimPaint.colorFilter = colorFilter
        invalidateSelf()
    }

    @Deprecated("Deprecated in Java")
    override fun getOpacity(): Int = PixelFormat.TRANSLUCENT
}

internal class MultiPcBorderDrawable(
    val accentColor: Int,
    val isColored: Boolean,
    var padPx: Int,
    private val density: Float,
    private val surfaceProvider: () -> View?,
    private val deckProvider: () -> View?,
    val drawXrSystemRim: Boolean = false,
    var isFocused: Boolean = false,
    var cornerRadiusScale: Float = 1.0f,
) : Drawable() {
    private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = accentColor
    }
    private val bezelFillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = Color.parseColor("#FF171A1F")
    }
    private val maskPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = Color.BLACK
    }
    private val innerKeylinePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 1f
        color = Color.argb(115, 0, 0, 0)
    }
    private val outerHighlightPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 1.1f * density
    }
    private val focusedMultiPcWhiteOverlayPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = Color.argb(128, 255, 255, 255)
    }
    private val focusedSinglePcWhiteFillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = Color.argb(128, 255, 255, 255)
    }
    private val focusedWhiteStrokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        color = Color.argb(128, 255, 255, 255)
    }
    private val maskPath = Path().apply {
        fillType = Path.FillType.EVEN_ODD
    }
    private val ringPath = Path().apply {
        fillType = Path.FillType.EVEN_ODD
    }
    private val outerRect = RectF()
    private val innerRect = RectF()
    private val keyRect = RectF()
    private val fullRect = RectF()
    private var lastGradL = -1f
    private var lastGradT = -1f
    private var lastGradR = -1f
    private var lastGradB = -1f

    private fun ensureRimGradient(l: Float, t: Float, r: Float, b: Float) {
        if (l == lastGradL && t == lastGradT && r == lastGradR && b == lastGradB) return
        lastGradL = l
        lastGradT = t
        lastGradR = r
        lastGradB = b
        outerHighlightPaint.shader = LinearGradient(
            l, t, r, b,
            intArrayOf(
                Color.argb(88, 210, 214, 224),
                Color.argb(44, 185, 190, 202),
                Color.argb(74, 210, 214, 224),
                Color.argb(44, 185, 190, 202),
            ),
            floatArrayOf(0f, 0.36f, 0.68f, 1f),
            Shader.TileMode.CLAMP,
        )
    }

    override fun draw(canvas: Canvas) {
        val bw = bounds.width().toFloat()
        val bh = bounds.height().toFloat()
        if (bw <= 0f || bh <= 0f) return
        val pad = padPx.coerceAtLeast(1).toFloat()
        val sv = surfaceProvider()
        var inL: Float
        var inT: Float
        var inR: Float
        var inB: Float
        if (sv != null && sv.width > 0 && sv.height > 0) {
            inL = sv.left.toFloat()
            inT = sv.top.toFloat()
            inR = sv.right.toFloat()
            inB = sv.bottom.toFloat()
        } else {
            inL = bounds.left + pad
            inT = bounds.top + pad
            inR = bounds.right - pad
            inB = bounds.bottom - pad
        }
        val dv = deckProvider()
        if (dv != null && dv.visibility == View.VISIBLE && dv.width > 0 && dv.height > 0) {
            inL = minOf(inL, dv.left.toFloat())
            inR = maxOf(inR, dv.right.toFloat())
            inB = maxOf(inB, dv.bottom.toFloat())
        }
        if (inR <= inL || inB <= inT) return

        val minEdge = minOf(bw, bh)
        val outerR = if (drawXrSystemRim) {
            32f * density * cornerRadiusScale
        } else {
            maxOf(minEdge * 0.0345f, 41.5f * density)
        }
        val innerR = if (drawXrSystemRim) {
            (outerR - pad).coerceAtLeast(16f * density * cornerRadiusScale)
        } else {
            (outerR - pad).coerceAtLeast(6f * density)
        }

        fullRect.set(bounds.left.toFloat(), bounds.top.toFloat(), bounds.right.toFloat(), bounds.bottom.toFloat())
        innerRect.set(inL, inT, inR, inB)

        if (drawXrSystemRim) {
            val outL = bounds.left.toFloat()
            val outT = bounds.top.toFloat()
            val outR = bounds.right.toFloat()
            val outB = bounds.bottom.toFloat()
            outerRect.set(outL, outT, outR, outB)

            val rimL = (outL + pad).coerceAtMost(outR)
            val rimT = (outT + pad).coerceAtMost(outB)
            val rimR = (outR - pad).coerceAtLeast(rimL)
            val rimB = (outB - pad).coerceAtLeast(rimT)
            val rimInnerRect = RectF(rimL, rimT, rimR, rimB)
            val rimInnerR = (outerR - pad).coerceAtLeast(16f * density * cornerRadiusScale)

            val hasLetterboxGap = inL > rimL + 1f || inT > rimT + 1f || inR < rimR - 1f || inB < rimB - 1f
            if (hasLetterboxGap) {
                ringPath.reset()
                ringPath.addRoundRect(rimInnerRect, rimInnerR, rimInnerR, Path.Direction.CW)
                ringPath.addRoundRect(innerRect, innerR, innerR, Path.Direction.CW)
                canvas.drawPath(ringPath, bezelFillPaint)
            }

            ringPath.reset()
            ringPath.addRoundRect(outerRect, outerR, outerR, Path.Direction.CW)
            ringPath.addRoundRect(rimInnerRect, rimInnerR, rimInnerR, Path.Direction.CW)
            canvas.drawPath(ringPath, if (isColored) borderPaint else bezelFillPaint)
            if (isFocused) {
                canvas.drawPath(
                    ringPath,
                    if (isColored) focusedMultiPcWhiteOverlayPaint else focusedSinglePcWhiteFillPaint,
                )
            }

            if (!isFocused) {
                keyRect.set(inL + 0.5f, inT + 0.5f, inR - 0.5f, inB - 0.5f)
                val keyR = (innerR - 0.5f).coerceAtLeast(1f)
                canvas.drawRoundRect(keyRect, keyR, keyR, innerKeylinePaint)

                val sw = outerHighlightPaint.strokeWidth
                val inset = sw * 0.5f
                ensureRimGradient(outL, outT, outR, outB)
                keyRect.set(outL + inset, outT + inset, outR - inset, outB - inset)
                canvas.drawRoundRect(keyRect, (outerR - inset).coerceAtLeast(2f), (outerR - inset).coerceAtLeast(2f), outerHighlightPaint)
            }
            return
        }

        if (!isColored) {
            maskPath.reset()
            maskPath.addRect(fullRect, Path.Direction.CW)
            maskPath.addRoundRect(innerRect, innerR, innerR, Path.Direction.CW)
            canvas.drawPath(maskPath, maskPaint)
            if (isFocused) {
                val inset = pad * 0.5f
                focusedWhiteStrokePaint.strokeWidth = pad
                keyRect.set(inL + inset, inT + inset, inR - inset, inB - inset)
                val r = (innerR - inset).coerceAtLeast(1f)
                canvas.drawRoundRect(keyRect, r, r, focusedWhiteStrokePaint)
            }
            return
        }

        val outL = (inL - pad).coerceAtLeast(bounds.left.toFloat())
        val outT = (inT - pad).coerceAtLeast(bounds.top.toFloat())
        val outR = (inR + pad).coerceAtMost(bounds.right.toFloat())
        val outB = (inB + pad).coerceAtMost(bounds.bottom.toFloat())
        outerRect.set(outL, outT, outR, outB)

        val fullSpanOuter = outL <= bounds.left + 1f &&
            outT <= bounds.top + 1f &&
            outR >= bounds.right - 1f &&
            outB >= bounds.bottom - 1f

        ringPath.reset()
        if (fullSpanOuter) {
            ringPath.addRect(outerRect, Path.Direction.CW)
        } else {
            maskPath.reset()
            maskPath.addRect(fullRect, Path.Direction.CW)
            maskPath.addRoundRect(outerRect, outerR, outerR, Path.Direction.CW)
            canvas.drawPath(maskPath, maskPaint)
            ringPath.addRoundRect(outerRect, outerR, outerR, Path.Direction.CW)
        }
        ringPath.addRoundRect(innerRect, innerR, innerR, Path.Direction.CW)
        canvas.drawPath(ringPath, borderPaint)
        if (isFocused) {
            canvas.drawPath(ringPath, focusedMultiPcWhiteOverlayPaint)
        }

        if (!isFocused) {
            keyRect.set(inL + 0.5f, inT + 0.5f, inR - 0.5f, inB - 0.5f)
            val keyR = (innerR - 0.5f).coerceAtLeast(1f)
            canvas.drawRoundRect(keyRect, keyR, keyR, innerKeylinePaint)
        }
    }

    override fun setAlpha(alpha: Int) {
        borderPaint.alpha = alpha
        invalidateSelf()
    }

    override fun setColorFilter(colorFilter: ColorFilter?) {
        borderPaint.colorFilter = colorFilter
        invalidateSelf()
    }

    @Deprecated("Deprecated in Java")
    override fun getOpacity(): Int = PixelFormat.TRANSLUCENT
}

internal class PinchHoldRingView(context: android.content.Context) : View(context) {
    private val density = context.resources.displayMetrics.density.coerceAtLeast(1f)
    private val sizePx = (44f * density).toInt()
    private val haloPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 4.2f * density
        strokeCap = Paint.Cap.ROUND
        color = Color.parseColor("#99101622")
    }
    private val ringPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 2.6f * density
        strokeCap = Paint.Cap.ROUND
        color = Color.parseColor("#F2F8FAFC")
    }
    private val arcRect = RectF()
    private var progress = 0f
    private var animator: android.animation.ValueAnimator? = null

    init {
        isClickable = false
        isFocusable = false
        importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_NO
        visibility = GONE
    }

    fun startHoldProgress(centerXInParent: Float, centerYInParent: Float, durationMs: Long) {
        animator?.cancel()
        translationX = centerXInParent - sizePx * 0.5f
        translationY = centerYInParent - sizePx * 0.5f
        alpha = 1f
        progress = 0f
        visibility = VISIBLE
        invalidate()
        animator = android.animation.ValueAnimator.ofFloat(0f, 1f).apply {
            duration = durationMs.coerceAtLeast(80L)
            interpolator = android.view.animation.LinearInterpolator()
            addUpdateListener { va ->
                progress = va.animatedValue as Float
                invalidate()
            }
            start()
        }
    }

    fun showInstantPulse(centerXInParent: Float, centerYInParent: Float) {
        animator?.cancel()
        translationX = centerXInParent - sizePx * 0.5f
        translationY = centerYInParent - sizePx * 0.5f
        progress = 1f
        alpha = 1f
        visibility = VISIBLE
        invalidate()
        animator = android.animation.ValueAnimator.ofFloat(1f, 0f).apply {
            duration = 160L
            interpolator = android.view.animation.DecelerateInterpolator()
            addUpdateListener { va ->
                alpha = va.animatedValue as Float
            }
            addListener(object : android.animation.AnimatorListenerAdapter() {
                override fun onAnimationEnd(animation: android.animation.Animator) {
                    if (animator === animation) {
                        visibility = GONE
                    }
                }

                override fun onAnimationCancel(animation: android.animation.Animator) {
                    if (animator === animation) {
                        visibility = GONE
                    }
                }
            })
            start()
        }
    }

    fun cancelAndHide() {
        animator?.cancel()
        animator = null
        progress = 0f
        alpha = 1f
        visibility = GONE
    }

    override fun onDraw(canvas: Canvas) {
        if (progress <= 0f) return
        val inset = haloPaint.strokeWidth * 0.5f + density
        arcRect.set(inset, inset, width - inset, height - inset)
        val sweep = (progress.coerceIn(0f, 1f)) * 360f
        canvas.drawArc(arcRect, -90f, sweep, false, haloPaint)
        canvas.drawArc(arcRect, -90f, sweep, false, ringPaint)
    }
}
