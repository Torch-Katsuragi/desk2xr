package com.k_root.desk2xr

import android.content.Context
import android.hardware.input.InputManager
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.os.SystemClock
import android.os.VibrationEffect
import android.os.Vibrator
import android.os.VibratorManager
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.widget.Toast
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.hypot
import kotlin.math.roundToInt

object GamepadRouter {
    private data class SlotState(
        var deviceId: Int = -1,
        var buttonMask: Int = 0,
        var hatMask: Int = 0,
        var dpadKeyMask: Int = 0,
        var ltDigital: Int = 0,
        var rtDigital: Int = 0,
        var ltAxis: Int = 0,
        var rtAxis: Int = 0,
        var lx: Int = 0,
        var ly: Int = 0,
        var rx: Int = 0,
        var ry: Int = 0,
        var active: Boolean = false,
        var lastSendUptimeMs: Long = 0L,
    ) {
        fun combinedButtons(): Int = buttonMask or hatMask or dpadKeyMask
        fun combinedLt(): Int = maxOf(ltAxis, ltDigital)
        fun combinedRt(): Int = maxOf(rtAxis, rtDigital)
        fun isNeutral(): Boolean =
            combinedButtons() == 0 && combinedLt() == 0 && combinedRt() == 0 &&
                lx == 0 && ly == 0 && rx == 0 && ry == 0
    }

    private const val MAX_SLOTS = 4
    private const val DEADZONE = 0.08f
    private const val AXIS_INTERVAL_MS = 4L   // ~250 Hz
    private const val HEARTBEAT_MS = 40L      // keep 200ms host watchdog alive while held

    private val lock = Any()
    private val slots = Array(MAX_SLOTS) { SlotState() }
    private val deviceToSlot = HashMap<Int, Int>()
    private var appContext: Context? = null
    private var listenerRegistered = false
    private var missingBannerShownHostKey: String? = null
    private var lastRumbleKey = -1

    private val mainHandler = Handler(Looper.getMainLooper())
    private val workerThread = HandlerThread("Desk2XRGamepad").apply { start() }
    private val workerHandler = Handler(workerThread.looper)

    private var heartbeatRunning = false
    private val heartbeatRunnable = object : Runnable {
        override fun run() {
            var anyNonNeutral = false
            val target = StreamWindowRegistry.findGamepadTargetWindow()
            synchronized(lock) {
                if (target != null) {
                    val now = SystemClock.uptimeMillis()
                    for (slot in 0 until MAX_SLOTS) {
                        val st = slots[slot]
                        if (st.active && !st.isNeutral()) {
                            anyNonNeutral = true
                            if ((now - st.lastSendUptimeMs) >= HEARTBEAT_MS) {
                                sendSlotLocked(target, slot, st, now)
                            }
                        }
                    }
                }
                if (anyNonNeutral && target != null) {
                    workerHandler.postDelayed(this, HEARTBEAT_MS)
                } else {
                    heartbeatRunning = false
                }
            }
        }
    }

    private val inputDeviceListener = object : InputManager.InputDeviceListener {
        override fun onInputDeviceAdded(deviceId: Int) {}
        override fun onInputDeviceChanged(deviceId: Int) {}
        override fun onInputDeviceRemoved(deviceId: Int) {
            val target = StreamWindowRegistry.findGamepadTargetWindow()
            synchronized(lock) {
                val slot = deviceToSlot.remove(deviceId) ?: return
                val st = slots[slot]
                resetSlotFields(st)
                if (target != null) {
                    val pkt = Desk2XRProtocol.buildGamepadPayload(
                        slot = slot,
                        active = false,
                        buttons = 0,
                        lt = 0,
                        rt = 0,
                        lx = 0,
                        ly = 0,
                        rx = 0,
                        ry = 0,
                    )
                    target.enqueueGamepadSnapshot(slot, pkt)
                }
            }
        }
    }

