@file:OptIn(androidx.xr.scenecore.ExperimentalSurfaceEntityPixelDimensionsApi::class)

package com.k_root.desk2xr

import android.content.Context
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.view.Gravity
import android.widget.LinearLayout
import android.widget.TextView
import androidx.xr.runtime.Session
import androidx.xr.runtime.math.FloatSize2d
import androidx.xr.runtime.math.IntSize2d
import androidx.xr.runtime.math.Pose
import androidx.xr.runtime.math.Quaternion
import androidx.xr.runtime.math.Vector3
import androidx.xr.scenecore.InteractableComponent
import androidx.xr.scenecore.PanelEntity
import androidx.xr.scenecore.Space
import androidx.xr.scenecore.SurfaceEntity
import kotlin.math.sqrt

internal class WindowStereoState {
    @Volatile
    var activeMode: Int = Desk2XRProtocol.STEREO_3D_NONE
    @Volatile
    var detectedMode: Int = Desk2XRProtocol.STEREO_3D_NONE
    @Volatile
    var dismissedEpisode: Boolean = false
    @Volatile
    var surfaceEntity: SurfaceEntity? = null
    @Volatile
    var promptEntity: PanelEntity? = null
    var saved2dPanelSize: FloatSize2d? = null
}

/**
 * Manages optional per-window stereoscopic 3D playback in Full Space by parenting
 * a SceneCore SurfaceEntity (SIDE_BY_SIDE / TOP_BOTTOM) to the stream's PanelEntity
 * and presenting a floating one-tap switch card directly in front of the window.
 */
internal object FullSpaceWindowStereoHelper {
    private const val TAG = "Desk2XR-WinStereo"
    private val mainHandler = Handler(Looper.getMainLooper())

    fun dismissPrompt(state: WindowStereoState) {
        val ent = state.promptEntity ?: return
        state.promptEntity = null
        val cleanup = Runnable {
            runCatching { ent.setEnabled(false) }
            runCatching { ent.parent = null }
            @Suppress("DEPRECATION")
            runCatching { ent.dispose() }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            cleanup.run()
        } else {
            mainHandler.post(cleanup)
        }
    }

