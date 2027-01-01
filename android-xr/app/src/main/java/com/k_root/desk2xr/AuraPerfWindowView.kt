package com.k_root.desk2xr

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.text.SpannableStringBuilder
import android.text.Spanned
import android.text.style.ForegroundColorSpan
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.widget.LinearLayout
import android.widget.TextView
import kotlin.math.max

/**
 * Windows 11 Task Manager "Performance"-style floating view for XREAL AURA.
 * Uses OST-safe opaque dark slate (#161A22 / #1D222D) — never pure #000000.
 */
internal class AuraPerfWindowView(
    context: Context,
    private val onClose: () -> Unit,
) : LinearLayout(context) {

    private val isJa: Boolean get() = AppI18n.resolvedCode(context).startsWith("ja")

    private val modeBadge: TextView
    private val heapValue: TextView
    private val heapUsageBar: MemoryUsageBarView
    private val heapSub: TextView
    private val heapChart: PerfSparklineView

    private val fpsValue: TextView
    private val fpsBadge: TextView
    private val fpsSub: TextView
    private val fpsChart: PerfSparklineView

    private val tempValue: TextView
    private val tempSub: TextView
    private val tempChart: PerfSparklineView

    private val pssValue: TextView
    private val ramUsageBar: MemoryUsageBarView
    private val pssSub: TextView
    private val pssChart: PerfSparklineView

    private val listener: (AuraPerfSnapshot) -> Unit = { snap ->
        bindSnapshot(snap)
    }

    init {
        orientation = VERTICAL
        setPadding(dp(14), dp(12), dp(14), dp(14))
        background = GradientDrawable().apply {
            setColor(Color.parseColor("#161A22"))
            cornerRadius = dp(14).toFloat()
            setStroke(dp(1), Color.parseColor("#333A4A"))
        }

        // Header bar
        val header = LinearLayout(context).apply {
            orientation = HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
                bottomMargin = dp(10)
            }
        }
        val title = TextView(context).apply {
            text = if (isJa) "AURA パフォーマンス" else "AURA Performance"
            textSize = 15f
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(Color.parseColor("#E6EAF2"))
            layoutParams = LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f)
        }
        modeBadge = TextView(context).apply {
            text = "Home Space"
            textSize = 11f
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(Color.parseColor("#93C5FD"))
            setPadding(dp(8), dp(3), dp(8), dp(3))
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#1E293B"))
                cornerRadius = dp(6).toFloat()
                setStroke(dp(1), Color.parseColor("#334155"))
            }
            layoutParams = LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT).apply {
                marginEnd = dp(8)
            }
        }
        val closeBtn = TextView(context).apply {
            text = "×"
            textSize = 18f
            gravity = Gravity.CENTER
            setTextColor(Color.parseColor("#CBD5E1"))
            isClickable = true
            isFocusable = true
            contentDescription = if (isJa) "閉じる" else "Close"
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#232936"))
                cornerRadius = dp(8).toFloat()
                setStroke(dp(1), Color.parseColor("#374054"))
            }
            layoutParams = LayoutParams(dp(34), dp(30))
            setOnClickListener { onClose() }
        }
        header.addView(title)
        header.addView(modeBadge)
        header.addView(closeBtn)
        addView(header)

        // Row 1: Java Heap | FPS
        val row1 = LinearLayout(context).apply {
            orientation = HORIZONTAL
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f).apply {
                bottomMargin = dp(8)
            }
        }
        val heapCard = buildCard(context, if (isJa) "Java ヒープ" else "Java Heap", "#38BDF8", includeUsageBar = true)
        heapValue = heapCard.valueText
        heapUsageBar = heapCard.usageBar!!
        heapSub = heapCard.subText
        heapChart = heapCard.sparkline
        row1.addView(heapCard.root, LayoutParams(0, LayoutParams.MATCH_PARENT, 1f).apply { marginEnd = dp(8) })

        val fpsCard = buildCard(context, "FPS", "#34D399", showTag = true)
        fpsValue = fpsCard.valueText
        fpsBadge = fpsCard.tagText!!
        fpsSub = fpsCard.subText
        fpsChart = fpsCard.sparkline
        row1.addView(fpsCard.root, LayoutParams(0, LayoutParams.MATCH_PARENT, 1f))
        addView(row1)

        // Row 2: Temperature / Thermal | Memory Breakdown / Device RAM
        val row2 = LinearLayout(context).apply {
            orientation = HORIZONTAL
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f)
        }
        val tempCard = buildCard(context, if (isJa) "温度 / Thermal" else "Temp / Thermal", "#FBBF24")
        tempValue = tempCard.valueText
        tempSub = tempCard.subText
        tempChart = tempCard.sparkline
        row2.addView(tempCard.root, LayoutParams(0, LayoutParams.MATCH_PARENT, 1f).apply { marginEnd = dp(8) })

        val pssCard = buildCard(context, if (isJa) "メモリ内訳 / 端末 RAM" else "Memory / Device RAM", "#A78BFA", includeUsageBar = true)
        pssValue = pssCard.valueText
        ramUsageBar = pssCard.usageBar!!
        pssSub = pssCard.subText
        pssChart = pssCard.sparkline
        row2.addView(pssCard.root, LayoutParams(0, LayoutParams.MATCH_PARENT, 1f))
        addView(row2)
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        AuraPerfMonitor.addListener(context, listener)
        val cur = AuraPerfMonitor.latestSnapshot
        if (cur.timestampMs > 0L) bindSnapshot(cur)
    }

    override fun onDetachedFromWindow() {
        AuraPerfMonitor.removeListener(listener)
        super.onDetachedFromWindow()
    }

    private fun bindSnapshot(snap: AuraPerfSnapshot) {
        val ja = isJa
        modeBadge.text = when {
            FullSpaceVrSurfaceController.isActive() -> "PCVR"
            FullSpaceSessionController.isFullSpaceActive -> "Full Space"
            else -> "Home Space"
        }

        // Java Heap card
        val heapColor = severityColor(snap.memSeverity, "#38BDF8")
        heapValue.setTextColor(heapColor)
        heapValue.text = "${snap.heapUsedMb.toInt()} / ${snap.heapMaxMb.toInt()} MB (${snap.heapPct.toInt()}%)"
        val heapFrac = if (snap.heapMaxMb > 0f) (snap.heapUsedMb / snap.heapMaxMb) else 0f
        heapUsageBar.setUsed(heapFrac, heapColor)
        heapSub.text = if (snap.totalPssMb > 0f) {
            "Native ${snap.nativeAllocMb.toInt()} MB · PSS ${snap.totalPssMb.toInt()} MB"
        } else {
            "Native ${snap.nativeAllocMb.toInt()} MB"
        }
        val hist = AuraPerfMonitor.copyHistories()
        val heapPeak = hist.heapMb.filter { it.isFinite() }.maxOrNull() ?: 32f
        val heapCeil = max(64f, heapPeak * 1.25f).coerceAtMost(max(64f, snap.heapMaxMb))
        heapChart.setAccentColor(heapColor)
        heapChart.updateData(hist.heapMb, 0f, heapCeil, "${heapCeil.toInt()}MB")

        // FPS card
        val fpsColor = severityColor(snap.fpsSeverity, "#34D399")
        fpsValue.setTextColor(fpsColor)
        fpsValue.text = if (snap.displayFps > 0f) "${"%.1f".format(snap.displayFps)} fps" else "-- fps"
        fpsBadge.text = snap.fpsSourceLabel
        fpsSub.text = when {
            snap.vrActive -> "rx ${"%.1f".format(snap.vrRxFps)} · ${"%.1f".format(snap.vrMbps)} Mbps · ATW ${"%.2f".format(snap.vrErrDeg)}°"
            snap.active2dCount > 0 -> {
                val streamsLabel = if (ja) "${snap.active2dCount}枚" else "${snap.active2dCount} win"
                "${"%.1f".format(snap.total2dMbps)} Mbps · dec ${"%.1f".format(snap.avg2dDecMs)}ms · $streamsLabel"
            }
            else -> if (ja) "UI 描画 (ストリーム待機)" else "UI render (idle)"
        }
        val fpsPeak = hist.fps.filter { it.isFinite() }.maxOrNull() ?: 72f
        val fpsCeil = max(75f, fpsPeak * 1.1f)
        fpsChart.setAccentColor(fpsColor)
        fpsChart.updateData(hist.fps, 0f, fpsCeil, "${fpsCeil.toInt()}fps")

        // Temperature / Thermal card
        val tempColor = severityColor(snap.thermalSeverity, "#FBBF24")
        tempValue.setTextColor(tempColor)
        tempValue.text = if (snap.batteryTempC.isFinite()) "${"%.1f".format(snap.batteryTempC)}°C" else "--°C"
        val statusLabel = AuraPerfLogic.formatThermalStatusLabel(snap.thermalStatus, ja)
        val hrPart = if (snap.thermalHeadroom.isFinite()) {
            " · HR ${(snap.thermalHeadroom * 100f).toInt()}%"
        } else {
            ""
        }
        val batPart = if (snap.batteryPct >= 0) {
            val chg = if (snap.isCharging) "+" else ""
            " · Bat ${snap.batteryPct}%$chg"
        } else {
            ""
        }
        tempSub.text = "$statusLabel$hrPart$batPart"
        val tempMax = max(55f, (hist.tempC.filter { it.isFinite() }.maxOrNull() ?: 45f) + 3f)
        tempChart.setAccentColor(tempColor)
        tempChart.updateData(hist.tempC, 25f, tempMax, "${tempMax.toInt()}°C")

        // Memory breakdown / Device RAM card
        pssValue.text = if (snap.totalPssMb > 0f) "PSS ${snap.totalPssMb.toInt()} MB" else "PSS -- MB"
        val pssPeak = hist.pssMb.filter { it.isFinite() }.maxOrNull() ?: 128f
        val pssCeil = max(256f, max(pssPeak, snap.totalPssMb) * 1.25f)
        ramUsageBar.setBreakdown(
            javaMb = snap.dalvikPssMb,
            nativeMb = snap.nativePssMb,
            otherMb = snap.otherPssMb,
            capacityMb = pssCeil,
        )
        val legend = SpannableStringBuilder()
        fun appendColored(text: String, colorHex: String) {
            val start = legend.length
            legend.append(text)
            legend.setSpan(
                ForegroundColorSpan(Color.parseColor(colorHex)),
                start,
                legend.length,
                Spanned.SPAN_EXCLUSIVE_EXCLUSIVE,
            )
        }
        appendColored("J ${snap.dalvikPssMb.toInt()}", COLOR_PSS_JAVA)
        legend.append(" · ")
        appendColored("N ${snap.nativePssMb.toInt()}", COLOR_PSS_NATIVE)
        legend.append(" · ")
        appendColored("${if (ja) "他" else "O"} ${snap.otherPssMb.toInt()}MB", COLOR_PSS_OTHER)
        if (snap.deviceTotalRamGb > 0f) {
            val freeLabel = if (ja) "空き" else "Free"
            legend.append(" | $freeLabel ${"%.1f".format(snap.deviceAvailRamGb)}/${"%.0f".format(snap.deviceTotalRamGb)}GB")
        }
        pssSub.text = legend
        pssChart.updateData(hist.pssMb, 0f, pssCeil, "${pssCeil.toInt()}MB")
    }

    private fun severityColor(sev: PerfSeverity, normalHex: String): Int = when (sev) {
        PerfSeverity.NORMAL -> Color.parseColor(normalHex)
        PerfSeverity.WARN -> Color.parseColor("#FBBF24")
        PerfSeverity.CRITICAL -> Color.parseColor("#F87171")
    }

    private class CardRefs(
        val root: LinearLayout,
        val valueText: TextView,
        val tagText: TextView?,
        val subText: TextView,
        val usageBar: MemoryUsageBarView?,
        val sparkline: PerfSparklineView,
    )

    private fun buildCard(
        context: Context,
        titleText: String,
        accentHex: String,
        showTag: Boolean = false,
        includeUsageBar: Boolean = false,
    ): CardRefs {
        val card = LinearLayout(context).apply {
            orientation = VERTICAL
            setPadding(dp(12), dp(10), dp(12), dp(10))
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#1D222D"))
                cornerRadius = dp(10).toFloat()
                setStroke(dp(1), Color.parseColor("#2E3545"))
            }
        }
        val titleRow = LinearLayout(context).apply {
            orientation = HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT)
        }
        val title = TextView(context).apply {
            text = titleText
            textSize = 11.5f
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(Color.parseColor("#94A3B8"))
            layoutParams = LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f)
        }
        titleRow.addView(title)
        val tagView = if (showTag) {
            TextView(context).apply {
                text = "--"
                textSize = 10f
                typeface = Typeface.DEFAULT_BOLD
                setTextColor(Color.parseColor("#0F172A"))
                setPadding(dp(6), dp(1), dp(6), dp(1))
                background = GradientDrawable().apply {
                    setColor(Color.parseColor(accentHex))
                    cornerRadius = dp(5).toFloat()
                }
            }.also { titleRow.addView(it) }
        } else {
            null
        }
        card.addView(titleRow)

        val value = TextView(context).apply {
            text = "--"
            textSize = 18f
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setTextColor(Color.parseColor(accentHex))
            maxLines = 1
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
                topMargin = dp(2)
            }
        }
        card.addView(value)

        val bar = if (includeUsageBar) {
            MemoryUsageBarView(context, Color.parseColor(accentHex)).apply {
                layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, dp(8)).apply {
                    topMargin = dp(4)
                    bottomMargin = dp(2)
                }
            }.also { card.addView(it) }
        } else {
            null
        }

        val sub = TextView(context).apply {
            text = "--"
            textSize = 10.5f
            setTextColor(Color.parseColor("#9AA6B8"))
            maxLines = 1
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
                topMargin = dp(1)
                bottomMargin = dp(6)
            }
        }
        card.addView(sub)

        val spark = PerfSparklineView(context, Color.parseColor(accentHex)).apply {
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f).apply {
                minimumHeight = dp(56)
            }
        }
        card.addView(spark)

        return CardRefs(card, value, tagView, sub, bar, spark)
    }

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP,
        v.toFloat(),
        resources.displayMetrics,
    ).toInt()

    companion object {
        internal const val COLOR_PSS_JAVA = "#38BDF8"
        internal const val COLOR_PSS_NATIVE = "#A78BFA"
        internal const val COLOR_PSS_OTHER = "#F472B6"
    }
}

