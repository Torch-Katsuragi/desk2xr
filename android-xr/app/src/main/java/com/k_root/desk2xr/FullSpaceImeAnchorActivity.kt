package com.k_root.desk2xr

import android.app.Activity
import android.content.Intent
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.text.Editable
import android.text.InputType
import android.text.TextWatcher
import android.util.TypedValue
import android.view.Gravity
import android.view.InputDevice
import android.view.KeyEvent
import android.view.View
import android.view.WindowInsets
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.TextView
import java.lang.ref.WeakReference

/**
 * Invisible Activity host for Android XR's SpaceFlinger VIRTUAL_KEYBOARD in Full Space.
 * XrSystemUI.KeyboardManager requires an Activity window's SurfaceTracking-VRI node to
 * summon Gboard XR; a bare PanelEntity cannot host the system IME surface.
 * When idle the window is 100% transparent (no visible bar/border/button). A compact
 * composing pill appears only while Japanese/voice input is mid-conversion.
 */
class FullSpaceImeAnchorActivity : Activity() {
    private val mainHandler = Handler(Looper.getMainLooper())
    private var composingPill: TextView? = null
    private var imeEdit: EditText? = null
    private var isResetting = false
    private var targetRef: WeakReference<StreamPanelSession>? = null
    private var imePickerShownForSession = false

