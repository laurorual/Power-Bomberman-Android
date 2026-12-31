// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

/** What the game's buttons are on the pads that pbshim shows it (android.c, setup.c), as Linux event codes. */
object Pads {
    const val A = 0x130; const val B = 0x131; const val D = 0x133; const val C = 0x134
    const val L = 0x136; const val R = 0x137; const val CHAT = 0x13a; const val START = 0x13b

    private const val EV_KEY = 1
    private const val EV_ABS = 3
    private val held = Array(4) { HashSet<Int>() }
    private val dir = Array(4) { intArrayOf(0, 0) }

    fun button(pad: Int, code: Int, down: Boolean) {
        if (if (down) held[pad].add(code) else held[pad].remove(code)) Native.send(Native.PAD, pad, EV_KEY, code, if (down) 1 else 0)
    }

    /** The direction as the pad's hat, -1 to 1 each. The new axis goes down before the old one goes up. */
    fun direction(pad: Int, x: Int, y: Int) {
        val d = dir[pad]
        val order = if (x != 0) intArrayOf(0, 1) else intArrayOf(1, 0)
        for (i in order) {
            val v = if (i == 0) x else y
            if (d[i] != v) { d[i] = v; Native.send(Native.PAD, pad, EV_ABS, 0x10 + i, v) }
        }
    }

    fun releaseAll() {
        for (p in 0..3) { held[p].toList().forEach { button(p, it, false) }; direction(p, 0, 0) }
    }
}
