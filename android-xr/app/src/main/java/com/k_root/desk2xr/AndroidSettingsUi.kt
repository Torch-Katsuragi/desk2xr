package com.k_root.desk2xr

import android.content.Context
import android.content.res.ColorStateList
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
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import com.google.android.material.materialswitch.MaterialSwitch
import kotlin.math.abs
import kotlin.math.ln
import kotlin.math.roundToInt

/**
 * Shared monochrome Android Settings tokens and responsive two-pane Split View + sub-page router
 * modeled after Android XR Settings (two-pane layout) and Kokage Map's SettingsScreen.
 */
object MonochromeTokens {
    const val BG_PAGE_OPAQUE = "#FF111214"
    const val BG_PAGE_TRANSLUCENT = "#ED111214"
    const val BG_RAIL_OPAQUE = "#FF0D0E10"
    const val BG_RAIL_TRANSLUCENT = "#EC0D0E10"
    const val BG_PANE_OPAQUE = "#FF121316"
    const val BG_PANE_TRANSLUCENT = "#ED121316"
    const val SURFACE_CARD_OPAQUE = "#FF1B1C1F"
    const val SURFACE_CARD_TRANSLUCENT = "#EA1B1C20"
    const val SURFACE_CONTAINER_HIGH = "#25272B"
    const val RAIL_SELECTED_BG = "#2A2D33"
    const val RAIL_SELECTED_BORDER = "#3A3E46"
    const val MASTER_BAR_ON = "#E832353B"
    const val MASTER_BAR_OFF = "#E81E2024"
    const val BORDER_SUBTLE = "#2C2E33"
    const val DIVIDER = "#26282D"
    const val TEXT_PRIMARY = "#F1F3F4"
    const val TEXT_SECONDARY = "#9AA0A6"
    const val TEXT_DISABLED = "#5F6368"
    const val ACCENT_LIGHT = "#E2E4E9"
    const val ON_ACCENT_DARK = "#111214"
    const val TEXT_DESTRUCTIVE = "#EE675C"
}

enum class VirtualResTier(val shortLabel: String) {
    R720P("720p"),
    R900P("900p"),
    R1080P("1080p"),
    R1440P("1440p"),
    R2160P("2160p"),
}

enum class VirtualAspectRatio(val landscapeRatio: String, val portraitRatio: String) {
    AR_16_9("16:9", "9:16"),
    AR_16_10("16:10", "10:16"),
    AR_4_3("4:3", "3:4"),
    AR_21_9("21:9", "9:21"),
    AR_32_9("32:9", "32:9"),
}

object VirtualResolutionMatrix {
    data class InferredSelection(
        val tier: VirtualResTier,
        val aspect: VirtualAspectRatio,
        val portrait: Boolean,
        val exactMatch: Boolean,
    )

    fun labelForTier(tier: VirtualResTier, s: AppStrings): String = when (tier) {
        VirtualResTier.R720P -> s.resTier720p
        VirtualResTier.R900P -> s.resTier900p
        VirtualResTier.R1080P -> s.resTier1080p
        VirtualResTier.R1440P -> s.resTier1440p
        VirtualResTier.R2160P -> s.resTier2160p
    }

    fun labelForAspect(aspect: VirtualAspectRatio, portrait: Boolean, s: AppStrings): String {
        val base = when (aspect) {
            VirtualAspectRatio.AR_16_9 -> s.aspect16x9
            VirtualAspectRatio.AR_16_10 -> s.aspect16x10
            VirtualAspectRatio.AR_4_3 -> s.aspect4x3
            VirtualAspectRatio.AR_21_9 -> s.aspect21x9
            VirtualAspectRatio.AR_32_9 -> s.aspect32x9
        }
        return if (portrait && aspect != VirtualAspectRatio.AR_32_9) "$base (${aspect.portraitRatio})" else base
    }

    fun resolveDimensions(tier: VirtualResTier, aspect: VirtualAspectRatio, portrait: Boolean): Pair<Int, Int> {
        val (w, h) = when (tier) {
            VirtualResTier.R720P -> when (aspect) {
                VirtualAspectRatio.AR_16_9 -> 1280 to 720
                VirtualAspectRatio.AR_16_10 -> 1280 to 800
                VirtualAspectRatio.AR_4_3 -> 1024 to 768
                VirtualAspectRatio.AR_21_9 -> 1720 to 720
                VirtualAspectRatio.AR_32_9 -> 2560 to 720
            }
            VirtualResTier.R900P -> when (aspect) {
                VirtualAspectRatio.AR_16_9 -> 1600 to 900
                VirtualAspectRatio.AR_16_10 -> 1600 to 1000
                VirtualAspectRatio.AR_4_3 -> 1280 to 960
                VirtualAspectRatio.AR_21_9 -> 2160 to 900
                VirtualAspectRatio.AR_32_9 -> 3200 to 900
            }
            VirtualResTier.R1080P -> when (aspect) {
                VirtualAspectRatio.AR_16_9 -> 1920 to 1080
                VirtualAspectRatio.AR_16_10 -> 1920 to 1200
                VirtualAspectRatio.AR_4_3 -> 1440 to 1080
                VirtualAspectRatio.AR_21_9 -> 2560 to 1080
                VirtualAspectRatio.AR_32_9 -> 3840 to 1080
            }
            VirtualResTier.R1440P -> when (aspect) {
                VirtualAspectRatio.AR_16_9 -> 2560 to 1440
                VirtualAspectRatio.AR_16_10 -> 2560 to 1600
                VirtualAspectRatio.AR_4_3 -> 1920 to 1440
                VirtualAspectRatio.AR_21_9 -> 3440 to 1440
                VirtualAspectRatio.AR_32_9 -> 4096 to 1152
            }
            VirtualResTier.R2160P -> when (aspect) {
                VirtualAspectRatio.AR_16_9 -> 3840 to 2160
                VirtualAspectRatio.AR_16_10 -> 3840 to 2400
                VirtualAspectRatio.AR_4_3 -> 2880 to 2160
                VirtualAspectRatio.AR_21_9 -> 4096 to 1728
                VirtualAspectRatio.AR_32_9 -> 4096 to 1152
            }
        }
        return if (portrait && aspect != VirtualAspectRatio.AR_32_9) (h to w) else (w to h)
    }

    fun infer(width: Int, height: Int): InferredSelection {
        val portrait = height > width
        val landW = maxOf(width, height).coerceAtLeast(1)
        val landH = minOf(width, height).coerceAtLeast(1)
        for (tier in VirtualResTier.entries) {
            for (aspect in VirtualAspectRatio.entries) {
                val (tw, th) = resolveDimensions(tier, aspect, false)
                if (tw == landW && th == landH) {
                    return InferredSelection(tier, aspect, portrait, exactMatch = true)
                }
            }
        }
        val curRatio = landW.toDouble() / landH.toDouble()
        var bestTier = VirtualResTier.R1080P
        var bestAspect = VirtualAspectRatio.AR_16_9
        var bestScore = Double.MAX_VALUE
        for (tier in VirtualResTier.entries) {
            for (aspect in VirtualAspectRatio.entries) {
                val (tw, th) = resolveDimensions(tier, aspect, false)
                val tr = tw.toDouble() / th.toDouble()
                val aspectErr = abs(ln(curRatio / tr))
                val sizeErr = abs(ln((landW.toDouble() * landH.toDouble()) / (tw.toDouble() * th.toDouble())))
                val score = aspectErr * 4.0 + sizeErr
                if (score < bestScore) {
                    bestScore = score
                    bestTier = tier
                    bestAspect = aspect
                }
            }
        }
        return InferredSelection(bestTier, bestAspect, portrait, exactMatch = false)
    }

