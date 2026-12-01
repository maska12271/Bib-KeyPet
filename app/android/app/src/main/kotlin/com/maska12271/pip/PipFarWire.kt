package com.maska12271.pip

import java.io.DataInputStream
import java.io.IOException
import java.net.Inet6Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.security.GeneralSecurityException
import java.security.MessageDigest
import java.security.SecureRandom
import javax.crypto.Cipher
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec
import javax.net.ssl.SSLSocket
import javax.net.ssl.SSLSocketFactory

/**
 * One connection to the broker for one friend code: the same wire as the web panel's docs/far.js (the topics, the
 * payload and the encryption are described there). Plain Java, no Android: `run` blocks on its own thread until the
 * connection ends; `publish`, `ping` and `close` write, so not from the main thread.
 */
class FarWire(code: String, private val who: String, private val on: Listener) {
    interface Listener {
        fun up()                        // connected and subscribed
        fun peer(there: Boolean)        // the friend's phone came or went
        fun marker(hex: String)         // the friend's Pip says this
    }

    companion object {
        private const val HOST = "broker.hivemq.com"
        private const val PORT = 8883
        const val ALPHA = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789" // 32 letters, none that look alike
        private const val HOUR = 3600L
        private const val GAME_OLD = 60L

        fun clean(text: String): String = text.uppercase().filter { it in ALPHA }.let { if (it.length == 16) it else "" }
        fun newCode(): String = SecureRandom().let { r -> String(CharArray(16) { ALPHA[r.nextInt(32)] }) }
        private fun sha(s: String): ByteArray = MessageDigest.getInstance("SHA-256").digest(s.toByteArray())
        private fun hex(b: ByteArray) = b.joinToString("") { "%02x".format(it) }
        private fun str(s: String): ByteArray = s.toByteArray().let { byteArrayOf((it.size shr 8).toByte(), it.size.toByte()) + it }
        private val MARKER = Regex("[0-9a-f]{16}")
    }

    private val key = SecretKeySpec(sha("keypet far key $code"), "AES")
    private val base = "keypet/" + hex(sha("keypet far topic $code")).take(24) + "/"
    private val peers = HashMap<String, Boolean>()
    @Volatile private var socket: SSLSocket? = null
    @Volatile private var closed = false
    @Volatile var connected = false
        private set

    private fun now() = System.currentTimeMillis() / 1000

    private fun cipher(mode: Int, iv: ByteArray, topic: String) = Cipher.getInstance("AES/GCM/NoPadding").apply {
        init(mode, key, GCMParameterSpec(128, iv))
        updateAAD(topic.toByteArray())
    }

    private fun seal(topic: String, body: String): ByteArray {
        val iv = ByteArray(12).also { SecureRandom().nextBytes(it) }
        return iv + cipher(Cipher.ENCRYPT_MODE, iv, topic).doFinal("${now()} $body".toByteArray())
    }

    @Synchronized
    private fun write(head: Int, body: ByteArray) {
        val out = socket?.outputStream ?: return
        val packet = java.io.ByteArrayOutputStream()
        packet.write(head)
        var n = body.size
        do {
            val x = n % 128
            n /= 128
            packet.write(if (n > 0) x or 128 else x)
        } while (n > 0)
        packet.write(body)
        try {
            out.write(packet.toByteArray())
            out.flush()
        } catch (_: IOException) {
            socket?.close() // the reader ends
        }
    }

    /** kind "m" or "on"; body null: clears what the broker keeps there. */
    fun publish(kind: String, body: String?) {
        val topic = "$base$who/$kind"
        write(0x31, str(topic) + (body?.let { seal(topic, it) } ?: ByteArray(0)))
    }

    fun marker(m: String) { if (connected && MARKER.matches(m)) publish("m", m) }

    fun ping() { if (connected) write(0xC0, ByteArray(0)) }

