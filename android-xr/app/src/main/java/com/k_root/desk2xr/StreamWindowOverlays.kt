package com.k_root.desk2xr

import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorFilter
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PixelFormat
import android.graphics.RectF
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

internal class MultiPcBorderDrawable(
    val accentColor: Int,
    val isColored: Boolean,
    var padPx: Int,
    private val density: Float,
    private val surfaceProvider: () -> View?,
    private val deckProvider: () -> View?,
) : Drawable() {
    private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = accentColor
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
        val outerR = maxOf(minEdge * 0.0345f, 41.5f * density)
        val innerR = (outerR - pad).coerceAtLeast(6f * density)

        fullRect.set(bounds.left.toFloat(), bounds.top.toFloat(), bounds.right.toFloat(), bounds.bottom.toFloat())
        innerRect.set(inL, inT, inR, inB)

        if (!isColored) {
            maskPath.reset()
            maskPath.addRect(fullRect, Path.Direction.CW)
            maskPath.addRoundRect(innerRect, innerR, innerR, Path.Direction.CW)
            canvas.drawPath(maskPath, maskPaint)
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

        keyRect.set(inL + 0.5f, inT + 0.5f, inR - 0.5f, inB - 0.5f)
        val keyR = (innerR - 0.5f).coerceAtLeast(1f)
        canvas.drawRoundRect(keyRect, keyR, keyR, innerKeylinePaint)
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