    fun formatPresetSummary(preset: MonitorControlPrefs.DefaultVirtualPreset, s: AppStrings): String {
        val inf = infer(preset.width, preset.height)
        val ratioTxt = if (inf.portrait) inf.aspect.portraitRatio else inf.aspect.landscapeRatio
        val specPart = if (inf.portrait) {
            "${inf.tier.shortLabel} • $ratioTxt • ${s.portraitShortBadge}"
        } else {
            "${inf.tier.shortLabel} • $ratioTxt"
        }
        val lockTxt = if (preset.aspectLocked) s.aspectLockShortOn else s.aspectLockShortOff
        return "${preset.width}×${preset.height} ($specPart) • ${preset.hz}Hz • DPI ${preset.dpi}% • $lockTxt"
    }
}

enum class SettingsIcon {
    DISPLAY,
    XR_VIEW,
    VR,
    AUDIO,
    INPUT,
    CONNECTION,
    LANGUAGE,
    TOOLS,
    VIRTUAL_MANAGE,
    FEEDBACK,
    INFO,
    BACK,
}

/** Crisp monochrome 1.9dp stroke vector icon drawer. */
class SettingsIconView(
    ctx: Context,
    private val icon: SettingsIcon,
    tintColor: Int,
) : View(ctx) {
    private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = tintColor
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = tintColor
        style = Paint.Style.FILL
    }
    private val path = Path()
    private val rectF = RectF()

    fun setTintColor(color: Int) {
        if (strokePaint.color != color) {
            strokePaint.color = color
            fillPaint.color = color
            invalidate()
        }
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width.toFloat()
        val h = height.toFloat()
        val s = minOf(w, h)
        if (s <= 0f) return
        val cx = w * 0.5f
        val cy = h * 0.5f
        val sw = (s * 0.082f).coerceAtLeast(2.2f)
        strokePaint.strokeWidth = sw

        when (icon) {
            SettingsIcon.BACK -> {
                val arm = s * 0.27f
                path.reset()
                path.moveTo(cx + arm, cy)
                path.lineTo(cx - arm, cy)
                path.moveTo(cx - arm * 0.15f, cy - arm * 0.78f)
                path.lineTo(cx - arm, cy)
                path.lineTo(cx - arm * 0.15f, cy + arm * 0.78f)
                canvas.drawPath(path, strokePaint)
            }

            SettingsIcon.DISPLAY -> {
                val mw = s * 0.70f
                val mh = s * 0.46f
                rectF.set(cx - mw * 0.5f, cy - s * 0.30f, cx + mw * 0.5f, cy - s * 0.30f + mh)
                canvas.drawRoundRect(rectF, s * 0.08f, s * 0.08f, strokePaint)
                val baseY = cy + s * 0.30f
                canvas.drawLine(cx, rectF.bottom, cx, baseY, strokePaint)
                canvas.drawLine(cx - s * 0.18f, baseY, cx + s * 0.18f, baseY, strokePaint)
            }

            SettingsIcon.XR_VIEW -> {
                // Visor frame (top-left) -> arrow -> PC monitor (bottom-right)
                val gw = s * 0.48f
                val gh = s * 0.22f
                rectF.set(cx - s * 0.36f, cy - s * 0.32f, cx - s * 0.36f + gw, cy - s * 0.32f + gh)
                canvas.drawRoundRect(rectF, s * 0.07f, s * 0.07f, strokePaint)
                // Arrow pointing down-right
                val ax1 = cx - s * 0.08f
                val ay1 = cy - s * 0.02f
                val ax2 = cx + s * 0.08f
                val ay2 = cy + s * 0.12f
                path.reset()
                path.moveTo(ax1, ay1)
                path.lineTo(ax2, ay2)
                path.moveTo(ax2 - s * 0.11f, ay2)
                path.lineTo(ax2, ay2)
                path.lineTo(ax2, ay2 - s * 0.11f)
                canvas.drawPath(path, strokePaint)
                // Monitor target at bottom-right
                val mw = s * 0.44f
                val mh = s * 0.30f
                rectF.set(cx + s * 0.36f - mw, cy + s * 0.04f, cx + s * 0.36f, cy + s * 0.04f + mh)
                canvas.drawRoundRect(rectF, s * 0.06f, s * 0.06f, strokePaint)
                canvas.drawLine(cx + s * 0.04f, cy + s * 0.38f, cx + s * 0.26f, cy + s * 0.38f, strokePaint)
            }

            SettingsIcon.VR -> {
                // Rounded VR headset goggles with bottom nose-bridge notch and dual lens rings
                val left = cx - s * 0.38f
                val right = cx + s * 0.38f
                val top = cy - s * 0.22f
                val bottom = cy + s * 0.22f
                val r = s * 0.10f
                val bridgeW = s * 0.10f
                val bridgeH = s * 0.09f
                path.reset()
                path.moveTo(left + r, top)
                path.lineTo(right - r, top)
                path.quadTo(right, top, right, top + r)
                path.lineTo(right, bottom - r)
                path.quadTo(right, bottom, right - r, bottom)
                path.lineTo(cx + bridgeW, bottom)
                path.lineTo(cx, bottom - bridgeH)
                path.lineTo(cx - bridgeW, bottom)
                path.lineTo(left + r, bottom)
                path.quadTo(left, bottom, left, bottom - r)
                path.lineTo(left, top + r)
                path.quadTo(left, top, left + r, top)
                path.close()
                canvas.drawPath(path, strokePaint)
                val lensR = s * 0.095f
                canvas.drawCircle(cx - s * 0.18f, cy - s * 0.01f, lensR, strokePaint)
                canvas.drawCircle(cx + s * 0.18f, cy - s * 0.01f, lensR, strokePaint)
            }

            SettingsIcon.AUDIO -> {
                val left = cx - s * 0.32f
                val midX = cx - s * 0.18f
                val coneX = cx - s * 0.01f
                path.reset()
                path.moveTo(left, cy - s * 0.10f)
                path.lineTo(midX, cy - s * 0.10f)
                path.lineTo(coneX, cy - s * 0.25f)
                path.lineTo(coneX, cy + s * 0.25f)
                path.lineTo(midX, cy + s * 0.10f)
                path.lineTo(left, cy + s * 0.10f)
                path.close()
                canvas.drawPath(path, strokePaint)
                val arcX = cx + s * 0.03f
                rectF.set(arcX - s * 0.12f, cy - s * 0.15f, arcX + s * 0.12f, cy + s * 0.15f)
                canvas.drawArc(rectF, -55f, 110f, false, strokePaint)
                rectF.set(arcX - s * 0.24f, cy - s * 0.27f, arcX + s * 0.26f, cy + s * 0.27f)
                canvas.drawArc(rectF, -55f, 110f, false, strokePaint)
            }

            SettingsIcon.INPUT -> {
                // Pointer cursor + subtle tap ring
                val ringX = cx - s * 0.10f
                val ringY = cy - s * 0.12f
                canvas.drawCircle(ringX, ringY, s * 0.16f, strokePaint)
                path.reset()
                path.moveTo(cx - s * 0.04f, cy - s * 0.06f)
                path.lineTo(cx - s * 0.02f, cy + s * 0.34f)
                path.lineTo(cx + s * 0.10f, cy + s * 0.22f)
                path.lineTo(cx + s * 0.28f, cy + s * 0.22f)
                path.close()
                canvas.drawPath(path, strokePaint)
            }

            SettingsIcon.CONNECTION -> {
                // Laptop/PC screen + link dot
                val mw = s * 0.62f
                val mh = s * 0.42f
                rectF.set(cx - mw * 0.5f, cy - s * 0.26f, cx + mw * 0.5f, cy - s * 0.26f + mh)
                canvas.drawRoundRect(rectF, s * 0.07f, s * 0.07f, strokePaint)
                val baseY = rectF.bottom + s * 0.10f
                canvas.drawLine(cx - s * 0.38f, baseY, cx + s * 0.38f, baseY, strokePaint)
                canvas.drawCircle(rectF.right - s * 0.12f, rectF.top + s * 0.12f, sw * 0.75f, fillPaint)
            }

            SettingsIcon.LANGUAGE -> {
                val r = s * 0.34f
                canvas.drawCircle(cx, cy, r, strokePaint)
                canvas.drawLine(cx - r, cy, cx + r, cy, strokePaint)
                rectF.set(cx - r * 0.48f, cy - r, cx + r * 0.48f, cy + r)
                canvas.drawOval(rectF, strokePaint)
            }

            SettingsIcon.TOOLS -> {
                val gap = s * 0.06f
                val cell = s * 0.26f
                val r = s * 0.06f
                rectF.set(cx - gap - cell, cy - gap - cell, cx - gap, cy - gap)
                canvas.drawRoundRect(rectF, r, r, strokePaint)
                rectF.set(cx + gap, cy - gap - cell, cx + gap + cell, cy - gap)
                canvas.drawRoundRect(rectF, r, r, strokePaint)
                rectF.set(cx - gap - cell, cy + gap, cx - gap, cy + gap + cell)
                canvas.drawRoundRect(rectF, r, r, strokePaint)
                rectF.set(cx + gap, cy + gap, cx + gap + cell, cy + gap + cell)
                canvas.drawRoundRect(rectF, r, r, strokePaint)
            }

            SettingsIcon.VIRTUAL_MANAGE -> {
                val mw = s * 0.62f
                val mh = s * 0.44f
                rectF.set(cx - mw * 0.5f - s * 0.05f, cy - mh * 0.5f - s * 0.06f, cx + mw * 0.5f - s * 0.05f, cy + mh * 0.5f - s * 0.06f)
                canvas.drawRoundRect(rectF, s * 0.07f, s * 0.07f, strokePaint)
                // Remove / minus badge on bottom-right corner
                val brX = cx + s * 0.18f
                val brY = cy + s * 0.18f
                val brR = s * 0.16f
                canvas.drawCircle(brX, brY, brR, strokePaint)
                canvas.drawLine(brX - brR * 0.45f, brY, brX + brR * 0.45f, brY, strokePaint)
            }

            SettingsIcon.FEEDBACK -> {
                val bw = s * 0.68f
                val bh = s * 0.50f
                val left = cx - bw * 0.5f
                val top = cy - s * 0.30f
                val right = cx + bw * 0.5f
                val bottom = top + bh
                val r = s * 0.09f
                val tailTipX = left + bw * 0.12f
                val tailTipY = cy + s * 0.34f
                path.reset()
                path.moveTo(left + r, top)
                path.lineTo(right - r, top)
                path.quadTo(right, top, right, top + r)
                path.lineTo(right, bottom - r)
                path.quadTo(right, bottom, right - r, bottom)
                path.lineTo(left + bw * 0.34f, bottom)
                path.lineTo(tailTipX, tailTipY)
                path.lineTo(left + bw * 0.16f, bottom)
                path.lineTo(left + r, bottom)
                path.quadTo(left, bottom, left, bottom - r)
                path.lineTo(left, top + r)
                path.quadTo(left, top, left + r, top)
                path.close()
                canvas.drawPath(path, strokePaint)
                canvas.drawLine(left + bw * 0.22f, top + bh * 0.38f, right - bw * 0.22f, top + bh * 0.38f, strokePaint)
                canvas.drawLine(left + bw * 0.22f, top + bh * 0.64f, right - bw * 0.36f, top + bh * 0.64f, strokePaint)
            }

            SettingsIcon.INFO -> {
                val r = s * 0.34f
                canvas.drawCircle(cx, cy, r, strokePaint)
                canvas.drawCircle(cx, cy - s * 0.14f, sw * 0.65f, fillPaint)
                canvas.drawLine(cx, cy - s * 0.02f, cx, cy + s * 0.17f, strokePaint)
            }
        }
    }
}