    /** forget: the code is given up, so what the broker keeps of ours goes too. */
    fun close(forget: Boolean) {
        closed = true
        if (connected) {
            if (forget) { publish("m", null); publish("on", null) } else publish("on", "0")
            write(0xE0, ByteArray(0))
        }
        try { socket?.close() } catch (_: IOException) {}
    }

    /** A connection to any of the host's addresses, IPv4 first: its IPv6 ones may refuse this port. */
    private fun reach(): Socket {
        var failed = IOException("no address")
        for (a in InetAddress.getAllByName(HOST).sortedBy { it is Inet6Address }) {
            val s = Socket()
            try {
                s.connect(InetSocketAddress(a, PORT), 8_000)
                return s
            } catch (e: IOException) {
                s.close()
                failed = e
            }
        }
        throw failed
    }

    /** Connects and reads until the connection ends (an exception) or `close`. */
    fun run() {
        val plain = reach()
        var tls: SSLSocket? = null
        try {
            // layered over it with the host's name: Android needs it to ask for and check the right certificate
            val s = (SSLSocketFactory.getDefault() as SSLSocketFactory).createSocket(plain, HOST, PORT, true) as SSLSocket
            tls = s
            s.soTimeout = 100_000 // a ping every 30 s is answered: this quiet means a dead connection
            s.sslParameters = s.sslParameters.apply { endpointIdentificationAlgorithm = "HTTPS" } // the certificate is the host's
            s.startHandshake()
            socket = s
            if (closed) return
            val willTopic = "$base$who/on"
            val will = seal(willTopic, "0")
            val id = "kp$who" + hex(ByteArray(4).also { SecureRandom().nextBytes(it) })
            write(0x10, str("MQTT") + byteArrayOf(4, 0x26, 0, 90) + str(id) + str(willTopic) +
                byteArrayOf((will.size shr 8).toByte(), will.size.toByte()) + will)
            val input = DataInputStream(s.inputStream)
            while (!closed) {
                val head = input.readUnsignedByte()
                var len = 0
                var mul = 1
                do {
                    val x = input.readUnsignedByte()
                    len += (x and 127) * mul
                    mul *= 128
                } while (x and 128 != 0 && mul <= 128 * 128)
                if (len > 4096) throw IOException("too long")
                val body = ByteArray(len)
                input.readFully(body)
                when (head shr 4) {
                    2 -> { // CONNACK
                        if (body.size < 2 || body[1].toInt() != 0) throw IOException("refused")
                        connected = true
                        write(0x82, byteArrayOf(0, 1) + str("$base+/+") + byteArrayOf(0))
                        publish("on", "1")
                        on.up()
                    }
                    3 -> {
                        val n = (body[0].toInt() and 255 shl 8) or (body[1].toInt() and 255)
                        val skip = 2 + n + if (head shr 1 and 3 > 0) 2 else 0
                        published(String(body, 2, n), body.copyOfRange(skip, body.size))
                    }
                }
            }
        } finally {
            connected = false
            try { (tls ?: plain).close() } catch (_: IOException) {}
        }
    }

    private fun there() = peers.values.any { it }

    private fun published(topic: String, payload: ByteArray) {
        val parts = topic.removePrefix(base).split("/")
        if (parts.size != 2 || parts[0] == who) return
        val (from, kind) = parts
        if (payload.size <= 12) { peers.remove(from); return }
        val text = try {
            String(cipher(Cipher.DECRYPT_MODE, payload.copyOf(12), topic).doFinal(payload, 12, payload.size - 12))
        } catch (_: GeneralSecurityException) {
            return // not ours
        }
        val ts = text.substringBefore(' ').toLongOrNull() ?: return
        val body = text.substringAfter(' ')
        if (kind == "on") {
            val was = there()
            peers[from] = body == "1"
            if (was != there()) on.peer(there())
        } else if (kind == "m" && MARKER.matches(body) && now() - ts < (if (body.startsWith("67")) GAME_OLD else HOUR)) {
            on.marker(body)
        }
    }
}