    fun handleKeyEvent(context: Context, event: KeyEvent): Boolean {
        if (event.keyCode == KeyEvent.KEYCODE_VOLUME_UP ||
            event.keyCode == KeyEvent.KEYCODE_VOLUME_DOWN ||
            event.keyCode == KeyEvent.KEYCODE_VOLUME_MUTE ||
            event.keyCode == KeyEvent.KEYCODE_HOME ||
            event.keyCode == KeyEvent.KEYCODE_APP_SWITCH
        ) {
            return false
        }
        val isGpBtn = isGamepadKeyCode(event.keyCode)
        val dev = event.device
        if (!isGpBtn && !isGamepadDevice(dev, event.source)) {
            return false
        }
        // Only treat DPAD/BACK as gamepad when the originating device is an actual gamepad/joystick
        if (dev != null && dev.keyboardType == InputDevice.KEYBOARD_TYPE_ALPHABETIC && !isGpBtn) {
            return false
        }

        val target = StreamWindowRegistry.findGamepadTargetWindow() ?: return false
        ensureDeviceListener(context)

        val action = event.action
        if (action != KeyEvent.ACTION_DOWN && action != KeyEvent.ACTION_UP) {
            // Consume repeat/multiple events from gamepad buttons so system doesn't synthesize BACK
            return true
        }
        val isDown = (action == KeyEvent.ACTION_DOWN)

        synchronized(lock) {
            val slot = allocateSlotLocked(event.deviceId)
            val st = slots[slot]
            st.active = true

            var changed = true
            when (event.keyCode) {
                KeyEvent.KEYCODE_BUTTON_L2 -> {
                    val nv = if (isDown) 255 else 0
                    changed = (st.ltDigital != nv)
                    st.ltDigital = nv
                }
                KeyEvent.KEYCODE_BUTTON_R2 -> {
                    val nv = if (isDown) 255 else 0
                    changed = (st.rtDigital != nv)
                    st.rtDigital = nv
                }
                KeyEvent.KEYCODE_DPAD_UP -> changed = updateMaskLocked(st, true, Desk2XRProtocol.XUSB_DPAD_UP, isDown)
                KeyEvent.KEYCODE_DPAD_DOWN -> changed = updateMaskLocked(st, true, Desk2XRProtocol.XUSB_DPAD_DOWN, isDown)
                KeyEvent.KEYCODE_DPAD_LEFT -> changed = updateMaskLocked(st, true, Desk2XRProtocol.XUSB_DPAD_LEFT, isDown)
                KeyEvent.KEYCODE_DPAD_RIGHT -> changed = updateMaskLocked(st, true, Desk2XRProtocol.XUSB_DPAD_RIGHT, isDown)
                else -> {
                    val bit = mapGamepadButtonMask(event.keyCode)
                    if (bit != 0) {
                        changed = updateMaskLocked(st, false, bit, isDown)
                    } else {
                        changed = false
                    }
                }
            }

            if (changed) {
                sendSlotLocked(target, slot, st, SystemClock.uptimeMillis())
                ensureHeartbeatLocked()
            }
        }
        return true
    }

