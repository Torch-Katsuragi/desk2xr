package com.k_root.desk2xr

import android.annotation.SuppressLint
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.SurfaceTexture
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.media.MediaFormat
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.Process
import android.os.SystemClock
import android.text.Editable
import android.text.InputType
import android.text.TextWatcher
import android.util.Log
import android.util.TypedValue
import android.view.Gravity
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.PointerIcon
import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.TextureView
import android.view.View
import android.view.WindowManager
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AppCompatActivity
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.OutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketTimeoutException
import java.net.URLEncoder
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.ln
import kotlin.math.sqrt
import com.k_root.desk2xr.StreamPanelSession.Companion.rawKeyPacerHandler
import com.k_root.desk2xr.StreamPanelSession.HeldDispatchKey
import com.k_root.desk2xr.StreamPanelSession.ShellViewportUpdate

internal fun applySoftKeyboardInputType(
    editText: EditText,
    isSecureContext: Boolean,
    setResetting: (Boolean) -> Unit,
) {
    val desiredType = if (isSecureContext) {
        InputType.TYPE_CLASS_TEXT or
            InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD or
            InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
    } else {
        InputType.TYPE_CLASS_TEXT
    }
    val desiredImeOpts = if (isSecureContext) {
        EditorInfo.IME_FLAG_NO_EXTRACT_UI or EditorInfo.IME_ACTION_DONE
    } else {
        EditorInfo.IME_FLAG_NO_EXTRACT_UI or EditorInfo.IME_ACTION_NONE
    }
    if (editText.inputType == desiredType && editText.imeOptions == desiredImeOpts) {
        return
    }
    setResetting(true)
    try {
        editText.inputType = desiredType
        editText.imeOptions = desiredImeOpts
        editText.setText(" ")
        editText.setSelection(1)
    } finally {
        setResetting(false)
    }
    val imm = editText.context.getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
    imm?.restartInput(editText)
}

internal fun processSentinelImeEditable(
    s: Editable,
    editText: EditText,
    setResetting: (Boolean) -> Unit,
    onBackspace: () -> Unit,
    onCommitText: (String) -> Unit,
    onComposingChanged: ((String) -> Unit)? = null,
) {
    val cs = android.view.inputmethod.BaseInputConnection.getComposingSpanStart(s)
    val ce = android.view.inputmethod.BaseInputConnection.getComposingSpanEnd(s)
    if (cs != -1 && ce > cs) {
        val rawComp = s.subSequence(cs, ce).toString()
        val comp = if (cs == 0 && rawComp.startsWith(" ")) rawComp.substring(1) else rawComp
        onComposingChanged?.invoke(comp)
        return
    }
    val str = s.toString()
    if (str.isEmpty()) {
        onComposingChanged?.invoke("")
        onBackspace()
        setResetting(true)
        try {
            s.replace(0, s.length, " ")
            editText.setSelection(1)
        } finally {
            setResetting(false)
        }
    } else if (str != " ") {
        onComposingChanged?.invoke("")
        val committed = if (str.startsWith(" ")) str.substring(1) else str
        if (committed.isNotEmpty()) {
            onCommitText(committed)
        }
        setResetting(true)
        try {
            s.replace(0, s.length, " ")
            editText.setSelection(1)
        } finally {
            setResetting(false)
        }
    } else {
        onComposingChanged?.invoke("")
    }
}

internal fun StreamPanelSession.sendAtomicTextToHost(text: String) {
    if (text.isEmpty() || hostIp.isEmpty() || token.isEmpty()) return
    Thread {
        try {
            Desk2XRProtocol.pushHostClipboard(hostIp, hostPort, token, text, paste = true, preserve = true)
        } catch (_: Exception) {}
    }.start()
}

internal fun StreamPanelSession.onRawMouseDragDelta(dx: Int, dy: Int) {
    if (!isCrossMonitorMouseDrag || srcType != "monitor") return
    if (!touchInputEnabled || isSettingsOverlayVisible() || isFinishing || isDestroyed) return
    val now = SystemClock.uptimeMillis()
    var sendNx = 0f
    var sendNy = 0f
    var shouldSend = false
    synchronized(crossDragLock) {
        if (!isCrossMonitorMouseDrag) return
        val motionFreshOutOfBounds = cpmExtrapolatesOutOfBounds && (now - lastUnclampedMotionMs) < 32L
        if (motionFreshOutOfBounds) return
        val nearEdgeX = (dragVirtualNx <= 0.01f && dx < 0) || (dragVirtualNx >= 0.99f && dx > 0)
        val nearEdgeY = (dragVirtualNy <= 0.01f && dy < 0) || (dragVirtualNy >= 0.99f && dy > 0)
        val motionStalled = (now - lastUnclampedMotionMs) >= 28L
        if (dragDetachedByEdgeClamp || nearEdgeX || nearEdgeY || motionStalled) {
            dragDetachedByEdgeClamp = true
            val effW = (if (codecWidth > 0) codecWidth else initSrcW).coerceAtLeast(640).toFloat()
            val effH = (if (codecHeight > 0) codecHeight else initSrcH).coerceAtLeast(480).toFloat()
            dragVirtualNx = (dragVirtualNx + dx.toFloat() / effW).coerceIn(-8f, 9f)
            dragVirtualNy = (dragVirtualNy + dy.toFloat() / effH).coerceIn(-8f, 9f)
            if (dragVirtualNx in 0.015f..0.985f && dragVirtualNy in 0.015f..0.985f) {
                dragDetachedByEdgeClamp = false
            }
            sendNx = dragVirtualNx
            sendNy = dragVirtualNy
            shouldSend = true
        }
    }
    if (shouldSend) {
        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_MOVE, 0, sendNx, sendNy)
    }
}