private class RadioIndicatorView(ctx: Context, private var checked: Boolean) : View(ctx) {
    private val ringPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
    }
    private val dotPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
    }

    fun setCheckedState(isChecked: Boolean) {
        if (checked != isChecked) {
            checked = isChecked
            invalidate()
        }
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val s = minOf(width, height).toFloat()
        if (s <= 0f) return
        val cx = width * 0.5f
        val cy = height * 0.5f
        val r = s * 0.40f
        ringPaint.strokeWidth = (s * 0.09f).coerceAtLeast(2.2f)
        if (checked) {
            ringPaint.color = Color.parseColor(MonochromeTokens.ACCENT_LIGHT)
            dotPaint.color = Color.parseColor(MonochromeTokens.ACCENT_LIGHT)
            canvas.drawCircle(cx, cy, r, ringPaint)
            canvas.drawCircle(cx, cy, r * 0.50f, dotPaint)
        } else {
            ringPaint.color = Color.parseColor(MonochromeTokens.TEXT_SECONDARY)
            canvas.drawCircle(cx, cy, r, ringPaint)
        }
    }
}

data class ExpandableChoiceItem(
    val title: String,
    val summary: String? = null,
    val selected: Boolean,
    val onSelect: () -> Unit,
)

private class ExpandChevronView(ctx: Context, private var expanded: Boolean) : View(ctx) {
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    private val path = Path()

    fun setExpanded(isExpanded: Boolean) {
        if (expanded != isExpanded) {
            expanded = isExpanded
            invalidate()
        }
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val s = minOf(width, height).toFloat()
        if (s <= 0f) return
        val cx = width * 0.5f
        val cy = height * 0.5f
        paint.strokeWidth = (s * 0.095f).coerceAtLeast(2.2f)
        paint.color = Color.parseColor(
            if (expanded) MonochromeTokens.ACCENT_LIGHT else MonochromeTokens.TEXT_SECONDARY
        )
        val dx = s * 0.25f
        val dy = s * 0.13f
        path.reset()
        if (expanded) {
            path.moveTo(cx - dx, cy + dy)
            path.lineTo(cx, cy - dy)
            path.lineTo(cx + dx, cy + dy)
        } else {
            path.moveTo(cx - dx, cy - dy)
            path.lineTo(cx, cy + dy)
            path.lineTo(cx + dx, cy - dy)
        }
        canvas.drawPath(path, paint)
    }
}

