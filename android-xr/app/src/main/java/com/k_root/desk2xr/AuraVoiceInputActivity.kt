package com.k_root.desk2xr

import android.Manifest
import android.app.Activity
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.speech.RecognitionListener
import android.speech.RecognizerIntent
import android.speech.SpeechRecognizer
import android.util.TypedValue
import android.view.Gravity
import android.view.ViewGroup
import android.view.Window
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import java.util.Locale

object AuraVoiceTypingController {
    private const val PREFS_NAME = "desk2xr_prefs"
    private const val KEY_INTERCEPT_WIN_H = "aura_voice_intercept_win_h"

    @Volatile
    private var cachedInterceptEnabled: Boolean? = null

    fun isInterceptWinHEnabled(context: Context?): Boolean {
        cachedInterceptEnabled?.let { return it }
        val c = context?.applicationContext ?: return false
        val v = c.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getBoolean(KEY_INTERCEPT_WIN_H, false)
        cachedInterceptEnabled = v
        return v
    }

    fun setInterceptWinHEnabled(context: Context, enabled: Boolean) {
        val ac = context.applicationContext
        cachedInterceptEnabled = enabled
        ac.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit()
            .putBoolean(KEY_INTERCEPT_WIN_H, enabled)
            .apply()
        PcKeyboardBridge.sendWinHInterceptState(enabled)
        StreamWindowRegistry.broadcastWinHInterceptSetting(enabled)
    }

    fun launch(
        context: Context,
        hostIp: String = "",
        hostPort: Int = Desk2XRProtocol.DEFAULT_TCP_PORT,
        hostToken: String = "",
        hostKey: String = "",
    ) {
        val ac = context.applicationContext
        var effIp = hostIp
        var effPort = hostPort
        var effTok = hostToken
        if (effIp.isEmpty() || effTok.isEmpty()) {
            val activeEp = PcKeyboardBridge.activeSyncEndpoint()
                ?: StreamWindowRegistry.activeHostEndpoints().firstOrNull { hostKey.isEmpty() || it.hostKey == hostKey }
                ?: StreamWindowRegistry.activeHostEndpoints().firstOrNull()
            if (activeEp != null) {
                effIp = activeEp.ip
                effPort = activeEp.port
                effTok = activeEp.token
            }
        }
        val intent = Intent(ac, AuraVoiceInputActivity::class.java).apply {
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP)
            putExtra(AuraVoiceInputActivity.EXTRA_HOST_IP, effIp)
            putExtra(AuraVoiceInputActivity.EXTRA_HOST_PORT, effPort)
            putExtra(AuraVoiceInputActivity.EXTRA_HOST_TOKEN, effTok)
        }
        try {
            ac.startActivity(intent)
        } catch (_: Throwable) {
        }
    }

    internal fun deliverRecognizedText(
        context: Context,
        text: String,
        hostIp: String,
        hostPort: Int,
        hostToken: String,
    ) {
        val trimmed = text.trim()
        if (trimmed.isEmpty()) return
        val ac = context.applicationContext

        // 1. If an XR external app editor is currently active via Desk2XR IME, commit directly into it.
        val ime = PcKeyboardImeService.activeInstance
        if (PcKeyboardBridge.isExternalEditorActiveNow() && ime != null && ime.commitFromPc(trimmed)) {
            Toast.makeText(ac, AppI18n.s(ac).auraVoiceInsertedToast, Toast.LENGTH_SHORT).show()
            return
        }

        // 2. Otherwise paste atomically into the target Windows PC (preserving user clipboard).
        if (hostIp.isNotEmpty() && hostToken.isNotEmpty()) {
            Thread {
                val ok = try {
                    Desk2XRProtocol.pushHostClipboard(
                        ip = hostIp,
                        port = hostPort,
                        token = hostToken,
                        text = trimmed,
                        paste = true,
                        preserve = true,
                    )
                } catch (_: Throwable) {
                    false
                }
                Handler(Looper.getMainLooper()).post {
                    if (ok) {
                        Toast.makeText(ac, AppI18n.s(ac).auraVoiceInsertedToast, Toast.LENGTH_SHORT).show()
                    } else {
                        copyFallbackClipboard(ac, trimmed)
                    }
                }
            }.start()
            return
        }

        copyFallbackClipboard(ac, trimmed)
    }

    private fun copyFallbackClipboard(context: Context, text: String) {
        try {
            ClipboardSyncCoordinator.markTextWrittenToXr(text)
            val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
            cm?.setPrimaryClip(ClipData.newPlainText("Desk2XR Voice", text))
            Toast.makeText(context, AppI18n.s(context).auraVoiceInsertedToast, Toast.LENGTH_SHORT).show()
        } catch (_: Throwable) {
        }
    }
}