@SuppressLint("ClickableViewAccessibility")
internal fun StreamPanelSession.attachVideoInputListeners(targetView: View) {
    var palmSuppressedGesture = false
    targetView.setOnTouchListener { v, ev ->
        val hwMouse = isHardwareMouseEvent(ev)
        if (palmSuppressedGesture) {
            if (ev.actionMasked == MotionEvent.ACTION_UP || ev.actionMasked == MotionEvent.ACTION_CANCEL) {
                palmSuppressedGesture = false
            }
            return@setOnTouchListener true
        }
        if (ev.actionMasked == MotionEvent.ACTION_DOWN &&
            !hwMouse &&
            isFullSpacePanel &&
            FullSpaceSessionController.shouldSuppressBareHandPanelClickForPalmGesture(SystemClock.uptimeMillis())
        ) {
            palmSuppressedGesture = true
            Log.i("Desk2XR", "Suppressed bare-hand panel click during secondary palm gesture")
            return@setOnTouchListener true
        }
        if (ev.actionMasked == MotionEvent.ACTION_DOWN && isPlacementOverlayShowing()) {
            dismissPlacementOverlay()
        }
        if (ev.actionMasked == MotionEvent.ACTION_DOWN && !isEmbeddedDockSession) {
            onExplicitUserPointerDown()
            StreamWindowRegistry.notifyHostStreamFocused(hostKeyForRegistry())
        }
        if (!touchInputEnabled || isSettingsOverlayVisible()) return@setOnTouchListener false
        if (!softKbPinnedOpen) {
            softKbRequested = false
        }
        val w = v.width.coerceAtLeast(1).toFloat()
        val h = v.height.coerceAtLeast(1).toFloat()
        val action = ev.actionMasked
        val customMapper = customViewToNormMapper

        if (action == MotionEvent.ACTION_DOWN) {
            cancelPendingPinchEditableFocusCheck()
            if (customMapper != null) {
                val mapped = customMapper.invoke(ev.getX(0), ev.getY(0), v.width, v.height)
                if (mapped == null) {
                    onCustomVoidTapWhileFlyoutOpen?.invoke()
                    return@setOnTouchListener true
                }
            }
            if (!softKbPinnedOpen && !videoView.isFocused) {
                videoView.requestFocus()
            }
            if (isFullSpacePanel) {
                FullSpaceSessionController.notifyStreamPanelExplicitInteraction(streamUriStr)
            }
            markThisStreamInteracted()
            if (srcType == "shell") {
                StreamWindowRegistry.notifyShellUserLaunchInteraction(hostKeyForRegistry())
            }
            currentGestureIsTouch = preferTouchMode && !rightClickArmed && !hwMouse
            val (rawNx, rawNy) = if (customMapper != null) {
                customMapper.invoke(ev.getX(0), ev.getY(0), v.width, v.height) ?: return@setOnTouchListener true
            } else {
                (ev.getX(0) / w).coerceIn(0f, 1f) to (ev.getY(0) / h).coerceIn(0f, 1f)
            }
            val (stabNx, stabNy) = if (customMapper != null) {
                rawNx to rawNy
            } else {
                pinchHoverStabilizer.onPointerDown(
                    ev.eventTime, ev.getX(0), ev.getY(0), rawNx, rawNy, hwMouse
                )
            }

            if (currentGestureIsTouch) {
                clearTouchSlots()
                val slot = allocTouchSlot(ev.getPointerId(0))
                if (slot >= 0) {
                    enqueueKdi(Desk2XRProtocol.CMD_TOUCH_DOWN, (slot or Desk2XRProtocol.TOUCH_FLAG_FLUSH).toShort(), stabNx, stabNy)
                }
                return@setOnTouchListener true
            }
            twoFingerRightArmed = false
            cancelPendingBareHandMouseHold()
            holdRightClickConsumed = false
            activeTouchBtn = when {
                rightClickArmed -> {
                    rightClickArmed = false
                    notifyStateChanged()
                    2
                }
                (ev.buttonState and MotionEvent.BUTTON_SECONDARY) != 0 -> 2
                (ev.buttonState and MotionEvent.BUTTON_TERTIARY) != 0 -> 3
                else -> 1
            }
            val useDeferredHoldRightClick = !hwMouse &&
                activeTouchBtn == 1.toShort() &&
                MonitorControlPrefs.isBareHandHoldRightClickEnabled(hostActivity)
            if (useDeferredHoldRightClick) {
                pendingBareHandMouseTap = true
                pendingTapStartRawX = ev.getX(0)
                pendingTapStartRawY = ev.getY(0)
                pendingTapStabNx = stabNx
                pendingTapStabNy = stabNy
                enqueueKdi(Desk2XRProtocol.CMD_MOUSE_MOVE, 0, stabNx, stabNy)
                mainHandler.postDelayed(revealHoldRingRunnable, 170L)
                mainHandler.postDelayed(fireHoldRightClickRunnable, 550L)
                return@setOnTouchListener true
            }
            if (srcType == "monitor") {
                synchronized(crossDragLock) {
                    isCrossMonitorMouseDrag = true
                    cpmExtrapolatesOutOfBounds = false
                    dragDetachedByEdgeClamp = false
                    prevMotionNx = stabNx
                    prevMotionNy = stabNy
                    dragVirtualNx = stabNx
                    dragVirtualNy = stabNy
                    lastUnclampedMotionMs = SystemClock.uptimeMillis()
                }
                StreamWindowRegistry.setActiveMouseDragStream(this)
            } else {
                cancelCrossMonitorMouseDrag()
            }
            enqueueKdi(Desk2XRProtocol.CMD_MOUSE_DOWN, activeTouchBtn, stabNx, stabNy)
            mouseDownSentBtn = activeTouchBtn
            return@setOnTouchListener true
        }

        fun stabilizeSinglePointer(rawX: Float, rawY: Float, allowOutOfBounds: Boolean = false): Pair<Float, Float> {
            if (customMapper != null) {
                return customMapper.invoke(rawX, rawY, v.width, v.height)
                    ?: (rawX / w).coerceIn(0f, 1f) to (rawY / h).coerceIn(0f, 1f)
            }
            return pinchHoverStabilizer.stabilizePointer(
                ev.eventTime, rawX, rawY, w, h, dp(12).toFloat(), hwMouse, allowOutOfBounds
            )
        }

        if (currentGestureIsTouch) {
            when (action) {
                MotionEvent.ACTION_POINTER_DOWN -> {
                    val idx = ev.actionIndex
                    val slot = allocTouchSlot(ev.getPointerId(idx))
                    if (slot >= 0) {
                        val nx = (ev.getX(idx) / w).coerceIn(0f, 1f)
                        val ny = (ev.getY(idx) / h).coerceIn(0f, 1f)
                        enqueueKdi(Desk2XRProtocol.CMD_TOUCH_DOWN, (slot or Desk2XRProtocol.TOUCH_FLAG_FLUSH).toShort(), nx, ny)
                    }
                }
                MotionEvent.ACTION_MOVE -> {
                    val moves = ArrayList<Triple<Int, Float, Float>>(ev.pointerCount)
                    for (i in 0 until ev.pointerCount) {
                        val slot = findTouchSlot(ev.getPointerId(i))
                        if (slot >= 0) {
                            val (nx, ny) = if (i == 0 && ev.pointerCount == 1) {
                                stabilizeSinglePointer(ev.getX(i), ev.getY(i))
                            } else {
                                (ev.getX(i) / w).coerceIn(0f, 1f) to (ev.getY(i) / h).coerceIn(0f, 1f)
                            }
                            moves.add(Triple(slot, nx, ny))
                        }
                    }
                    for (k in moves.indices) {
                        val (slot, nx, ny) = moves[k]
                        val flag = if (k == moves.lastIndex) Desk2XRProtocol.TOUCH_FLAG_FLUSH else 0
                        enqueueKdi(Desk2XRProtocol.CMD_TOUCH_MOVE, (slot or flag).toShort(), nx, ny)
                    }
                }
                MotionEvent.ACTION_POINTER_UP -> {
                    val idx = ev.actionIndex
                    val slot = freeTouchSlot(ev.getPointerId(idx))
                    if (slot >= 0) {
                        val nx = (ev.getX(idx) / w).coerceIn(0f, 1f)
                        val ny = (ev.getY(idx) / h).coerceIn(0f, 1f)
                        enqueueKdi(Desk2XRProtocol.CMD_TOUCH_UP, (slot or Desk2XRProtocol.TOUCH_FLAG_FLUSH).toShort(), nx, ny)
                    }
                }
                MotionEvent.ACTION_UP -> {
                    val idx = ev.actionIndex
                    val slot = freeTouchSlot(ev.getPointerId(idx))
                    if (slot >= 0) {
                        val (nx, ny) = stabilizeSinglePointer(ev.getX(idx), ev.getY(idx))
                        enqueueKdi(Desk2XRProtocol.CMD_TOUCH_UP, (slot or Desk2XRProtocol.TOUCH_FLAG_FLUSH).toShort(), nx, ny)
                    }
                    clearTouchSlots()
                    StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
                    if (!hwMouse && shouldAutoSummonNativeSoftKb()) {
                        schedulePinchEditableFocusCheck()
                    }
                }
                MotionEvent.ACTION_CANCEL -> {
                    clearTouchSlots()
                    enqueueKdi(Desk2XRProtocol.CMD_TOUCH_CANCEL, (-1).toShort(), 0f, 0f)
                }
            }
            return@setOnTouchListener true
        }

        val allowCrossMonitor = (srcType == "monitor")
        val (nx, ny) = stabilizeSinglePointer(ev.getX(0), ev.getY(0), allowOutOfBounds = allowCrossMonitor)
        if (allowCrossMonitor && (nx < -0.04f || nx > 1.04f || ny < -0.04f || ny > 1.04f)) {
            cpmExtrapolatesOutOfBounds = true
        }
        when (action) {
            MotionEvent.ACTION_POINTER_DOWN -> {
                if (holdRightClickConsumed) return@setOnTouchListener true
                if (ev.pointerCount == 2 && activeTouchBtn == 1.toShort()) {
                    if (pendingBareHandMouseTap) {
                        val sx = pendingTapStabNx
                        val sy = pendingTapStabNy
                        cancelPendingBareHandMouseHold()
                        holdRightClickConsumed = true
                        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_DOWN, 2, sx, sy)
                        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_UP, 2, sx, sy)
                        StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
                        return@setOnTouchListener true
                    }
                    twoFingerRightArmed = true
                }
            }
            MotionEvent.ACTION_MOVE -> {
                if (holdRightClickConsumed) return@setOnTouchListener true
                if (pendingBareHandMouseTap) {
                    val travel = hypot(ev.getX(0) - pendingTapStartRawX, ev.getY(0) - pendingTapStartRawY)
                    if (travel < dp(12).toFloat()) {
                        return@setOnTouchListener true
                    }
                    val sx = pendingTapStabNx
                    val sy = pendingTapStabNy
                    cancelPendingBareHandMouseHold()
                    if (allowCrossMonitor) {
                        synchronized(crossDragLock) {
                            isCrossMonitorMouseDrag = true
                            cpmExtrapolatesOutOfBounds = false
                            dragDetachedByEdgeClamp = false
                            prevMotionNx = sx
                            prevMotionNy = sy
                            dragVirtualNx = sx
                            dragVirtualNy = sy
                            lastUnclampedMotionMs = SystemClock.uptimeMillis()
                        }
                        StreamWindowRegistry.setActiveMouseDragStream(this)
                    } else {
                        cancelCrossMonitorMouseDrag()
                    }
                    enqueueKdi(Desk2XRProtocol.CMD_MOUSE_DOWN, 1, sx, sy)
                    mouseDownSentBtn = 1
                }
                var sendNx = nx
                var sendNy = ny
                var shouldSend = true
                if (allowCrossMonitor) {
                    val now = SystemClock.uptimeMillis()
                    synchronized(crossDragLock) {
                        val motionAdvanced = kotlin.math.abs(nx - prevMotionNx) > 0.0003f ||
                            kotlin.math.abs(ny - prevMotionNy) > 0.0003f
                        prevMotionNx = nx
                        prevMotionNy = ny
                        if (cpmExtrapolatesOutOfBounds) {
                            if (motionAdvanced) {
                                dragDetachedByEdgeClamp = false
                                dragVirtualNx = nx
                                dragVirtualNy = ny
                                lastUnclampedMotionMs = now
                            } else if (dragDetachedByEdgeClamp) {
                                shouldSend = false
                            }
                        } else if (nx in 0.004f..0.996f && ny in 0.004f..0.996f) {
                            if (motionAdvanced) {
                                lastUnclampedMotionMs = now
                            }
                            if (!dragDetachedByEdgeClamp || (dragVirtualNx in -0.02f..1.02f && dragVirtualNy in -0.02f..1.02f)) {
                                dragDetachedByEdgeClamp = false
                                dragVirtualNx = nx
                                dragVirtualNy = ny
                            } else {
                                shouldSend = false
                            }
                        } else if (dragDetachedByEdgeClamp) {
                            shouldSend = false
                        } else {
                            dragVirtualNx = nx
                            dragVirtualNy = ny
                        }
                    }
                }
                if (shouldSend) {
                    enqueueKdi(Desk2XRProtocol.CMD_MOUSE_MOVE, 0, sendNx, sendNy)
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                if (holdRightClickConsumed) {
                    cancelPendingBareHandMouseHold()
                    holdRightClickConsumed = false
                    twoFingerRightArmed = false
                    activeTouchBtn = 1
                    return@setOnTouchListener true
                }
                if (pendingBareHandMouseTap) {
                    val sx = pendingTapStabNx
                    val sy = pendingTapStabNy
                    cancelPendingBareHandMouseHold()
                    twoFingerRightArmed = false
                    if (action == MotionEvent.ACTION_UP) {
                        val btn = activeTouchBtn
                        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_DOWN, btn, sx, sy)
                        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_UP, btn, sx, sy)
                        StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
                        if (!hwMouse && btn == 1.toShort() && shouldAutoSummonNativeSoftKb()) {
                            schedulePinchEditableFocusCheck()
                        }
                    }
                    activeTouchBtn = 1
                    return@setOnTouchListener true
                }
                var upNx = nx
                var upNy = ny
                if (allowCrossMonitor) {
                    synchronized(crossDragLock) {
                        if (dragDetachedByEdgeClamp && !cpmExtrapolatesOutOfBounds) {
                            upNx = dragVirtualNx
                            upNy = dragVirtualNy
                        }
                        isCrossMonitorMouseDrag = false
                        dragDetachedByEdgeClamp = false
                    }
                    StreamWindowRegistry.clearActiveMouseDragStream(this)
                }
                val btn = activeTouchBtn
                val wasTwoFingerRc = twoFingerRightArmed
                enqueueKdi(Desk2XRProtocol.CMD_MOUSE_UP, btn, upNx, upNy)
                mouseDownSentBtn = 0
                if (twoFingerRightArmed) {
                    twoFingerRightArmed = false
                    val rcNx = upNx.coerceIn(-8f, 9f)
                    val rcNy = upNy.coerceIn(-8f, 9f)
                    enqueueKdi(Desk2XRProtocol.CMD_MOUSE_DOWN, 2, rcNx, rcNy)
                    enqueueKdi(Desk2XRProtocol.CMD_MOUSE_UP, 2, rcNx, rcNy)
                }
                activeTouchBtn = 1
                StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
                if (action == MotionEvent.ACTION_UP && !hwMouse && !wasTwoFingerRc && btn == 1.toShort() && shouldAutoSummonNativeSoftKb()) {
                    schedulePinchEditableFocusCheck()
                }
            }
        }
        true
    }

    targetView.setOnGenericMotionListener { v, ev ->
        if (!touchInputEnabled || isSettingsOverlayVisible()) return@setOnGenericMotionListener false
        val w = v.width.coerceAtLeast(1).toFloat()
        val h = v.height.coerceAtLeast(1).toFloat()
        val customMapper = customViewToNormMapper
        val mappedCustom = if (customMapper != null) customMapper.invoke(ev.x, ev.y, v.width, v.height) else null
        val rawHoverX = ev.x / w
        val rawHoverY = ev.y / h
        val hoverInBounds = if (customMapper != null) {
            mappedCustom != null
        } else {
            rawHoverX in -0.002f..1.002f && rawHoverY in -0.002f..1.002f
        }
        val nx = mappedCustom?.first ?: rawHoverX.coerceIn(0f, 1f)
        val ny = mappedCustom?.second ?: rawHoverY.coerceIn(0f, 1f)
        when (ev.actionMasked) {
            MotionEvent.ACTION_HOVER_MOVE, MotionEvent.ACTION_HOVER_ENTER -> {
                if (!hoverInBounds) {
                    if (isHandRayHovering) {
                        isHandRayHovering = false
                        if (isFullSpacePanel) {
                            FullSpaceSessionController.notifyStreamPanelHandHoverExited(this)
                        }
                    }
                    videoView.pointerIcon = null
                    if (isRootFrameInitialized()) {
                        rootFrame.pointerIcon = null
                    }
                    return@setOnGenericMotionListener false
                }
                val hwMouse = isHardwareMouseEvent(ev)
                refreshSurfacePointerIcon(ev)
                if (hwMouse && !PcKeyboardBridge.isExternalEditorActiveNow() &&
                    !PcKeyboardBridge.vrKeyboardFocused &&
                    (!isCrossStreamSelected || !isEffectiveWindowFocused)) {
                    markThisStreamInteracted(switchLauncherTab = false)
                }
                if (!hwMouse) {
                    isHandRayHovering = true
                    lastHandHoverUptimeMs = ev.eventTime
                    if (isFullSpacePanel) {
                        FullSpaceSessionController.notifyStreamPanelHandHovered(this)
                    }
                    pinchHoverStabilizer.recordHoverSample(ev.eventTime, nx, ny)
                } else if (isHandRayHovering) {
                    isHandRayHovering = false
                    if (isFullSpacePanel) {
                        FullSpaceSessionController.notifyStreamPanelHandHoverExited(this)
                    }
                }
                if (!preferTouchMode || hwMouse) {
                    enqueueKdi(Desk2XRProtocol.CMD_MOUSE_MOVE, 0, nx, ny)
                    return@setOnGenericMotionListener true
                }
                false
            }
            MotionEvent.ACTION_SCROLL -> {
                val vScroll = ev.getAxisValue(MotionEvent.AXIS_VSCROLL)
                val hScroll = ev.getAxisValue(MotionEvent.AXIS_HSCROLL)
                if (vScroll != 0f || hScroll != 0f) {
                    StreamWindowRegistry.notifyHostStreamFocused(hostKeyForRegistry())
                    if (isFullSpacePanel) {
                        FullSpaceSessionController.notifyStreamPanelExplicitInteraction(streamUriStr)
                    }
                    if (!isCrossStreamSelected || !isEffectiveWindowFocused || srcType == "window") {
                        markThisStreamInteracted(switchLauncherTab = false)
                    }
                }
                val wheelPct = PcKeyboardBridge.getWheelSpeedPct(hostActivity)
                if (vScroll != 0f) {
                    val delta = normalizeAndroidScrollAxis(vScroll, wheelPct)
                    if (delta.toInt() != 0) {
                        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_WHEEL, delta, nx, ny)
                    }
                }
                if (hScroll != 0f) {
                    val delta = normalizeAndroidScrollAxis(hScroll, wheelPct)
                    if (delta.toInt() != 0) {
                        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_HWHEEL, delta, nx, ny)
                    }
                }
                true
            }
            MotionEvent.ACTION_HOVER_EXIT -> {
                isHandRayHovering = false
                if (isFullSpacePanel) {
                    FullSpaceSessionController.notifyStreamPanelHandHoverExited(this)
                }
                videoView.pointerIcon = null
                if (isRootFrameInitialized()) {
                    rootFrame.pointerIcon = null
                }
                false
            }
            else -> false
        }
    }
}

