// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.text.InputType
import android.view.KeyEvent
import android.view.View
import android.view.inputmethod.BaseInputConnection
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputConnection
import android.view.inputmethod.InputMethodManager

/** Gives the phone's keyboard something to write to while the game waits for text; each letter goes on as a key press. */
class TextCatcher(c: Context) : View(c) {
    private val main = Handler(Looper.getMainLooper())
    private var at = 0L         // the game reads its keyboard once per step: one key every other step


    fun open(on: Boolean) {
        val keyboard = context.getSystemService(InputMethodManager::class.java)
        isFocusable = on; isFocusableInTouchMode = on     // else a stray key would open the keyboard
        if (on) { requestFocus(); keyboard.showSoftInput(this, 0) }
        else { keyboard.hideSoftInputFromWindow(windowToken, 0); clearFocus() }
    }

    fun confirm() = press(ENTER)
    fun cancel() = press(ESCAPE)
    /** Back closes the keyboard, and with it what the game was asking. */
    override fun onKeyPreIme(code: Int, e: KeyEvent): Boolean {
        if (code == KeyEvent.KEYCODE_BACK && e.action == KeyEvent.ACTION_UP) cancel()
        return super.onKeyPreIme(code, e)
    }

    override fun onCheckIsTextEditor() = true
    override fun onCreateInputConnection(out: EditorInfo): InputConnection {
        // no suggestions: with them a keyboard keeps the word to itself until it is finished
        out.inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
        out.imeOptions = EditorInfo.IME_ACTION_DONE or EditorInfo.IME_FLAG_NO_FULLSCREEN or EditorInfo.IME_FLAG_NO_EXTRACT_UI
        return object : BaseInputConnection(this, false) {
            private var composing = ""
            override fun commitText(t: CharSequence, pos: Int): Boolean { replace(t.toString()); composing = ""; return true }
            override fun setComposingText(t: CharSequence, pos: Int): Boolean { replace(t.toString()); composing = t.toString(); return true }
            override fun finishComposingText(): Boolean { composing = ""; return true }
            override fun deleteSurroundingText(before: Int, after: Int): Boolean { repeat(before) { press(BACKSPACE) }; return true }
            override fun performEditorAction(action: Int): Boolean { press(ENTER); return true }
            override fun sendKeyEvent(e: KeyEvent) = key(e)
            private fun replace(new: String) {
                val same = composing.commonPrefixWith(new).length
                repeat(composing.length - same) { press(BACKSPACE) }
                new.drop(same).forEach { type(it) }
            }
        }
    }

    fun key(e: KeyEvent): Boolean {
        if (e.action == KeyEvent.ACTION_DOWN) when (e.keyCode) {
            KeyEvent.KEYCODE_DEL -> press(BACKSPACE)
            KeyEvent.KEYCODE_ENTER -> press(ENTER)
            else -> if (e.unicodeChar != 0) type(e.unicodeChar.toChar())
        }
        return true
    }

    /** The game reads a US keyboard: letters lose their accents, what has no key is left out. */
    private fun type(ch: Char) {
        val c = java.text.Normalizer.normalize(ch.toString(), java.text.Normalizer.Form.NFD)[0]
        when {
            c in 'a'..'z' -> press(4 + (c - 'a'))
            c in 'A'..'Z' -> press(4 + (c - 'A'), true)
            c == '\n' -> press(ENTER)
            c == ' ' -> press(44)
            else -> {
                var i = PLAIN.indexOf(c)
                if (i >= 0) press(CODES[i]) else { i = SHIFTED.indexOf(c); if (i >= 0) press(CODES[i], true) }
            }
        }
    }

    private fun press(code: Int, shift: Boolean = false) {
        val now = android.os.SystemClock.uptimeMillis()
        at = maxOf(at, now)
        val mods = if (shift) 1 else 0
        main.postAtTime({ Native.send(Native.KEY, code, 1, mods, 0) }, at)
        main.postAtTime({ Native.send(Native.KEY, code, 0, mods, 0) }, at + 35)
        at += 70
    }

    private companion object {
        const val ENTER = 40
        const val ESCAPE = 41
        const val BACKSPACE = 42
        const val PLAIN = "1234567890-=[]\\;'`,./"
        const val SHIFTED = "!@#$%^&*()_+{}|:\"~<>?"
        val CODES = intArrayOf(30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 45, 46, 47, 48, 49, 51, 52, 53, 54, 55, 56)
    }
}