class AuraVoiceInputActivity : Activity() {
    companion object {
        const val EXTRA_HOST_IP = "host_ip"
        const val EXTRA_HOST_PORT = "host_port"
        const val EXTRA_HOST_TOKEN = "host_token"
        private const val REQ_MIC_PERM = 3101
    }

    private val mainHandler = Handler(Looper.getMainLooper())
    private var speechRecognizer: SpeechRecognizer? = null
    private var fallbackLauncherUsed = false
    private var committed = false

    private var hostIp = ""
    private var hostPort = Desk2XRProtocol.DEFAULT_TCP_PORT
    private var hostToken = ""
    private var latestPartial = ""

    private lateinit var titleText: TextView
    private lateinit var transcriptText: TextView
    private lateinit var levelBar: FrameLayout
    private lateinit var levelFill: FrameLayout

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics
    ).toInt()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        requestWindowFeature(Window.FEATURE_NO_TITLE)
        readHostExtras(intent)
        buildFloatingCardUi()

        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.RECORD_AUDIO), REQ_MIC_PERM)
        } else {
            startVoiceRecognition()
        }
    }

    override fun onNewIntent(intent: Intent?) {
        super.onNewIntent(intent)
        if (intent != null) {
            setIntent(intent)
            readHostExtras(intent)
        }
        if (!committed && speechRecognizer == null &&
            checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED
        ) {
            startVoiceRecognition()
        }
    }

    private fun readHostExtras(src: Intent) {
        hostIp = src.getStringExtra(EXTRA_HOST_IP) ?: ""
        hostPort = src.getIntExtra(EXTRA_HOST_PORT, Desk2XRProtocol.DEFAULT_TCP_PORT)
        hostToken = src.getStringExtra(EXTRA_HOST_TOKEN) ?: ""
    }

    private fun buildFloatingCardUi() {
        val s = AppI18n.s(this)
        window?.setBackgroundDrawableResource(android.R.color.transparent)

        val outer = FrameLayout(this).apply {
            setPadding(dp(20), dp(20), dp(20), dp(20))
            setOnClickListener { finishQuietly() }
        }

        val card = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            isClickable = true
            setPadding(dp(24), dp(20), dp(24), dp(20))
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#F2161A22"))
                cornerRadius = dp(20).toFloat()
                setStroke(dp(1), Color.parseColor("#FF475569"))
            }
            layoutParams = FrameLayout.LayoutParams(dp(440), ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER)
        }

        titleText = TextView(this).apply {
            text = s.auraVoiceListeningTitle
            textSize = 18f
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(Color.parseColor("#FFF8FAFC"))
        }

        levelBar = FrameLayout(this).apply {
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#FF262C3A"))
                cornerRadius = dp(4).toFloat()
            }
            layoutParams = LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(6)).apply {
                topMargin = dp(12)
                bottomMargin = dp(14)
            }
        }
        levelFill = FrameLayout(this).apply {
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#FF38BDF8"))
                cornerRadius = dp(4).toFloat()
            }
            layoutParams = FrameLayout.LayoutParams(dp(24), ViewGroup.LayoutParams.MATCH_PARENT)
        }
        levelBar.addView(levelFill)

        transcriptText = TextView(this).apply {
            text = s.auraVoiceSpeakHint
            textSize = 16f
            minLines = 2
            setTextColor(Color.parseColor("#FFCBD5E1"))
        }

        val btnRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.END
            layoutParams = LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                topMargin = dp(18)
            }
        }

        fun makeActionPill(label: String, bgHex: String, fgHex: String, onClick: () -> Unit): TextView {
            return TextView(this).apply {
                text = label
                textSize = 14f
                typeface = Typeface.DEFAULT_BOLD
                gravity = Gravity.CENTER
                minHeight = dp(40)
                setPadding(dp(18), dp(8), dp(18), dp(8))
                background = GradientDrawable().apply {
                    setColor(Color.parseColor(bgHex))
                    cornerRadius = dp(10).toFloat()
                }
                setTextColor(Color.parseColor(fgHex))
                setOnClickListener { onClick() }
            }
        }

        val cancelBtn = makeActionPill(s.cancelBtn, "#FF2D3446", "#FFE2E8F0") {
            finishQuietly()
        }
        val doneBtn = makeActionPill(getString(android.R.string.ok), "#FFE2E8F0", "#FF0F172A") {
            if (latestPartial.isNotBlank()) {
                commitAndClose(latestPartial)
            } else {
                try {
                    speechRecognizer?.stopListening()
                } catch (_: Throwable) {
                    finishQuietly()
                }
            }
        }

        btnRow.addView(cancelBtn)
        btnRow.addView(TextView(this).apply { width = dp(10) })
        btnRow.addView(doneBtn)

        card.addView(titleText)
        card.addView(levelBar)
        card.addView(transcriptText)
        card.addView(btnRow)
        outer.addView(card)
        setContentView(outer)
    }

    private fun startVoiceRecognition() {
        latestPartial = ""
        if (!SpeechRecognizer.isRecognitionAvailable(this)) {
            launchSystemRecognizerFallback()
            return
        }
        try {
            val sr = SpeechRecognizer.createSpeechRecognizer(this)
            speechRecognizer = sr
            sr.setRecognitionListener(object : RecognitionListener {
                override fun onReadyForSpeech(params: Bundle?) {
                    titleText.text = AppI18n.s(this@AuraVoiceInputActivity).auraVoiceListeningTitle
                }

                override fun onBeginningOfSpeech() {}

                override fun onRmsChanged(rmsdB: Float) {
                    val totalW = levelBar.width.coerceAtLeast(dp(120))
                    val norm = ((rmsdB + 2.0f) / 12.0f).coerceIn(0.06f, 1.0f)
                    val lp = levelFill.layoutParams
                    lp.width = (totalW * norm).toInt().coerceAtLeast(dp(16))
                    levelFill.layoutParams = lp
                }

                override fun onBufferReceived(buffer: ByteArray?) {}

                override fun onEndOfSpeech() {}

                override fun onError(error: Int) {
                    if (committed) return
                    if (latestPartial.isNotBlank()) {
                        commitAndClose(latestPartial)
                        return
                    }
                    if (error == SpeechRecognizer.ERROR_NO_MATCH || error == SpeechRecognizer.ERROR_SPEECH_TIMEOUT) {
                        Toast.makeText(
                            applicationContext,
                            AppI18n.s(this@AuraVoiceInputActivity).auraVoiceNoSpeechToast,
                            Toast.LENGTH_SHORT
                        ).show()
                        finishQuietly()
                    } else if (!fallbackLauncherUsed) {
                        launchSystemRecognizerFallback()
                    } else {
                        finishQuietly()
                    }
                }

                override fun onResults(results: Bundle?) {
                    val list = results?.getStringArrayList(SpeechRecognizer.RESULTS_RECOGNITION)
                    val best = list?.firstOrNull { it.isNotBlank() } ?: latestPartial
                    if (best.isNotBlank()) {
                        commitAndClose(best)
                    } else {
                        finishQuietly()
                    }
                }

                override fun onPartialResults(partialResults: Bundle?) {
                    val list = partialResults?.getStringArrayList(SpeechRecognizer.RESULTS_RECOGNITION)
                    val part = list?.firstOrNull { it.isNotBlank() }.orEmpty()
                    if (part.isNotBlank()) {
                        latestPartial = part
                        transcriptText.text = part
                        transcriptText.setTextColor(Color.parseColor("#FFF8FAFC"))
                    }
                }

                override fun onEvent(eventType: Int, params: Bundle?) {}
            })

            val langTag = Locale.getDefault().toLanguageTag()
            val recIntent = Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH).apply {
                putExtra(RecognizerIntent.EXTRA_LANGUAGE_MODEL, RecognizerIntent.LANGUAGE_MODEL_FREE_FORM)
                putExtra(RecognizerIntent.EXTRA_PARTIAL_RESULTS, true)
                putExtra(RecognizerIntent.EXTRA_MAX_RESULTS, 3)
                if (langTag.isNotEmpty()) {
                    putExtra(RecognizerIntent.EXTRA_LANGUAGE, langTag)
                    putExtra(RecognizerIntent.EXTRA_LANGUAGE_PREFERENCE, langTag)
                }
            }
            sr.startListening(recIntent)
        } catch (_: Throwable) {
            launchSystemRecognizerFallback()
        }
    }

    private fun launchSystemRecognizerFallback() {
        fallbackLauncherUsed = true
        destroyRecognizer()
        try {
            val langTag = Locale.getDefault().toLanguageTag()
            val intent = Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH).apply {
                putExtra(RecognizerIntent.EXTRA_LANGUAGE_MODEL, RecognizerIntent.LANGUAGE_MODEL_FREE_FORM)
                if (langTag.isNotEmpty()) {
                    putExtra(RecognizerIntent.EXTRA_LANGUAGE, langTag)
                }
            }
            @Suppress("DEPRECATION")
            startActivityForResult(intent, 3102)
        } catch (_: Throwable) {
            finishQuietly()
        }
    }

    @Deprecated("Fallback recognizer result")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        @Suppress("DEPRECATION")
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == 3102) {
            val list = data?.getStringArrayListExtra(RecognizerIntent.EXTRA_RESULTS)
            val best = list?.firstOrNull { it.isNotBlank() }.orEmpty()
            if (resultCode == RESULT_OK && best.isNotBlank()) {
                commitAndClose(best)
            } else {
                finishQuietly()
            }
        }
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == REQ_MIC_PERM) {
            if (grantResults.isNotEmpty() && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
                startVoiceRecognition()
            } else {
                finishQuietly()
            }
        }
    }

    private fun suppressCloseTransition() {
        if (android.os.Build.VERSION.SDK_INT >= 34) {
            overrideActivityTransition(OVERRIDE_TRANSITION_CLOSE, 0, 0)
        } else {
            @Suppress("DEPRECATION")
            overridePendingTransition(0, 0)
        }
    }

    private fun commitAndClose(text: String) {
        if (committed) return
        committed = true
        destroyRecognizer()
        AuraVoiceTypingController.deliverRecognizedText(
            context = applicationContext,
            text = text,
            hostIp = hostIp,
            hostPort = hostPort,
            hostToken = hostToken,
        )
        finish()
        suppressCloseTransition()
    }

    private fun finishQuietly() {
        if (committed) return
        committed = true
        destroyRecognizer()
        finish()
        suppressCloseTransition()
    }

    private fun destroyRecognizer() {
        val sr = speechRecognizer ?: return
        speechRecognizer = null
        mainHandler.post {
            try {
                sr.cancel()
            } catch (_: Throwable) {
            }
            try {
                sr.destroy()
            } catch (_: Throwable) {
            }
        }
    }

    override fun onDestroy() {
        destroyRecognizer()
        super.onDestroy()
    }
}