internal fun StreamPanelSession.normalizeAndroidScrollAxis(rawAxis: Float, wheelPct: Int): Short {
    if (rawAxis == 0f || !rawAxis.isFinite()) return 0
    val a = kotlin.math.abs(rawAxis)
    val deAccel = if (a <= 1f) a else (1f + kotlin.math.ln(a) * 0.35f)
    val baseDelta = 72f * (wheelPct.coerceIn(25, 200) / 100f)
    val scaled = kotlin.math.sign(rawAxis) * deAccel * baseDelta
    val rounded = kotlin.math.round(scaled).toInt()
    val nonZero = if (rounded == 0) (if (rawAxis > 0f) 1 else -1) else rounded
    return nonZero.coerceIn(-3600, 3600).toShort()
}

internal fun StreamPanelSession.hasDirectLocalPhysicalMouseCached(): Boolean {
    val now = SystemClock.uptimeMillis()
    if (now - lastDirectPhysMouseCheckMs < 1000L) {
        return cachedHasDirectPhysMouse
    }
    lastDirectPhysMouseCheckMs = now
    var found = false
    for (id in InputDevice.getDeviceIds()) {
        if (id <= 0) continue
        val d = InputDevice.getDevice(id) ?: continue
        if (d.isVirtual) continue
        if ((d.vendorId == 6353 && d.productId == 20479) ||
            d.name.contains("Desk2XR Spatial Mouse", ignoreCase = true)
        ) {
            continue
        }
        val hasMouse = d.supportsSource(InputDevice.SOURCE_MOUSE) ||
            (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && d.supportsSource(InputDevice.SOURCE_MOUSE_RELATIVE))
        val hasTouch = d.supportsSource(InputDevice.SOURCE_TOUCHPAD) ||
            d.supportsSource(InputDevice.SOURCE_TOUCHSCREEN)
        if (hasMouse && !hasTouch) {
            found = true
            break
        }
    }
    cachedHasDirectPhysMouse = found
    return found
}

