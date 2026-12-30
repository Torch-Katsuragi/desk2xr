package com.k_root.desk2xr

import android.animation.Animator
import android.animation.AnimatorListenerAdapter
import android.animation.ArgbEvaluator
import android.animation.ValueAnimator
import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.drawable.Drawable
import android.graphics.drawable.GradientDrawable
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.text.TextUtils
import android.util.TypedValue
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.animation.Interpolator
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.TextView
import androidx.xr.runtime.Session
import androidx.xr.runtime.math.IntSize2d
import androidx.xr.runtime.math.Pose
import androidx.xr.runtime.math.Quaternion
import androidx.xr.runtime.math.Vector3
import androidx.xr.scenecore.InputEvent
import androidx.xr.scenecore.InteractableComponent
import androidx.xr.scenecore.PanelEntity
import androidx.xr.scenecore.Space
import org.json.JSONArray
import org.json.JSONObject
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * Desk2XR's floating spatial window bar and dropdown menu for Full Space mode:
 * - Resting state: compact horizontal handle bar floating 12dp above the top edge.
 * - Hover-expanded state: spring-animated dark capsule with 4 actions
 *   [App Icon | Follow Mode | Minimize | Close].
 * - App Icon dropdown menu: rendered inside the Activity's opaque overlay host so it stays
 *   crisp and legible over bright desktop video on optical see-through displays.
 * All icons are drawn procedurally on Canvas with geometric primitives.
 */
