package com.k_root.desk2xr

import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.Callable
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import javax.crypto.Cipher
import javax.crypto.spec.GCMParameterSpec
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class StreamWireCodecTest {
    @Test
    fun kde2RoundTrip_sequentialNoncesAndBadTagRecovery() {
        val key = StreamWireCodec.deriveV2ChannelAesKey("test-token-1234", "0123456789abcdef", Desk2XRProtocol.DIR_C2H, Desk2XRProtocol.CHAN_INPUT)
        assertNotNull(key)
        key!!

        for (seq in 1L..25L) {
            val plain = ByteArray(64) { i -> ((seq * 17 + i) and 0xFF).toByte() }
            val pkt = StreamWireCodec.buildKde2Packet(
                key = key,
                dir = Desk2XRProtocol.DIR_C2H,
                chan = Desk2XRProtocol.CHAN_INPUT,
                type = 7,
                flags = 3,
                seq = seq,
                plain = plain,
            )
            assertEquals(20 + plain.size + 16, pkt.size)
            val hdrAfterMagic = pkt.copyOfRange(4, 20)
            val ctAndTag = pkt.copyOfRange(20, pkt.size)

            val dec = StreamWireCodec.decryptKde2Packet(
                key = key,
                dir = Desk2XRProtocol.DIR_C2H,
                expectedChan = Desk2XRProtocol.CHAN_INPUT,
                hdrAfterMagic16 = hdrAfterMagic,
                seq = seq,
                ctAndTag = ctAndTag,
            )
            assertArrayEquals("seq=$seq mismatch", plain, dec)

            // Tamper last tag byte to verify ThreadLocal Cipher recovers cleanly on subsequent valid calls.
            if (seq == 5L) {
                val bad = ctAndTag.copyOf()
                bad[bad.size - 1] = (bad[bad.size - 1].toInt() xor 0xFF).toByte()
                assertNull(
                    StreamWireCodec.decryptKde2Packet(
                        key = key,
                        dir = Desk2XRProtocol.DIR_C2H,
                        expectedChan = Desk2XRProtocol.CHAN_INPUT,
                        hdrAfterMagic16 = hdrAfterMagic,
                        seq = seq,
                        ctAndTag = bad,
                    ),
                )
            }
        }
    }

    @Test
    fun kde1Kue1Kue2_matchIndependentCipherDecrypt() {
        val k1 = StreamWireCodec.deriveInputAesKey("tok-v1", "deadbeefcafebabe")!!
        val k2 = StreamWireCodec.deriveV2ChannelAesKey("tok-v2", "feedface12345678", Desk2XRProtocol.DIR_C2H, 2)!!
        val kdi = StreamWireCodec.buildKdiPacket(1, 2, 0.25f, -0.5f)

        val kde1 = StreamWireCodec.buildKdePacket(k1, 9L, kdi)
        assertEquals(40, kde1.size)
        val ivKde1 = ByteArray(12).apply {
            this[0] = 'T'.code.toByte(); this[1] = 'C'.code.toByte(); this[2] = 'P'.code.toByte(); this[3] = '1'.code.toByte()
            ByteBuffer.wrap(this, 4, 8).order(ByteOrder.LITTLE_ENDIAN).putLong(9L)
        }
        val decKde1 = Cipher.getInstance("AES/GCM/NoPadding").run {
            init(Cipher.DECRYPT_MODE, k1, GCMParameterSpec(128, ivKde1))
            updateAAD(kde1, 0, 12)
            doFinal(kde1, 12, 28)
        }
        assertArrayEquals(kdi.copyOfRange(4, 16), decKde1)

        val sessKey = 0x1122334455667788L
        val kue1 = StreamWireCodec.buildKuePacket(k1, sessKey, 12, kdi)
        assertEquals(44, kue1.size)
        val ivKue1 = ByteArray(12).apply {
            this[0] = 'U'.code.toByte(); this[1] = 'D'.code.toByte(); this[2] = 'P'.code.toByte(); this[3] = '1'.code.toByte()
            ByteBuffer.wrap(this, 4, 8).order(ByteOrder.LITTLE_ENDIAN).apply {
                putInt((sessKey and 0xFFFFFFFFL).toInt())
                putInt(12)
            }
        }
        val decKue1 = Cipher.getInstance("AES/GCM/NoPadding").run {
            init(Cipher.DECRYPT_MODE, k1, GCMParameterSpec(128, ivKue1))
            updateAAD(kue1, 0, 16)
            doFinal(kue1, 16, 28)
        }
        assertArrayEquals(kdi.copyOfRange(4, 16), decKue1)

        val plain2 = byteArrayOf(10, 20, 30, 40, 50)
        val kue2 = StreamWireCodec.buildKue2Packet(k2, sessKey, Desk2XRProtocol.DIR_C2H, 2, 4, 1, 77, plain2)
        assertEquals(24 + plain2.size + 16, kue2.size)
        val ivKue2 = ByteArray(12).apply {
            this[0] = 'U'.code.toByte(); this[1] = '2'.code.toByte(); this[2] = Desk2XRProtocol.DIR_C2H.toByte(); this[3] = 2
            ByteBuffer.wrap(this, 4, 8).order(ByteOrder.LITTLE_ENDIAN).apply {
                putInt((sessKey and 0xFFFFFFFFL).toInt())
                putInt(77)
            }
        }
        val decKue2 = Cipher.getInstance("AES/GCM/NoPadding").run {
            init(Cipher.DECRYPT_MODE, k2, GCMParameterSpec(128, ivKue2))
            updateAAD(kue2, 0, 24)
            doFinal(kue2, 24, plain2.size + 16)
        }
        assertArrayEquals(plain2, decKue2)
    }

    @Test
    fun kde2ConcurrentThreads_noStateBleed() {
        val key = StreamWireCodec.deriveV2ChannelAesKey("mt-tok", "0011223344556677", Desk2XRProtocol.DIR_C2H, 1)!!
        val pool = Executors.newFixedThreadPool(4)
        try {
            val futures = (1..4).map { tid ->
                pool.submit(
                    Callable {
                        for (i in 1..150) {
                            val seq = tid.toLong() * 10_000L + i.toLong()
                            val plain = ByteArray(48) { idx -> ((seq + idx * 13) and 0xFF).toByte() }
                            val pkt = StreamWireCodec.buildKde2Packet(key, Desk2XRProtocol.DIR_C2H, 1, 3, 0, seq, plain)
                            val dec = StreamWireCodec.decryptKde2Packet(
                                key, Desk2XRProtocol.DIR_C2H, 1,
                                pkt.copyOfRange(4, 20), seq, pkt.copyOfRange(20, pkt.size),
                            )
                            if (dec == null || !dec.contentEquals(plain)) return@Callable false
                        }
                        true
                    },
                )
            }
            for (f in futures) {
                assertTrue(f.get(15, TimeUnit.SECONDS))
            }
        } finally {
            pool.shutdownNow()
        }
    }
}