internal fun StreamPanelSession.syncLocalPointerCaptureState() {
    val sv = surfaceView ?: return
    if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
    val kbBridgeOwnsMouse = PcKeyboardBridge.isRunning && PcKeyboardBridge.mouseActive && !PcKeyboardBridge.clipboardOnly
    val wantCapture = !stopFlag.get() && !isFinishing && !isDestroyed &&
        surfaceReady && isHostCursorLocked && isEffectiveWindowFocused &&
        touchInputEnabled && !isSettingsOverlayVisible() &&
        !kbBridgeOwnsMouse && hasDirectLocalPhysicalMouseCached()
    if (wantCapture && !isLocalPointerCaptured) {
        cancelCrossMonitorMouseDrag()
        isLocalPointerCaptured = true
        localCapturedBtnMask = 0
        localCapturedFracX = 0f
        localCapturedFracY = 0f
        localCapturedWheelAccumV = 0f
        localCapturedWheelAccumH = 0f
        try {
            if (!sv.isFocused) {
                sv.requestFocus()
            }
            sv.requestPointerCapture()
        } catch (_: Throwable) {
            isLocalPointerCaptured = false
        }
    } else if (!wantCapture && isLocalPointerCaptured) {
        isLocalPointerCaptured = false
        localCapturedFracX = 0f
        localCapturedFracY = 0f
        localCapturedWheelAccumV = 0f
        localCapturedWheelAccumH = 0f
        try {
            sv.releasePointerCapture()
        } catch (_: Throwable) {
        }
        if (localCapturedBtnMask != 0) {
            localCapturedBtnMask = 0
            handleForwardedRemoteRelativeMouse(0, true, 0, 0, 0, 0)
        }
    }
}

