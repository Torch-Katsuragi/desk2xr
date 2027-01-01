package com.k_root.desk2xr

import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.GeneralSecurityException
import java.security.MessageDigest
import javax.crypto.Cipher
import javax.crypto.Mac
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

// Stateless binary packet builders, thread-local AES-GCM/HKDF helpers, and bitstream/semver utilities.
// Each thread reuses its own Cipher and scratch IV/header arrays to avoid per-packet JCA allocations.
object StreamWireCodec {

    private class AesGcmScratch {
        val cipher: Cipher = Cipher.getInstance("AES/GCM/NoPadding")
        val iv12 = ByteArray(12)
        val hdr12 = ByteArray(12)
        val hdr16 = ByteArray(16)
        val hdr20 = ByteArray(20)
        val hdr24 = ByteArray(24)
    }

    private val aesGcmScratch = object : ThreadLocal<AesGcmScratch>() {
        override fun initialValue(): AesGcmScratch = AesGcmScratch()
    }

    private inline fun <T> withAesGcmCipher(block: (AesGcmScratch) -> T): T {
        val scratch = aesGcmScratch.get() ?: AesGcmScratch().also { aesGcmScratch.set(it) }
        return try {
            block(scratch)
        } catch (e: GeneralSecurityException) {
            aesGcmScratch.remove()
            throw e
        } catch (e: RuntimeException) {
            aesGcmScratch.remove()
            throw e
        }
    }

    private fun putIntLe(dst: ByteArray, off: Int, value: Int) {
        dst[off] = (value and 0xFF).toByte()
        dst[off + 1] = ((value ushr 8) and 0xFF).toByte()
        dst[off + 2] = ((value ushr 16) and 0xFF).toByte()
        dst[off + 3] = ((value ushr 24) and 0xFF).toByte()
    }

    private fun putShortLe(dst: ByteArray, off: Int, value: Int) {
        dst[off] = (value and 0xFF).toByte()
        dst[off + 1] = ((value ushr 8) and 0xFF).toByte()
    }

    private fun putLongLe(dst: ByteArray, off: Int, value: Long) {
        dst[off] = (value and 0xFFL).toByte()
        dst[off + 1] = ((value ushr 8) and 0xFFL).toByte()
        dst[off + 2] = ((value ushr 16) and 0xFFL).toByte()
        dst[off + 3] = ((value ushr 24) and 0xFFL).toByte()
        dst[off + 4] = ((value ushr 32) and 0xFFL).toByte()
        dst[off + 5] = ((value ushr 40) and 0xFFL).toByte()
        dst[off + 6] = ((value ushr 48) and 0xFFL).toByte()
        dst[off + 7] = ((value ushr 56) and 0xFFL).toByte()
    }

    fun buildKdiPacket(cmd: Short, btnOrDelta: Short, normX: Float, normY: Float): ByteArray {
        val bb = ByteBuffer.allocate(16).order(ByteOrder.LITTLE_ENDIAN)
        bb.putInt(Desk2XRProtocol.KDI1_MAGIC)
        bb.putShort(cmd)
        bb.putShort(btnOrDelta)
        bb.putFloat(normX)
        bb.putFloat(normY)
        return bb.array()
    }

    fun buildKuiPacket(sessionKey: Long, seq: Int, kdi16: ByteArray, dst32: ByteArray? = null): ByteArray {
        val out = if (dst32 != null && dst32.size >= 32) dst32 else ByteArray(32)
        val bb = ByteBuffer.wrap(out).order(ByteOrder.LITTLE_ENDIAN)
        bb.putInt(Desk2XRProtocol.KUI1_MAGIC)
        bb.putLong(sessionKey)
        bb.putInt(seq)
        bb.put(kdi16, 0, 16)
        return out
    }

    fun deriveInputAesKey(authToken: String, nonceHex: String): SecretKeySpec? {
        if (authToken.isEmpty() || nonceHex.isEmpty()) return null
        val material = "Desk2XR-Input-AES256GCM-v1|$authToken|$nonceHex".toByteArray(Charsets.UTF_8)
        val keyBytes = MessageDigest.getInstance("SHA-256").digest(material)
        return SecretKeySpec(keyBytes, "AES")
    }