/**
 * Responsive Two-Pane Android Settings UI with:
 * - Wide layout (>= 600dp): Left Category Rail + Vertical Divider + Right Detail Pane
 * - Narrow layout (< 600dp): Single-pane Category List pushing into Detail Pane
 * - In-Pane Hierarchical Sub-Page Browsing (push/pop stack inside Right Detail Pane)
 */
class SettingsTwoPaneView(
    private val ctx: Context,
    private val translucent: Boolean,
    private val onExit: () -> Unit,
) {
    data class CategorySpec(
        val id: String,
        val icon: SettingsIcon,
        val title: String,
        val summary: String? = null,
        val buildRoot: (SettingsPaneBuilder) -> Unit,
    )

    private data class SubPageEntry(
        val id: String,
        val title: String,
        val build: (SettingsPaneBuilder) -> Unit,
    )

    val rootLayout: LinearLayout
    private val leftRailContainer: LinearLayout
    private val leftBackBtn: View
    private val leftTitleView: TextView
    private val leftSubtitleView: TextView
    private val leftScrollView: ScrollView
    private val categoryListColumn: LinearLayout

    private val verticalDivider: View

    private val rightPaneContainer: LinearLayout
    private val rightBackBtn: View
    private val rightTitleView: TextView
    private val rightBreadcrumbView: TextView
    private val rightScrollView: ScrollView
    private val rightContentColumn: LinearLayout

    private var categories: List<CategorySpec> = emptyList()
    var selectedCategoryId: String = ""
        private set
    private val subPageStack = ArrayList<SubPageEntry>()
    val currentSubPageId: String?
        get() = subPageStack.lastOrNull()?.id
    private val registeredSubPages = HashMap<String, Pair<String, (SettingsPaneBuilder) -> Unit>>()
    private val expandedRowIds = HashSet<String>()

    private var isWideLayout: Boolean = true
    private var narrowDetailOpen: Boolean = false

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), ctx.resources.displayMetrics
    ).toInt()

    init {
        rootLayout = LinearLayout(ctx).apply {
            orientation = LinearLayout.HORIZONTAL
            isClickable = true
            isFocusable = true
            setBackgroundColor(
                Color.parseColor(
                    if (translucent) MonochromeTokens.BG_PAGE_TRANSLUCENT else MonochromeTokens.BG_PAGE_OPAQUE
                )
            )
        }

        // === Left Category Rail ===
        leftRailContainer = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(
                Color.parseColor(
                    if (translucent) MonochromeTokens.BG_RAIL_TRANSLUCENT else MonochromeTokens.BG_RAIL_OPAQUE
                )
            )
            layoutParams = LinearLayout.LayoutParams(dp(276), LinearLayout.LayoutParams.MATCH_PARENT)
        }

        val leftHeader = LinearLayout(ctx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            minimumHeight = dp(60)
            setPadding(dp(10), dp(10), dp(16), dp(8))
        }
        leftBackBtn = SettingsIconView(
            ctx, SettingsIcon.BACK, Color.parseColor(MonochromeTokens.TEXT_PRIMARY)
        ).apply {
            layoutParams = LinearLayout.LayoutParams(dp(44), dp(44))
            val outVal = TypedValue()
            if (ctx.theme.resolveAttribute(android.R.attr.selectableItemBackgroundBorderless, outVal, true) && outVal.resourceId != 0) {
                setBackgroundResource(outVal.resourceId)
            }
            contentDescription = "Back"
            setOnClickListener { onExit() }
        }
        val leftTitleCol = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(6), 0, 0, 0)
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        leftTitleView = TextView(ctx).apply {
            textSize = 19f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
            maxLines = 1
            ellipsize = TextUtils.TruncateAt.END
        }
        leftSubtitleView = TextView(ctx).apply {
            textSize = 12f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            maxLines = 1
            ellipsize = TextUtils.TruncateAt.END
            visibility = View.GONE
        }
        leftTitleCol.addView(leftTitleView)
        leftTitleCol.addView(leftSubtitleView)
        leftHeader.addView(leftBackBtn)
        leftHeader.addView(leftTitleCol)
        leftRailContainer.addView(leftHeader)

        categoryListColumn = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(10), dp(6), dp(10), dp(20))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
        }
        leftScrollView = ScrollView(ctx).apply {
            isScrollbarFadingEnabled = true
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f
            )
            addView(categoryListColumn)
            attachWheelScroll(this)
        }
        leftRailContainer.addView(leftScrollView)

        // === Vertical Divider ===
        verticalDivider = View(ctx).apply {
            setBackgroundColor(Color.parseColor(MonochromeTokens.DIVIDER))
            layoutParams = LinearLayout.LayoutParams(dp(1), LinearLayout.LayoutParams.MATCH_PARENT)
        }

        // === Right Detail Pane ===
        rightPaneContainer = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(
                Color.parseColor(
                    if (translucent) MonochromeTokens.BG_PANE_TRANSLUCENT else MonochromeTokens.BG_PANE_OPAQUE
                )
            )
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1f)
        }

        val rightHeader = LinearLayout(ctx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            minimumHeight = dp(60)
            setPadding(dp(14), dp(10), dp(20), dp(8))
        }
        rightBackBtn = SettingsIconView(
            ctx, SettingsIcon.BACK, Color.parseColor(MonochromeTokens.TEXT_PRIMARY)
        ).apply {
            visibility = View.GONE
            layoutParams = LinearLayout.LayoutParams(dp(44), dp(44)).apply { rightMargin = dp(4) }
            val outVal = TypedValue()
            if (ctx.theme.resolveAttribute(android.R.attr.selectableItemBackgroundBorderless, outVal, true) && outVal.resourceId != 0) {
                setBackgroundResource(outVal.resourceId)
            }
            contentDescription = "Back"
            setOnClickListener { handleBackPressed() }
        }
        val rightTitleCol = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        rightBreadcrumbView = TextView(ctx).apply {
            textSize = 12f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            maxLines = 1
            ellipsize = TextUtils.TruncateAt.END
            visibility = View.GONE
        }
        rightTitleView = TextView(ctx).apply {
            textSize = 20f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
            maxLines = 1
            ellipsize = TextUtils.TruncateAt.END
        }
        rightTitleCol.addView(rightBreadcrumbView)
        rightTitleCol.addView(rightTitleView)
        rightHeader.addView(rightBackBtn)
        rightHeader.addView(rightTitleCol)
        rightPaneContainer.addView(rightHeader)

        rightContentColumn = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(24), dp(4), dp(24), dp(28))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
        }
        rightScrollView = ScrollView(ctx).apply {
            isScrollbarFadingEnabled = true
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f
            )
            addView(rightContentColumn)
            attachWheelScroll(this)
            addOnLayoutChangeListener { _, l, _, r, _, ol, _, or_, _ ->
                val nw = r - l
                val ow = or_ - ol
                if (nw > 0 && nw != ow) {
                    val sidePad = maxOf(dp(20), (nw - dp(680)) / 2)
                    rightContentColumn.setPadding(sidePad, dp(4), sidePad, dp(28))
                }
            }
        }
        rightPaneContainer.addView(rightScrollView)

        rootLayout.addView(leftRailContainer)
        rootLayout.addView(verticalDivider)
        rootLayout.addView(rightPaneContainer)

        rootLayout.addOnLayoutChangeListener { _, l, _, r, _, ol, _, or_, _ ->
            val nw = r - l
            val ow = or_ - ol
            if (nw > 0 && nw != ow) {
                val wide = nw >= dp(600)
                if (wide != isWideLayout) {
                    isWideLayout = wide
                    if (!wide && selectedCategoryId.isNotEmpty()) {
                        narrowDetailOpen = true
                    }
                    applyResponsiveLayout()
                    renderLeftRail()
                    updateRightHeader()
                }
            }
        }
        applyResponsiveLayout()
    }

    private fun attachWheelScroll(sv: ScrollView) {
        sv.setOnGenericMotionListener { _, ev ->
            if (ev.actionMasked == MotionEvent.ACTION_SCROLL) {
                val vScroll = ev.getAxisValue(MotionEvent.AXIS_VSCROLL)
                if (vScroll != 0f) {
                    sv.smoothScrollBy(0, (-vScroll * dp(56)).roundToInt())
                    return@setOnGenericMotionListener true
                }
            }
            false
        }
    }

    private fun applyResponsiveLayout() {
        if (isWideLayout) {
            leftRailContainer.visibility = View.VISIBLE
            leftRailContainer.layoutParams = LinearLayout.LayoutParams(dp(276), LinearLayout.LayoutParams.MATCH_PARENT)
            verticalDivider.visibility = View.VISIBLE
            rightPaneContainer.visibility = View.VISIBLE
            rightPaneContainer.layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1f)
        } else {
            verticalDivider.visibility = View.GONE
            if (narrowDetailOpen) {
                leftRailContainer.visibility = View.GONE
                rightPaneContainer.visibility = View.VISIBLE
                rightPaneContainer.layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.MATCH_PARENT
                )
            } else {
                leftRailContainer.visibility = View.VISIBLE
                leftRailContainer.layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.MATCH_PARENT
                )
                rightPaneContainer.visibility = View.GONE
            }
        }
    }

    fun setHeader(title: String, subtitle: String? = null) {
        leftTitleView.text = title
        if (subtitle.isNullOrBlank()) {
            leftSubtitleView.visibility = View.GONE
        } else {
            leftSubtitleView.text = subtitle
            leftSubtitleView.visibility = View.VISIBLE
        }
    }

    fun setCategories(
        list: List<CategorySpec>,
        initialCategoryId: String? = null,
        preserveNavigation: Boolean = true,
    ) {
        val prevCatId = selectedCategoryId
        val prevScrollY = rightScrollView.scrollY
        categories = list
        if (list.isEmpty()) {
            selectedCategoryId = ""
            subPageStack.clear()
            registeredSubPages.clear()
            categoryListColumn.removeAllViews()
            rightContentColumn.removeAllViews()
            return
        }

        val resolvedCat = if (preserveNavigation && list.any { it.id == prevCatId }) {
            prevCatId
        } else {
            val target = initialCategoryId ?: list.first().id
            if (list.any { it.id == target }) target else list.first().id
        }

        val catChanged = resolvedCat != prevCatId
        selectedCategoryId = resolvedCat
        if (!preserveNavigation || catChanged) {
            subPageStack.clear()
            expandedRowIds.clear()
            if (!preserveNavigation) {
                narrowDetailOpen = false
                applyResponsiveLayout()
            }
        }

        renderLeftRail()
        renderRightPane(resetScroll = !preserveNavigation || catChanged, targetScrollY = prevScrollY)
    }

    fun selectCategory(categoryId: String) {
        val spec = categories.firstOrNull { it.id == categoryId } ?: return
        val changed = selectedCategoryId != spec.id
        selectedCategoryId = spec.id
        subPageStack.clear()
        if (changed) {
            expandedRowIds.clear()
        }
        if (!isWideLayout) {
            narrowDetailOpen = true
            applyResponsiveLayout()
        }
        renderLeftRail()
        if (changed || rightContentColumn.childCount == 0) {
            renderRightPane(resetScroll = true)
        } else {
            updateRightHeader()
        }
    }

    fun pushSubPage(id: String, title: String, build: (SettingsPaneBuilder) -> Unit) {
        if (!isWideLayout && !narrowDetailOpen) {
            narrowDetailOpen = true
            applyResponsiveLayout()
        }
        val existingIdx = subPageStack.indexOfFirst { it.id == id }
        if (existingIdx >= 0) {
            while (subPageStack.size > existingIdx) {
                subPageStack.removeAt(subPageStack.lastIndex)
            }
        }
        subPageStack.add(SubPageEntry(id, title, build))
        renderRightPane(resetScroll = true)
    }

    fun openRegisteredSubPage(id: String): Boolean {
        val reg = registeredSubPages[id] ?: return false
        pushSubPage(id, reg.first, reg.second)
        return true
    }

    fun popSubPage(): Boolean {
        if (subPageStack.isEmpty()) return false
        subPageStack.removeAt(subPageStack.lastIndex)
        renderRightPane(resetScroll = true)
        return true
    }

    fun handleBackPressed(): Boolean {
        if (popSubPage()) return true
        if (!isWideLayout && narrowDetailOpen) {
            narrowDetailOpen = false
            applyResponsiveLayout()
            renderLeftRail()
            return true
        }
        return false
    }

    private fun activeCategory(): CategorySpec? =
        categories.firstOrNull { it.id == selectedCategoryId } ?: categories.firstOrNull()

    private fun renderLeftRail() {
        categoryListColumn.removeAllViews()
        for (cat in categories) {
            val isSelected = isWideLayout && (cat.id == selectedCategoryId)
            val row = LinearLayout(ctx).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                minimumHeight = dp(56)
                setPadding(dp(14), dp(10), dp(14), dp(10))
                if (isSelected) {
                    background = GradientDrawable().apply {
                        setColor(Color.parseColor(MonochromeTokens.RAIL_SELECTED_BG))
                        cornerRadius = dp(18).toFloat()
                        setStroke(dp(1), Color.parseColor(MonochromeTokens.RAIL_SELECTED_BORDER))
                    }
                } else {
                    val outVal = TypedValue()
                    if (ctx.theme.resolveAttribute(android.R.attr.selectableItemBackground, outVal, true) && outVal.resourceId != 0) {
                        setBackgroundResource(outVal.resourceId)
                    }
                }
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply { bottomMargin = dp(4) }
                setOnClickListener { selectCategory(cat.id) }
            }

            val iconColor = Color.parseColor(
                if (isSelected) MonochromeTokens.ACCENT_LIGHT else MonochromeTokens.TEXT_SECONDARY
            )
            val iconView = SettingsIconView(ctx, cat.icon, iconColor).apply {
                layoutParams = LinearLayout.LayoutParams(dp(22), dp(22)).apply {
                    rightMargin = dp(14)
                }
            }
            val textCol = LinearLayout(ctx).apply {
                orientation = LinearLayout.VERTICAL
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            }
            textCol.addView(TextView(ctx).apply {
                text = cat.title
                textSize = 15f
                typeface = if (isSelected) Typeface.create("sans-serif-medium", Typeface.NORMAL) else Typeface.DEFAULT
                setTextColor(
                    Color.parseColor(
                        if (isSelected) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.ACCENT_LIGHT
                    )
                )
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
            })
            if (!cat.summary.isNullOrBlank()) {
                textCol.addView(TextView(ctx).apply {
                    text = cat.summary
                    textSize = 12f
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                    maxLines = 1
                    ellipsize = TextUtils.TruncateAt.END
                    setPadding(0, dp(2), 0, 0)
                })
            }

            row.addView(iconView)
            row.addView(textCol)
            if (!isWideLayout) {
                row.addView(TextView(ctx).apply {
                    text = "›"
                    textSize = 20f
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                    setPadding(dp(8), 0, 0, dp(2))
                })
            }
            categoryListColumn.addView(row)
        }
    }

    private fun updateRightHeader() {
        val cat = activeCategory()
        val topSub = subPageStack.lastOrNull()
        val showBack = (topSub != null) || !isWideLayout
        rightBackBtn.visibility = if (showBack) View.VISIBLE else View.GONE

        if (topSub != null) {
            rightTitleView.text = topSub.title
            if (cat != null) {
                rightBreadcrumbView.text = "${cat.title}  ›  ${topSub.title}"
                rightBreadcrumbView.visibility = View.VISIBLE
            } else {
                rightBreadcrumbView.visibility = View.GONE
            }
        } else {
            rightTitleView.text = cat?.title ?: ""
            if (!cat?.summary.isNullOrBlank()) {
                rightBreadcrumbView.text = cat?.summary
                rightBreadcrumbView.visibility = View.VISIBLE
            } else {
                rightBreadcrumbView.visibility = View.GONE
            }
        }
    }

    private fun renderRightPane(resetScroll: Boolean, targetScrollY: Int = 0) {
        updateRightHeader()
        rightContentColumn.removeAllViews()
        val cat = activeCategory() ?: return

        // Always build the category root first into a disposable collector if we are on a sub-page,
        // or into the live rightContentColumn when at root, so registeredSubPages stay up-to-date.
        if (subPageStack.isEmpty()) {
            val builder = SettingsPaneBuilder(ctx, translucent, rightContentColumn) { id, title, subBuild ->
                registeredSubPages[id] = title to subBuild
                pushSubPage(id, title, subBuild)
            }
            cat.buildRoot(builder)
        } else {
            val offscreenRoot = LinearLayout(ctx).apply { orientation = LinearLayout.VERTICAL }
            val probeBuilder = SettingsPaneBuilder(ctx, translucent, offscreenRoot) { id, title, subBuild ->
                registeredSubPages[id] = title to subBuild
            }
            cat.buildRoot(probeBuilder)

            // Refresh stacked sub-pages top-down if their builders are registered
            for (i in subPageStack.indices) {
                val entry = subPageStack[i]
                val fresh = registeredSubPages[entry.id]
                if (fresh != null) {
                    subPageStack[i] = SubPageEntry(entry.id, fresh.first, fresh.second)
                }
            }
            val top = subPageStack.last()
            updateRightHeader()
            val subBuilder = SettingsPaneBuilder(ctx, translucent, rightContentColumn) { id, title, subBuild ->
                registeredSubPages[id] = title to subBuild
                pushSubPage(id, title, subBuild)
            }
            top.build(subBuilder)
        }

        if (resetScroll) {
            rightScrollView.post { rightScrollView.scrollTo(0, 0) }
        } else if (targetScrollY > 0) {
            rightScrollView.post { rightScrollView.scrollTo(0, targetScrollY) }
        }
    }

    inner class SettingsPaneBuilder(
        private val context: Context,
        private val isTranslucent: Boolean,
        private val column: LinearLayout,
        private val onRegisterSubPage: (String, String, (SettingsPaneBuilder) -> Unit) -> Unit,
    ) {
        fun addMasterSwitchBar(title: String, checked: Boolean, onToggle: (Boolean) -> Unit) {
            val bar = LinearLayout(context).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                minimumHeight = dp(72)
                setPadding(dp(22), dp(14), dp(20), dp(14))
                background = GradientDrawable().apply {
                    setColor(
                        Color.parseColor(
                            if (checked) MonochromeTokens.MASTER_BAR_ON else MonochromeTokens.MASTER_BAR_OFF
                        )
                    )
                    cornerRadius = dp(26).toFloat()
                    setStroke(dp(1), Color.parseColor(MonochromeTokens.BORDER_SUBTLE))
                }
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = dp(4)
                    bottomMargin = dp(12)
                }
            }
            val label = TextView(context).apply {
                text = title
                textSize = 17f
                typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            }
            val sw = createMonochromeSwitch(checked, true)
            bar.addView(label)
            bar.addView(sw)
            bar.setOnClickListener { onToggle(!checked) }
            column.addView(bar)
        }

        fun addDescription(text: String) {
            column.addView(TextView(context).apply {
                this.text = text
                textSize = 13.5f
                setLineSpacing(dp(3).toFloat(), 1f)
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                setPadding(dp(16), dp(4), dp(16), dp(10))
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                )
            })
        }

        fun addSection(title: String? = null, builder: PreferenceCardBuilder.() -> Unit) {
            if (!title.isNullOrBlank()) {
                column.addView(TextView(context).apply {
                    text = title
                    textSize = 13.5f
                    typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                    setPadding(dp(16), dp(10), dp(16), dp(8))
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT
                    )
                })
            }

            val card = LinearLayout(context).apply {
                orientation = LinearLayout.VERTICAL
                clipToOutline = true
                background = GradientDrawable().apply {
                    setColor(
                        Color.parseColor(
                            if (isTranslucent) MonochromeTokens.SURFACE_CARD_TRANSLUCENT
                            else MonochromeTokens.SURFACE_CARD_OPAQUE
                        )
                    )
                    cornerRadius = dp(20).toFloat()
                    setStroke(dp(1), Color.parseColor(MonochromeTokens.BORDER_SUBTLE))
                }
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply {
                    if (title.isNullOrBlank()) topMargin = dp(4)
                    bottomMargin = dp(10)
                }
            }
            val cardBuilder = PreferenceCardBuilder(context, card, onRegisterSubPage)
            cardBuilder.builder()
            column.addView(card)
        }
    }

    private fun createMonochromeSwitch(checked: Boolean, enabled: Boolean): MaterialSwitch =
        MaterialSwitch(ctx).apply {
            isChecked = checked
            isEnabled = enabled
            isClickable = false
            isFocusable = false
            thumbTintList = ColorStateList(
                arrayOf(intArrayOf(android.R.attr.state_checked), intArrayOf()),
                intArrayOf(
                    Color.parseColor(MonochromeTokens.ON_ACCENT_DARK),
                    Color.parseColor(MonochromeTokens.TEXT_SECONDARY)
                )
            )
            trackTintList = ColorStateList(
                arrayOf(intArrayOf(android.R.attr.state_checked), intArrayOf()),
                intArrayOf(
                    Color.parseColor(MonochromeTokens.ACCENT_LIGHT),
                    Color.parseColor(MonochromeTokens.SURFACE_CONTAINER_HIGH)
                )
            )
            trackDecorationTintList = ColorStateList(
                arrayOf(intArrayOf(android.R.attr.state_checked), intArrayOf()),
                intArrayOf(
                    Color.parseColor(MonochromeTokens.ACCENT_LIGHT),
                    Color.parseColor(MonochromeTokens.TEXT_DISABLED)
                )
            )
        }

    inner class PreferenceCardBuilder(
        private val context: Context,
        private val container: LinearLayout,
        private val onRegisterSubPage: (String, String, (SettingsPaneBuilder) -> Unit) -> Unit,
    ) {
        private var rowCount = 0

        private fun appendDividerIfNeeded() {
            if (rowCount > 0) {
                val div = View(context).apply {
                    setBackgroundColor(Color.parseColor(MonochromeTokens.DIVIDER))
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT,
                        dp(1)
                    ).apply {
                        leftMargin = dp(20)
                        rightMargin = dp(20)
                    }
                }
                container.addView(div)
            }
            rowCount++
        }

        private fun baseRow(enabled: Boolean, onClick: (() -> Unit)?): LinearLayout {
            appendDividerIfNeeded()
            return LinearLayout(context).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                minimumHeight = dp(62)
                setPadding(dp(20), dp(13), dp(20), dp(13))
                if (onClick != null) {
                    val outValue = TypedValue()
                    if (context.theme.resolveAttribute(android.R.attr.selectableItemBackground, outValue, true) && outValue.resourceId != 0) {
                        setBackgroundResource(outValue.resourceId)
                    }
                }
                isClickable = onClick != null
                isFocusable = onClick != null
                alpha = if (enabled) 1.0f else 0.50f
                if (onClick != null) {
                    setOnClickListener { onClick() }
                }
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                )
            }
        }

        private fun buildTextCol(
            title: String,
            summary: String?,
            titleColorHex: String,
            boldTitle: Boolean = true,
        ): LinearLayout {
            val col = LinearLayout(context).apply {
                orientation = LinearLayout.VERTICAL
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                    rightMargin = dp(12)
                }
            }
            col.addView(TextView(context).apply {
                text = title
                textSize = 15.5f
                typeface = if (boldTitle) Typeface.create("sans-serif-medium", Typeface.NORMAL) else Typeface.DEFAULT
                setTextColor(Color.parseColor(titleColorHex))
                maxLines = 2
                ellipsize = TextUtils.TruncateAt.END
            })
            if (!summary.isNullOrBlank()) {
                col.addView(TextView(context).apply {
                    text = summary
                    textSize = 13f
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                    setPadding(0, dp(2), 0, 0)
                    maxLines = 3
                    ellipsize = TextUtils.TruncateAt.END
                })
            }
            return col
        }

        fun addNavRow(
            title: String,
            summary: String?,
            enabled: Boolean = true,
            onClick: () -> Unit,
        ) {
            val row = baseRow(enabled, onClick)
            row.addView(buildTextCol(title, summary, MonochromeTokens.TEXT_PRIMARY))
            row.addView(TextView(context).apply {
                text = "›"
                textSize = 21f
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                setPadding(dp(6), 0, 0, dp(2))
            })
            container.addView(row)
        }

        fun addSubPageRow(
            id: String,
            title: String,
            summary: String?,
            subPageTitle: String = title,
            enabled: Boolean = true,
            buildSubPage: (SettingsPaneBuilder) -> Unit,
        ) {
            registeredSubPages[id] = subPageTitle to buildSubPage
            addNavRow(title, summary, enabled) {
                onRegisterSubPage(id, subPageTitle, buildSubPage)
            }
        }

        fun addExpandableChoiceRow(
            id: String,
            title: String,
            summary: String?,
            enabled: Boolean = true,
            collapseOnSelect: Boolean = true,
            choices: List<ExpandableChoiceItem>,
        ) {
            appendDividerIfNeeded()
            val isExpanded = id in expandedRowIds
            val wrapper = LinearLayout(context).apply {
                orientation = LinearLayout.VERTICAL
                alpha = if (enabled) 1.0f else 0.50f
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                )
            }

            val chevron = ExpandChevronView(context, isExpanded).apply {
                layoutParams = LinearLayout.LayoutParams(dp(20), dp(20)).apply { leftMargin = dp(6) }
            }

            val optionsBox = LinearLayout(context).apply {
                orientation = LinearLayout.VERTICAL
                visibility = if (isExpanded) View.VISIBLE else View.GONE
                setBackgroundColor(
                    Color.parseColor(if (translucent) "#D8141519" else "#FF15161A")
                )
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                )
            }
            optionsBox.addView(View(context).apply {
                setBackgroundColor(Color.parseColor("#23252A"))
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(1)
                )
            })

            choices.forEachIndexed { idx, item ->
                if (idx > 0) {
                    optionsBox.addView(View(context).apply {
                        setBackgroundColor(Color.parseColor("#222429"))
                        layoutParams = LinearLayout.LayoutParams(
                            LinearLayout.LayoutParams.MATCH_PARENT, dp(1)
                        ).apply {
                            leftMargin = dp(52)
                            rightMargin = dp(20)
                        }
                    })
                }
                val optRow = LinearLayout(context).apply {
                    orientation = LinearLayout.HORIZONTAL
                    gravity = Gravity.CENTER_VERTICAL
                    minimumHeight = dp(48)
                    setPadding(dp(32), dp(10), dp(20), dp(10))
                    val outVal = TypedValue()
                    if (context.theme.resolveAttribute(android.R.attr.selectableItemBackground, outVal, true) && outVal.resourceId != 0) {
                        setBackgroundResource(outVal.resourceId)
                    }
                    isClickable = enabled
                    isFocusable = enabled
                    if (enabled) {
                        setOnClickListener {
                            if (collapseOnSelect) {
                                expandedRowIds.remove(id)
                                optionsBox.visibility = View.GONE
                                chevron.setExpanded(false)
                            }
                            item.onSelect()
                        }
                    }
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT
                    )
                }
                val radio = RadioIndicatorView(context, item.selected).apply {
                    layoutParams = LinearLayout.LayoutParams(dp(20), dp(20)).apply {
                        rightMargin = dp(14)
                    }
                }
                optRow.addView(radio)
                optRow.addView(
                    buildTextCol(
                        title = item.title,
                        summary = item.summary,
                        titleColorHex = MonochromeTokens.TEXT_PRIMARY,
                        boldTitle = item.selected
                    )
                )
                optionsBox.addView(optRow)
            }

            val header = LinearLayout(context).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                minimumHeight = dp(62)
                setPadding(dp(20), dp(13), dp(20), dp(13))
                if (enabled) {
                    val outValue = TypedValue()
                    if (context.theme.resolveAttribute(android.R.attr.selectableItemBackground, outValue, true) && outValue.resourceId != 0) {
                        setBackgroundResource(outValue.resourceId)
                    }
                }
                isClickable = enabled
                isFocusable = enabled
                if (enabled) {
                    setOnClickListener {
                        val nextExpanded = !(id in expandedRowIds)
                        if (nextExpanded) {
                            expandedRowIds.add(id)
                        } else {
                            expandedRowIds.remove(id)
                        }
                        optionsBox.visibility = if (nextExpanded) View.VISIBLE else View.GONE
                        chevron.setExpanded(nextExpanded)
                    }
                }
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                )
            }
            header.addView(buildTextCol(title, summary, MonochromeTokens.TEXT_PRIMARY))
            header.addView(chevron)

            wrapper.addView(header)
            wrapper.addView(optionsBox)
            container.addView(wrapper)
        }

        fun addRadioRow(
            title: String,
            summary: String? = null,
            selected: Boolean,
            enabled: Boolean = true,
            onSelect: () -> Unit,
        ) {
            val row = baseRow(enabled, onSelect)
            val radio = RadioIndicatorView(context, selected).apply {
                layoutParams = LinearLayout.LayoutParams(dp(22), dp(22)).apply {
                    rightMargin = dp(16)
                }
            }
            row.addView(radio)
            row.addView(
                buildTextCol(
                    title = title,
                    summary = summary,
                    titleColorHex = MonochromeTokens.TEXT_PRIMARY,
                    boldTitle = selected
                )
            )
            container.addView(row)
        }

        fun addSwitchRow(
            title: String,
            summary: String?,
            checked: Boolean,
            enabled: Boolean = true,
            onToggle: (Boolean) -> Unit,
        ) {
            val row = baseRow(enabled) { onToggle(!checked) }
            row.addView(buildTextCol(title, summary, MonochromeTokens.TEXT_PRIMARY))
            row.addView(createMonochromeSwitch(checked, enabled))
            container.addView(row)
        }

        fun addActionRow(
            title: String,
            summary: String? = null,
            trailingText: String? = null,
            destructive: Boolean = false,
            enabled: Boolean = true,
            onClick: () -> Unit,
        ) {
            val row = baseRow(enabled, onClick)
            val titleColor = when {
                destructive && enabled -> MonochromeTokens.TEXT_DESTRUCTIVE
                !enabled -> MonochromeTokens.TEXT_DISABLED
                else -> MonochromeTokens.TEXT_PRIMARY
            }
            row.addView(buildTextCol(title, summary, titleColor))
            if (!trailingText.isNullOrBlank()) {
                row.addView(TextView(context).apply {
                    text = trailingText
                    textSize = 13f
                    setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                })
            }
            container.addView(row)
        }

        fun addStaticRow(title: String, summary: String?) {
            val row = baseRow(enabled = true, onClick = null)
            row.addView(buildTextCol(title, summary, MonochromeTokens.TEXT_PRIMARY))
            container.addView(row)
        }

        fun addCustomView(view: View) {
            appendDividerIfNeeded()
            container.addView(view)
        }

        fun addInfoRow(title: String, value: String): TextView {
            val row = baseRow(enabled = true, onClick = null)
            row.addView(TextView(context).apply {
                text = title
                textSize = 15.5f
                typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
                layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                    rightMargin = dp(12)
                }
            })
            val valueView = TextView(context).apply {
                text = value
                textSize = 13.5f
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                gravity = Gravity.END
                maxLines = 4
                ellipsize = TextUtils.TruncateAt.END
            }
            row.addView(valueView)
            container.addView(row)
            return valueView
        }

        fun addSliderRow(
            title: String,
            summary: String? = null,
            value: Int,
            minValue: Int,
            maxValue: Int,
            stepValue: Int = 5,
            referenceValue: Int? = 100,
            enabled: Boolean = true,
            wheelCommitDelayMs: Long = 0L,
            meterLevelProvider: (() -> Float)? = null,
            formatValue: (Int) -> String = { "${it}%" },
            onValueChanged: (newValue: Int, persist: Boolean) -> Unit,
        ) {
            val row = baseRow(enabled = enabled, onClick = null)
            row.addView(buildTextCol(title, summary, if (enabled) MonochromeTokens.TEXT_PRIMARY else MonochromeTokens.TEXT_DISABLED))

            val valBadge = TextView(context).apply {
                text = formatValue(value.coerceIn(minValue, maxValue))
                textSize = 13.5f
                typeface = Typeface.DEFAULT_BOLD
                setTextColor(Color.parseColor(if (enabled) MonochromeTokens.ACCENT_LIGHT else MonochromeTokens.TEXT_DISABLED))
                gravity = Gravity.END
                isSingleLine = true
                minWidth = dp(58)
                setPadding(dp(4), dp(4), dp(10), dp(4))
            }

            var pendingWheelCommit: Runnable? = null
            val slider = ValueSliderBarView(
                context = context,
                minVal = minValue,
                maxVal = maxValue,
                stepVal = stepValue,
                refVal = referenceValue,
            ).apply {
                this.isEnabled = enabled
                this.highlighted = enabled
                this.consumeOwnWheel = false
                this.value = value
                this.meterLevelProvider = meterLevelProvider
                layoutParams = LinearLayout.LayoutParams(dp(196), dp(32))
            }

            slider.onValueChanged = { nv, persist ->
                valBadge.text = formatValue(nv)
                pendingWheelCommit?.let { slider.removeCallbacks(it) }
                pendingWheelCommit = null
                onValueChanged(nv, persist)
            }

            valBadge.setOnClickListener {
                val ref = referenceValue ?: return@setOnClickListener
                if (enabled && ref in minValue..maxValue) {
                    pendingWheelCommit?.let { slider.removeCallbacks(it) }
                    pendingWheelCommit = null
                    slider.value = ref
                    valBadge.text = formatValue(ref)
                    onValueChanged(ref, true)
                }
            }

            row.setOnGenericMotionListener { _, ev ->
                if (!enabled || ev.actionMasked != MotionEvent.ACTION_SCROLL) return@setOnGenericMotionListener false
                val vScroll = ev.getAxisValue(MotionEvent.AXIS_VSCROLL)
                val hScroll = ev.getAxisValue(MotionEvent.AXIS_HSCROLL)
                val rawDelta = if (vScroll != 0f) vScroll else hScroll
                if (rawDelta == 0f || !rawDelta.isFinite()) return@setOnGenericMotionListener false

                val dir = if (rawDelta > 0f) 1 else -1
                val step = stepValue.coerceAtLeast(1)
                val aligned = ((slider.value.toFloat() / step.toFloat()).roundToInt() * step)
                var nextV = (aligned + dir * step).coerceIn(minValue, maxValue)
                if (nextV == slider.value && ((dir > 0 && slider.value < maxValue) || (dir < 0 && slider.value > minValue))) {
                    nextV = (slider.value + dir * step).coerceIn(minValue, maxValue)
                }
                if (nextV != slider.value) {
                    slider.value = nextV
                    valBadge.text = formatValue(nextV)
                    pendingWheelCommit?.let { slider.removeCallbacks(it) }
                    if (wheelCommitDelayMs > 0L) {
                        onValueChanged(nextV, false)
                        val commitRun = Runnable {
                            pendingWheelCommit = null
                            onValueChanged(slider.value, true)
                        }
                        pendingWheelCommit = commitRun
                        slider.postDelayed(commitRun, wheelCommitDelayMs)
                    } else {
                        onValueChanged(nextV, true)
                    }
                }
                true
            }

            row.addView(valBadge)
            row.addView(slider)
            container.addView(row)
        }
    }
}