@SuppressLint("ViewConstructor")
class FullSpaceWindowChrome(
    private val context: Context,
    private val session: Session,
    private val parentPanel: PanelEntity,
    private val name: String,
    private val isLauncher: Boolean,
    private val isAppWindow: Boolean = false,
    private val isFollowEnabled: () -> Boolean,
    private val onToggleFollowClick: () -> Unit,
    private val onMinimizeClick: () -> Unit,
    private val onCloseClick: () -> Unit,
    private val onInfoOrSettingsClick: () -> Unit,
    private val isSpatialAudioEnabled: () -> Boolean,
    private val onToggleSpatialAudioClick: () -> Unit,
    private val onTidyUpClick: () -> Unit,
    private val onHomeSpaceClick: () -> Unit,
    private val onMenuCloseClick: () -> Unit,
    private val onPresentMenuOverlay: (menuOverlay: View, open: Boolean) -> Int,
    private val onParentPoseDragged: ((Pose, Boolean) -> Unit)? = null,
    private val onChromeInteracted: (() -> Unit)? = null,
    private val onManipulationActiveChanged: ((Boolean) -> Unit)? = null,
    private val getStereo3dMode: (() -> Int)? = null,
    private val onStereo3dMenuClick: (() -> Unit)? = null,
) {
    companion object {
        private const val COLLAPSED_W_DP = 64f
        private const val COLLAPSED_H_DP = 6f
        private const val EXPANDED_W_DP = 256f
        private const val EXPANDED_H_DP = 64f
        private const val BUTTON_SIZE_DP = 48f
        private const val BUTTON_GAP_DP = 8f
        private const val PILL_GAP_ABOVE_WINDOW_DP = 12f
        private const val MENU_WIDTH_DP = 260f
        private const val MENU_ITEM_HEIGHT_DP = 58f
        private const val MENU_VERT_PAD_DP = 8f
        private const val MENU_ITEM_COUNT = 5
        private const val MENU_GAP_BELOW_PILL_DP = 8f
        private const val HOVER_EXIT_DELAY_MS = 140L
        private const val MENU_IDLE_TIMEOUT_MS = 5000L
        private const val DRAG_SLOP_M = 0.018f
        private const val DRAG_CLICK_SUPPRESS_MS = 220L

        private const val SPRING_STIFFNESS = 450f
        private const val SPRING_DAMPING = 0.8f

        private val COLOR_RESTING_HANDLE = Color.parseColor("#EEF2F3F9")
        private val COLOR_SURFACE_EXPANDED = Color.parseColor("#FF1D2024")
        private val COLOR_ICON_IDLE = Color.parseColor("#FFF2F3F9")
        private val COLOR_ICON_ACTIVE = Color.parseColor("#FF003258")
        private val COLOR_BTN_HOVER_IDLE = Color.parseColor("#26F2F3F9")
        private val COLOR_APP_ICON_HALO = Color.parseColor("#389ECAFF")
        private val COLOR_ACTIVE_PILL = Color.parseColor("#FF9ECAFF")
        private val COLOR_MENU_ROW_HOVER = Color.parseColor("#22F2F3F9")
    }

    private enum class ChromeGlyph {
        STEREO_3D,
        FOLLOW,
        MINIMIZE,
        CLOSE,
        INFO,
        SPATIAL_AUDIO_ON,
        SPATIAL_AUDIO_OFF,
        TIDY_UP,
        SPACE_SWAP,
    }

    private class DampedSpringInterpolator(
        stiffness: Float = SPRING_STIFFNESS,
        dampingRatio: Float = SPRING_DAMPING,
    ) : Interpolator {
        private val omega = sqrt(stiffness.toDouble())
        private val zeta = dampingRatio.toDouble()
        private val omegaD = omega * sqrt((1.0 - zeta * zeta).coerceAtLeast(1e-6))
        private val totalSec = 0.42

        override fun getInterpolation(input: Float): Float {
            if (input <= 0f) return 0f
            if (input >= 1f) return 1f
            val t = input * totalSec
            val decay = exp(-zeta * omega * t)
            val valOut = 1.0 - decay * (cos(omegaD * t) + (zeta * omega / omegaD) * sin(omegaD * t))
            return valOut.toFloat()
        }
    }

    private val density = context.resources.displayMetrics.density.coerceAtLeast(1f)
    private fun dp(v: Float): Int = (v * density).roundToInt()
    private fun dpF(v: Float): Float = v * density

    private val mainHandler = Handler(Looper.getMainLooper())
    private val argbEval = ArgbEvaluator()
    private val springInterpolator = DampedSpringInterpolator()

    private var isExpanded = false
    private var isMenuOpen = false
    private var pillHovered = false
    private var containerSelfHovered = false
    private var topBarRayHovered = false
    private var menuHovered = false
    private var appBtnHovered = false
    private var manipulationReported = false
    private var expandProgress = 0f
    private var expandAnimator: ValueAnimator? = null
    private var chromeEntity: PanelEntity? = null
    private var chromeInteractable: InteractableComponent? = null
    private var chromeLocalScale: Float = 1f
    private var disposed = false

    private var dragActive = false
    private var dragExceededSlop = false
    private var dragGrabDistM = 2.0f
    private var dragDownDir = Vector3(0f, 0f, -1f)
    private var dragAnchorPoint = Vector3.Zero
    private var dragPosOffset = Vector3.Zero
    private var dragDownParentRot = Quaternion.Identity
    private var suppressClicksUntilUptimeMs = 0L

    private val hasStereo3dMenu = (!isLauncher && onStereo3dMenuClick != null)
    private val collapsedW = dp(COLLAPSED_W_DP)
    private val collapsedH = dp(COLLAPSED_H_DP)
    private val expandedW = dp(EXPANDED_W_DP)
    private val expandedH = dp(EXPANDED_H_DP)
    private val outerW = dp(EXPANDED_W_DP + 16f)
    private val outerH = dp(EXPANDED_H_DP + 14f)
    private val menuCardW = dp(MENU_WIDTH_DP)
    private val menuItemCountTotal = MENU_ITEM_COUNT + if (hasStereo3dMenu) 1 else 0
    private val menuCardH = dp(MENU_ITEM_HEIGHT_DP * menuItemCountTotal + MENU_VERT_PAD_DP * 2f)

    private val capsuleBgDrawable: PillBackgroundDrawable
    private val rootContainer: FrameLayout
    private val capsuleView: FrameLayout
    private val buttonsRow: LinearLayout
    private val appIconBtn: FrameLayout
    private val appIconBg: GradientDrawable
    private val followBtn: ChromeIconButton
    private val minimizeBtn: ChromeIconButton
    private val closeBtn: ChromeIconButton

    private val menuRootContainer: FrameLayout
    private val menuCard: LinearLayout
    private var spatialAudioRowIcon: MenuIconView? = null
    private var spatialAudioRowLabel: TextView? = null
    private var stereo3dRowLabel: TextView? = null
    private var infoRowLabel: TextView? = null
    private var closeRowLabel: TextView? = null
    private var tidyRowLabel: TextView? = null
    private var homeSpaceRowLabel: TextView? = null

    private val collapseRunnable = Runnable {
        if (!isAnyPillPartHovered() && !topBarRayHovered && !menuHovered && !dragActive && !disposed) {
            closeMenu()
            setExpanded(false)
        }
    }

    private class PillBackgroundDrawable(private val density: Float) : Drawable() {
        var fillColor: Int = COLOR_RESTING_HANDLE
        var strokeAlpha: Float = 0f
        var cornerRadiusPx: Float = 3f * density

        private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeWidth = (1.2f * density).coerceAtLeast(1f)
        }
        private val rect = RectF()
        private var lastW = -1f
        private var lastH = -1f

        override fun draw(canvas: Canvas) {
            val bw = bounds.width().toFloat()
            val bh = bounds.height().toFloat()
            if (bw <= 1f || bh <= 1f) return
            rect.set(bounds.left.toFloat(), bounds.top.toFloat(), bounds.right.toFloat(), bounds.bottom.toFloat())
            fillPaint.color = fillColor
            canvas.drawRoundRect(rect, cornerRadiusPx, cornerRadiusPx, fillPaint)
            if (strokeAlpha > 0.01f) {
                if (bw != lastW || bh != lastH) {
                    lastW = bw
                    lastH = bh
                    strokePaint.shader = LinearGradient(
                        rect.left, rect.top, rect.right, rect.bottom,
                        intArrayOf(
                            Color.argb(110, 244, 246, 250),
                            Color.argb(44, 198, 204, 214),
                            Color.argb(96, 240, 243, 248),
                        ),
                        floatArrayOf(0f, 0.5f, 1f),
                        Shader.TileMode.CLAMP,
                    )
                }
                strokePaint.alpha = (strokeAlpha.coerceIn(0f, 1f) * 255f).roundToInt()
                val inset = strokePaint.strokeWidth * 0.5f
                rect.inset(inset, inset)
                val sr = (cornerRadiusPx - inset).coerceAtLeast(1f)
                canvas.drawRoundRect(rect, sr, sr, strokePaint)
            }
        }

        override fun setAlpha(alpha: Int) {}
        override fun setColorFilter(colorFilter: android.graphics.ColorFilter?) {}
        @Deprecated("Deprecated in Java")
        override fun getOpacity(): Int = android.graphics.PixelFormat.TRANSLUCENT
    }

    private fun drawChromeGlyph(
        canvas: Canvas,
        glyph: ChromeGlyph,
        cx: Float,
        cy: Float,
        sizePx: Float,
        color: Int,
        strokePaint: Paint,
        fillPaint: Paint,
        tmpRect: RectF,
        tmpPath: Path,
    ) {
        val s = sizePx
        val strokeW = (s * 0.085f).coerceAtLeast(1.6f)
        strokePaint.color = color
        strokePaint.strokeWidth = strokeW
        fillPaint.color = color

        when (glyph) {
            ChromeGlyph.STEREO_3D -> {
                tmpRect.set(cx - s * 0.46f, cy - s * 0.30f, cx + s * 0.46f, cy + s * 0.30f)
                canvas.drawRoundRect(tmpRect, s * 0.12f, s * 0.12f, strokePaint)
                val savedAlign = fillPaint.textAlign
                val savedSize = fillPaint.textSize
                val savedTypeface = fillPaint.typeface
                fillPaint.textAlign = Paint.Align.CENTER
                fillPaint.textSize = s * 0.40f
                fillPaint.typeface = android.graphics.Typeface.DEFAULT_BOLD
                val fm = fillPaint.fontMetrics
                val baseY = cy - (fm.ascent + fm.descent) * 0.5f
                canvas.drawText("3D", cx, baseY, fillPaint)
                fillPaint.textAlign = savedAlign
                fillPaint.textSize = savedSize
                fillPaint.typeface = savedTypeface
            }
            ChromeGlyph.FOLLOW -> {
                // Three framing corner brackets + centered mini monitor + person indicator at bottom-right.
                val bx = s * 0.36f
                val by = s * 0.32f
                val leg = s * 0.16f
                // Top-left bracket
                canvas.drawLine(cx - bx, cy - by + leg, cx - bx, cy - by, strokePaint)
                canvas.drawLine(cx - bx, cy - by, cx - bx + leg, cy - by, strokePaint)
                // Top-right bracket
                canvas.drawLine(cx + bx - leg, cy - by, cx + bx, cy - by, strokePaint)
                canvas.drawLine(cx + bx, cy - by, cx + bx, cy - by + leg, strokePaint)
                // Bottom-left bracket
                canvas.drawLine(cx - bx, cy + by - leg, cx - bx, cy + by, strokePaint)
                canvas.drawLine(cx - bx, cy + by, cx - bx + leg, cy + by, strokePaint)
                // Mini monitor pane
                tmpRect.set(cx - s * 0.20f, cy - s * 0.14f, cx + s * 0.10f, cy + s * 0.08f)
                canvas.drawRoundRect(tmpRect, s * 0.04f, s * 0.04f, fillPaint)
                // Person head + shoulder arc at bottom-right
                val px = cx + s * 0.25f
                val headY = cy + s * 0.12f
                canvas.drawCircle(px, headY, s * 0.10f, fillPaint)
                tmpRect.set(px - s * 0.18f, cy + s * 0.23f, px + s * 0.18f, cy + s * 0.50f)
                canvas.drawArc(tmpRect, 180f, 180f, true, fillPaint)
            }
            ChromeGlyph.MINIMIZE -> {
                val half = s * 0.30f
                val y = cy + s * 0.24f
                canvas.drawLine(cx - half, y, cx + half, y, strokePaint)
            }
            ChromeGlyph.CLOSE -> {
                val half = s * 0.26f
                canvas.drawLine(cx - half, cy - half, cx + half, cy + half, strokePaint)
                canvas.drawLine(cx + half, cy - half, cx - half, cy + half, strokePaint)
            }
            ChromeGlyph.INFO -> {
                val r = s * 0.40f
                canvas.drawCircle(cx, cy, r, strokePaint)
                canvas.drawCircle(cx, cy - r * 0.42f, (s * 0.055f).coerceAtLeast(1.3f), fillPaint)
                canvas.drawLine(cx, cy - r * 0.10f, cx, cy + r * 0.46f, strokePaint)
            }
            ChromeGlyph.SPATIAL_AUDIO_ON, ChromeGlyph.SPATIAL_AUDIO_OFF -> {
                // Listener silhouette on lower-left + concentric acoustic wave arcs on upper-right.
                val headX = cx - s * 0.12f
                val headY = cy - s * 0.12f
                canvas.drawCircle(headX, headY, s * 0.14f, fillPaint)
                tmpRect.set(headX - s * 0.26f, cy + s * 0.08f, headX + s * 0.26f, cy + s * 0.52f)
                canvas.drawArc(tmpRect, 180f, 180f, true, fillPaint)

                val waveStroke = (s * 0.07f).coerceAtLeast(1.4f)
                strokePaint.strokeWidth = waveStroke
                val wCx = headX + s * 0.20f
                val wCy = headY - s * 0.02f
                val r1 = s * 0.18f
                tmpRect.set(wCx - r1, wCy - r1, wCx + r1, wCy + r1)
                canvas.drawArc(tmpRect, -65f, 95f, false, strokePaint)
                val r2 = s * 0.34f
                tmpRect.set(wCx - r2, wCy - r2, wCx + r2, wCy + r2)
                canvas.drawArc(tmpRect, -65f, 95f, false, strokePaint)

                if (glyph == ChromeGlyph.SPATIAL_AUDIO_OFF) {
                    strokePaint.strokeWidth = (s * 0.08f).coerceAtLeast(1.6f)
                    canvas.drawLine(cx + s * 0.06f, cy - s * 0.36f, cx + s * 0.42f, cy + s * 0.04f, strokePaint)
                }
            }
            ChromeGlyph.TIDY_UP -> {
                // Three arranged panels: upright center monitor flanked by angled side panels.
                tmpRect.set(cx - s * 0.10f, cy - s * 0.23f, cx + s * 0.10f, cy + s * 0.23f)
                canvas.drawRoundRect(tmpRect, s * 0.025f, s * 0.025f, strokePaint)

                tmpPath.reset()
                tmpPath.moveTo(cx - s * 0.40f, cy - s * 0.27f)
                tmpPath.lineTo(cx - s * 0.21f, cy - s * 0.23f)
                tmpPath.lineTo(cx - s * 0.21f, cy + s * 0.23f)
                tmpPath.lineTo(cx - s * 0.40f, cy + s * 0.27f)
                tmpPath.close()
                canvas.drawPath(tmpPath, strokePaint)

                tmpPath.reset()
                tmpPath.moveTo(cx + s * 0.40f, cy - s * 0.27f)
                tmpPath.lineTo(cx + s * 0.21f, cy - s * 0.23f)
                tmpPath.lineTo(cx + s * 0.21f, cy + s * 0.23f)
                tmpPath.lineTo(cx + s * 0.40f, cy + s * 0.27f)
                tmpPath.close()
                canvas.drawPath(tmpPath, strokePaint)
            }
            ChromeGlyph.SPACE_SWAP -> {
                // Opposing diagonal resize/space-toggle arrows.
                canvas.save()
                canvas.rotate(-45f, cx, cy)
                val shaftHalf = s * 0.32f
                val headLen = s * 0.15f
                canvas.drawLine(cx - shaftHalf, cy, cx + shaftHalf, cy, strokePaint)
                canvas.drawLine(cx - shaftHalf, cy, cx - shaftHalf + headLen, cy - headLen, strokePaint)
                canvas.drawLine(cx - shaftHalf, cy, cx - shaftHalf + headLen, cy + headLen, strokePaint)
                canvas.drawLine(cx + shaftHalf, cy, cx + shaftHalf - headLen, cy - headLen, strokePaint)
                canvas.drawLine(cx + shaftHalf, cy, cx + shaftHalf - headLen, cy + headLen, strokePaint)
                canvas.restore()
            }
        }
    }

    private inner class ChromeIconButton(
        private val glyph: ChromeGlyph,
        private val iconDp: Float,
        desc: String,
        private val isToggledOn: () -> Boolean = { false },
        onClick: () -> Unit,
    ) : View(context) {
        private var hovered = false
        val isHoveredNow: Boolean get() = hovered
        private var activeColor = COLOR_ICON_IDLE
        private val bgDrawable = GradientDrawable().apply {
            shape = GradientDrawable.OVAL
            setColor(Color.TRANSPARENT)
        }
        private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeJoin = Paint.Join.ROUND
            strokeCap = Paint.Cap.ROUND
        }
        private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
        }
        private val tmpRect = RectF()
        private val tmpPath = Path()

        init {
            background = bgDrawable
            contentDescription = desc
            isClickable = true
            isFocusable = false
            isFocusableInTouchMode = false
            val sz = dp(BUTTON_SIZE_DP)
            layoutParams = LinearLayout.LayoutParams(sz, sz)
            setOnClickListener {
                if (SystemClock.uptimeMillis() < suppressClicksUntilUptimeMs) return@setOnClickListener
                mainHandler.removeCallbacks(collapseRunnable)
                onClick()
                refreshStyle()
            }
            setOnHoverListener { _, ev ->
                val nextHover = when (ev.actionMasked) {
                    MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> true
                    MotionEvent.ACTION_HOVER_EXIT -> false
                    else -> hovered
                }
                if (nextHover != hovered) {
                    hovered = nextHover
                    refreshStyle()
                }
                syncPillHoverState()
                false
            }
            refreshStyle()
        }

        fun refreshStyle() {
            val active = isToggledOn()
            when {
                active -> {
                    bgDrawable.setColor(COLOR_ACTIVE_PILL)
                    activeColor = COLOR_ICON_ACTIVE
                }
                hovered -> {
                    bgDrawable.setColor(COLOR_BTN_HOVER_IDLE)
                    activeColor = COLOR_ICON_IDLE
                }
                else -> {
                    bgDrawable.setColor(Color.TRANSPARENT)
                    activeColor = COLOR_ICON_IDLE
                }
            }
            invalidate()
        }

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val iconPx = dpF(iconDp).coerceAtMost(minOf(width, height).toFloat())
            drawChromeGlyph(
                canvas = canvas,
                glyph = glyph,
                cx = width * 0.5f,
                cy = height * 0.5f,
                sizePx = iconPx,
                color = activeColor,
                strokePaint = strokePaint,
                fillPaint = fillPaint,
                tmpRect = tmpRect,
                tmpPath = tmpPath,
            )
        }
    }

    private inner class MenuIconView(
        var glyph: ChromeGlyph,
    ) : View(context) {
        private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            strokeJoin = Paint.Join.ROUND
            strokeCap = Paint.Cap.ROUND
        }
        private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
        }
        private val tmpRect = RectF()
        private val tmpPath = Path()

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val sz = minOf(width, height).toFloat()
            drawChromeGlyph(
                canvas = canvas,
                glyph = glyph,
                cx = width * 0.5f,
                cy = height * 0.5f,
                sizePx = sz,
                color = COLOR_ICON_IDLE,
                strokePaint = strokePaint,
                fillPaint = fillPaint,
                tmpRect = tmpRect,
                tmpPath = tmpPath,
            )
        }
    }

    init {
        val s = AppI18n.s(context)

        rootContainer = FrameLayout(context).apply {
            setBackgroundColor(Color.TRANSPARENT)
            clipChildren = false
            clipToPadding = false
        }

        capsuleBgDrawable = PillBackgroundDrawable(density)
        capsuleView = FrameLayout(context).apply {
            background = capsuleBgDrawable
            layoutParams = FrameLayout.LayoutParams(
                collapsedW,
                collapsedH,
                Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL
            ).apply {
                bottomMargin = dp(6f)
            }
            clipChildren = true
            clipToPadding = false
        }

        buttonsRow = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
            setPadding(dp(12f), 0, dp(12f), 0)
            alpha = 0f
            visibility = View.INVISIBLE
            layoutParams = FrameLayout.LayoutParams(
                expandedW,
                expandedH,
                Gravity.CENTER
            )
        }

        appIconBg = GradientDrawable().apply {
            shape = GradientDrawable.OVAL
            setColor(Color.TRANSPARENT)
        }
        val appDrawable: Drawable? = try {
            context.packageManager.getApplicationIcon(context.packageName)
        } catch (_: Throwable) {
            null
        }
        val appIconImg = ImageView(context).apply {
            scaleType = ImageView.ScaleType.FIT_CENTER
            if (appDrawable != null) {
                setImageDrawable(appDrawable)
            }
            layoutParams = FrameLayout.LayoutParams(dp(26f), dp(26f), Gravity.CENTER)
        }
        appIconBtn = FrameLayout(context).apply {
            background = appIconBg
            contentDescription = "Desk2XR"
            isClickable = true
            isFocusable = true
            layoutParams = LinearLayout.LayoutParams(dp(BUTTON_SIZE_DP), dp(BUTTON_SIZE_DP))
            addView(appIconImg)
            setOnClickListener {
                if (SystemClock.uptimeMillis() < suppressClicksUntilUptimeMs) return@setOnClickListener
                mainHandler.removeCallbacks(collapseRunnable)
                toggleMenu()
            }
            setOnHoverListener { _, ev ->
                appBtnHovered = when (ev.actionMasked) {
                    MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> true
                    MotionEvent.ACTION_HOVER_EXIT -> false
                    else -> appBtnHovered
                }
                refreshAppIconHalo()
                syncPillHoverState()
                false
            }
        }

        followBtn = ChromeIconButton(
            glyph = ChromeGlyph.FOLLOW,
            iconDp = 24f,
            desc = s.xrChromeFollowModeDesc,
            isToggledOn = isFollowEnabled,
            onClick = {
                closeMenu()
                onToggleFollowClick()
            },
        )
        minimizeBtn = ChromeIconButton(
            glyph = ChromeGlyph.MINIMIZE,
            iconDp = 22f,
            desc = s.xrChromeMinimizeDesc,
            onClick = {
                closeMenu()
                onMinimizeClick()
            },
        )
        closeBtn = ChromeIconButton(
            glyph = ChromeGlyph.CLOSE,
            iconDp = 22f,
            desc = if (isLauncher) s.xrChromeCloseApp else s.xrChromeCloseWindow,
            onClick = {
                closeMenu()
                onCloseClick()
            },
        )

        buttonsRow.addView(appIconBtn)
        buttonsRow.addView(makeSpacer(BUTTON_GAP_DP))
        buttonsRow.addView(followBtn)
        buttonsRow.addView(makeSpacer(BUTTON_GAP_DP))
        buttonsRow.addView(minimizeBtn)
        buttonsRow.addView(makeSpacer(BUTTON_GAP_DP))
        buttonsRow.addView(closeBtn)

        capsuleView.addView(buttonsRow)
        rootContainer.addView(capsuleView)

        val pillHoverListener = View.OnHoverListener { _, ev ->
            when (ev.actionMasked) {
                MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> containerSelfHovered = true
                MotionEvent.ACTION_HOVER_EXIT -> containerSelfHovered = false
            }
            syncPillHoverState()
            false
        }
        rootContainer.setOnHoverListener(pillHoverListener)
        capsuleView.setOnHoverListener(pillHoverListener)
        capsuleView.setOnClickListener {
            if (SystemClock.uptimeMillis() < suppressClicksUntilUptimeMs) return@setOnClickListener
            onChromeInteracted?.invoke()
            if (!isExpanded) {
                setExpanded(true)
                mainHandler.removeCallbacks(collapseRunnable)
                mainHandler.postDelayed(collapseRunnable, 3500L)
            }
        }

        // Dropdown menu rendered inside the Activity's opaque overlay host so it stays
        // legible over bright desktop video on optical see-through displays.
        menuRootContainer = FrameLayout(context).apply {
            setBackgroundColor(Color.TRANSPARENT)
            clipChildren = false
            clipToPadding = false
            isClickable = true
            visibility = View.GONE
            setOnClickListener {
                closeMenu()
                setExpanded(false)
            }
        }
        menuCard = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            isClickable = true
            setPadding(dp(4f), dp(MENU_VERT_PAD_DP), dp(4f), dp(MENU_VERT_PAD_DP))
            background = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                setColor(COLOR_SURFACE_EXPANDED)
                cornerRadius = dpF(24f)
            }
            foreground = SpatialPanelRimDrawable(density, cornerRadiusDp = 24f, strokeWidthDp = 1.2f)
            layoutParams = FrameLayout.LayoutParams(
                menuCardW,
                menuCardH,
                Gravity.TOP or Gravity.CENTER_HORIZONTAL
            ).apply {
                topMargin = dp(4f)
            }
        }
        val menuHoverListener = View.OnHoverListener { _, ev ->
            onMenuHoverEvent(ev)
            false
        }
        menuRootContainer.setOnHoverListener(menuHoverListener)
        menuCard.setOnHoverListener(menuHoverListener)

        val (infoRow, _, infoTv) = buildMenuRow(
            iconView = MenuIconView(ChromeGlyph.INFO),
            label = when {
                isLauncher -> s.xrChromeAppSettings
                isAppWindow -> s.xrChromeWindowSettings
                else -> s.xrChromeMonitorSettings
            },
        ) {
            closeMenu()
            setExpanded(false)
            onInfoOrSettingsClick()
        }
        infoRowLabel = infoTv

        val spatialIcon = MenuIconView(ChromeGlyph.SPATIAL_AUDIO_ON)
        val (spatialRow, _, spatialTv) = buildMenuRow(
            iconView = spatialIcon,
            label = s.xrChromeDisableSpatialAudio,
        ) {
            onToggleSpatialAudioClick()
            closeMenu()
            setExpanded(false)
        }
        spatialAudioRowIcon = spatialIcon
        spatialAudioRowLabel = spatialTv

        val (tidyRow, _, tidyTv) = buildMenuRow(
            iconView = MenuIconView(ChromeGlyph.TIDY_UP),
            label = s.xrChromeTidyUp,
        ) {
            closeMenu()
            setExpanded(false)
            onTidyUpClick()
        }
        tidyRowLabel = tidyTv

        val (homeRow, _, homeTv) = buildMenuRow(
            iconView = MenuIconView(ChromeGlyph.SPACE_SWAP),
            label = s.xrChromeReturnHomeSpace,
        ) {
            closeMenu()
            setExpanded(false)
            onHomeSpaceClick()
        }
        homeSpaceRowLabel = homeTv

        val (closeRow, _, closeTv) = buildMenuRow(
            iconView = MenuIconView(ChromeGlyph.CLOSE),
            label = if (isLauncher) s.xrChromeCloseApp else s.xrChromeCloseWindow,
        ) {
            closeMenu()
            setExpanded(false)
            onMenuCloseClick()
        }
        closeRowLabel = closeTv

        menuCard.addView(infoRow)
        if (hasStereo3dMenu) {
            val (s3dRow, _, s3dTv) = buildMenuRow(
                iconView = MenuIconView(ChromeGlyph.STEREO_3D),
                label = AppI18nStereo3d.s(context).chromeMenu3dOff,
            ) {
                closeMenu()
                setExpanded(false)
                onStereo3dMenuClick?.invoke()
            }
            stereo3dRowLabel = s3dTv
            menuCard.addView(s3dRow)
        }
        menuCard.addView(spatialRow)
        menuCard.addView(tidyRow)
        menuCard.addView(homeRow)
        menuCard.addView(closeRow)
        menuRootContainer.addView(menuCard)
        refreshMenuLabels()
    }

    private fun buildMenuRow(
        iconView: MenuIconView,
        label: String,
        onClick: () -> Unit,
    ): Triple<LinearLayout, MenuIconView, TextView> {
        val rowBg = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            setColor(Color.TRANSPARENT)
            cornerRadius = dpF(16f)
        }
        val tv = TextView(context).apply {
            text = label
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15.5f)
            setTextColor(COLOR_ICON_IDLE)
            maxLines = 1
            ellipsize = TextUtils.TruncateAt.END
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                marginStart = dp(14f)
            }
        }
        iconView.layoutParams = LinearLayout.LayoutParams(dp(22f), dp(22f))
        val row = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            background = rowBg
            setPadding(dp(18f), 0, dp(16f), 0)
            isClickable = true
            isFocusable = true
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                dp(MENU_ITEM_HEIGHT_DP)
            )
            addView(iconView)
            addView(tv)
            setOnClickListener { onClick() }
            setOnHoverListener { _, ev ->
                when (ev.actionMasked) {
                    MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                        rowBg.setColor(COLOR_MENU_ROW_HOVER)
                    }
                    MotionEvent.ACTION_HOVER_EXIT -> {
                        rowBg.setColor(Color.TRANSPARENT)
                    }
                }
                onMenuHoverEvent(ev)
                false
            }
        }
        return Triple(row, iconView, tv)
    }

    private fun refreshAppIconHalo() {
        appIconBg.setColor(if (appBtnHovered || isMenuOpen) COLOR_APP_ICON_HALO else Color.TRANSPARENT)
    }

    private fun refreshMenuLabels() {
        val s = AppI18n.s(context)
        val spatialOn = isSpatialAudioEnabled()
        infoRowLabel?.text = when {
            isLauncher -> s.xrChromeAppSettings
            isAppWindow -> s.xrChromeWindowSettings
            else -> s.xrChromeMonitorSettings
        }
        spatialAudioRowLabel?.text = if (spatialOn) s.xrChromeDisableSpatialAudio else s.xrChromeEnableSpatialAudio
        stereo3dRowLabel?.let { lbl ->
            val st3d = AppI18nStereo3d.s(context)
            val curMode = getStereo3dMode?.invoke() ?: Desk2XRProtocol.STEREO_3D_NONE
            lbl.text = if (curMode == Desk2XRProtocol.STEREO_3D_NONE) {
                st3d.chromeMenu3dOff
            } else {
                AppI18n.fmt(st3d.chromeMenu3dOnFmt, AppI18nStereo3d.chipLabel(context, curMode))
            }
        }
        spatialAudioRowIcon?.apply {
            glyph = if (spatialOn) ChromeGlyph.SPATIAL_AUDIO_ON else ChromeGlyph.SPATIAL_AUDIO_OFF
            invalidate()
        }
        tidyRowLabel?.text = s.xrChromeTidyUp
        homeSpaceRowLabel?.text = s.xrChromeReturnHomeSpace
        closeRowLabel?.text = if (isLauncher) s.xrChromeCloseApp else s.xrChromeCloseWindow
    }

    fun refreshDynamicStates() {
        followBtn.refreshStyle()
        refreshAppIconHalo()
        refreshMenuLabels()
    }

    private fun isAnyPillPartHovered(): Boolean =
        containerSelfHovered ||
            appBtnHovered ||
            followBtn.isHoveredNow ||
            minimizeBtn.isHoveredNow ||
            closeBtn.isHoveredNow

    private fun syncPillHoverState() {
        if (disposed) return
        val anyHovered = isAnyPillPartHovered() || topBarRayHovered
        pillHovered = anyHovered
        if (anyHovered) {
            mainHandler.removeCallbacks(collapseRunnable)
            setExpanded(true)
        } else if (!dragActive) {
            mainHandler.removeCallbacks(collapseRunnable)
            val delay = if (isMenuOpen) MENU_IDLE_TIMEOUT_MS else HOVER_EXIT_DELAY_MS
            mainHandler.postDelayed(collapseRunnable, delay)
        }
    }

    private fun setManipulating(active: Boolean) {
        if (active == manipulationReported) return
        manipulationReported = active
        onManipulationActiveChanged?.invoke(active)
    }

    private fun onPillHoverEvent(ev: MotionEvent) {
        when (ev.actionMasked) {
            MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> containerSelfHovered = true
            MotionEvent.ACTION_HOVER_EXIT -> containerSelfHovered = false
        }
        syncPillHoverState()
    }

    private fun onMenuHoverEvent(ev: MotionEvent) {
        when (ev.actionMasked) {
            MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                menuHovered = true
                mainHandler.removeCallbacks(collapseRunnable)
            }
            MotionEvent.ACTION_HOVER_EXIT -> {
                menuHovered = false
                mainHandler.removeCallbacks(collapseRunnable)
                mainHandler.postDelayed(collapseRunnable, MENU_IDLE_TIMEOUT_MS)
            }
        }
    }

    fun attach(): PanelEntity? {
        if (disposed) return null
        val cur = chromeEntity
        if (cur != null) return cur
        return try {
            val initPose = computePillPose(parentPanel.size.width, parentPanel.size.height)
            val entity = PanelEntity.create(
                session = session,
                view = rootContainer,
                pixelDimensions = IntSize2d(outerW, outerH),
                name = "chrome:$name",
                pose = initPose,
                parent = parentPanel,
            )
            entity.cornerRadius = 0f
            chromeEntity = entity
            entity.setPose(computePillPose(parentPanel.size.width, parentPanel.size.height))
            attachTopBarInteractable(entity)
            entity
        } catch (t: Throwable) {
            android.util.Log.w("Desk2XR", "FullSpaceWindowChrome attach failed for $name: ${t.message}")
            null
        }
    }

    private fun normalizeOrNull(v: Vector3): Vector3? {
        val len = v.length
        if (!len.isFinite() || len < 1e-4f) return null
        return Vector3(v.x / len, v.y / len, v.z / len)
    }

    private fun yawFacingPoint(panelPos: Vector3, viewerPos: Vector3, fallback: Quaternion): Quaternion {
        val dx = viewerPos.x - panelPos.x
        val dz = viewerPos.z - panelPos.z
        if (!dx.isFinite() || !dz.isFinite() || (dx * dx + dz * dz) < 1e-4f) return fallback
        val yawDeg = Math.toDegrees(kotlin.math.atan2(dx.toDouble(), dz.toDouble())).toFloat()
        return Quaternion.fromEulerAngles(0f, yawDeg, 0f)
    }

    private fun attachTopBarInteractable(entity: PanelEntity) {
        try {
            val interactable = InteractableComponent.create(
                session = session,
                executor = context.mainExecutor,
                inputEventListener = { ev ->
                    handleTopBarInputEvent(ev)
                },
            )
            if (entity.addComponent(interactable)) {
                chromeInteractable = interactable
            }
        } catch (t: Throwable) {
            android.util.Log.w("Desk2XR", "FullSpaceWindowChrome interactable failed for $name: ${t.message}")
        }
    }

    private fun handleTopBarInputEvent(ev: InputEvent) {
        if (disposed) return
        if (ev.origin.x.isFinite() && ev.origin.y.isFinite() && ev.origin.z.isFinite()) {
            FullSpaceSessionController.notifyPointerRay(ev.origin, ev.direction)
        }
        when (ev.action) {
            InputEvent.Action.HOVER_ENTER, InputEvent.Action.HOVER_MOVE -> {
                topBarRayHovered = true
                syncPillHoverState()
            }
            InputEvent.Action.HOVER_EXIT -> {
                topBarRayHovered = false
                syncPillHoverState()
            }
            InputEvent.Action.DOWN -> {
                onChromeInteracted?.invoke()
                val normDir = normalizeOrNull(ev.direction) ?: return
                val parentPose = try { parentPanel.getPose(Space.ACTIVITY) } catch (_: Throwable) { return }
                val dist = (parentPose.translation - ev.origin).length.coerceIn(0.45f, 6.5f)
                dragGrabDistM = dist
                dragDownDir = normDir
                dragAnchorPoint = ev.origin + (normDir * dist)
                dragPosOffset = parentPose.translation - dragAnchorPoint
                dragDownParentRot = parentPose.rotation
                dragActive = true
                dragExceededSlop = false
            }
            InputEvent.Action.MOVE -> {
                if (!dragActive) return
                val normDir = normalizeOrNull(ev.direction) ?: return
                val curPoint = ev.origin + (normDir * dragGrabDistM)
                if (!dragExceededSlop) {
                    if ((curPoint - dragAnchorPoint).length < DRAG_SLOP_M) return
                    dragExceededSlop = true
                    closeMenu()
                    setManipulating(true)
                    FullSpaceSessionController.playWindowGrabSound(parentPanel)
                }
                val h0 = dragDownDir.x * dragDownDir.x + dragDownDir.z * dragDownDir.z
                val h1 = normDir.x * normDir.x + normDir.z * normDir.z
                val deltaYawDeg = if (h0 > 1e-4f && h1 > 1e-4f) {
                    val y0 = kotlin.math.atan2(-dragDownDir.x.toDouble(), -dragDownDir.z.toDouble())
                    val y1 = kotlin.math.atan2(-normDir.x.toDouble(), -normDir.z.toDouble())
                    (((Math.toDegrees(y1 - y0)) + 540.0) % 360.0 - 180.0).toFloat()
                } else {
                    0f
                }
                val deltaQ = Quaternion.fromEulerAngles(0f, deltaYawDeg, 0f)
                val targetPos = curPoint + (deltaQ * dragPosOffset)
                val targetRot = deltaQ * dragDownParentRot
                val nextPose = Pose(targetPos, targetRot)
                try {
                    parentPanel.setPose(nextPose, Space.ACTIVITY)
                    onParentPoseDragged?.invoke(nextPose, false)
                } catch (_: Throwable) {
                }
            }
            InputEvent.Action.UP, InputEvent.Action.CANCEL -> {
                val wasDragging = dragActive && dragExceededSlop
                dragActive = false
                dragExceededSlop = false
                setManipulating(false)
                if (wasDragging) {
                    FullSpaceSessionController.playWindowReleaseSound(parentPanel)
                    suppressClicksUntilUptimeMs = SystemClock.uptimeMillis() + DRAG_CLICK_SUPPRESS_MS
                    try {
                        onParentPoseDragged?.invoke(parentPanel.getPose(Space.ACTIVITY), true)
                    } catch (_: Throwable) {
                    }
                }
                syncPillHoverState()
            }
        }
    }

    fun simulateTopBarDragForTest(dx: Float, dy: Float, dz: Float) {
        if (disposed) return
        try {
            val cur = parentPanel.getPose(Space.ACTIVITY)
            val nextPos = Vector3(cur.translation.x + dx, cur.translation.y + dy, cur.translation.z + dz)
            val nextRot = yawFacingPoint(nextPos, Vector3.Zero, cur.rotation)
            val nextPose = Pose(nextPos, nextRot)
            parentPanel.setPose(nextPose, Space.ACTIVITY)
            onParentPoseDragged?.invoke(nextPose, true)
        } catch (_: Throwable) {
        }
    }

    private fun syncMenuOverlayScale(hostWidthPx: Int) {
        val mpp = metersPerPx()
        val parentW = try { parentPanel.size.width.coerceAtLeast(0.20f) } catch (_: Throwable) { 0.53f }
        val pxPerMeterInHost = if (hostWidthPx > 0) (hostWidthPx.toFloat() / parentW) else (1f / mpp)
        val uiScale = (pxPerMeterInHost * mpp * chromeLocalScale).coerceIn(0.35f, 2.8f)
        menuCard.pivotX = menuCardW * 0.5f
        menuCard.pivotY = 0f
        menuCard.scaleX = uiScale
        menuCard.scaleY = uiScale
        menuCard.translationX = dpF(2f) * uiScale
    }

    private fun toggleMenu() {
        if (isMenuOpen) {
            closeMenu()
        } else {
            openMenu()
        }
    }

    private fun openMenu() {
        if (disposed) return
        onChromeInteracted?.invoke()
        refreshMenuLabels()
        setExpanded(true)
        isMenuOpen = true
        menuRootContainer.visibility = View.VISIBLE
        val hostW = try { onPresentMenuOverlay(menuRootContainer, true) } catch (_: Throwable) { 0 }
        syncMenuOverlayScale(hostW)
        if (hostW <= 0) {
            mainHandler.postDelayed({
                if (isMenuOpen && !disposed) {
                    val rw = try { onPresentMenuOverlay(menuRootContainer, true) } catch (_: Throwable) { 0 }
                    if (rw > 0) syncMenuOverlayScale(rw)
                }
            }, 120L)
        }
        refreshAppIconHalo()
        mainHandler.removeCallbacks(collapseRunnable)
        mainHandler.postDelayed(collapseRunnable, MENU_IDLE_TIMEOUT_MS)
    }

    fun closeMenu() {
        if (!isMenuOpen && menuRootContainer.visibility != View.VISIBLE) return
        isMenuOpen = false
        menuHovered = false
        menuRootContainer.visibility = View.GONE
        try {
            onPresentMenuOverlay(menuRootContainer, false)
        } catch (_: Throwable) {
        }
        refreshAppIconHalo()
    }

    fun hitTestParentLocalMeters(localX: Float, localY: Float): Float? {
        if (disposed || chromeEntity == null) return null
        val mpp = metersPerPx()
        val pillPose = computePillPose(parentPanel.size.width, parentPanel.size.height)
        val visWpx = if (isExpanded) expandedW.toFloat() else maxOf(collapsedW, dp(96f)).toFloat()
        val visHpx = if (isExpanded) expandedH.toFloat() else maxOf(collapsedH, dp(28f)).toFloat()
        val halfWM = (visWpx * mpp * 0.5f + 0.012f) * chromeLocalScale
        val halfHM = (visHpx * mpp * 0.5f + 0.012f) * chromeLocalScale
        return if (kotlin.math.abs(localX) <= halfWM && kotlin.math.abs(localY - pillPose.translation.y) <= halfHM) {
            localX / (mpp * chromeLocalScale)
        } else {
            null
        }
    }

    fun onProxyHover(active: Boolean) {
        if (disposed) return
        if (active) {
            pillHovered = true
            mainHandler.removeCallbacks(collapseRunnable)
            setExpanded(true)
        } else if (pillHovered) {
            pillHovered = false
            mainHandler.removeCallbacks(collapseRunnable)
            mainHandler.postDelayed(collapseRunnable, if (isMenuOpen) MENU_IDLE_TIMEOUT_MS else HOVER_EXIT_DELAY_MS)
        }
    }

    fun performProxyClickAtOffsetPx(offsetXFromCenterPx: Float) {
        if (disposed) return
        onChromeInteracted?.invoke()
        if (!isExpanded) {
            setExpanded(true)
            mainHandler.removeCallbacks(collapseRunnable)
            mainHandler.postDelayed(collapseRunnable, 3500L)
            return
        }
        when {
            offsetXFromCenterPx < -dpF(56f) -> toggleMenu()
            offsetXFromCenterPx < 0f -> {
                closeMenu()
                onToggleFollowClick()
            }
            offsetXFromCenterPx < dpF(56f) -> {
                closeMenu()
                onMinimizeClick()
            }
            else -> {
                closeMenu()
                onCloseClick()
            }
        }
    }

    fun isExpandedNow(): Boolean = isExpanded

    fun isMenuOpenNow(): Boolean = isMenuOpen

    fun driveForTest(action: String) {
        mainHandler.post {
            if (disposed) return@post
            when (action) {
                "expand" -> {
                    mainHandler.removeCallbacks(collapseRunnable)
                    closeMenu()
                    setExpanded(true)
                    mainHandler.postDelayed(collapseRunnable, 15_000L)
                }
                "collapse" -> {
                    mainHandler.removeCallbacks(collapseRunnable)
                    closeMenu()
                    setExpanded(false)
                }
                "open_menu" -> {
                    mainHandler.removeCallbacks(collapseRunnable)
                    openMenu()
                    mainHandler.removeCallbacks(collapseRunnable)
                    mainHandler.postDelayed(collapseRunnable, 15_000L)
                }
                "close_menu" -> {
                    closeMenu()
                }
                "drag_test" -> {
                    simulateTopBarDragForTest(0.18f, 0.08f, -0.05f)
                }
                "interrupt_collapse_selftest" -> {
                    runInterruptCollapseSelfTest()
                }
            }
        }
    }

    internal fun runInterruptCollapseSelfTest(): Boolean {
        if (disposed) return false
        mainHandler.removeCallbacks(collapseRunnable)
        closeMenu()
        setExpanded(true)
        setExpanded(false)
        setExpanded(true)
        val ok = buttonsRow.visibility == View.VISIBLE && isExpanded
        mainHandler.postDelayed(collapseRunnable, 15_000L)
        return ok
    }

    fun buildTelemetryJson(): JSONObject {
        fun poseToJson(p: Pose?): JSONObject? {
            if (p == null) return null
            return JSONObject().apply {
                put("x", p.translation.x.toDouble())
                put("y", p.translation.y.toDouble())
                put("z", p.translation.z.toDouble())
                put("qx", p.rotation.x.toDouble())
                put("qy", p.rotation.y.toDouble())
                put("qz", p.rotation.z.toDouble())
                put("qw", p.rotation.w.toDouble())
            }
        }
        val ce = chromeEntity
        return JSONObject().apply {
            put("expanded", isExpanded)
            put("expandProgress", expandProgress.toDouble())
            put("buttonsVisible", buttonsRow.visibility == View.VISIBLE && buttonsRow.alpha > 0.05f)
            put("menuOpen", isMenuOpen)
            put("chromeEnabled", try { ce?.isEnabled() ?: false } catch (_: Throwable) { false })
            put("chromeLocalPose", try { poseToJson(ce?.getPose(Space.PARENT)) } catch (_: Throwable) { null })
            put("chromeWorldPose", try { poseToJson(ce?.getPose(Space.ACTIVITY)) } catch (_: Throwable) { null })
            put("chromeSizeMeters", try {
                ce?.size?.let { JSONArray().put(it.width.toDouble()).put(it.height.toDouble()) }
            } catch (_: Throwable) { null })
            put("menuOverlayAttached", menuRootContainer.parent != null)
            put("menuOverlayVisible", isMenuOpen && menuRootContainer.visibility == View.VISIBLE)
            put("menuUiScale", menuCard.scaleX.toDouble())
        }
    }

    fun updateForParentSize(
        parentWidthM: Float,
        parentHeightM: Float,
        parentScale: Float = 0f,
        referenceScale: Float = 0f,
    ) {
        if (disposed) return
        if (parentScale > 0.05f && referenceScale > 0.05f) {
            chromeLocalScale = (referenceScale / parentScale).coerceIn(0.35f, 2.5f)
            try {
                chromeEntity?.setScale(chromeLocalScale, Space.PARENT)
            } catch (_: Throwable) {
            }
        }
        try {
            chromeEntity?.setPose(computePillPose(parentWidthM, parentHeightM))
        } catch (_: Throwable) {
        }
        if (isMenuOpen) {
            try {
                val hostW = onPresentMenuOverlay(menuRootContainer, true)
                syncMenuOverlayScale(hostW)
            } catch (_: Throwable) {
            }
        }
    }

    fun dispose() {
        disposed = true
        setManipulating(false)
        mainHandler.removeCallbacks(collapseRunnable)
        val prev = expandAnimator
        expandAnimator = null
        prev?.cancel()
        closeMenu()
        try {
            (menuRootContainer.parent as? android.view.ViewGroup)?.removeView(menuRootContainer)
        } catch (_: Throwable) {
        }
        val e = chromeEntity
        chromeEntity = null
        val ic = chromeInteractable
        chromeInteractable = null
        if (e != null) {
            if (ic != null) {
                try { e.removeComponent(ic) } catch (_: Throwable) {}
            }
            try {
                e.setEnabled(false)
                e.parent = null
            } catch (_: Throwable) {}
            @Suppress("DEPRECATION")
            try { e.dispose() } catch (_: Throwable) {}
        }
    }

    private fun metersPerPx(): Float {
        val ce = chromeEntity
        if (ce != null && ce.size.height > 0.004f && outerH > 0) {
            return ce.size.height / outerH.toFloat()
        }
        return 0.00052f
    }

    private fun computePillPose(parentWidthM: Float, parentHeightM: Float): Pose {
        val mpp = metersPerPx()
        val chromeH = outerH * mpp
        val bottomPadM = dp(6f) * mpp
        val gapM = dp(PILL_GAP_ABOVE_WINDOW_DP) * mpp
        // Capsule bottom floats PILL_GAP_ABOVE_WINDOW_DP above the top edge of parentPanel.
        val y = (parentHeightM * 0.5f) + (gapM - bottomPadM + (chromeH * 0.5f)) * chromeLocalScale
        return Pose(Vector3(0f, y, 0.005f))
    }

    private fun setExpanded(expand: Boolean) {
        if (disposed) return
        if (isExpanded == expand) {
            if (expand && expandAnimator?.isRunning != true) {
                buttonsRow.visibility = View.VISIBLE
                buttonsRow.alpha = 1f
                capsuleBgDrawable.fillColor = COLOR_SURFACE_EXPANDED
                capsuleBgDrawable.strokeAlpha = 1f
                capsuleBgDrawable.cornerRadiusPx = dpF(32f)
                capsuleBgDrawable.invalidateSelf()
            }
            return
        }
        isExpanded = expand
        // Cancel any in-flight animator BEFORE changing buttonsRow visibility so its synchronous
        // onAnimationEnd callback cannot hide the row while re-expanding.
        val prev = expandAnimator
        expandAnimator = null
        prev?.cancel()

        if (expand) {
            followBtn.refreshStyle()
            refreshAppIconHalo()
            buttonsRow.visibility = View.VISIBLE
        }
        val startP = expandProgress
        val endP = if (expand) 1f else 0f
        lateinit var nextAnimator: ValueAnimator
        nextAnimator = ValueAnimator.ofFloat(0f, 1f).apply {
            duration = if (expand) 340L else 260L
            interpolator = springInterpolator
            addUpdateListener { anim ->
                if (expandAnimator !== nextAnimator || disposed) return@addUpdateListener
                val rawT = anim.animatedValue as Float
                val p = (startP + (endP - startP) * rawT)
                expandProgress = p
                val clamped = p.coerceIn(0f, 1f)
                val lp = capsuleView.layoutParams as FrameLayout.LayoutParams
                lp.width = (collapsedW + (expandedW - collapsedW) * p).roundToInt().coerceIn(collapsedW, expandedW + dp(12f))
                lp.height = (collapsedH + (expandedH - collapsedH) * p).roundToInt().coerceIn(collapsedH, expandedH + dp(6f))
                capsuleView.layoutParams = lp

                capsuleBgDrawable.cornerRadiusPx = dpF(3f + (32f - 3f) * clamped)
                capsuleBgDrawable.fillColor = argbEval.evaluate(clamped, COLOR_RESTING_HANDLE, COLOR_SURFACE_EXPANDED) as Int
                capsuleBgDrawable.strokeAlpha = clamped
                capsuleBgDrawable.invalidateSelf()

                buttonsRow.alpha = ((clamped - 0.28f) / 0.72f).coerceIn(0f, 1f)
            }
            addListener(object : AnimatorListenerAdapter() {
                private var canceled = false

                override fun onAnimationCancel(animation: Animator) {
                    canceled = true
                }

                override fun onAnimationEnd(animation: Animator) {
                    if (canceled || expandAnimator !== nextAnimator || disposed) return
                    expandAnimator = null
                    if (this@FullSpaceWindowChrome.isExpanded) {
                        buttonsRow.visibility = View.VISIBLE
                        buttonsRow.alpha = 1f
                        expandProgress = 1f
                    } else {
                        buttonsRow.visibility = View.INVISIBLE
                        buttonsRow.alpha = 0f
                        expandProgress = 0f
                    }
                }
            })
        }
        expandAnimator = nextAnimator
        nextAnimator.start()
    }

    private fun makeSpacer(widthDp: Float): View = View(context).apply {
        layoutParams = LinearLayout.LayoutParams(dp(widthDp), 1)
    }
}