    fun buildKdePacket(
        key: SecretKeySpec,
        seq: Long,
        kdi16: ByteArray,
        dst40: ByteArray? = null,
    ): ByteArray {
        val out = if (dst40 != null && dst40.size >= 40) dst40 else ByteArray(40)
        withAesGcmCipher { sc ->
            val iv = sc.iv12
            iv[0] = 'T'.code.toByte()
            iv[1] = 'C'.code.toByte()
            iv[2] = 'P'.code.toByte()
            iv[3] = '1'.code.toByte()
            putLongLe(iv, 4, seq)

            val aad = sc.hdr12
            putIntLe(aad, 0, Desk2XRProtocol.KDE1_MAGIC)
            putLongLe(aad, 4, seq)

            val cipher = sc.cipher
            cipher.init(Cipher.ENCRYPT_MODE, key, GCMParameterSpec(128, iv))
            cipher.updateAAD(aad)
            System.arraycopy(aad, 0, out, 0, 12)
            cipher.doFinal(kdi16, 4, 12, out, 12) // 12B ciphertext + 16B tag
        }
        return out
    }

    fun buildKuePacket(
        key: SecretKeySpec,
        sessionKey: Long,
        seq: Int,
        kdi16: ByteArray,
        dst44: ByteArray? = null,
    ): ByteArray {
        val out = if (dst44 != null && dst44.size >= 44) dst44 else ByteArray(44)
        withAesGcmCipher { sc ->
            val iv = sc.iv12
            iv[0] = 'U'.code.toByte()
            iv[1] = 'D'.code.toByte()
            iv[2] = 'P'.code.toByte()
            iv[3] = '1'.code.toByte()
            putIntLe(iv, 4, (sessionKey and 0xFFFFFFFFL).toInt())
            putIntLe(iv, 8, seq)

            val aad = sc.hdr16
            putIntLe(aad, 0, Desk2XRProtocol.KUE1_MAGIC)
            putLongLe(aad, 4, sessionKey)
            putIntLe(aad, 12, seq)

            val cipher = sc.cipher
            cipher.init(Cipher.ENCRYPT_MODE, key, GCMParameterSpec(128, iv))
            cipher.updateAAD(aad)
            System.arraycopy(aad, 0, out, 0, 16)
            cipher.doFinal(kdi16, 4, 12, out, 16)
        }
        return out
    }

    private fun hmacSha256(key: ByteArray, data: ByteArray): ByteArray {
        val mac = Mac.getInstance("HmacSHA256")
        mac.init(SecretKeySpec(key, "HmacSHA256"))
        return mac.doFinal(data)
    }

    fun deriveV2ChannelAesKey(
        authToken: String,
        nonceHex: String,
        dir: Int,
        chan: Int,
    ): SecretKeySpec? {
        if (authToken.isEmpty() || nonceHex.isEmpty()) return null
        val salt = "Desk2XR-v2-Salt|$nonceHex".toByteArray(Charsets.UTF_8)
        val prk = hmacSha256(salt, authToken.toByteArray(Charsets.UTF_8))
        val infoPrefix = "d2x/v2|$dir|$chan".toByteArray(Charsets.UTF_8)
        val info = ByteArray(infoPrefix.size + 1)
        System.arraycopy(infoPrefix, 0, info, 0, infoPrefix.size)
        info[infoPrefix.size] = 1
        val okm = hmacSha256(prk, info)
        prk.fill(0)
        return SecretKeySpec(okm, "AES")
    }

    fun deriveV2SessionChannelKeys(
        authToken: String,
        nonceHex: String,
        dir: Int = Desk2XRProtocol.DIR_C2H,
    ): Array<SecretKeySpec?> {
        return Array(Desk2XRProtocol.CHAN_COUNT) { ch ->
            deriveV2ChannelAesKey(authToken, nonceHex, dir, ch)
        }
    }

