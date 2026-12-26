package com.k_root.desk2xr

import java.io.BufferedReader
import java.io.FileDescriptor
import java.io.FileInputStream
import java.io.InputStreamReader
import java.io.PrintStream
import java.lang.reflect.Method
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.concurrent.thread

/**
 * Executed via app_process64 under uid=2000 (ADB shell) to grab external Bluetooth
 * keyboards exclusively via Linux EVIOCGRAB and stream EV_KEY events to Desk2XR Host.
 */
object BtEvdevGrabMain {
    private const val EVIOCGRAB = 0x40044590
    private const val EV_KEY = 1

    private val EXCLUDED_NAME_SUBSTRINGS = listOf(
        "desk2xr spatial",
        "gpio-keys",
        "pmic_pwrkey",
        "pmic_resin",
        "gf-keys",
        "iqs9150",
        "uinput",
        "frames-virtual-keyboard",
        "xreal",
        "qcom-hv-haptics",
        "headset",
        "avr",
    )

    data class EvdevDevice(val path: String, val name: String)

    private data class IoctlHandle(
        val osObj: Any?,
        val method: Method,
        val arity: Int,
        val int32RefCtor: java.lang.reflect.Constructor<*>?,
    ) {
        fun grab(fd: FileDescriptor): Boolean {
            return try {
                when {
                    arity == 2 -> method.invoke(osObj, fd, EVIOCGRAB)
                    int32RefCtor != null -> {
                        val ref = int32RefCtor.newInstance(1)
                        method.invoke(osObj, fd, EVIOCGRAB, ref)
                    }
                    else -> method.invoke(osObj, fd, EVIOCGRAB, 1)
                }
                true
            } catch (_: Throwable) {
                false
            }
        }

        fun ungrab(fd: FileDescriptor) {
            // For 2-arg ioctlInt(fd, cmd), Linux_ioctlInt allocates a non-null stack int*,
            // so invoking it would re-grab. Closing the FileInputStream triggers kernel evdev_release().
            if (arity == 2) return
            try {
                if (int32RefCtor != null) {
                    method.invoke(osObj, fd, EVIOCGRAB, null)
                } else {
                    method.invoke(osObj, fd, EVIOCGRAB, 0)
                }
            } catch (_: Throwable) {
            }
        }

        fun describe(): String {
            return method.parameterTypes.joinToString(",") { it.simpleName }
        }
    }

    private fun resolveIoctlInt(): IoctlHandle? {
        // 1. Static android.system.Os.ioctlInt(FileDescriptor, int)
        runCatching {
            val osCls = Class.forName("android.system.Os")
            val m = osCls.getMethod("ioctlInt", FileDescriptor::class.java, Int::class.javaPrimitiveType)
            return IoctlHandle(null, m, arity = 2, int32RefCtor = null)
        }
        return try {
            val libcoreCls = Class.forName("libcore.io.Libcore")
            val osObj = libcoreCls.getField("os").get(null) ?: return null
            val methods = osObj.javaClass.methods.filter { it.name == "ioctlInt" }
            // 2. Instance Libcore.os.ioctlInt(FileDescriptor, int)
            val twoArg = methods.firstOrNull {
                val p = it.parameterTypes
                p.size == 2 &&
                    p[0] == FileDescriptor::class.java &&
                    (p[1] == Int::class.javaPrimitiveType || p[1] == Int::class.javaObjectType)
            }
            if (twoArg != null) {
                return IoctlHandle(osObj, twoArg, arity = 2, int32RefCtor = null)
            }
            // 3. Fallback 3-arg Int32Ref / int for older Android runtimes
            val int32RefCls = runCatching { Class.forName("android.system.Int32Ref") }.getOrNull()
            if (int32RefCls != null) {
                val refMethod = methods.firstOrNull {
                    val p = it.parameterTypes
                    p.size == 3 &&
                        p[0] == FileDescriptor::class.java &&
                        (p[1] == Int::class.javaPrimitiveType || p[1] == Int::class.javaObjectType) &&
                        p[2] == int32RefCls
                }
                if (refMethod != null) {
                    val ctor = int32RefCls.getConstructor(Int::class.javaPrimitiveType)
                    return IoctlHandle(osObj, refMethod, arity = 3, int32RefCtor = ctor)
                }
            }
            val intMethod = methods.firstOrNull {
                val p = it.parameterTypes
                p.size == 3 &&
                    p[0] == FileDescriptor::class.java &&
                    (p[1] == Int::class.javaPrimitiveType || p[1] == Int::class.javaObjectType) &&
                    (p[2] == Int::class.javaPrimitiveType || p[2] == Int::class.javaObjectType)
            }
            if (intMethod != null) {
                return IoctlHandle(osObj, intMethod, arity = 3, int32RefCtor = null)
            }
            null
        } catch (_: Throwable) {
            null
        }
    }