internal fun StreamPanelSession.attachCapturedPointerListener(targetView: View) {
    if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
    targetView.setOnCapturedPointerListener { _, ev ->
        if (!touchInputEnabled || isSettingsOverlayVisible() || stopFlag.get() || isFinishing || isDestroyed) {
            return@setOnCapturedPointerListener false
        }
        val bs = ev.buttonState
        var btnMask = 0
        if ((bs and MotionEvent.BUTTON_PRIMARY) != 0) btnMask = btnMask or 0x01
        if ((bs and MotionEvent.BUTTON_SECONDARY) != 0) btnMask = btnMask or 0x02
        if ((bs and MotionEvent.BUTTON_TERTIARY) != 0) btnMask = btnMask or 0x04
        if ((bs and MotionEvent.BUTTON_BACK) != 0) btnMask = btnMask or 0x08
        if ((bs and MotionEvent.BUTTON_FORWARD) != 0) btnMask = btnMask or 0x10

        var dx = 0
        var dy = 0
        var wSteps = 0
        var hwSteps = 0
        when (ev.actionMasked) {
            MotionEvent.ACTION_SCROLL -> {
                localCapturedWheelAccumV += ev.getAxisValue(MotionEvent.AXIS_VSCROLL)
                localCapturedWheelAccumH += ev.getAxisValue(MotionEvent.AXIS_HSCROLL)
                val sv = localCapturedWheelAccumV.toInt()
                val sh = localCapturedWheelAccumH.toInt()
                if (sv != 0) {
                    localCapturedWheelAccumV -= sv.toFloat()
                    wSteps = sv.coerceIn(-64, 64)
                }
                if (sh != 0) {
                    localCapturedWheelAccumH -= sh.toFloat()
                    hwSteps = sh.coerceIn(-64, 64)
                }
            }
            else -> {
                val rx = ev.x
                val ry = ev.y
                if (rx.isFinite()) localCapturedFracX += rx
                if (ry.isFinite()) localCapturedFracY += ry
                dx = localCapturedFracX.toInt()
                dy = localCapturedFracY.toInt()
                if (dx != 0) localCapturedFracX -= dx.toFloat()
                if (dy != 0) localCapturedFracY -= dy.toFloat()
            }
        }
        val btnChanged = btnMask != localCapturedBtnMask
        localCapturedBtnMask = btnMask
        if (btnChanged || dx != 0 || dy != 0 || wSteps != 0 || hwSteps != 0) {
            handleForwardedRemoteRelativeMouse(btnMask, true, dx, dy, wSteps, hwSteps)
        }
        true
    }
}

internal fun StreamPanelSession.handleForwardedRemoteRelativeMouse(
    btnMask: Int,
    hasBtnMask: Boolean,
    dx: Int,
    dy: Int,
    wheelSteps: Int,
    hwheelSteps: Int,
) {
    if (stopFlag.get()) return
    val isPureRelease = hasBtnMask && (btnMask and Desk2XRProtocol.REL_MOUSE_BTN_MASK) == 0 &&
        dx == 0 && dy == 0 && wheelSteps == 0 && hwheelSteps == 0
    if (!isPureRelease && (!isHostCursorLocked || !touchInputEnabled || isSettingsOverlayVisible() || isFinishing || isDestroyed)) {
        return
    }
    val cleanMask = btnMask and Desk2XRProtocol.REL_MOUSE_BTN_MASK
    if (wheelSteps != 0 && hwheelSteps != 0) {
        val p1 = Desk2XRProtocol.packRelativeMouseParam(cleanMask, hasBtnMask, wheelSteps, false)
        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_REL, p1, dx.toFloat(), dy.toFloat())
        val p2 = Desk2XRProtocol.packRelativeMouseParam(cleanMask, hasBtnMask, hwheelSteps, true)
        enqueueKdi(Desk2XRProtocol.CMD_MOUSE_REL, p2, 0f, 0f)
        return
    }
    val useHWheel = hwheelSteps != 0
    val wVal = if (useHWheel) hwheelSteps else wheelSteps
    val packed = Desk2XRProtocol.packRelativeMouseParam(cleanMask, hasBtnMask, wVal, useHWheel)
    enqueueKdi(Desk2XRProtocol.CMD_MOUSE_REL, packed, dx.toFloat(), dy.toFloat())
}

internal fun StreamPanelSession.hasExternalMouseDeviceCached(): Boolean {
    if (PcKeyboardBridge.isRunning && PcKeyboardBridge.mouseActive && !PcKeyboardBridge.clipboardOnly) {
        return true
    }
    val now = SystemClock.uptimeMillis()
    if (now - lastExtMouseCheckMs < 1000L) {
        return cachedHasExternalMouse
    }
    lastExtMouseCheckMs = now
    var found = false
    for (id in InputDevice.getDeviceIds()) {
        if (id <= 0) continue
        val d = InputDevice.getDevice(id) ?: continue
        val hasMouse = d.supportsSource(InputDevice.SOURCE_MOUSE)
        val hasTouch = d.supportsSource(InputDevice.SOURCE_TOUCHPAD) ||
            d.supportsSource(InputDevice.SOURCE_TOUCHSCREEN)
        if (hasMouse && !hasTouch) {
            found = true
            break
        }
    }
    cachedHasExternalMouse = found
    return found
}