    fun buildKde2Packet(
        key: SecretKeySpec,
        dir: Int,
        chan: Int,
        type: Int,
        flags: Int,
        seq: Long,
        plain: ByteArray,
    ): ByteArray {
        val out = ByteArray(20 + plain.size + 16)
        withAesGcmCipher { sc ->
            val hdr = sc.hdr20
            putIntLe(hdr, 0, Desk2XRProtocol.KDE2_MAGIC)
            hdr[4] = Desk2XRProtocol.PROTO_VER_2.toByte()
            hdr[5] = chan.toByte()
            putShortLe(hdr, 6, type)
            putShortLe(hdr, 8, plain.size)
            putShortLe(hdr, 10, flags)
            putLongLe(hdr, 12, seq)

            val iv = sc.iv12
            iv[0] = 'K'.code.toByte()
            iv[1] = '2'.code.toByte()
            iv[2] = dir.toByte()
            iv[3] = chan.toByte()
            putLongLe(iv, 4, seq)

            val cipher = sc.cipher
            cipher.init(Cipher.ENCRYPT_MODE, key, GCMParameterSpec(128, iv))
            cipher.updateAAD(hdr)
            System.arraycopy(hdr, 0, out, 0, 20)
            cipher.doFinal(plain, 0, plain.size, out, 20)
        }
        return out
    }

    fun buildKue2Packet(
        key: SecretKeySpec,
        sessionKey: Long,
        dir: Int,
        chan: Int,
        type: Int,
        flags: Int,
        seq: Int,
        plain: ByteArray,
    ): ByteArray {
        val out = ByteArray(24 + plain.size + 16)
        withAesGcmCipher { sc ->
            val hdr = sc.hdr24
            putIntLe(hdr, 0, Desk2XRProtocol.KUE2_MAGIC)
            putLongLe(hdr, 4, sessionKey)
            hdr[12] = Desk2XRProtocol.PROTO_VER_2.toByte()
            hdr[13] = chan.toByte()
            putShortLe(hdr, 14, type)
            putShortLe(hdr, 16, plain.size)
            putShortLe(hdr, 18, flags)
            putIntLe(hdr, 20, seq)

            val iv = sc.iv12
            iv[0] = 'U'.code.toByte()
            iv[1] = '2'.code.toByte()
            iv[2] = dir.toByte()
            iv[3] = chan.toByte()
            putIntLe(iv, 4, (sessionKey and 0xFFFFFFFFL).toInt())
            putIntLe(iv, 8, seq)

            val cipher = sc.cipher
            cipher.init(Cipher.ENCRYPT_MODE, key, GCMParameterSpec(128, iv))
            cipher.updateAAD(hdr)
            System.arraycopy(hdr, 0, out, 0, 24)
            cipher.doFinal(plain, 0, plain.size, out, 24)
        }
        return out
    }

    fun buildFeedbackPayload(
        highestFrameId: Int,
        rxBytesDelta: Int,
        rxFramesDelta: Int,
        decodeAvgUsDiv10: Int,
        owdSlopeUsPerS: Int,
        decodeQueueDepth: Int,
        clientFlags: Int,
        intervalMs: Int,
    ): ByteArray {
        val buf = ByteArray(24)
        ByteBuffer.wrap(buf).order(ByteOrder.LITTLE_ENDIAN).apply {
            putInt(highestFrameId)
            putInt(rxBytesDelta)
            putShort(rxFramesDelta.coerceIn(0, 65535).toShort())
            putShort(decodeAvgUsDiv10.coerceIn(0, 65535).toShort())
            putInt(owdSlopeUsPerS)
            putShort(decodeQueueDepth.coerceIn(0, 65535).toShort())
            putShort(clientFlags.coerceIn(0, 65535).toShort())
            putInt(intervalMs)
        }
        return buf
    }

    fun buildDeckPayload(
        latchedMods: Int,
        lockedMods: Int,
        actionId: Int = 0,
        param1: Int = 0,
        flags: Int = 0,
    ): ByteArray {
        val buf = ByteArray(8)
        ByteBuffer.wrap(buf).order(ByteOrder.LITTLE_ENDIAN).apply {
            put((latchedMods and 0x0F).toByte())
            put((lockedMods and latchedMods and 0x0F).toByte())
            put((actionId and 0xFF).toByte())
            put(0)
            putShort(param1.toShort())
            putShort(flags.toShort())
        }
        return buf
    }

