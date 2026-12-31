// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.view.Surface

/** native/pbhost/app.c: the game's process, its picture and the messages to it (proto.h). */
object Native {
    interface Listener {
        fun onMessage(type: Int, a: Int, b: Int, text: String)
        fun onExit(code: Int)
    }

    const val WANT_TEXT = 3
    const val NOTE = 4
    const val NOTE_ONLINE = 1
    const val NOTE_END = 2
    const val NOTE_HELD = 3
    const val PAD = 33
    const val PLUG = 34
    const val KEY = 35
    const val QUIT = 36
    const val HOLD = 37

    init { System.loadLibrary("pbapp") }

    /** The process, or 0. Its listener is called on a thread of its own and is the same for the app's whole life. */
    @JvmStatic external fun start(argv: Array<String>, env: Array<String>, dir: String, log: String, listener: Listener): Int
    @JvmStatic external fun send(type: Int, a: Int, b: Int, c: Int, d: Int)
    @JvmStatic external fun signal(sig: Int)
    @JvmStatic external fun surface(surface: Surface?, left: Int, top: Int, right: Int, bottom: Int)
    @JvmStatic external fun frames(): Long
}
