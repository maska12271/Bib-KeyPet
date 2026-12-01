package com.maska12271.pip

import android.annotation.SuppressLint
import android.content.Context
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import java.util.concurrent.Executors

/**
 * The friend far away: while Pip is on the link and has a code (the secret the two Pips swapped when introduced), a connection to the broker carries the two Pips'
 * markers (FarWire). Lines to Pip: "far on <friend there 0|1>", "far off", "far <marker>"; from Pip "@A far <marker>".
 * Its state lives on the main thread. Pip's status every 30 s calls `tick`, which also wakes a sleeping phone.
 */
object PipFar {
    private val main = Handler(Looper.getMainLooper())
    private val io = Executors.newSingleThreadExecutor() // writes to the broker, in order
    @SuppressLint("StaticFieldLeak") // the application's context
    private var app: Context? = null
    private var wire: FarWire? = null
    private var up = false
    private var peer = false
    private var told = 0L
    private var pinged = 0L

    fun code(ctx: Context): String = PipLink.prefs(ctx).getString("farCode", "") ?: ""

    /** "off" (no code, or Pip is not here), "connecting", "on" (the server), "peer" (the friend is there too). */
    fun state(): String = if (wire == null) "off" else if (!up) "connecting" else if (peer) "peer" else "on"

    /**
     * What Pip says it shares with its friend ("" nothing). A friend from before the secret keeps the code typed in
     * then; with no friend any more, there is none.
     */
    fun fromPip(ctx: Context, said: String, hasFriend: Boolean) {
        val clean = FarWire.clean(said)
        main.post {
            val old = code(ctx)
            val now = if (clean.isNotEmpty()) clean else if (hasFriend) old else ""
            if (now == old) return@post
            stop(true) // what the broker keeps under the old one goes
            PipLink.prefs(ctx).edit().putString("farCode", now).apply()
            start()
        }
    }

    /** Pip came onto the link, or left it. */
    fun link(ctx: Context?, on: Boolean) {
        main.post {
            if (on) {
                app = ctx?.applicationContext
                told = 0
                start()
                if (up) tell()
                main.removeCallbacks(every)
                main.postDelayed(every, 30_000)
            } else {
                main.removeCallbacks(every)
                stop(false)
                app = null
            }
        }
    }

    /** Pip's marker, for the friend. */
    fun marker(m: String) {
        main.post {
            val w = wire ?: return@post
            io.execute { w.marker(m) }
        }
    }

    fun tick() {
        main.post {
            val now = SystemClock.elapsedRealtime()
            val w = wire
            if (w == null) { start(); return@post }
            if (!up) return@post
            if (now - pinged >= 25_000) { pinged = now; io.execute { w.ping() } }
            if (now - told >= 60_000) tell()
        }
    }

    private val every = object : Runnable {
        override fun run() {
            tick()
            main.postDelayed(this, 30_000)
        }
    }

    private val again = Runnable { start() }

    private fun tell() {
        told = SystemClock.elapsedRealtime()
        PipLink.send(if (up) "far on ${if (peer) 1 else 0}" else "far off")
    }

    private fun who(ctx: Context): String {
        val p = PipLink.prefs(ctx)
        return p.getString("farWho", null)
            ?: java.util.UUID.randomUUID().toString().take(8).also { p.edit().putString("farWho", it).apply() }
    }

    private fun start() {
        val ctx = app ?: return
        val code = code(ctx)
        if (wire != null || code.isEmpty()) return
        main.removeCallbacks(again)
        var mine: FarWire? = null
        val w = FarWire(code, who(ctx), object : FarWire.Listener {
            private fun now(f: () -> Unit) { main.post { if (wire === mine) f() } }
            override fun up() = now {
                up = true
                PipLink.send("far off") // then on: Pip says where it is again, what it said into a broken link was lost
                tell()
                PipLink.changed()
            }
            override fun peer(there: Boolean) = now { peer = there; tell(); PipLink.changed() }
            override fun marker(hex: String) = now { PipLink.send("far $hex") }
        })
        mine = w
        wire = w
        Thread {
            try { w.run() } catch (e: Exception) { Log.w("PipFar", "the relay: $e") } // no network, the server gone: again soon
            main.post {
                if (wire !== w) return@post
                wire = null
                up = false
                peer = false
                tell()
                PipLink.changed()
                main.postDelayed(again, 10_000)
            }
        }.start()
        PipLink.changed()
    }

    private fun stop(forget: Boolean) {
        main.removeCallbacks(again)
        val w = wire ?: return
        wire = null
        val was = up
        up = false
        peer = false
        io.execute { w.close(forget) }
        if (was) tell()
        PipLink.changed()
    }
}