    fun handleGenericMotionEvent(context: Context, event: MotionEvent): Boolean {
        if (!isGamepadSource(event.source)) return false
        val dev = event.device
        if (dev != null && dev.keyboardType == InputDevice.KEYBOARD_TYPE_ALPHABETIC) return false
        val target = StreamWindowRegistry.findGamepadTargetWindow() ?: return false
        ensureDeviceListener(context)

        val (lx, ly) = normalizeStick(
            event.getAxisValue(MotionEvent.AXIS_X),
            -event.getAxisValue(MotionEvent.AXIS_Y)
        )
        val rawRx = event.getAxisValue(MotionEvent.AXIS_Z)
        val rawRy = -event.getAxisValue(MotionEvent.AXIS_RZ)
        val (rx, ry) = normalizeStick(rawRx, rawRy)

        val ltRaw = maxOf(
            event.getAxisValue(MotionEvent.AXIS_LTRIGGER),
            event.getAxisValue(MotionEvent.AXIS_BRAKE)
        ).coerceIn(0f, 1f)
        val rtRaw = maxOf(
            event.getAxisValue(MotionEvent.AXIS_RTRIGGER),
            event.getAxisValue(MotionEvent.AXIS_GAS)
        ).coerceIn(0f, 1f)
        val lt = (ltRaw * 255f).roundToInt().coerceIn(0, 255)
        val rt = (rtRaw * 255f).roundToInt().coerceIn(0, 255)

        val hatX = event.getAxisValue(MotionEvent.AXIS_HAT_X)
        val hatY = event.getAxisValue(MotionEvent.AXIS_HAT_Y)
        var hMask = 0
        if (hatX <= -0.5f) hMask = hMask or Desk2XRProtocol.XUSB_DPAD_LEFT
        else if (hatX >= 0.5f) hMask = hMask or Desk2XRProtocol.XUSB_DPAD_RIGHT
        if (hatY <= -0.5f) hMask = hMask or Desk2XRProtocol.XUSB_DPAD_UP
        else if (hatY >= 0.5f) hMask = hMask or Desk2XRProtocol.XUSB_DPAD_DOWN

        synchronized(lock) {
            val slot = allocateSlotLocked(event.deviceId)
            val st = slots[slot]
            val wasNeutral = st.isNeutral()
            val prevButtons = st.combinedButtons()
            val prevLt = st.combinedLt()
            val prevRt = st.combinedRt()
            val sameAxes = (st.lx == lx && st.ly == ly && st.rx == rx && st.ry == ry)

            st.active = true
            st.hatMask = hMask
            st.ltAxis = lt
            st.rtAxis = rt
            st.lx = lx
            st.ly = ly
            st.rx = rx
            st.ry = ry

            val now = SystemClock.uptimeMillis()
            val becameNeutral = !wasNeutral && st.isNeutral()
            val hatChanged = (st.combinedButtons() != prevButtons)
            val triggerChanged = (st.combinedLt() != prevLt || st.combinedRt() != prevRt)

            if (becameNeutral || hatChanged || (!sameAxes && (now - st.lastSendUptimeMs) >= AXIS_INTERVAL_MS) ||
                (triggerChanged && (now - st.lastSendUptimeMs) >= AXIS_INTERVAL_MS)
            ) {
                sendSlotLocked(target, slot, st, now)
                ensureHeartbeatLocked()
            } else if (!st.isNeutral()) {
                ensureHeartbeatLocked()
            }
        }
        return true
    }

    fun releaseAllToNeutral() {
        val target = StreamWindowRegistry.findGamepadTargetWindow()
        synchronized(lock) {
            for (slot in 0 until MAX_SLOTS) {
                val st = slots[slot]
                if (st.active && !st.isNeutral()) {
                    st.buttonMask = 0
                    st.hatMask = 0
                    st.dpadKeyMask = 0
                    st.ltDigital = 0
                    st.rtDigital = 0
                    st.ltAxis = 0
                    st.rtAxis = 0
                    st.lx = 0
                    st.ly = 0
                    st.rx = 0
                    st.ry = 0
                    if (target != null) {
                        sendSlotLocked(target, slot, st, SystemClock.uptimeMillis())
                    }
                }
            }
            heartbeatRunning = false
            workerHandler.removeCallbacks(heartbeatRunnable)
        }
    }

