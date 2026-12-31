package com.k_root.desk2xr

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.graphics.Color
import android.graphics.Typeface
import android.inputmethodservice.InputMethodService
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.text.InputType
import android.util.TypedValue
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.widget.Button
import android.widget.LinearLayout
import android.widget.TextView

class PcKeyboardImeService : InputMethodService() {

    companion object {
        @Volatile
        var activeInstance: PcKeyboardImeService? = null
            private set
    }

    private val mainHandler = Handler(Looper.getMainLooper())
    private var hasActiveComposing = false
    private var statusLabel: TextView? = null
    private var barRoot: LinearLayout? = null
    private var turnOnBtn: Button? = null
    private var pasteBtn: Button? = null
    private var enterBtn: Button? = null
    private var switchBackBtn: Button? = null

    private val bridgeListener: () -> Unit = {
        updateBarUi()
    }

    override fun onCreate() {
        super.onCreate()
        PcKeyboardBridge.init(this)
        activeInstance = this
        ClipboardSyncCoordinator.init(this)
        PcKeyboardBridge.addListener(bridgeListener)
    }

    override fun onDestroy() {
        super.onDestroy()
        PcKeyboardBridge.sendEditorState(false, externalWindowFocused = false)
        PcKeyboardBridge.removeListener(bridgeListener)
        if (activeInstance === this) {
            activeInstance = null
        }
    }

    private fun isExternalEditor(info: EditorInfo?): Boolean {
        val pkg = info?.packageName ?: return false
        return pkg.isNotEmpty() && pkg != packageName
    }