    internal fun parseGeteventKeyboards(raw: String): List<EvdevDevice> {
        val result = ArrayList<EvdevDevice>()
        var curPath = ""
        var curName = ""
        var curCaps = StringBuilder()

        fun flush() {
            if (curPath.isEmpty()) return
            val lowerName = curName.lowercase()
            val excluded = EXCLUDED_NAME_SUBSTRINGS.any { lowerName.contains(it) }
            if (!excluded) {
                val caps = curCaps.toString()
                val hasA = caps.contains("KEY_A") || Regex("""\b001e\b""").containsMatchIn(caps)
                val hasZ = caps.contains("KEY_Z") || Regex("""\b002c\b""").containsMatchIn(caps)
                val hasEnter = caps.contains("KEY_ENTER") || Regex("""\b001c\b""").containsMatchIn(caps)
                val hasSpace = caps.contains("KEY_SPACE") || Regex("""\b0039\b""").containsMatchIn(caps)
                if (hasA && hasZ && hasEnter && hasSpace) {
                    result.add(EvdevDevice(curPath, curName))
                }
            }
            curPath = ""
            curName = ""
            curCaps = StringBuilder()
        }

        for (line in raw.lineSequence()) {
            val trimmed = line.trim()
            if (trimmed.startsWith("add device ")) {
                flush()
                val colonIdx = trimmed.indexOf(':')
                if (colonIdx > 0) {
                    curPath = trimmed.substring(colonIdx + 1).trim()
                }
            } else if (trimmed.startsWith("name:")) {
                val q1 = trimmed.indexOf('"')
                val q2 = trimmed.lastIndexOf('"')
                if (q1 >= 0 && q2 > q1) {
                    curName = trimmed.substring(q1 + 1, q2)
                }
            } else if (curPath.isNotEmpty()) {
                curCaps.append(' ').append(trimmed)
            }
        }
        flush()
        return result
    }

    private fun enumerateExternalKeyboards(): List<EvdevDevice> {
        return try {
            val proc = ProcessBuilder("/system/bin/getevent", "-pl")
                .redirectErrorStream(true)
                .start()
            val text = proc.inputStream.bufferedReader().use { it.readText() }
            proc.waitFor()
            parseGeteventKeyboards(text)
        } catch (_: Throwable) {
            emptyList()
        }
    }

    @JvmStatic
    fun main(args: Array<String>) {
        val out = System.out
        val ioctl = resolveIoctlInt()
        if (args.contains("--probe")) {
            val devs = enumerateExternalKeyboards()
            val devSummary = devs.joinToString(",") { "${it.path}(${it.name})" }
            out.println("PROBE_OK ioctl=${ioctl != null} sig=${ioctl?.describe() ?: "none"} devices=$devSummary")
            out.flush()
            return
        }

        if (ioctl == null) {
            out.println("ERR no_ioctl_int")
            out.flush()
            return
        }

        val activeStreams = CopyOnWriteArrayList<FileInputStream>()
        val activeReaders = CopyOnWriteArrayList<Thread>()
        val grabbing = AtomicBoolean(false)
        val outLock = Any()

        fun emit(line: String) {
            synchronized(outLock) {
                out.println(line)
                out.flush()
            }
        }

        fun ungrabAll() {
            grabbing.set(false)
            for (fis in activeStreams) {
                try { ioctl.ungrab(fis.fd) } catch (_: Throwable) {}
                try { fis.close() } catch (_: Throwable) {}
            }
            activeStreams.clear()
            activeReaders.clear()
        }

        fun grabAll() {
            ungrabAll()
            val devs = enumerateExternalKeyboards()
            if (devs.isEmpty()) {
                emit("GRABBED 0")
                return
            }
            grabbing.set(true)
            val grabbedNames = ArrayList<String>()
            val ctrlHeld = AtomicBoolean(false)
            val altHeld = AtomicBoolean(false)
            val shiftHeld = AtomicBoolean(false)
            for (dev in devs) {
                val fis = try {
                    FileInputStream(dev.path)
                } catch (_: Throwable) {
                    continue
                }
                if (!ioctl.grab(fis.fd)) {
                    try { fis.close() } catch (_: Throwable) {}
                    continue
                }
                activeStreams.add(fis)
                grabbedNames.add(dev.name.ifEmpty { dev.path })
                val reader = thread(isDaemon = true, name = "evgrab-${dev.path}") {
                    val buf = ByteArray(24 * 16)
                    val bb = ByteBuffer.wrap(buf).order(ByteOrder.LITTLE_ENDIAN)
                    try {
                        while (grabbing.get()) {
                            val n = fis.read(buf)
                            if (n < 24) break
                            var off = 0
                            while (off + 24 <= n) {
                                val type = bb.getShort(off + 16).toInt() and 0xFFFF
                                val code = bb.getShort(off + 18).toInt() and 0xFFFF
                                val value = bb.getInt(off + 20)
                                off += 24
                                if (type != EV_KEY || value !in 0..2) continue
                                val down = value != 0
                                when (code) {
                                    29, 97 -> ctrlHeld.set(down)
                                    56, 100 -> altHeld.set(down)
                                    42, 54 -> shiftHeld.set(down)
                                }
                                if (code == 16 && value == 1 && ctrlHeld.get() && altHeld.get() && shiftHeld.get()) {
                                    emit("EMERGENCY_UNGRAB")
                                    ungrabAll()
                                    return@thread
                                }
                                emit("K $code $value")
                            }
                        }
                    } catch (_: Throwable) {
                    }
                }
                activeReaders.add(reader)
            }
            emit("GRABBED ${grabbedNames.size} ${grabbedNames.joinToString("|")}")
        }

        val stdin = BufferedReader(InputStreamReader(System.`in`))
        try {
            while (true) {
                val line = stdin.readLine() ?: break
                when (line.trim().uppercase()) {
                    "GRAB" -> grabAll()
                    "UNGRAB" -> {
                        ungrabAll()
                        emit("UNGRABBED")
                    }
                    "QUIT" -> break
                }
            }
        } finally {
            ungrabAll()
        }
    }
}