internal fun StreamPanelSession.isHardwareMouseEvent(ev: MotionEvent): Boolean {
    if (ev.isFromSource(InputDevice.SOURCE_TOUCHSCREEN) || ev.isFromSource(InputDevice.SOURCE_TOUCHPAD)) {
        return false
    }
    if (ev.pointerCount > 0 && ev.getToolType(0) == MotionEvent.TOOL_TYPE_STYLUS) {
        return false
    }
    if (ev.deviceId > 0) {
        val dev = InputDevice.getDevice(ev.deviceId) ?: return false
        if (dev.supportsSource(InputDevice.SOURCE_TOUCHSCREEN) ||
            dev.supportsSource(InputDevice.SOURCE_TOUCHPAD)) {
            return false
        }
    } else {
        if (!hasExternalMouseDeviceCached()) return false
    }
    if (ev.pointerCount > 0 && ev.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE) return true
    if (ev.isFromSource(InputDevice.SOURCE_MOUSE)) return true
    return (ev.buttonState and (MotionEvent.BUTTON_SECONDARY or MotionEvent.BUTTON_TERTIARY)) != 0
}

internal fun StreamPanelSession.allocTouchSlot(pointerId: Int): Int {
    for (i in touchSlotOwner.indices) {
        if (touchSlotOwner[i] == pointerId) return i
    }
    for (i in touchSlotOwner.indices) {
        if (touchSlotOwner[i] == -1) {
            touchSlotOwner[i] = pointerId
            return i
        }
    }
    return -1
}

internal fun StreamPanelSession.findTouchSlot(pointerId: Int): Int {
    for (i in touchSlotOwner.indices) {
        if (touchSlotOwner[i] == pointerId) return i
    }
    return -1
}

internal fun StreamPanelSession.freeTouchSlot(pointerId: Int): Int {
    for (i in touchSlotOwner.indices) {
        if (touchSlotOwner[i] == pointerId) {
            touchSlotOwner[i] = -1
            return i
        }
    }
    return -1
}

internal fun StreamPanelSession.clearTouchSlots() {
    for (i in touchSlotOwner.indices) {
        touchSlotOwner[i] = -1
    }
}

internal fun StreamPanelSession.resetImeSentinel(s: Editable) {
    isResettingIme = true
    s.replace(0, s.length, " ")
    imeCatcher.setSelection(1)
    isResettingIme = false
}

private var forwardedRawModMask: Int = 0

internal fun StreamPanelSession.triggerRemoteLockFromControl() {
    val hk = hostKeyForRegistry()
    val targetName = hostName.ifEmpty { hostIp }
    val ip = hostIp
    val port = hostPort
    val tok = token
    val useV2Deck = isHostProtoV2
    StreamWindowRegistry.notifyHostStreamFocused(hk)
    releaseLocalWindowHeldInputs(cancelTouchAndMouse = false)
    if (useV2Deck) {
        triggerDeckAction(Desk2XRProtocol.ACT_LOCK_PC)
    }
    if (ip.isNotEmpty() && tok.isNotEmpty()) {
        Thread {
            val res = Desk2XRProtocol.lockHostWorkstation(ip, port, tok)
            if (res == Desk2XRProtocol.LockPcResult.OK) {
                StreamWindowRegistry.notifyHostSecureDesktopState(
                    context = applicationContext,
                    hostKey = hk,
                    hostId = hostId,
                    hostName = targetName,
                    hostIp = ip,
                    hostPort = port,
                    token = tok,
                    isUsbWired = currentIsUsb,
                    codec = reqCodec,
                    bitrateMbps = (reqBitrate / 1_000_000).coerceIn(10, 80),
                    secureActive = true,
                    primaryW = if (srcType == "monitor" && initSrcW > 0) initSrcW else 1920,
                    primaryH = if (srcType == "monitor" && initSrcH > 0) initSrcH else 1080,
                    fromLivePush = true,
                )
            }
            mainHandler.post {
                val s = AppI18n.s(hostActivity)
                val msg = when (res) {
                    Desk2XRProtocol.LockPcResult.OK -> AppI18n.fmt(s.pcLockedToastFmt, targetName)
                    Desk2XRProtocol.LockPcResult.UNSUPPORTED_HOST ->
                        if (useV2Deck) AppI18n.fmt(s.pcLockedToastFmt, targetName) else s.pcLockNeedHostUpdateToast
                    Desk2XRProtocol.LockPcResult.FAILED -> AppI18n.fmt(s.pcLockFailedToastFmt, targetName)
                }
                Toast.makeText(hostActivity, msg, Toast.LENGTH_SHORT).show()
            }
        }.start()
    }
}

internal fun StreamPanelSession.releaseLocalWindowHeldInputs(cancelTouchAndMouse: Boolean) {
    forwardedRawModMask = 0
    if (cancelTouchAndMouse) {
        cancelPendingBareHandMouseHold()
        holdRightClickConsumed = false
    }
    if (localCapturedBtnMask != 0) {
        localCapturedBtnMask = 0
        localCapturedFracX = 0f
        localCapturedFracY = 0f
        localCapturedWheelAccumV = 0f
        localCapturedWheelAccumH = 0f
        handleForwardedRemoteRelativeMouse(0, true, 0, 0, 0, 0)
    }
    if (heldDispatchKeys.isNotEmpty()) {
        val snapshot = ArrayList(heldDispatchKeys.values)
        heldDispatchKeys.clear()
        for (hk in snapshot) {
            sendVkEvent(hk.vk, false, hk.isExt)
        }
    }
    if (cancelTouchAndMouse) {
        val hadTouch = touchSlotOwner.any { it != -1 }
        clearTouchSlots()
        if (hadTouch) {
            enqueueKdi(Desk2XRProtocol.CMD_TOUCH_CANCEL, (-1).toShort(), 0f, 0f)
        }
        val heldBtn = mouseDownSentBtn
        if (heldBtn != 0.toShort() && !isCrossMonitorMouseDrag) {
            mouseDownSentBtn = 0
            enqueueKdi(
                Desk2XRProtocol.CMD_MOUSE_UP,
                heldBtn,
                pinchHoverStabilizer.anchorNx.coerceIn(0f, 1f),
                pinchHoverStabilizer.anchorNy.coerceIn(0f, 1f)
            )
        }
    }
    if (remappedWinTabActive) {
        remappedWinTabActive = false
        triggerDeckAction(Desk2XRProtocol.ACT_ALT_TAB_DONE)
    }
    if (remappedWinKeyHeld) {
        remappedWinKeyHeld = false
        heldDispatchKeys.remove(0x5B or 0x100)
        sendVkEvent(0x5B, false, true)
    }
}

internal fun StreamPanelSession.sendVkEvent(vk: Int, isDown: Boolean, isExtended: Boolean, scanCode: Int = 0) {
    val packed = (vk and 0xFF) or (if (isDown) 0x0100 else 0) or (if (isExtended) 0x0200 else 0)
    val scFloat = if (scanCode in 1..255) scanCode.toFloat() else 0f
    enqueueKdi(Desk2XRProtocol.CMD_KEY_EVENT, packed.toShort(), scFloat, 0f)
}

