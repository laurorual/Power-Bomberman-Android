// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

/** The pads that pbshim shows the game (android.c, setup.c), in Linux event codes. Pad 0 is player 1: touch and the first real pad. */
object Pads {
    private const val EV_KEY = 1
    private const val EV_ABS = 3
    private val held = Array(4) { HashSet<Int>() }
    private val dir = Array(4) { intArrayOf(0, 0) }
    private val there = booleanArrayOf(true, false, false, false)

    /** While the game waits for text its buttons do nothing there: A and B go to this instead. */
    var typing: ((Key) -> Unit)? = null

    fun button(pad: Int, key: Key, down: Boolean) {
        val t = typing
        if (t != null && down) t(key) else button(pad, key.code, down)
    }
    private fun button(pad: Int, code: Int, down: Boolean) {
        if (if (down) held[pad].add(code) else held[pad].remove(code)) Native.send(Native.PAD, pad, EV_KEY, code, if (down) 1 else 0)
    }

    /** The direction as the pad's hat, -1 to 1 each. */
    fun direction(pad: Int, x: Int, y: Int) {
        val d = dir[pad]
        for (i in if (x != 0) intArrayOf(0, 1) else intArrayOf(1, 0)) {
            val v = if (i == 0) x else y
            if (d[i] != v) { d[i] = v; Native.send(Native.PAD, pad, EV_ABS, 0x10 + i, v) }
        }
    }

    fun plug(pad: Int, on: Boolean) {
        if (pad == 0 || there[pad] == on) return
        if (!on) release(pad)
        there[pad] = on
        Native.send(Native.PLUG, pad, if (on) 1 else 0, 0, 0)
    }
    /** How many the game finds at its start. */
    fun count() = there.indexOfLast { it } + 1

    private fun release(p: Int) { held[p].toList().forEach { button(p, it, false) }; direction(p, 0, 0) }
    fun releaseAll() = (0..3).forEach { release(it) }
    /** A new game knows of nothing held. */
    fun forget() { held.forEach { it.clear() }; dir.forEach { it.fill(0) } }
}