    override fun onEvaluateFullscreenMode(): Boolean = false

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics
    ).toInt()

    override fun onCreateInputView(): View {
        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setBackgroundColor(Color.parseColor("#0F172A"))
            setPadding(dp(12), dp(8), dp(12), dp(8))
        }
        barRoot = bar

        statusLabel = TextView(this).apply {
            textSize = 13f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor("#F8FAFC"))
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }

        turnOnBtn = makeBarBtn("#10B981", Color.parseColor("#0B1120")) {
            val prefs = getSharedPreferences("desk2xr_prefs", MODE_PRIVATE)
            HostStore.migrateLegacyPrefs(prefs)
            val saved = HostStore.getLastHost(prefs)
            val ip = saved?.addresses?.firstOrNull()
            val tok = saved?.token
            if (!ip.isNullOrEmpty() && !tok.isNullOrEmpty()) {
                PcKeyboardBridge.start(ip, saved.port, tok, applicationContext, saved.hostId, clipOnly = false)
            }
        }

        pasteBtn = makeBarBtn("#334155", Color.WHITE) {
            val ic = currentInputConnection ?: return@makeBarBtn
            val cm = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
            val clipText = cm?.primaryClip?.getItemAt(0)?.coerceToText(this)?.toString()
            if (!clipText.isNullOrEmpty()) {
                ic.finishComposingText()
                ic.commitText(clipText, 1)
                hasActiveComposing = false
            } else {
                ic.performContextMenuAction(android.R.id.paste)
            }
        }

        enterBtn = makeBarBtn("#0284C7", Color.WHITE) {
            handleKeyActionFromPc(PcKeyboardBridge.ACT_ENTER, "")
        }

        switchBackBtn = makeBarBtn("#EF4444", Color.WHITE) {
            val activeKey = PcKeyboardBridge.currentHostId
            if (activeKey.isNotEmpty()) {
                HostDisplayProfileStore.setSavedKbShareEnabled(this@PcKeyboardImeService, activeKey, false)
            }
            PcKeyboardBridge.stop(restoreKeyboard = true, context = this@PcKeyboardImeService)
            if (!restorePreviousKeyboard() || PcKeyboardBridge.isImeSelected(this@PcKeyboardImeService)) {
                mainHandler.postDelayed({
                    if (PcKeyboardBridge.isImeSelected(this@PcKeyboardImeService)) {
                        val imm = getSystemService(INPUT_METHOD_SERVICE) as? InputMethodManager
                        imm?.showInputMethodPicker()
                    }
                }, 120L)
            }
        }

        bar.addView(statusLabel)
        bar.addView(turnOnBtn)
        bar.addView(barSpacer(6))
        bar.addView(pasteBtn)
        bar.addView(barSpacer(6))
        bar.addView(enterBtn)
        bar.addView(barSpacer(6))
        bar.addView(switchBackBtn)

        updateBarUi()
        return bar
    }

    private fun yieldToDefaultKeyboardIfInactive(editable: Boolean): Boolean {
        if (PcKeyboardBridge.isRunning && !PcKeyboardBridge.clipboardOnly) {
            barRoot?.visibility = View.VISIBLE
            return false
        }
        if (!editable) return false
        val switched = restorePreviousKeyboard()
        if (switched) {
            barRoot?.visibility = View.GONE
            return true
        }
        barRoot?.visibility = View.VISIBLE
        return false
    }

    override fun onStartInput(attribute: EditorInfo?, restarting: Boolean) {
        super.onStartInput(attribute, restarting)
        hasActiveComposing = false
        val externalApp = isExternalEditor(attribute)
        if (externalApp) {
            StreamWindowRegistry.notifyNonStreamWindowFocused()
        }
        val editable = attribute != null && (attribute.inputType and InputType.TYPE_MASK_CLASS) != 0
        if (yieldToDefaultKeyboardIfInactive(editable)) return
        PcKeyboardBridge.sendEditorState(editable, externalWindowFocused = externalApp)
    }

    override fun onStartInputView(editorInfo: EditorInfo?, restarting: Boolean) {
        super.onStartInputView(editorInfo, restarting)
        val externalApp = isExternalEditor(editorInfo)
        if (externalApp) {
            StreamWindowRegistry.notifyNonStreamWindowFocused()
        }
        val hasEditor = editorInfo != null && ((editorInfo.inputType and InputType.TYPE_MASK_CLASS) != 0 || externalApp)
        if (yieldToDefaultKeyboardIfInactive(hasEditor)) return
        val editable = editorInfo != null && (editorInfo.inputType and InputType.TYPE_MASK_CLASS) != 0
        if (editable || externalApp) {
            PcKeyboardBridge.sendEditorState(editable, externalWindowFocused = externalApp)
        }
        ClipboardSyncCoordinator.checkLocalXrClipboardNow(this)
        barRoot?.visibility = View.VISIBLE
        updateBarUi()
    }

    override fun onFinishInput() {
        super.onFinishInput()
        hasActiveComposing = false
        PcKeyboardBridge.sendEditorState(false, externalWindowFocused = false)
    }

    private fun makeBarBtn(bgHex: String, textColor: Int, onClick: () -> Unit): Button {
        return Button(this).apply {
            isAllCaps = false
            textSize = 12f
            setPadding(dp(10), dp(4), dp(10), dp(4))
            setBackgroundColor(Color.parseColor(bgHex))
            setTextColor(textColor)
            setOnClickListener { onClick() }
        }
    }

    private fun barSpacer(dpWidth: Int): View {
        return View(this).apply {
            layoutParams = LinearLayout.LayoutParams(dp(dpWidth), 1)
        }
    }

    private fun updateBarUi() {
        val s = AppI18n.s(this)
        val running = PcKeyboardBridge.isRunning
        if (running && !PcKeyboardBridge.clipboardOnly) {
            barRoot?.visibility = View.VISIBLE
        }
        statusLabel?.text = if (running) s.imeBarActiveLabel else s.imeBarInactiveLabel
        statusLabel?.setTextColor(Color.parseColor(if (running) "#34D399" else "#CBD5E1"))
        turnOnBtn?.apply {
            text = s.imeBarTurnOnBtn
            visibility = if (running) View.GONE else View.VISIBLE
        }
        pasteBtn?.text = s.imeBarPasteBtn
        enterBtn?.text = s.imeBarEnterBtn
        switchBackBtn?.text = s.imeBarSwitchBackBtn
    }

    fun commitFromPc(text: String): Boolean {
        val ic = currentInputConnection ?: return false
        if (text.isNotEmpty()) {
            ic.commitText(text, 1)
        } else if (hasActiveComposing) {
            ic.setComposingText("", 1)
            ic.finishComposingText()
        }
        hasActiveComposing = false
        return true
    }

    fun setComposingFromPc(text: String): Boolean {
        val ic = currentInputConnection ?: return false
        if (text.isEmpty()) {
            if (hasActiveComposing) {
                ic.setComposingText("", 1)
                ic.finishComposingText()
                hasActiveComposing = false
            }
        } else {
            ic.setComposingText(text, 1)
            hasActiveComposing = true
        }
        return true
    }

    fun handleKeyActionFromPc(arg1: Int, payload: String): Boolean {
        val ic = currentInputConnection ?: return false
        val act = arg1 and 0xFF
        val shift = (arg1 and PcKeyboardBridge.MOD_SHIFT) != 0
        val ctrl = (arg1 and PcKeyboardBridge.MOD_CTRL) != 0
        val alt = (arg1 and PcKeyboardBridge.MOD_ALT) != 0
        var meta = 0
        if (shift) meta = meta or KeyEvent.META_SHIFT_ON or KeyEvent.META_SHIFT_LEFT_ON
        if (ctrl) meta = meta or KeyEvent.META_CTRL_ON or KeyEvent.META_CTRL_LEFT_ON
        if (alt) meta = meta or KeyEvent.META_ALT_ON or KeyEvent.META_ALT_LEFT_ON

        when (act) {
            PcKeyboardBridge.ACT_ENTER -> {
                val ei = currentInputEditorInfo
                if (!shift && !ctrl && !alt && ei != null) {
                    val action = ei.imeOptions and EditorInfo.IME_MASK_ACTION
                    val noEnterAction = (ei.imeOptions and EditorInfo.IME_FLAG_NO_ENTER_ACTION) != 0
                    val isMultiLine = (ei.inputType and EditorInfo.TYPE_TEXT_FLAG_MULTI_LINE) != 0
                    if (!noEnterAction && !isMultiLine &&
                        (action == EditorInfo.IME_ACTION_SEARCH ||
                            action == EditorInfo.IME_ACTION_GO ||
                            action == EditorInfo.IME_ACTION_SEND ||
                            action == EditorInfo.IME_ACTION_DONE ||
                            action == EditorInfo.IME_ACTION_NEXT)
                    ) {
                        if (ic.performEditorAction(action)) return true
                    }
                }
                sendDownUp(ic, KeyEvent.KEYCODE_ENTER, meta)
                return true
            }
            PcKeyboardBridge.ACT_BACKSPACE -> {
                if (meta == 0) {
                    val sel = ic.getSelectedText(0)
                    if (sel.isNullOrEmpty()) {
                        if (!hasActiveComposing &&
                            FullSpaceSessionController.isVrTextInputFocused() &&
                            ic.getTextBeforeCursor(1, 0).isNullOrEmpty()
                        ) {
                            FullSpaceSessionController.sendVrTextBackspaceFromOverlay()
                            return true
                        }
                        ic.deleteSurroundingText(1, 0)
                    } else {
                        ic.commitText("", 1)
                    }
                } else {
                    sendDownUp(ic, KeyEvent.KEYCODE_DEL, meta)
                }
                return true
            }
            PcKeyboardBridge.ACT_DELETE -> {
                if (meta == 0) {
                    val sel = ic.getSelectedText(0)
                    if (sel.isNullOrEmpty()) {
                        ic.deleteSurroundingText(0, 1)
                    } else {
                        ic.commitText("", 1)
                    }
                } else {
                    sendDownUp(ic, KeyEvent.KEYCODE_FORWARD_DEL, meta)
                }
                return true
            }
            PcKeyboardBridge.ACT_TAB -> {
                sendDownUp(ic, KeyEvent.KEYCODE_TAB, meta)
                return true
            }
            PcKeyboardBridge.ACT_ESCAPE -> {
                sendDownUp(ic, KeyEvent.KEYCODE_ESCAPE, meta)
                return true
            }
            PcKeyboardBridge.ACT_LEFT -> {
                sendDownUp(ic, KeyEvent.KEYCODE_DPAD_LEFT, meta)
                return true
            }
            PcKeyboardBridge.ACT_RIGHT -> {
                sendDownUp(ic, KeyEvent.KEYCODE_DPAD_RIGHT, meta)
                return true
            }
            PcKeyboardBridge.ACT_UP -> {
                sendDownUp(ic, KeyEvent.KEYCODE_DPAD_UP, meta)
                return true
            }
            PcKeyboardBridge.ACT_DOWN -> {
                sendDownUp(ic, KeyEvent.KEYCODE_DPAD_DOWN, meta)
                return true
            }
            PcKeyboardBridge.ACT_HOME -> {
                sendDownUp(ic, KeyEvent.KEYCODE_MOVE_HOME, meta)
                return true
            }
            PcKeyboardBridge.ACT_END -> {
                sendDownUp(ic, KeyEvent.KEYCODE_MOVE_END, meta)
                return true
            }
            PcKeyboardBridge.ACT_PAGE_UP -> {
                sendDownUp(ic, KeyEvent.KEYCODE_PAGE_UP, meta)
                return true
            }
            PcKeyboardBridge.ACT_PAGE_DOWN -> {
                sendDownUp(ic, KeyEvent.KEYCODE_PAGE_DOWN, meta)
                return true
            }
            PcKeyboardBridge.ACT_SELECT_ALL -> {
                if (!ic.performContextMenuAction(android.R.id.selectAll)) {
                    sendDownUp(ic, KeyEvent.KEYCODE_A, KeyEvent.META_CTRL_ON or KeyEvent.META_CTRL_LEFT_ON)
                }
                return true
            }
            PcKeyboardBridge.ACT_CUT -> {
                if (!ic.performContextMenuAction(android.R.id.cut)) {
                    sendDownUp(ic, KeyEvent.KEYCODE_X, KeyEvent.META_CTRL_ON or KeyEvent.META_CTRL_LEFT_ON)
                }
                syncXrClipboardBackToPc()
                return true
            }
            PcKeyboardBridge.ACT_COPY -> {
                if (!ic.performContextMenuAction(android.R.id.copy)) {
                    sendDownUp(ic, KeyEvent.KEYCODE_C, KeyEvent.META_CTRL_ON or KeyEvent.META_CTRL_LEFT_ON)
                }
                syncXrClipboardBackToPc()
                return true
            }
            PcKeyboardBridge.ACT_PASTE -> {
                ic.finishComposingText()
                hasActiveComposing = false
                if (payload.isNotEmpty()) {
                    ClipboardSyncCoordinator.markTextWrittenToXr(payload)
                    val cm = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
                    cm?.setPrimaryClip(ClipData.newPlainText("Desk2XR PC Paste", payload))
                    ic.commitText(payload, 1)
                } else if (!ClipboardSyncCoordinator.tryCommitCurrentImageToEditor(this, ic, currentInputEditorInfo)) {
                    ic.performContextMenuAction(android.R.id.paste)
                }
                return true
            }
            PcKeyboardBridge.ACT_UNDO -> {
                if (Build.VERSION.SDK_INT >= 23 && ic.performContextMenuAction(android.R.id.undo)) {
                    return true
                }
                sendDownUp(ic, KeyEvent.KEYCODE_Z, KeyEvent.META_CTRL_ON or KeyEvent.META_CTRL_LEFT_ON)
                return true
            }
            PcKeyboardBridge.ACT_REDO -> {
                if (Build.VERSION.SDK_INT >= 23 && ic.performContextMenuAction(android.R.id.redo)) {
                    return true
                }
                sendDownUp(
                    ic, KeyEvent.KEYCODE_Z,
                    KeyEvent.META_CTRL_ON or KeyEvent.META_CTRL_LEFT_ON or KeyEvent.META_SHIFT_ON or KeyEvent.META_SHIFT_LEFT_ON
                )
                return true
            }
        }
        return false
    }

    private fun syncXrClipboardBackToPc() {
        mainHandler.postDelayed({
            ClipboardSyncCoordinator.checkLocalXrClipboardNow(this)
            val cm = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return@postDelayed
            val text = cm.primaryClip?.getItemAt(0)?.coerceToText(this)?.toString() ?: return@postDelayed
            if (text.isNotEmpty()) {
                PcKeyboardBridge.sendSetPcClipboard(text)
            }
        }, 45)
    }

    private fun sendDownUp(ic: android.view.inputmethod.InputConnection, keyCode: Int, metaState: Int) {
        val now = SystemClock.uptimeMillis()
        ic.sendKeyEvent(KeyEvent(now, now, KeyEvent.ACTION_DOWN, keyCode, 0, metaState))
        ic.sendKeyEvent(KeyEvent(now, now, KeyEvent.ACTION_UP, keyCode, 0, metaState))
    }

    fun restorePreviousKeyboardQuietly(): Boolean {
        try {
            val imm = getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
            val candidates = imm?.enabledInputMethodList
                ?.map { it.id.trim() }
                ?.filter {
                    it.isNotEmpty() &&
                        it != PcKeyboardBridge.desk2xrImeId(this) &&
                        !it.contains("VoiceInputMethodService", ignoreCase = true) &&
                        !it.contains("voiceime", ignoreCase = true)
                }
                .orEmpty()
            val best = candidates.firstOrNull {
                it.contains("latin", ignoreCase = true) || it.contains("gboard", ignoreCase = true)
            } ?: candidates.firstOrNull()
            if (!best.isNullOrBlank()) {
                switchInputMethod(best)
                return true
            }
        } catch (_: Throwable) {
        }
        if (Build.VERSION.SDK_INT >= 28) {
            if (switchToPreviousInputMethod()) return true
        }
        return try {
            switchToNextInputMethod(false)
        } catch (_: Throwable) {
            false
        }
    }

    fun restorePreviousKeyboard(): Boolean {
        if (PcKeyboardBridge.restorePreviousImeSilently(this)) return true
        return restorePreviousKeyboardQuietly()
    }
}