internal fun StreamPanelSession.handleForwardedPcRawKey(
    vk: Int,
    scanCode: Int,
    isDown: Boolean,
    isExt: Boolean,
    bypassFocusGuard: Boolean = false,
) {
    if (isDown && !bypassFocusGuard && (!touchInputEnabled || isSettingsOverlayVisible())) return
    val normVk = when (vk) {
        0x10 -> 0xA0
        0x11 -> 0xA2
        0x12 -> 0xA4
        else -> vk
    }
    val rawBit = when (normVk) {
        0xA0, 0xA1 -> 0x01
        0xA2, 0xA3 -> 0x02
        0xA4, 0xA5 -> 0x04
        else -> 0
    }
    if (rawBit != 0) {
        forwardedRawModMask = if (isDown) {
            forwardedRawModMask or rawBit
        } else {
            forwardedRawModMask and rawBit.inv()
        }
    }
    if (isDown && normVk == 0x4C && forwardedRawModMask == 0x07) {
        triggerRemoteLockFromControl()
        return
    }
    if (normVk !in 1..254 && scanCode !in 1..255) return
    val normExt = isExt && scanCode != 0x2A && scanCode != 0x36 &&
        normVk != 0xA0 && normVk != 0xA1 && normVk != 0x10
    val isJisToggle = normVk == 0x15 || normVk == 0x16 || normVk == 0x19 || normVk == 0x1A ||
        normVk in 0xF0..0xF6 || scanCode == 0x29 || scanCode == 0x3A || scanCode == 0x70
    if (!isJisToggle) {
        val now = SystemClock.uptimeMillis()
        val deferUntil: Long = synchronized(rawKeyPacerLock) {
            if (now < minGlobalRawKeyUptimeMs) minGlobalRawKeyUptimeMs else 0L
        }
        if (deferUntil > 0L) {
            rawKeyPacerHandler.postAtTime(
                Runnable {
                    if (!stopFlag.get() && !isFinishing && !isDestroyed) {
                        sendVkEvent(normVk, isDown, normExt, scanCode)
                    }
                },
                this,
                deferUntil
            )
        } else if (!stopFlag.get() && !isFinishing && !isDestroyed) {
            sendVkEvent(normVk, isDown, normExt, scanCode)
        }
        return
    }
    val slot = if (scanCode in 1..255) {
        scanCode + (if (normExt) 256 else 0)
    } else {
        normVk and 0xFF
    }
    val now = SystemClock.uptimeMillis()
    val targetAt: Long
    synchronized(rawKeyPacerLock) {
        val prevSlotAt = lastSlotScheduledUptimeMs[slot]
        val minForSlot = if (prevSlotAt > 0L) prevSlotAt + 24L else now
        targetAt = maxOf(now, minForSlot, minGlobalRawKeyUptimeMs)
        lastSlotScheduledUptimeMs[slot] = targetAt
        minGlobalRawKeyUptimeMs = targetAt
    }
    rawKeyPacerHandler.postAtTime(
        Runnable {
            if (!stopFlag.get() && !isFinishing && !isDestroyed) {
                sendVkEvent(normVk, isDown, normExt, scanCode)
            }
        },
        this,
        targetAt
    )
}

internal fun StreamPanelSession.pulseAndroidFallbackImeKey(vk: Int, scanCode: Int) {
    val now = SystemClock.uptimeMillis()
    if (now - lastAndroidFallbackImeTapMs >= 150L) {
        lastAndroidFallbackImeTapMs = now
        sendVkEvent(vk, true, false, scanCode)
        mainHandler.postDelayed({
            sendVkEvent(vk, false, false, scanCode)
        }, 24L)
    }
}