    fun onHostFeedback(context: Context, hostKey: String, payload: ByteArray) {
        if (payload.size < 8) return
        val bb = ByteBuffer.wrap(payload).order(ByteOrder.LITTLE_ENDIAN)
        val slot = bb.get().toInt() and 0x03
        val status = bb.get().toInt() and 0xFF
        val largeMotor = bb.get().toInt() and 0xFF
        val smallMotor = bb.get().toInt() and 0xFF
        bb.get() // led_number

        if (status == Desk2XRProtocol.GAMEPAD_STATUS_VIGEM_MISSING) {
            val shouldNotify = synchronized(lock) {
                if (missingBannerShownHostKey != hostKey) {
                    missingBannerShownHostKey = hostKey
                    true
                } else {
                    false
                }
            }
            if (shouldNotify) {
                val app = context.applicationContext
                mainHandler.post {
                    val targetAct = StreamWindowRegistry.findGamepadTargetWindow()
                    if (targetAct != null && !targetAct.isFinishing && !targetAct.isDestroyed) {
                        targetAct.promptViGEmInstallDialog()
                    } else {
                        Toast.makeText(app, AppI18n.s(app).gamepadVigemMissingToast, Toast.LENGTH_LONG).show()
                    }
                }
            }
            return
        }

        val devId = synchronized(lock) { slots[slot].deviceId }
        val amp = maxOf(largeMotor, (smallMotor * 3) / 4).coerceIn(0, 255)
        val rumbleKey = (devId shl 8) or amp
        synchronized(lock) {
            if (rumbleKey == lastRumbleKey) return
            lastRumbleKey = rumbleKey
        }
        applyRumble(context.applicationContext, devId, amp)
    }