    private val showAttempt1 = Runnable { tryShowImeOnce(useForced = true) }
    private val showAttempt2 = Runnable { tryShowImeOnce(useForced = true) }
    private val showAttempt3 = Runnable { tryShowImeOnce(useForced = true) }

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics
    ).toInt()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        activeInstanceRef = WeakReference(this)

        val root = FrameLayout(this).apply {
            setBackgroundColor(Color.TRANSPARENT)
        }

        val edit = EditText(this).apply {
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
            )
            setBackgroundColor(Color.TRANSPARENT)
            setTextColor(Color.TRANSPARENT)
            isCursorVisible = false
            highlightColor = Color.TRANSPARENT
            setPadding(0, 0, 0, 0)
            if (Build.VERSION.SDK_INT >= 26) {
                importantForAutofill = View.IMPORTANT_FOR_AUTOFILL_NO
                defaultFocusHighlightEnabled = false
            }
            inputType = InputType.TYPE_CLASS_TEXT
            imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI or EditorInfo.IME_ACTION_NONE
            isFocusable = true
            isFocusableInTouchMode = true
            isResetting = true
            setText(" ")
            setSelection(1)
            isResetting = false
            setOnClickListener {
                imePickerShownForSession = false
                requestShowImeWithRetries(allowPickerIfBlocked = true)
            }
            setOnKeyListener { _, keyCode, event ->
                val cur = targetRef?.get()
                if (cur != null && cur.isAlive && event.action == KeyEvent.ACTION_DOWN && keyCode == KeyEvent.KEYCODE_ENTER) {
                    updateComposingPill("")
                    cur.handleProxySoftKeyboardEnter()
                    return@setOnKeyListener true
                }
                false
            }
            addTextChangedListener(object : TextWatcher {
                override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
                override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {}
                override fun afterTextChanged(s: Editable?) {
                    if (isResetting || s == null) return
                    val cur = targetRef?.get()
                    processSentinelImeEditable(
                        s = s,
                        editText = this@apply,
                        setResetting = { isResetting = it },
                        onBackspace = {
                            if (cur != null && cur.isAlive) {
                                cur.handleProxySoftKeyboardBackspace()
                            }
                        },
                        onCommitText = { committed ->
                            if (cur != null && cur.isAlive) {
                                cur.handleProxySoftKeyboardText(committed)
                            }
                        },
                        onComposingChanged = { comp ->
                            updateComposingPill(comp)
                        },
                    )
                }
            })
        }
        imeEdit = edit

        val pill = TextView(this).apply {
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.CENTER
            )
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#E6141923"))
                cornerRadius = dp(18).toFloat()
                setStroke(dp(1), Color.parseColor("#6638BDF8"))
            }
            setPadding(dp(14), dp(6), dp(14), dp(6))
            setTextColor(Color.parseColor("#FFF8FAFC"))
            textSize = 15f
            maxLines = 2
            isClickable = false
            isFocusable = false
            isFocusableInTouchMode = false
            visibility = View.GONE
        }
        composingPill = pill

        root.addView(edit)
        root.addView(pill)
        setContentView(root)

        pendingTargetRef?.get()?.let { pending ->
            retargetAndShowIme(pending)
        } ?: run {
            requestShowImeWithRetries(allowPickerIfBlocked = true)
        }
    }

    override fun onNewIntent(intent: Intent?) {
        super.onNewIntent(intent)
        setIntent(intent)
        pendingTargetRef?.get()?.let { pending ->
            retargetAndShowIme(pending)
        } ?: run {
            requestShowImeWithRetries(allowPickerIfBlocked = true)
        }
    }

    override fun onResume() {
        super.onResume()
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (event.keyCode != KeyEvent.KEYCODE_BACK &&
            event.keyCode != KeyEvent.KEYCODE_HOME &&
            event.keyCode != KeyEvent.KEYCODE_APP_SWITCH &&
            event.keyCode != KeyEvent.KEYCODE_VOLUME_UP &&
            event.keyCode != KeyEvent.KEYCODE_VOLUME_DOWN &&
            event.keyCode != KeyEvent.KEYCODE_VOLUME_MUTE
        ) {
            val dev = event.device
            val isPhysKb = event.deviceId > 0 && dev != null && !dev.isVirtual &&
                dev.keyboardType == InputDevice.KEYBOARD_TYPE_ALPHABETIC
            if (isPhysKb) {
                val cur = targetRef?.get()
                if (cur != null) {
                    cur.dismissSoftKeyboardFromControl(markUserDismissed = false)
                } else {
                    hideImeOnly()
                    finish()
                }
                if (dev.name.contains("Desk2XR Spatial Keyboard", ignoreCase = true)) {
                    cur?.markThisStreamInteracted()
                    return true
                }
                cur?.dispatchExternalHardwareKey(event)
                return true
            }
        }
        return super.dispatchKeyEvent(event)
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            requestShowImeWithRetries(allowPickerIfBlocked = false, immediate = true)
        } else {
            mainHandler.removeCallbacks(showAttempt1)
            mainHandler.removeCallbacks(showAttempt2)
            mainHandler.removeCallbacks(showAttempt3)
            updateComposingPill("")
            FullSpaceSessionController.onImeAnchorWindowFocusLost(this)
        }
    }

    override fun onDestroy() {
        mainHandler.removeCallbacks(showAttempt1)
        mainHandler.removeCallbacks(showAttempt2)
        mainHandler.removeCallbacks(showAttempt3)
        if (activeInstanceRef?.get() === this) {
            activeInstanceRef = null
        }
        super.onDestroy()
    }

    private fun updateComposingPill(comp: String) {
        val tv = composingPill ?: return
        if (comp.isBlank()) {
            tv.text = ""
            if (tv.visibility != View.GONE) tv.visibility = View.GONE
        } else {
            tv.text = comp
            if (tv.visibility != View.VISIBLE) tv.visibility = View.VISIBLE
        }
    }

    private fun tryShowImeOnce(useForced: Boolean) {
        if (isFinishing || isDestroyed || !hasWindowFocus()) return
        val edit = imeEdit ?: return
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            val imeVisible = window?.decorView?.rootWindowInsets?.isVisible(WindowInsets.Type.ime()) == true
            if (imeVisible) return
        }
        val imm = getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager
        val res = PcKeyboardBridge.ensureNativeVisualImeSelectedWithInfo(this)
        if (!res.ready) {
            if (!imePickerShownForSession) {
                imePickerShownForSession = true
                imm?.showInputMethodPicker()
            }
            return
        }
        edit.requestFocus()
        @Suppress("DEPRECATION")
        val flags = if (useForced) InputMethodManager.SHOW_FORCED else InputMethodManager.SHOW_IMPLICIT
        imm?.showSoftInput(edit, flags)
    }

    private fun requestShowImeWithRetries(allowPickerIfBlocked: Boolean, immediate: Boolean = false) {
        if (allowPickerIfBlocked) {
            imePickerShownForSession = false
        }
        mainHandler.removeCallbacks(showAttempt1)
        mainHandler.removeCallbacks(showAttempt2)
        mainHandler.removeCallbacks(showAttempt3)
        val res = PcKeyboardBridge.ensureNativeVisualImeSelectedWithInfo(this)
        if (immediate && !res.switchedNow) {
            tryShowImeOnce(useForced = true)
            mainHandler.postDelayed(showAttempt2, 180L)
            return
        }
        val firstDelay = if (res.switchedNow) 220L else 50L
        mainHandler.postDelayed(showAttempt1, firstDelay)
        mainHandler.postDelayed(showAttempt2, firstDelay + 180L)
    }

    fun retargetAndShowIme(target: StreamPanelSession) {
        targetRef = WeakReference(target)
        pendingTargetRef = targetRef
        pendingLabel = target.srcLabel.ifEmpty { target.srcId.ifEmpty { "PC" } }
        updateComposingPill("")
        val edit = imeEdit ?: return
        isResetting = true
        edit.setText(" ")
        edit.setSelection(1)
        isResetting = false
        requestShowImeWithRetries(allowPickerIfBlocked = true)
    }

    fun hideImeOnly() {
        mainHandler.removeCallbacks(showAttempt1)
        mainHandler.removeCallbacks(showAttempt2)
        mainHandler.removeCallbacks(showAttempt3)
        updateComposingPill("")
        val edit = imeEdit ?: return
        val imm = getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager
        imm?.hideSoftInputFromWindow(edit.windowToken, 0)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            edit.windowInsetsController?.hide(WindowInsets.Type.ime())
        }
        edit.clearFocus()
    }

    companion object {
        @Volatile
        internal var activeInstanceRef: WeakReference<FullSpaceImeAnchorActivity>? = null

        @Volatile
        internal var pendingTargetRef: WeakReference<StreamPanelSession>? = null

        @Volatile
        internal var pendingLabel: String = ""

        fun setPendingTarget(target: StreamPanelSession) {
            pendingTargetRef = WeakReference(target)
            pendingLabel = target.srcLabel.ifEmpty { target.srcId.ifEmpty { "PC" } }
        }
    }
}