/**
 * Windows 11 Task Manager style area sparkline with pre-allocated drawing objects.
 */
internal class PerfSparklineView(
    context: Context,
    initialAccentColor: Int,
) : View(context) {

    private var accentColor = initialAccentColor
    private var samples: FloatArray = FloatArray(0)
    private var minVal = 0f
    private var maxVal = 100f
    private var topLabel = ""

    private val density = resources.displayMetrics.density
    private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#141922")
        style = Paint.Style.FILL
    }
    private val gridPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#262C38")
        style = Paint.Style.STROKE
        strokeWidth = 1f * density
    }
    private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#333C4D")
        style = Paint.Style.STROKE
        strokeWidth = 1f * density
    }
    private val linePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = initialAccentColor
        style = Paint.Style.STROKE
        strokeWidth = 2f * density
        strokeJoin = Paint.Join.ROUND
        strokeCap = Paint.Cap.ROUND
    }
    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = (initialAccentColor and 0x00FFFFFF) or 0x2E000000
        style = Paint.Style.FILL
    }
    private val labelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#7D889B")
        textSize = TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_SP,
            9.5f,
            resources.displayMetrics,
        )
        textAlign = Paint.Align.RIGHT
    }
    private val rect = RectF()
    private val linePath = Path()
    private val fillPath = Path()

    fun setAccentColor(color: Int) {
        if (accentColor == color) return
        accentColor = color
        linePaint.color = color
        fillPaint.color = (color and 0x00FFFFFF) or 0x2E000000
    }

    fun updateData(values: FloatArray, minValue: Float, maxValue: Float, topScaleLabel: String) {
        samples = values
        minVal = minValue
        maxVal = if (maxValue > minValue) maxValue else minValue + 1f
        topLabel = topScaleLabel
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        val w = width.toFloat()
        val h = height.toFloat()
        if (w <= 4f || h <= 4f) return

        val pad = 1f * density
        rect.set(pad, pad, w - pad, h - pad)
        val radius = 6f * density
        canvas.drawRoundRect(rect, radius, radius, bgPaint)

        // Subtle 4x4 grid
        for (i in 1..3) {
            val gy = rect.top + rect.height() * (i / 4f)
            canvas.drawLine(rect.left, gy, rect.right, gy, gridPaint)
            val gx = rect.left + rect.width() * (i / 4f)
            canvas.drawLine(gx, rect.top, gx, rect.bottom, gridPaint)
        }

        val data = samples
        val n = data.size
        if (n >= 2) {
            val span = maxVal - minVal
            val capacity = 60
            val innerW = rect.width()
            val innerH = rect.height() - 4f * density
            val bottom = rect.bottom - 2f * density

            linePath.reset()
            fillPath.reset()
            var started = false
            var firstX = 0f
            var lastX = 0f
            for (i in 0 until n) {
                val v = data[i]
                if (!v.isFinite()) continue
                val fracX = (capacity - n + i).toFloat() / (capacity - 1).toFloat()
                val x = rect.left + fracX * innerW
                val normY = ((v - minVal) / span).coerceIn(0f, 1f)
                val y = bottom - normY * innerH
                if (!started) {
                    linePath.moveTo(x, y)
                    fillPath.moveTo(x, bottom)
                    fillPath.lineTo(x, y)
                    firstX = x
                    started = true
                } else {
                    linePath.lineTo(x, y)
                    fillPath.lineTo(x, y)
                }
                lastX = x
            }
            if (started) {
                fillPath.lineTo(lastX, bottom)
                fillPath.lineTo(firstX, bottom)
                fillPath.close()
                canvas.drawPath(fillPath, fillPaint)
                canvas.drawPath(linePath, linePaint)
            }
        }

        if (topLabel.isNotEmpty()) {
            canvas.drawText(topLabel, rect.right - 5f * density, rect.top + 11f * density, labelPaint)
        }
        canvas.drawRoundRect(rect, radius, radius, borderPaint)
    }
}