    fun buildGamepadPayload(
        slot: Int,
        active: Boolean,
        buttons: Int,
        lt: Int,
        rt: Int,
        lx: Int,
        ly: Int,
        rx: Int,
        ry: Int,
    ): ByteArray {
        val buf = ByteArray(16)
        ByteBuffer.wrap(buf).order(ByteOrder.LITTLE_ENDIAN).apply {
            put((slot and 0x03).toByte())
            put(if (active) 1.toByte() else 0.toByte())
            putShort((buttons and 0xFFFF).toShort())
            put(lt.coerceIn(0, 255).toByte())
            put(rt.coerceIn(0, 255).toByte())
            putShort(lx.coerceIn(-32768, 32767).toShort())
            putShort(ly.coerceIn(-32768, 32767).toShort())
            putShort(rx.coerceIn(-32768, 32767).toShort())
            putShort(ry.coerceIn(-32768, 32767).toShort())
            putShort(0)
        }
        return buf
    }

    fun decryptKde2Packet(
        key: SecretKeySpec,
        dir: Int,
        expectedChan: Int,
        hdrAfterMagic16: ByteArray,
        seq: Long,
        ctAndTag: ByteArray,
    ): ByteArray? {
        if (hdrAfterMagic16.size != 16 || ctAndTag.size < 16 || seq <= 0L) return null
        return try {
            withAesGcmCipher { sc ->
                val hdr20 = sc.hdr20
                putIntLe(hdr20, 0, Desk2XRProtocol.KDE2_MAGIC)
                System.arraycopy(hdrAfterMagic16, 0, hdr20, 4, 16)

                val iv = sc.iv12
                iv[0] = 'K'.code.toByte()
                iv[1] = '2'.code.toByte()
                iv[2] = dir.toByte()
                iv[3] = expectedChan.toByte()
                putLongLe(iv, 4, seq)

                val cipher = sc.cipher
                cipher.init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(128, iv))
                cipher.updateAAD(hdr20)
                cipher.doFinal(ctAndTag)
            }
        } catch (_: Exception) {
            null
        }
    }

    fun peekKdiCmd(pkt: ByteArray): Short {
        if (pkt.size < 6) return 0
        return ((pkt[4].toInt() and 0xFF) or ((pkt[5].toInt() and 0xFF) shl 8)).toShort()
    }

    fun peekKdiBtnOrDelta(pkt: ByteArray): Int {
        if (pkt.size < 8) return 0
        return (pkt[6].toInt() and 0xFF) or ((pkt[7].toInt() and 0xFF) shl 8)
    }

    fun packRelativeMouseParam(
        btnMask: Int,
        hasBtnMask: Boolean,
        wheelSteps: Int = 0,
        isHorizontalWheel: Boolean = false,
    ): Short {
        var low = if (hasBtnMask) {
            Desk2XRProtocol.REL_MOUSE_HAS_BTN_MASK or (btnMask and Desk2XRProtocol.REL_MOUSE_BTN_MASK)
        } else {
            0
        }
        if (isHorizontalWheel && wheelSteps != 0) {
            low = low or Desk2XRProtocol.REL_MOUSE_HWHEEL_FLAG
        }
        val clampedSteps = wheelSteps.coerceIn(-120, 120)
        val high = (clampedSteps and 0xFF) shl 8
        return (low or high).toShort()
    }

    fun addKdiFloatsInPlace(dstPkt: ByteArray, addPkt: ByteArray) {
        if (dstPkt.size < 16 || addPkt.size < 16) return
        val bbDst = ByteBuffer.wrap(dstPkt).order(ByteOrder.LITTLE_ENDIAN)
        val bbAdd = ByteBuffer.wrap(addPkt).order(ByteOrder.LITTLE_ENDIAN)
        val nx = (bbDst.getFloat(8) + bbAdd.getFloat(8)).coerceIn(-16384f, 16384f)
        val ny = (bbDst.getFloat(12) + bbAdd.getFloat(12)).coerceIn(-16384f, 16384f)
        bbDst.putFloat(8, nx)
        bbDst.putFloat(12, ny)
    }

    fun readExact(input: BufferedInputStream, dst: ByteArray, len: Int = dst.size): Boolean {
        var off = 0
        while (off < len) {
            val n = input.read(dst, off, len - off)
            if (n <= 0) return false
            off += n
        }
        return true
    }

    private fun findAnnexBNalStarts(annexB: ByteArray, len: Int): ArrayList<Int> {
        val starts = ArrayList<Int>()
        var i = 0
        while (i + 3 < len) {
            if (annexB[i].toInt() == 0 && annexB[i + 1].toInt() == 0) {
                if (annexB[i + 2].toInt() == 1) {
                    starts.add(i)
                    i += 3
                    continue
                } else if (i + 3 < len && annexB[i + 2].toInt() == 0 && annexB[i + 3].toInt() == 1) {
                    starts.add(i)
                    i += 4
                    continue
                }
            }
            i++
        }
        return starts
    }

    fun extractSpsPps(annexB: ByteArray, length: Int = annexB.size): Pair<ByteArray?, ByteArray?> {
        val len = length.coerceAtMost(annexB.size)
        val starts = findAnnexBNalStarts(annexB, len)
        var sps: ByteArray? = null
        var pps: ByteArray? = null
        for (idx in starts.indices) {
            val s = starts[idx]
            val scLen = if (annexB[s + 2].toInt() == 1) 3 else 4
            val e = if (idx + 1 < starts.size) starts[idx + 1] else len
            if (s + scLen >= e) continue
            val nalType = annexB[s + scLen].toInt() and 0x1F
            if (nalType == 7) {
                sps = annexB.copyOfRange(s, e)
            } else if (nalType == 8) {
                pps = annexB.copyOfRange(s, e)
            }
        }
        return sps to pps
    }

    fun extractHevcCsd0(annexB: ByteArray, length: Int = annexB.size): ByteArray? {
        val len = length.coerceAtMost(annexB.size)
        val starts = findAnnexBNalStarts(annexB, len)
        var vps: ByteArray? = null
        var sps: ByteArray? = null
        var pps: ByteArray? = null
        for (idx in starts.indices) {
            val s = starts[idx]
            val scLen = if (annexB[s + 2].toInt() == 1) 3 else 4
            val e = if (idx + 1 < starts.size) starts[idx + 1] else len
            if (s + scLen >= e) continue
            val nalType = (annexB[s + scLen].toInt() ushr 1) and 0x3F
            when (nalType) {
                32 -> vps = annexB.copyOfRange(s, e)
                33 -> sps = annexB.copyOfRange(s, e)
                34 -> pps = annexB.copyOfRange(s, e)
            }
        }
        if (vps == null || sps == null || pps == null) return null
        return ByteArrayOutputStream(vps.size + sps.size + pps.size).apply {
            write(vps)
            write(sps)
            write(pps)
        }.toByteArray()
    }

    fun parseSemverTriple(raw: String): IntArray? {
        val cleaned = raw.trim().removePrefix("v").removePrefix("V").substringBefore('-')
        val parts = cleaned.split('.')
        if (parts.size < 2) return null
        val major = parts.getOrNull(0)?.toIntOrNull() ?: return null
        val minor = parts.getOrNull(1)?.toIntOrNull() ?: return null
        val patch = parts.getOrNull(2)?.toIntOrNull() ?: 0
        return intArrayOf(major, minor, patch)
    }

    fun isNewerSemver(currentVer: String, candidateVer: String): Boolean {
        val cur = parseSemverTriple(currentVer) ?: return false
        val cand = parseSemverTriple(candidateVer) ?: return false
        for (i in 0..2) {
            if (cand[i] != cur[i]) return cand[i] > cur[i]
        }
        return false
    }
}
