package com.k_root.desk2xr

import android.Manifest
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.text.TextUtils
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.widget.Button
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast

/**
 * Full-window 4-step Initial Setup Wizard modeled after Kokage Map's onboarding screen:
 * 1. Welcome & Camera Permission (QR Pairing)
 * 2. AURA Screenshot Auto-Sync (Optional)
 * 3. Unlock PC KB & Mouse Spatial Cursor + USB Wired Mode (Developer Options - Optional)
 * 4. Ready to Connect PC (Host URL + QR Pairing Launch)
 */
class InitialSetupOverlayView(
    context: Context,
    private val onRequestCameraPermission: () -> Unit,
    private val onRequestMediaPermission: () -> Unit,
    private val onCompleted: (launchQr: Boolean) -> Unit,
) : FrameLayout(context) {

    private var currentPage = 0
    private val totalPages = 4

    private val dotViews = ArrayList<View>(totalPages)
    private lateinit var backBtn: Button
    private lateinit var stepCounterText: TextView

    private lateinit var titleView: TextView
    private lateinit var subtitleView: TextView
    private lateinit var bodyContainer: LinearLayout
    private lateinit var badgeView: TextView
    private lateinit var primaryBtn: Button
    private lateinit var secondaryBtn: Button

    init {
        isClickable = true
        isFocusable = true
        setBackgroundColor(Color.parseColor("#F40E1015"))
        buildLayout()
        renderPage()
    }

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics
    ).toInt()

    private fun stylePill(btn: Button, bgHex: String, fgHex: String, strokeHex: String? = null) {
        btn.setTextColor(Color.parseColor(fgHex))
        btn.background = GradientDrawable().apply {
            setColor(Color.parseColor(bgHex))
            cornerRadius = dp(12).toFloat()
            if (strokeHex != null) {
                setStroke(dp(1), Color.parseColor(strokeHex))
            }
        }
    }

    private fun buildLayout() {
        val hostBox = FrameLayout(context).apply {
            layoutParams = LayoutParams(
                LayoutParams.MATCH_PARENT,
                LayoutParams.MATCH_PARENT
            )
            setPadding(dp(24), dp(20), dp(24), dp(20))
        }

        val card = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(26), dp(20), dp(26), dp(22))
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#161920"))
                cornerRadius = dp(18).toFloat()
                setStroke(dp(1), Color.parseColor("#2A2F3A"))
            }
            layoutParams = LayoutParams(
                dp(680),
                LayoutParams.WRAP_CONTENT,
                Gravity.CENTER
            )
        }

        // Top row: Back button + Pill Dot Indicator + Step counter
        val topBar = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
        }
        backBtn = Button(context).apply {
            isAllCaps = false
            textSize = 13f
            setPadding(dp(12), dp(6), dp(12), dp(6))
            minimumHeight = dp(34)
            minHeight = dp(34)
            stylePill(this, MonochromeTokens.SURFACE_CONTAINER_HIGH, MonochromeTokens.TEXT_PRIMARY, MonochromeTokens.BORDER_SUBTLE)
            setOnClickListener {
                if (currentPage > 0) {
                    currentPage--
                    renderPage()
                }
            }
        }
        val dotsRow = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        dotViews.clear()
        for (i in 0 until totalPages) {
            val dot = View(context).apply {
                layoutParams = LinearLayout.LayoutParams(dp(8), dp(8)).apply {
                    leftMargin = dp(4)
                    rightMargin = dp(4)
                }
            }
            dotViews.add(dot)
            dotsRow.addView(dot)
        }
        stepCounterText = TextView(context).apply {
            textSize = 12f
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
            gravity = Gravity.END
            minWidth = dp(52)
        }
        topBar.addView(backBtn)
        topBar.addView(dotsRow)
        topBar.addView(stepCounterText)
        card.addView(topBar)

        val contentScroll = ScrollView(context).apply {
            isVerticalScrollBarEnabled = true
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                0,
                1f
            ).apply {
                topMargin = dp(16)
                bottomMargin = dp(14)
            }
        }
        val innerCol = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
        }

        titleView = TextView(context).apply {
            textSize = 21f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor(MonochromeTokens.TEXT_PRIMARY))
        }
        subtitleView = TextView(context).apply {
            textSize = 14f
            setTextColor(Color.parseColor("#CBD5E1"))
            setLineSpacing(dp(4).toFloat(), 1.0f)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(8)
            }
        }
        bodyContainer = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(14)
            }
        }

        innerCol.addView(titleView)
        innerCol.addView(subtitleView)
        innerCol.addView(bodyContainer)
        contentScroll.addView(innerCol)
        card.addView(contentScroll)

        badgeView = TextView(context).apply {
            textSize = 13f
            setTypeface(null, Typeface.BOLD)
            gravity = Gravity.CENTER
            setPadding(dp(14), dp(10), dp(14), dp(10))
            visibility = View.GONE
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                bottomMargin = dp(10)
            }
        }
        card.addView(badgeView)

        primaryBtn = Button(context).apply {
            isAllCaps = false
            textSize = 14.5f
            setTypeface(null, Typeface.BOLD)
            setPadding(dp(16), dp(12), dp(16), dp(12))
            minimumHeight = dp(46)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
        }
        card.addView(primaryBtn)

        secondaryBtn = Button(context).apply {
            isAllCaps = false
            textSize = 13.5f
            setPadding(dp(14), dp(10), dp(14), dp(10))
            minimumHeight = dp(40)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = dp(8)
            }
        }
        card.addView(secondaryBtn)

        hostBox.addView(card)
        addView(hostBox)
    }

    fun showWizard(startPage: Int = 0) {
        currentPage = startPage.coerceIn(0, totalPages - 1)
        visibility = View.VISIBLE
        bringToFront()
        renderPage()
    }

    fun refreshState(advanceIfPageCompleted: Boolean = false) {
        if (visibility != View.VISIBLE) return
        if (advanceIfPageCompleted) {
            when (currentPage) {
                0 -> if (hasCameraPermission()) currentPage = 1
                1 -> if (ClipboardSyncCoordinator.hasMediaImagePermission(context)) currentPage = 2
                2 -> if (XrDeveloperModeHelper.isAnyDebuggingEnabled(context)) currentPage = 3
            }
        }
        renderPage()
    }

    fun handleBackPressed(): Boolean {
        if (visibility != View.VISIBLE) return false
        if (currentPage > 0) {
            currentPage--
            renderPage()
            return true
        }
        onCompleted(false)
        return true
    }

    private fun hasCameraPermission(): Boolean =
        context.checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED

    private fun addBulletBox(lines: List<String>, highlightText: String? = null, footerNoteText: String? = null) {
        if (!highlightText.isNullOrEmpty()) {
            bodyContainer.addView(TextView(context).apply {
                text = highlightText
                textSize = 13f
                setTextColor(Color.parseColor("#CBD5E1"))
                setLineSpacing(dp(4).toFloat(), 1.0f)
                setPadding(dp(14), dp(11), dp(14), dp(11))
                background = GradientDrawable().apply {
                    setColor(Color.parseColor("#1D212B"))
                    cornerRadius = dp(10).toFloat()
                    setStroke(dp(1), Color.parseColor("#2F3646"))
                }
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply {
                    bottomMargin = dp(10)
                }
            })
        }

        if (lines.isNotEmpty()) {
            val box = LinearLayout(context).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(dp(14), dp(12), dp(14), dp(12))
                background = GradientDrawable().apply {
                    setColor(Color.parseColor("#12151B"))
                    cornerRadius = dp(12).toFloat()
                    setStroke(dp(1), Color.parseColor("#252A34"))
                }
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                )
            }
            lines.forEachIndexed { idx, ln ->
                box.addView(TextView(context).apply {
                    text = ln
                    textSize = 13f
                    setTextColor(Color.parseColor("#E2E8F0"))
                    setLineSpacing(dp(4).toFloat(), 1.0f)
                    if (idx > 0) {
                        setPadding(0, dp(8), 0, 0)
                    }
                })
            }
            bodyContainer.addView(box)
        }

        if (!footerNoteText.isNullOrEmpty()) {
            bodyContainer.addView(TextView(context).apply {
                text = footerNoteText
                textSize = 12.5f
                setTextColor(Color.parseColor("#CBD5E1"))
                setLineSpacing(dp(4).toFloat(), 1.0f)
                setPadding(dp(14), dp(10), dp(14), dp(10))
                background = GradientDrawable().apply {
                    setColor(Color.parseColor("#1D212B"))
                    cornerRadius = dp(10).toFloat()
                    setStroke(dp(1), Color.parseColor("#2F3646"))
                }
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply {
                    topMargin = dp(10)
                }
            })
        }
    }

    private fun showStatusBadge(text: String, positive: Boolean) {
        badgeView.text = text
        badgeView.visibility = View.VISIBLE
        if (positive) {
            badgeView.setTextColor(Color.parseColor("#A7F3D0"))
            badgeView.background = GradientDrawable().apply {
                setColor(Color.parseColor("#143326"))
                cornerRadius = dp(10).toFloat()
                setStroke(dp(1), Color.parseColor("#236647"))
            }
        } else {
            badgeView.setTextColor(Color.parseColor("#E2E8F0"))
            badgeView.background = GradientDrawable().apply {
                setColor(Color.parseColor("#1E2430"))
                cornerRadius = dp(10).toFloat()
                setStroke(dp(1), Color.parseColor("#384359"))
            }
        }
    }

    private fun renderPage() {
        val s = AppI18n.s(context)
        for (i in dotViews.indices) {
            val dot = dotViews[i]
            val active = (i == currentPage)
            val past = (i < currentPage)
            val lp = dot.layoutParams as LinearLayout.LayoutParams
            lp.width = dp(if (active) 26 else 8)
            lp.height = dp(8)
            dot.layoutParams = lp
            dot.background = GradientDrawable().apply {
                cornerRadius = dp(4).toFloat()
                setColor(
                    Color.parseColor(
                        when {
                            active -> "#F8FAFC"
                            past -> "#94A3B8"
                            else -> "#334155"
                        }
                    )
                )
            }
        }

        backBtn.text = s.setupBackBtn
        backBtn.visibility = if (currentPage > 0) View.VISIBLE else View.INVISIBLE
        stepCounterText.text = "${currentPage + 1} / $totalPages"

        bodyContainer.removeAllViews()
        badgeView.visibility = View.GONE
        secondaryBtn.visibility = View.VISIBLE

        when (currentPage) {
            0 -> {
                titleView.text = s.setupWelcomeTitle
                subtitleView.text = s.setupWelcomeDesc
                addBulletBox(listOf(s.setupCameraReasonDesc))

                if (hasCameraPermission()) {
                    showStatusBadge(s.setupCameraGrantedBadge, positive = true)
                    stylePill(primaryBtn, MonochromeTokens.ACCENT_LIGHT, MonochromeTokens.ON_ACCENT_DARK)
                    primaryBtn.text = s.setupNextBtn
                    primaryBtn.setOnClickListener {
                        currentPage = 1
                        renderPage()
                    }
                    secondaryBtn.visibility = View.GONE
                } else {
                    stylePill(primaryBtn, MonochromeTokens.ACCENT_LIGHT, MonochromeTokens.ON_ACCENT_DARK)
                    primaryBtn.text = s.setupCameraAllowBtn
                    primaryBtn.setOnClickListener { onRequestCameraPermission() }

                    stylePill(secondaryBtn, "#1A1D24", MonochromeTokens.TEXT_SECONDARY, MonochromeTokens.BORDER_SUBTLE)
                    secondaryBtn.text = s.setupCameraSkipBtn
                    secondaryBtn.setOnClickListener {
                        currentPage = 1
                        renderPage()
                    }
                }
            }

            1 -> {
                titleView.text = s.setupMediaTitle
                subtitleView.text = s.setupMediaDesc
                addBulletBox(listOf(s.setupMediaHint))

                if (ClipboardSyncCoordinator.hasMediaImagePermission(context)) {
                    showStatusBadge(s.setupMediaGrantedBadge, positive = true)
                    stylePill(primaryBtn, MonochromeTokens.ACCENT_LIGHT, MonochromeTokens.ON_ACCENT_DARK)
                    primaryBtn.text = s.setupNextBtn
                    primaryBtn.setOnClickListener {
                        currentPage = 2
                        renderPage()
                    }
                    secondaryBtn.visibility = View.GONE
                } else {
                    stylePill(primaryBtn, MonochromeTokens.ACCENT_LIGHT, MonochromeTokens.ON_ACCENT_DARK)
                    primaryBtn.text = s.setupMediaAllowBtn
                    primaryBtn.setOnClickListener { onRequestMediaPermission() }

                    stylePill(secondaryBtn, "#1A1D24", MonochromeTokens.TEXT_SECONDARY, MonochromeTokens.BORDER_SUBTLE)
                    secondaryBtn.text = s.setupLaterBtn
                    secondaryBtn.setOnClickListener {
                        currentPage = 2
                        renderPage()
                    }
                }
            }

            2 -> {
                titleView.text = s.setupDevTitle

                val devUnlocked = XrDeveloperModeHelper.isDeveloperOptionsEnabled(context)
                val usbOn = XrDeveloperModeHelper.isUsbDebuggingEnabled(context)
                val wifiOn = XrDeveloperModeHelper.isWirelessDebuggingEnabled(context)
                val dbgOn = usbOn || wifiOn

                when {
                    dbgOn -> {
                        subtitleView.text = s.setupDevUnlockedSubtitle
                        addBulletBox(
                            lines = listOf(
                                s.setupDevSwitchUsbDesc,
                                s.setupDevSwitchWifiDesc,
                            ),
                            footerNoteText = s.setupDevWifiAutoOffNote
                        )
                        showStatusBadge(
                            AppI18n.fmt(
                                s.setupDevReadyDetailFmt,
                                if (usbOn) "ON" else "OFF",
                                if (wifiOn) "ON" else "OFF"
                            ),
                            positive = true
                        )
                        stylePill(primaryBtn, MonochromeTokens.ACCENT_LIGHT, MonochromeTokens.ON_ACCENT_DARK)
                        primaryBtn.text = s.setupNextBtn
                        primaryBtn.setOnClickListener {
                            currentPage = 3
                            renderPage()
                        }
                        if (!usbOn || !wifiOn) {
                            stylePill(secondaryBtn, "#1A1D24", MonochromeTokens.TEXT_SECONDARY, MonochromeTokens.BORDER_SUBTLE)
                            secondaryBtn.text = s.setupDevOpenDevOptionsBtn
                            secondaryBtn.setOnClickListener {
                                XrDeveloperModeHelper.openDeveloperOptionsSettings(context)
                            }
                        } else {
                            secondaryBtn.visibility = View.GONE
                        }
                    }
                    devUnlocked -> {
                        subtitleView.text = s.setupDevUnlockedSubtitle
                        addBulletBox(
                            lines = listOf(
                                s.setupDevSwitchUsbDesc,
                                s.setupDevSwitchWifiDesc,
                            ),
                            footerNoteText = s.setupDevWifiAutoOffNote
                        )
                        showStatusBadge(s.setupDevUnlockedNeedDebugBadge, positive = false)
                        stylePill(primaryBtn, MonochromeTokens.ACCENT_LIGHT, MonochromeTokens.ON_ACCENT_DARK)
                        primaryBtn.text = s.setupDevOpenDevOptionsBtn
                        primaryBtn.setOnClickListener {
                            XrDeveloperModeHelper.openDeveloperOptionsSettings(context)
                        }

                        stylePill(secondaryBtn, "#1A1D24", MonochromeTokens.TEXT_SECONDARY, MonochromeTokens.BORDER_SUBTLE)
                        secondaryBtn.text = s.setupDevSkipBtn
                        secondaryBtn.setOnClickListener {
                            currentPage = 3
                            renderPage()
                        }
                    }
                    else -> {
                        subtitleView.text = s.setupDevDesc
                        addBulletBox(
                            lines = listOf(
                                s.setupDevPerk1,
                                s.setupDevPerk2,
                                s.setupDevPerk3,
                            ),
                            highlightText = s.setupDevSafeNote
                        )
                        stylePill(primaryBtn, MonochromeTokens.ACCENT_LIGHT, MonochromeTokens.ON_ACCENT_DARK)
                        primaryBtn.text = s.setupDevOpenDeviceInfoBtn
                        primaryBtn.setOnClickListener {
                            XrDeveloperModeHelper.openDeviceInfoSettings(context)
                        }

                        stylePill(secondaryBtn, "#1A1D24", MonochromeTokens.TEXT_SECONDARY, MonochromeTokens.BORDER_SUBTLE)
                        secondaryBtn.text = s.setupDevSkipBtn
                        secondaryBtn.setOnClickListener {
                            currentPage = 3
                            renderPage()
                        }
                    }
                }
            }

            else -> {
                titleView.text = s.setupReadyTitle
                subtitleView.text = AppI18n.fmt(s.setupReadyDescFmt, Desk2XRProtocol.PC_HOST_DISPLAY_URL)

                val urlRow = LinearLayout(context).apply {
                    orientation = LinearLayout.HORIZONTAL
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT
                    )
                }
                val copyBtn = Button(context).apply {
                    text = s.copyUrlBtn
                    textSize = 13f
                    isAllCaps = false
                    isSingleLine = true
                    ellipsize = TextUtils.TruncateAt.END
                    setPadding(dp(12), dp(8), dp(12), dp(8))
                    stylePill(this, MonochromeTokens.SURFACE_CONTAINER_HIGH, MonochromeTokens.TEXT_PRIMARY, MonochromeTokens.BORDER_SUBTLE)
                    layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
                    setOnClickListener {
                        val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
                        cm?.setPrimaryClip(ClipData.newPlainText("Desk2XR Host URL", Desk2XRProtocol.PC_HOST_DOWNLOAD_URL))
                        Toast.makeText(context, s.urlCopiedToast, Toast.LENGTH_SHORT).show()
                    }
                }
                val openBtn = Button(context).apply {
                    text = s.openPageBtn
                    textSize = 13f
                    isAllCaps = false
                    isSingleLine = true
                    ellipsize = TextUtils.TruncateAt.END
                    setPadding(dp(12), dp(8), dp(12), dp(8))
                    stylePill(this, MonochromeTokens.SURFACE_CONTAINER_HIGH, MonochromeTokens.TEXT_PRIMARY, MonochromeTokens.BORDER_SUBTLE)
                    layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                        leftMargin = dp(8)
                    }
                    setOnClickListener {
                        try {
                            context.startActivity(
                                Intent(Intent.ACTION_VIEW, Uri.parse(Desk2XRProtocol.PC_HOST_DOWNLOAD_URL)).apply {
                                    addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                                }
                            )
                        } catch (_: Exception) {
                            Toast.makeText(context, s.browserOpenFailedToast, Toast.LENGTH_SHORT).show()
                        }
                    }
                }
                urlRow.addView(copyBtn)
                urlRow.addView(openBtn)
                bodyContainer.addView(urlRow)

                stylePill(primaryBtn, MonochromeTokens.ACCENT_LIGHT, MonochromeTokens.ON_ACCENT_DARK)
                primaryBtn.text = s.setupFinishQrBtn
                primaryBtn.setOnClickListener {
                    visibility = View.GONE
                    onCompleted(true)
                }

                stylePill(secondaryBtn, "#1A1D24", MonochromeTokens.TEXT_PRIMARY, MonochromeTokens.BORDER_SUBTLE)
                secondaryBtn.text = s.setupFinishHomeBtn
                secondaryBtn.setOnClickListener {
                    visibility = View.GONE
                    onCompleted(false)
                }
            }
        }
    }
}