    fun showPromptInFrontOfPanel(
        context: Context,
        session: Session,
        parentPanel: PanelEntity,
        panelScale: Float,
        state: WindowStereoState,
        initialMode: Int,
        isAutoDetected: Boolean,
        executor: java.util.concurrent.Executor,
        onAcceptMode: (Int) -> Unit,
        onDecline: () -> Unit,
    ) {
        dismissPrompt(state)

        val st = AppI18nStereo3d.s(context)
        val safeInitial = if (initialMode in Desk2XRProtocol.STEREO_3D_HALF_SBS..Desk2XRProtocol.STEREO_3D_FULL_TB) {
            initialMode
        } else {
            Desk2XRProtocol.STEREO_3D_HALF_SBS
        }
        var selectedMode = safeInitial

        val card = LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
            setPadding(34, 24, 34, 24)
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#EC14171D"))
                cornerRadius = 28f
                setStroke(2, Color.parseColor("#66A8C7FA"))
            }
        }

        val titleView = TextView(context).apply {
            text = st.promptTitle
            setTextColor(Color.WHITE)
            textSize = 21f
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
        }
        val bodyView = TextView(context).apply {
            text = if (isAutoDetected) {
                AppI18n.fmt(st.promptBodyFmt, AppI18nStereo3d.modeLabel(context, safeInitial))
            } else {
                AppI18n.fmt(st.promptBodyFmt, AppI18nStereo3d.modeLabel(context, selectedMode))
            }
            setTextColor(Color.parseColor("#FFD6DAE3"))
            textSize = 14.5f
            gravity = Gravity.CENTER
            setPadding(0, 10, 0, 14)
        }

        val chipsRow = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
            setPadding(0, 0, 0, 18)
        }

        val modes = intArrayOf(
            Desk2XRProtocol.STEREO_3D_HALF_SBS,
            Desk2XRProtocol.STEREO_3D_FULL_SBS,
            Desk2XRProtocol.STEREO_3D_HALF_TB,
            Desk2XRProtocol.STEREO_3D_FULL_TB,
        )
        val chipViews = ArrayList<Pair<Int, TextView>>(4)

        fun refreshChips() {
            for ((m, tv) in chipViews) {
                val active = (m == selectedMode)
                tv.setTextColor(Color.parseColor(if (active) "#FF0E131B" else "#FFE3E7EF"))
                tv.background = GradientDrawable().apply {
                    setColor(Color.parseColor(if (active) "#FFA8C7FA" else "#FF262B34"))
                    cornerRadius = 14f
                    if (!active) {
                        setStroke(1, Color.parseColor("#33FFFFFF"))
                    }
                }
            }
            bodyView.text = AppI18n.fmt(st.promptBodyFmt, AppI18nStereo3d.modeLabel(context, selectedMode))
        }

        for ((idx, m) in modes.withIndex()) {
            val tv = TextView(context).apply {
                text = AppI18nStereo3d.chipLabel(context, m)
                textSize = 13.5f
                typeface = Typeface.DEFAULT_BOLD
                gravity = Gravity.CENTER
                setPadding(18, 10, 18, 10)
                setOnClickListener {
                    selectedMode = m
                    refreshChips()
                }
            }
            chipViews.add(m to tv)
            chipsRow.addView(
                tv,
                LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                ).apply {
                    if (idx > 0) marginStart = 10
                },
            )
        }
        refreshChips()

        val btnRow = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
        }
        fun makeBtn(label: String, bgHex: String, fgHex: String, onClick: () -> Unit): TextView {
            return TextView(context).apply {
                text = label
                setTextColor(Color.parseColor(fgHex))
                textSize = 15.5f
                typeface = Typeface.DEFAULT_BOLD
                gravity = Gravity.CENTER
                setPadding(30, 14, 30, 14)
                background = GradientDrawable().apply {
                    setColor(Color.parseColor(bgHex))
                    cornerRadius = 18f
                }
                setOnClickListener { onClick() }
            }
        }
        val declineBtn = makeBtn(st.declineBtn, "#2C313A", "#FFE3E7EF") {
            dismissPrompt(state)
            onDecline()
        }
        val acceptBtn = makeBtn(st.acceptBtn, "#A8C7FA", "#FF0E131B") {
            val chosen = selectedMode
            dismissPrompt(state)
            onAcceptMode(chosen)
        }
        btnRow.addView(
            declineBtn,
            LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT,
            ).apply {
                marginEnd = 18
            },
        )
        btnRow.addView(
            acceptBtn,
            LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT,
            ),
        )

        card.addView(titleView)
        card.addView(bodyView)
        card.addView(chipsRow)
        card.addView(btnRow)

        val liveScale = runCatching { parentPanel.getScale(Space.ACTIVITY) }.getOrDefault(panelScale)
            .takeIf { it.isFinite() && it > 0.1f } ?: 1.0f
        val localW = (0.46f / liveScale).coerceIn(0.10f, 1.2f)
        val localH = (0.24f / liveScale).coerceIn(0.055f, 0.7f)
        val localZ = (0.045f / liveScale).coerceIn(0.015f, 0.12f)

        try {
            val ent = PanelEntity.create(
                session = session,
                view = card,
                pixelDimensions = IntSize2d(640, 330),
                name = "desk2xr_win_stereo_prompt",
                pose = Pose(Vector3(0f, 0f, localZ), Quaternion.Identity),
                parent = parentPanel,
            )
            ent.size = FloatSize2d(localW, localH)
            runCatching {
                val tracker = InteractableComponent.create(
                    session = session,
                    executor = executor,
                    inputEventListener = { xrEv ->
                        FullSpaceSessionController.notifyPointerRay(xrEv.origin, xrEv.direction)
                    },
                )
                ent.addComponent(tracker)
            }
            state.promptEntity = ent
        } catch (t: Throwable) {
            Log.w(TAG, "Failed to create stereo prompt PanelEntity: ${t.message}")
        }
    }

    fun applyStereoMode(
        session: Session,
        parentPanel: PanelEntity,
        streamSession: StreamPanelSession,
        state: WindowStereoState,
        targetMode: Int,
        rawW: Int,
        rawH: Int,
        minW: Float,
        maxW: Float,
        minH: Float,
        maxH: Float,
        onPanelSizeAdjusted: (Float, Float) -> Unit,
    ) {
        dismissPrompt(state)

        if (targetMode == Desk2XRProtocol.STEREO_3D_NONE) {
            // Release decoder binding FIRST to prevent zombie codec holding a disposed Surface.
            streamSession.setExternalVideoSurface(null)
            val ent = state.surfaceEntity
            state.surfaceEntity = null
            if (ent != null) {
                runCatching { ent.setEnabled(false) }
                runCatching { ent.parent = null }
                @Suppress("DEPRECATION")
                runCatching { ent.dispose() }
            }
            val restoreSize = state.saved2dPanelSize
            state.saved2dPanelSize = null
            state.activeMode = Desk2XRProtocol.STEREO_3D_NONE
            if (restoreSize != null) {
                runCatching { parentPanel.size = restoreSize }
                onPanelSizeAdjusted(restoreSize.width, restoreSize.height)
            }
            Log.i(TAG, "Window stereo disabled; restored 2D panel")
            return
        }

        if (state.activeMode == Desk2XRProtocol.STEREO_3D_NONE && state.saved2dPanelSize == null) {
            state.saved2dPanelSize = runCatching { parentPanel.size }.getOrNull()
        }

        val baseSize = state.saved2dPanelSize ?: runCatching { parentPanel.size }.getOrDefault(FloatSize2d(0.64f, 0.36f))
        val targetSize = computeEyePanelSize(baseSize, targetMode, rawW, rawH, minW, maxW, minH, maxH)
        val targetW = targetSize.width
        val targetH = targetSize.height

        runCatching { parentPanel.size = FloatSize2d(targetW, targetH) }
        onPanelSizeAdjusted(targetW, targetH)

        val xrStereoMode = when (targetMode) {
            Desk2XRProtocol.STEREO_3D_HALF_TB,
            Desk2XRProtocol.STEREO_3D_FULL_TB -> SurfaceEntity.StereoMode.TOP_BOTTOM
            else -> SurfaceEntity.StereoMode.SIDE_BY_SIDE
        }

        var surfEnt = state.surfaceEntity
        if (surfEnt == null) {
            try {
                surfEnt = SurfaceEntity.create(
                    session = session,
                    pose = Pose(Vector3(0f, 0f, -0.004f), Quaternion.Identity),
                    shape = SurfaceEntity.Shape.Quad(FloatSize2d(targetW, targetH)),
                    stereoMode = xrStereoMode,
                    mediaBlendingMode = SurfaceEntity.MediaBlendingMode.OPAQUE,
                    superSampling = SurfaceEntity.SuperSampling.NONE,
                    surfaceProtection = SurfaceEntity.SurfaceProtection.NONE,
                    parent = parentPanel,
                )
                state.surfaceEntity = surfEnt
            } catch (t: Throwable) {
                Log.e(TAG, "SurfaceEntity.create failed for window stereo: ${t.message}", t)
                state.activeMode = Desk2XRProtocol.STEREO_3D_NONE
                return
            }
        } else {
            runCatching { surfEnt.stereoMode = xrStereoMode }
            runCatching { surfEnt.shape = SurfaceEntity.Shape.Quad(FloatSize2d(targetW, targetH)) }
        }

        if (rawW > 0 && rawH > 0) {
            runCatching { surfEnt.setSurfacePixelDimensions(IntSize2d(rawW, rawH)) }
        }
        runCatching { surfEnt.setEnabled(parentPanel.isEnabled(true)) }

        state.activeMode = targetMode
        val surf = runCatching { surfEnt.getSurface() }.getOrNull()
        if (surf != null && streamSession.externalVideoSurface !== surf) {
            streamSession.setExternalVideoSurface(surf)
        }
        Log.i(TAG, "Window stereo enabled mode=$targetMode quad=${targetW}x${targetH} raw=${rawW}x${rawH}")
    }

    private fun computeEyePanelSize(
        baseSize: FloatSize2d,
        mode: Int,
        rawW: Int,
        rawH: Int,
        minW: Float,
        maxW: Float,
        minH: Float,
        maxH: Float,
    ): FloatSize2d {
        if (rawW <= 0 || rawH <= 0) return baseSize
        if (mode == Desk2XRProtocol.STEREO_3D_HALF_SBS || mode == Desk2XRProtocol.STEREO_3D_HALF_TB) {
            return baseSize
        }
        val eyeAspect = when (mode) {
            Desk2XRProtocol.STEREO_3D_FULL_SBS -> ((rawW * 0.5f) / rawH.toFloat()).coerceIn(0.4f, 4.0f)
            Desk2XRProtocol.STEREO_3D_FULL_TB -> (rawW.toFloat() / (rawH * 0.5f)).coerceIn(0.4f, 4.0f)
            else -> return baseSize
        }
        val area = (baseSize.width * baseSize.height).coerceAtLeast(minW * minH)
        var w = sqrt((area * eyeAspect).toDouble()).toFloat()
        var h = (w / eyeAspect)
        if (w > maxW) {
            w = maxW
            h = w / eyeAspect
        }
        if (h > maxH) {
            h = maxH
            w = h * eyeAspect
        }
        if (w < minW) {
            w = minW
            h = w / eyeAspect
        }
        if (h < minH) {
            h = minH
            w = h * eyeAspect
        }
        return FloatSize2d(w.coerceIn(minW, maxW), h.coerceIn(minH, maxH))
    }

    fun syncSurfaceSize(state: WindowStereoState, w: Float, h: Float, rawW: Int = 0, rawH: Int = 0) {
        val ent = state.surfaceEntity ?: return
        if (state.activeMode == Desk2XRProtocol.STEREO_3D_NONE) return
        if (w > 0.05f && h > 0.05f) {
            runCatching { ent.shape = SurfaceEntity.Shape.Quad(FloatSize2d(w, h)) }
        }
        if (rawW > 0 && rawH > 0) {
            runCatching { ent.setSurfacePixelDimensions(IntSize2d(rawW, rawH)) }
        }
    }

    fun syncVisibility(state: WindowStereoState, enabled: Boolean) {
        if (!enabled) {
            dismissPrompt(state)
        }
        state.surfaceEntity?.let { ent ->
            runCatching { ent.setEnabled(enabled) }
        }
    }

    fun disposeForPanel(state: WindowStereoState, streamSession: StreamPanelSession) {
        dismissPrompt(state)
        streamSession.setExternalVideoSurface(null)
        val ent = state.surfaceEntity
        state.surfaceEntity = null
        state.activeMode = Desk2XRProtocol.STEREO_3D_NONE
        state.saved2dPanelSize = null
        if (ent != null) {
            runCatching { ent.setEnabled(false) }
            runCatching { ent.parent = null }
            @Suppress("DEPRECATION")
            runCatching { ent.dispose() }
        }
    }
}