internal fun StreamPanelSession.dispatchKeyEvent(event: KeyEvent): Boolean {
    if (isSettingsOverlayVisible()) {
        if (event.keyCode == KeyEvent.KEYCODE_BACK) {
            if (event.action == KeyEvent.ACTION_UP) {
                if (settingsPageCtrl?.handleBackPressed() != true) {
                    hideSettingsOverlay()
                }
            }
            return true
        }
        return false
    }
    if (touchInputEnabled && GamepadRouter.handleKeyEvent(hostActivity, event)) {
        return true
    }
    if (FullSpaceVrSurfaceController.isVrFocused()) {
        val vrVk = FullSpaceVrSurfaceController.androidKeyCodeToWinVk(event.keyCode)
        if (vrVk != 0 && (event.action == KeyEvent.ACTION_DOWN || event.action == KeyEvent.ACTION_UP)) {
            if ((event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) || event.action == KeyEvent.ACTION_UP) {
                FullSpaceVrSurfaceController.sendVrKeyEvent(vrVk, event.action == KeyEvent.ACTION_DOWN)
            }
            return true
        }
    }
    if (touchInputEnabled && event.keyCode != KeyEvent.KEYCODE_BACK && event.keyCode != KeyEvent.KEYCODE_VOLUME_UP && event.keyCode != KeyEvent.KEYCODE_VOLUME_DOWN) {
        val dev = event.device
        val isDesk2XrSpatialKb = dev != null && dev.name.contains("Desk2XR Spatial Keyboard", ignoreCase = true)
        if (isDesk2XrSpatialKb) {
            if (softKbPinnedOpen) {
                dismissSoftKeyboardFromControl(markUserDismissed = false)
            }
            markThisStreamInteracted(switchLauncherTab = false)
            return true
        }
        val isPhysicalKeyboard = event.deviceId > 0 && dev != null && !dev.isVirtual &&
            dev.keyboardType == InputDevice.KEYBOARD_TYPE_ALPHABETIC
        if (isPhysicalKeyboard) {
            if (softKbPinnedOpen) {
                dismissSoftKeyboardFromControl(markUserDismissed = false)
            } else if (!softKbRequested && isImeCatcherInitialized() && imeCatcher.hasFocus()) {
                imeCatcher.clearFocus()
                videoView.requestFocus()
            }
        }
        val isDown = event.action == KeyEvent.ACTION_DOWN
        val isUp = event.action == KeyEvent.ACTION_UP
        if (isDown || isUp) {
            if (!BtKeyboardGrabBridge.isGrabbingActive) {
                val winRemapMode = MonitorControlPrefs.getBtKbWinRemapMode(hostActivity)
                val isRemappedWinKey = (winRemapMode == MonitorControlPrefs.BT_WIN_REMAP_RIGHT_CTRL && event.keyCode == KeyEvent.KEYCODE_CTRL_RIGHT) ||
                    (winRemapMode == MonitorControlPrefs.BT_WIN_REMAP_CAPS_LOCK && event.keyCode == KeyEvent.KEYCODE_CAPS_LOCK)
                if (isRemappedWinKey) {
                    if (isDown) {
                        if (event.repeatCount == 0) {
                            remappedWinKeyHeld = true
                            StreamWindowRegistry.markShellFlyoutTriggerInteraction()
                            heldDispatchKeys[0x5B or 0x100] = HeldDispatchKey(0x5B, true)
                            sendVkEvent(0x5B, true, true)
                        }
                    } else {
                        remappedWinKeyHeld = false
                        heldDispatchKeys.remove(0x5B or 0x100)
                        sendVkEvent(0x5B, false, true)
                        if (remappedWinTabActive) {
                            remappedWinTabActive = false
                            triggerDeckAction(Desk2XRProtocol.ACT_ALT_TAB_DONE)
                        }
                    }
                    return true
                }
                if (MonitorControlPrefs.isBtKbAltTabFallbackEnabled(hostActivity)) {
                    val isCtrlAltTab = event.keyCode == KeyEvent.KEYCODE_TAB && event.isCtrlPressed && event.isAltPressed && !event.isMetaPressed
                    val isRemappedWinTab = event.keyCode == KeyEvent.KEYCODE_TAB && remappedWinKeyHeld
                    if (isCtrlAltTab || isRemappedWinTab) {
                        if (isDown && event.repeatCount == 0) {
                            remappedWinTabActive = true
                            triggerDeckAction(Desk2XRProtocol.ACT_ALT_TAB_STEP)
                        }
                        return true
                    }
                    if (remappedWinTabActive && isUp &&
                        (event.keyCode == KeyEvent.KEYCODE_ALT_LEFT || event.keyCode == KeyEvent.KEYCODE_ALT_RIGHT ||
                            event.keyCode == KeyEvent.KEYCODE_CTRL_LEFT || event.keyCode == KeyEvent.KEYCODE_CTRL_RIGHT)
                    ) {
                        remappedWinTabActive = false
                        triggerDeckAction(Desk2XRProtocol.ACT_ALT_TAB_DONE)
                    }
                }
            }
            if (isDown && event.repeatCount == 0 &&
                (event.keyCode == KeyEvent.KEYCODE_META_LEFT || event.keyCode == KeyEvent.KEYCODE_META_RIGHT)
            ) {
                StreamWindowRegistry.markShellFlyoutTriggerInteraction()
            }
            if (isDown && event.repeatCount == 0 && srcType == "shell" &&
                (event.keyCode == KeyEvent.KEYCODE_ENTER ||
                    event.keyCode == KeyEvent.KEYCODE_NUMPAD_ENTER ||
                    event.keyCode == KeyEvent.KEYCODE_SPACE)
            ) {
                StreamWindowRegistry.notifyShellUserLaunchInteraction(hostKeyForRegistry())
            }
            if (isDown && event.repeatCount == 0 && event.keyCode == KeyEvent.KEYCODE_K &&
                event.isCtrlPressed && event.isAltPressed && event.isShiftPressed && !event.isMetaPressed
            ) {
                openSoftKeyboardFromControl()
                return true
            }
            if (isDown && event.repeatCount == 0 && event.keyCode == KeyEvent.KEYCODE_L) {
                val winOnly = event.isMetaPressed && !event.isCtrlPressed && !event.isAltPressed && !event.isShiftPressed
                val ctrlAltShift = event.isCtrlPressed && event.isAltPressed && event.isShiftPressed && !event.isMetaPressed
                if (winOnly || ctrlAltShift) {
                    triggerRemoteLockFromControl()
                    return true
                }
            }
            if (AuraVoiceTypingController.isInterceptWinHEnabled(hostActivity)) {
                val deckMods = StreamWindowRegistry.getHostDeckState(hostKeyForRegistry()).latched
                val winDown = event.isMetaPressed || (deckMods and Desk2XRProtocol.MOD_WIN) != 0
                val ctrlShiftVoice = event.isCtrlPressed && event.isShiftPressed && !event.isAltPressed && !event.isMetaPressed
                if (event.keyCode == KeyEvent.KEYCODE_H && (winDown || ctrlShiftVoice)) {
                    if (isDown && event.repeatCount == 0) {
                        StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
                        AuraVoiceTypingController.launch(
                            context = hostActivity,
                            hostIp = hostIp,
                            hostPort = hostPort,
                            hostToken = token,
                            hostKey = hostKeyForRegistry(),
                        )
                    }
                    return true
                }
            }
            when (event.keyCode) {
                KeyEvent.KEYCODE_ZENKAKU_HANKAKU, KeyEvent.KEYCODE_NUMPAD_LEFT_PAREN -> {
                    pulseAndroidFallbackImeKey(0xF3, 0x29)
                    return true
                }
                KeyEvent.KEYCODE_EISU, KeyEvent.KEYCODE_NUMPAD_COMMA -> {
                    pulseAndroidFallbackImeKey(0xF0, 0x3A)
                    return true
                }
                KeyEvent.KEYCODE_KANA, KeyEvent.KEYCODE_KATAKANA_HIRAGANA, KeyEvent.KEYCODE_NUMPAD_RIGHT_PAREN -> {
                    pulseAndroidFallbackImeKey(0xF2, 0x70)
                    return true
                }
            }
            val mapped = AndroidVkKeyMapper.mapAndroidKeyToVk(event.keyCode)
            if (mapped != null) {
                val dSlot = (mapped.first and 0xFF) or (if (mapped.second) 0x100 else 0)
                if (isDown) {
                    heldDispatchKeys[dSlot] = HeldDispatchKey(mapped.first, mapped.second)
                } else if (isUp) {
                    heldDispatchKeys.remove(dSlot)
                }
                sendVkEvent(mapped.first, isDown, mapped.second)
                val vk = mapped.first
                val isModVk = vk == 0x10 || vk == 0x11 || vk == 0x12 || vk == 0x5B || vk == 0x5C ||
                    vk in 0xA0..0xA5
                if (isUp && !isModVk) {
                    StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
                }
                return true
            }
            if (isDown && event.unicodeChar > 0) {
                val ch = event.unicodeChar
                if (ch <= 0xFFFF) {
                    enqueueKdi(Desk2XRProtocol.CMD_UNICODE_CHAR, ch.toShort(), 0f, 0f)
                } else {
                    val chars = Character.toChars(ch)
                    for (c in chars) {
                        enqueueKdi(Desk2XRProtocol.CMD_UNICODE_CHAR, c.code.toShort(), 0f, 0f)
                    }
                }
                StreamWindowRegistry.consumeOneShotForHost(hostKeyForRegistry())
                return true
            }
        }
    }
    return false
}

internal fun StreamPanelSession.dispatchGenericMotionEvent(event: MotionEvent): Boolean {
    if (touchInputEnabled && !isSettingsOverlayVisible() && GamepadRouter.handleGenericMotionEvent(hostActivity, event)) {
        return true
    }
    return false
}

internal fun StreamPanelSession.enqueueKdi(cmd: Short, btn: Short, nx: Float, ny: Float) {
    sendQueue.offer(Desk2XRProtocol.buildKdiPacket(cmd, btn, nx, ny))
}