    private fun applyRumble(context: Context, deviceId: Int, amplitude: Int) {
        try {
            val dev = if (deviceId > 0) InputDevice.getDevice(deviceId) else null
            var vib: Vibrator? = null
            if (dev != null) {
                vib = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                    dev.vibratorManager.defaultVibrator.takeIf { it.hasVibrator() }
                } else {
                    @Suppress("DEPRECATION")
                    dev.vibrator.takeIf { it.hasVibrator() }
                }
            }
            if (vib == null) {
                vib = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                    context.getSystemService(VibratorManager::class.java)?.defaultVibrator
                } else {
                    @Suppress("DEPRECATION")
                    context.getSystemService(Context.VIBRATOR_SERVICE) as? Vibrator
                }
            }
            if (vib == null || !vib.hasVibrator()) return
            if (amplitude <= 0) {
                vib.cancel()
            } else {
                vib.vibrate(VibrationEffect.createOneShot(180L, amplitude.coerceIn(1, 255)))
            }
        } catch (_: Exception) {
        }
    }

    private fun ensureDeviceListener(context: Context) {
        val app = context.applicationContext
        synchronized(lock) {
            appContext = app
            if (!listenerRegistered) {
                try {
                    app.getSystemService(InputManager::class.java)
                        ?.registerInputDeviceListener(inputDeviceListener, mainHandler)
                    listenerRegistered = true
                } catch (_: Exception) {
                }
            }
        }
    }

    private fun allocateSlotLocked(deviceId: Int): Int {
        deviceToSlot[deviceId]?.let { return it }
        for (i in 0 until MAX_SLOTS) {
            if (!slots[i].active) {
                resetSlotFields(slots[i])
                slots[i].deviceId = deviceId
                deviceToSlot[deviceId] = i
                return i
            }
        }
        val oldDev = slots[0].deviceId
        if (oldDev != -1) deviceToSlot.remove(oldDev)
        resetSlotFields(slots[0])
        slots[0].deviceId = deviceId
        deviceToSlot[deviceId] = 0
        return 0
    }

    private fun resetSlotFields(st: SlotState) {
        st.deviceId = -1
        st.buttonMask = 0
        st.hatMask = 0
        st.dpadKeyMask = 0
        st.ltDigital = 0
        st.rtDigital = 0
        st.ltAxis = 0
        st.rtAxis = 0
        st.lx = 0
        st.ly = 0
        st.rx = 0
        st.ry = 0
        st.active = false
        st.lastSendUptimeMs = 0L
    }

    private fun updateMaskLocked(st: SlotState, isDpad: Boolean, bit: Int, down: Boolean): Boolean {
        val cur = if (isDpad) st.dpadKeyMask else st.buttonMask
        val next = if (down) (cur or bit) else (cur and bit.inv())
        if (cur == next) return false
        if (isDpad) st.dpadKeyMask = next else st.buttonMask = next
        return true
    }

    private fun sendSlotLocked(target: StreamWindowActivity, slot: Int, st: SlotState, nowMs: Long) {
        st.lastSendUptimeMs = nowMs
        val pkt = Desk2XRProtocol.buildGamepadPayload(
            slot = slot,
            active = st.active,
            buttons = st.combinedButtons(),
            lt = st.combinedLt(),
            rt = st.combinedRt(),
            lx = st.lx,
            ly = st.ly,
            rx = st.rx,
            ry = st.ry,
        )
        if (Looper.myLooper() == workerThread.looper) {
            target.enqueueGamepadSnapshot(slot, pkt)
        } else {
            workerHandler.post {
                target.enqueueGamepadSnapshot(slot, pkt)
            }
        }
    }

    private fun ensureHeartbeatLocked() {
        var anyNonNeutral = false
        for (i in 0 until MAX_SLOTS) {
            if (slots[i].active && !slots[i].isNeutral()) {
                anyNonNeutral = true
                break
            }
        }
        if (anyNonNeutral && !heartbeatRunning) {
            heartbeatRunning = true
            workerHandler.postDelayed(heartbeatRunnable, HEARTBEAT_MS)
        }
    }

    private fun normalizeStick(x: Float, y: Float): Pair<Int, Int> {
        val mag = hypot(x, y)
        if (mag <= DEADZONE) return 0 to 0
        val scaled = ((mag - DEADZONE) / (1f - DEADZONE)).coerceIn(0f, 1f)
        val nx = (x / mag) * scaled
        val ny = (y / mag) * scaled
        return floatToInt16(nx) to floatToInt16(ny)
    }

    private fun floatToInt16(v: Float): Int {
        val clamped = v.coerceIn(-1f, 1f)
        return if (clamped >= 0f) {
            (clamped * 32767f).roundToInt().coerceIn(0, 32767)
        } else {
            (clamped * 32768f).roundToInt().coerceIn(-32768, 0)
        }
    }

    private fun isGamepadSource(source: Int): Boolean =
        (source and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
            (source and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK

    private fun isGamepadDevice(dev: InputDevice?, source: Int): Boolean =
        isGamepadSource(source) ||
            (dev != null && isGamepadSource(dev.sources))

    private fun isGamepadKeyCode(keyCode: Int): Boolean =
        KeyEvent.isGamepadButton(keyCode)

    private fun mapGamepadButtonMask(keyCode: Int): Int = when (keyCode) {
        KeyEvent.KEYCODE_BUTTON_A -> Desk2XRProtocol.XUSB_A
        KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BACK -> Desk2XRProtocol.XUSB_B
        KeyEvent.KEYCODE_BUTTON_X -> Desk2XRProtocol.XUSB_X
        KeyEvent.KEYCODE_BUTTON_Y -> Desk2XRProtocol.XUSB_Y
        KeyEvent.KEYCODE_BUTTON_L1 -> Desk2XRProtocol.XUSB_LEFT_SHOULDER
        KeyEvent.KEYCODE_BUTTON_R1 -> Desk2XRProtocol.XUSB_RIGHT_SHOULDER
        KeyEvent.KEYCODE_BUTTON_START -> Desk2XRProtocol.XUSB_START
        KeyEvent.KEYCODE_BUTTON_SELECT -> Desk2XRProtocol.XUSB_BACK
        KeyEvent.KEYCODE_BUTTON_THUMBL -> Desk2XRProtocol.XUSB_LEFT_THUMB
        KeyEvent.KEYCODE_BUTTON_THUMBR -> Desk2XRProtocol.XUSB_RIGHT_THUMB
        KeyEvent.KEYCODE_BUTTON_MODE -> Desk2XRProtocol.XUSB_GUIDE
        else -> 0
    }
}