/**
 * Horizontal usage bar rendering either a single used segment or stacked J/N/O segments
 * over an OST-safe dark-gray unused track (#262D3B with subtle outline — never pure #000000).
 */
internal class MemoryUsageBarView(
    context: Context,
    initialUsedColor: Int,
) : View(context) {
    private var segCount = 1
    private val segFractions = FloatArray(3)
    private val segColors = IntArray(3).apply { this[0] = initialUsedColor }

    private val density = resources.displayMetrics.density
    private val trackPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#262D3B")
        style = Paint.Style.FILL
    }
    private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#3B4457")
        style = Paint.Style.STROKE
        strokeWidth = 1f * density
    }
    private val segPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = initialUsedColor
        style = Paint.Style.FILL
    }
    private val rect = RectF()
    private val segRect = RectF()
    private val clipPath = Path()

    fun setUsed(fraction: Float, color: Int) {
        segCount = 1
        segFractions[0] = if (fraction.isFinite()) fraction.coerceIn(0f, 1f) else 0f
        segColors[0] = color
        invalidate()
    }

    fun setBreakdown(javaMb: Float, nativeMb: Float, otherMb: Float, capacityMb: Float) {
        val cap = if (capacityMb.isFinite() && capacityMb > 0.1f) capacityMb else 1f
        segCount = 3
        segFractions[0] = (if (javaMb.isFinite()) javaMb.coerceAtLeast(0f) else 0f) / cap
        segFractions[1] = (if (nativeMb.isFinite()) nativeMb.coerceAtLeast(0f) else 0f) / cap
        segFractions[2] = (if (otherMb.isFinite()) otherMb.coerceAtLeast(0f) else 0f) / cap
        segColors[0] = Color.parseColor(AuraPerfWindowView.COLOR_PSS_JAVA)
        segColors[1] = Color.parseColor(AuraPerfWindowView.COLOR_PSS_NATIVE)
        segColors[2] = Color.parseColor(AuraPerfWindowView.COLOR_PSS_OTHER)
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        val w = width.toFloat()
        val h = height.toFloat()
        if (w <= 0f || h <= 0f) return
        val halfStroke = 0.5f * density
        rect.set(halfStroke, halfStroke, w - halfStroke, h - halfStroke)
        val r = rect.height() * 0.5f

        canvas.drawRoundRect(rect, r, r, trackPaint)
        val innerW = rect.width()
        val save = canvas.save()
        clipPath.reset()
        clipPath.addRoundRect(rect, r, r, Path.Direction.CW)
        canvas.clipPath(clipPath)
        val gap = if (segCount > 1) 1.5f * density else 0f
        var x = rect.left
        for (i in 0 until segCount) {
            val frac = segFractions[i].coerceIn(0f, 1f)
            val segW = innerW * frac
            if (segW > 1f && x < rect.right) {
                val endX = (x + segW).coerceAtMost(rect.right)
                segPaint.color = segColors[i]
                segRect.set(x, rect.top, endX, rect.bottom)
                canvas.drawRect(segRect, segPaint)
                x = endX + gap
            }
        }
        canvas.restoreToCount(save)
        canvas.drawRoundRect(rect, r, r, borderPaint)
    }
}
