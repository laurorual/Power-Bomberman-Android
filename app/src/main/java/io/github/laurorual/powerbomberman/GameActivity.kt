// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.media.AudioManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.view.Gravity
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.ViewGroup
import android.view.Window
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.TextView
import android.widget.Toast
import io.github.laurorual.powerbomberman.Ui.dp
import io.github.laurorual.powerbomberman.Ui.put
import kotlin.math.min

/** The game's picture, the controls over it, and the menu behind the Back button. */
class GameActivity : Activity(), SurfaceHolder.Callback, Game.Screen {
    private lateinit var s: Settings
    private lateinit var picture: SurfaceView
    private lateinit var text: TextCatcher
    private lateinit var touch: TouchView
    private lateinit var status: TextView
    private lateinit var pads: PadInput
    private var menu: View? = null
    private var typing = false
    private var chatting = false
    private var quitting = false
    private var seen = false                    // on the screen, and not only behind something of ours
    private val main = Handler(Looper.getMainLooper())

    override fun attachBaseContext(c: Context) = super.attachBaseContext(Settings.localized(c))

    override fun onCreate(b: Bundle?) {
        super.onCreate(b)
        s = Settings(this)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        window.attributes = window.attributes.apply { layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES }
        volumeControlStream = AudioManager.STREAM_MUSIC
        picture = SurfaceView(this).apply { holder.addCallback(this@GameActivity) }
        text = TextCatcher(this)
        touch = TouchView(this, s.layout, s.vibrate) { openMenu() }
        pads = PadInput(this, { if (!touch.hidden) touch.hidden = true }, { openMenu() }) { last ->
            // a pad ran out of battery or went out of reach: the touch buttons are back, and the match waits
            if (last) touch.hidden = false
            if (!Game.online && Native.frames() > 0) openMenu()
        }
        status = Ui.text(this, getString(R.string.opening), 16f).apply { gravity = Gravity.CENTER; setPadding(dp(18), dp(10), dp(18), dp(10)); setBackgroundColor(0xb0000000.toInt()) }
        setContentView(FrameLayout(this).apply {
            setBackgroundColor(Color.BLACK)
            addView(picture); addView(text, 1, 1); addView(touch)
            addView(status, FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL).apply { bottomMargin = dp(14) })
        })
        if (Build.VERSION.SDK_INT >= 30) window.decorView.setOnApplyWindowInsetsListener { v, i -> lift(i.getInsets(WindowInsets.Type.ime()).bottom); v.onApplyWindowInsets(i) }
        // each movement at once, not collected until the next frame: less delay
        if (Build.VERSION.SDK_INT >= 30) { touch.requestUnbufferedDispatch(InputDevice.SOURCE_CLASS_POINTER); window.decorView.requestUnbufferedDispatch(InputDevice.SOURCE_CLASS_JOYSTICK) }
        Game.screen = this
        watch.run()
    }

    override fun onDestroy() {
        main.removeCallbacksAndMessages(null)
        if (Game.screen === this) { Game.screen = null; Pads.typing = null }
        super.onDestroy()
    }
    override fun onStart() { super.onStart(); seen = true; touch.layout = s.layout; touch.invalidate(); freeze() }
    override fun onResume() { super.onResume(); pads.start() }
    override fun onPause() { super.onPause(); pads.stop(); touch.releaseAll(); Pads.releaseAll() }
    override fun onStop() { super.onStop(); seen = false; freeze() }
    override fun onWindowFocusChanged(on: Boolean) { super.onWindowFocusChanged(on); if (on) fullscreen(window) }

    /** Out of sight the game stands still; behind the menu too, but not in an online room, where the others go on. */
    private fun freeze() = Game.freeze(!quitting && (!seen || (menu != null && !Game.online)))

    /** The first start takes minutes, and says so. */
    private val watch = object : Runnable {
        override fun run() {
            val n = Files.stages(this@GameActivity)
            val first = n < Files.STAGES
            touch.visibility = if (first || Native.frames() == 0L) View.INVISIBLE else View.VISIBLE
            status.text = if (first) getString(R.string.first_start, n, Files.STAGES) else getString(if (quitting) R.string.saving else R.string.opening)
            status.visibility = if (first || quitting || Native.frames() == 0L) View.VISIBLE else View.GONE
            main.postDelayed(this, if (status.visibility == View.VISIBLE) 500 else 2000)
        }
    }

    // ---- the picture ----
    override fun surfaceCreated(h: SurfaceHolder) {}
    override fun surfaceDestroyed(h: SurfaceHolder) = Native.surface(null, 0, 0, 0, 0)
    override fun surfaceChanged(h: SurfaceHolder, f: Int, w: Int, ht: Int) {
        if (w < ht) return              // still upright: another change follows
        // the game draws at 16:9 at most; on a squarer screen at the screen's own shape
        val wide = w * 9 > ht * 16
        val pw = if (wide && !s.fill) ht * 16 / 9 else w
        Native.surface(h.surface, (w - pw) / 2, 0, (w + pw) / 2, ht)
        val lines = min(1080, ht)
        val columns = (if (wide) lines * 16 / 9 else w * lines / ht) and 1.inv()
        val extra = intent.getStringArrayExtra("env")?.associate { it.substringBefore('=') to it.substringAfter('=') } ?: emptyMap()
        if (!Game.start(this, columns, lines, extra)) { Toast.makeText(this, R.string.no_game, Toast.LENGTH_LONG).show(); finish() }
        else freeze()
    }

    // ---- input ----
    override fun dispatchKeyEvent(e: KeyEvent): Boolean {
        if (menu != null) {
            if (e.keyCode == KeyEvent.KEYCODE_BUTTON_B || e.keyCode == KeyEvent.KEYCODE_BUTTON_MODE) { if (e.action == KeyEvent.ACTION_DOWN && e.repeatCount == 0) closeMenu(); return true }
            return super.dispatchKeyEvent(e)
        }
        if (typing && e.isPrintingKey || typing && (e.keyCode == KeyEvent.KEYCODE_ENTER || e.keyCode == KeyEvent.KEYCODE_DEL || e.keyCode == KeyEvent.KEYCODE_SPACE)) return text.key(e)
        return pads.key(e) || super.dispatchKeyEvent(e)
    }
    override fun dispatchGenericMotionEvent(e: MotionEvent) = (menu == null && pads.motion(e)) || super.dispatchGenericMotionEvent(e)

    override fun wantText(on: Boolean, chat: Boolean) {
        typing = on; chatting = chat
        Pads.typing = if (on) { k -> if (k == Key.A || k == Key.START) text.confirm() else if (k == Key.B) text.cancel() } else null
        text.open(on)
        lift(0)
    }
    /** The picture goes up as far as the keyboard hides what is being written: the middle of it, or the chat's line at the bottom. */
    private fun lift(keyboard: Int) {
        val h = picture.height
        val need = if (chatting) keyboard else maxOf(0, h * 6 / 10 - (h - keyboard))
        picture.translationY = if (typing && keyboard > 0) -need.toFloat() else 0f
    }

    // ---- the menu ----
    @Deprecated("Deprecated in Java")
    override fun onBackPressed() { if (menu == null) openMenu() else closeMenu() }

    private fun openMenu() {
        if (menu != null || quitting) return
        touch.releaseAll(); Pads.releaseAll()
        val first = Ui.button(this, getString(R.string.resume), true) { closeMenu() }
        menu = FrameLayout(this).apply {
            setBackgroundColor(0xb0000000.toInt())
            isClickable = true
            setOnClickListener { closeMenu() }
            addView(Ui.card(context) {
                isClickable = true
                addView(Ui.text(context, getString(if (Game.online) R.string.menu_online else R.string.paused), 20f, bold = true).apply { gravity = Gravity.CENTER })
                put(first, 14)
                put(Ui.button(context, getString(R.string.edit_touch)) { startActivity(Intent(context, EditorActivity::class.java)) })
                put(Ui.button(context, getString(R.string.save_quit)) { quit() })
            }, FrameLayout.LayoutParams(dp(340), ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER))
        }
        addContentView(menu, ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))
        first.requestFocus()
        freeze()
    }
    private fun closeMenu() {
        menu?.let { (it.parent as ViewGroup).removeView(it) }
        menu = null
        freeze()
    }

    /** The game saves when its window is closed. */
    private fun quit() {
        quitting = true
        closeMenu()
        main.removeCallbacks(watch); watch.run()
        Native.send(Native.QUIT, 0, 0, 0, 0)
        main.postDelayed({ Native.signal(KILL) }, 8000)
    }
    override fun ended(code: Int) {
        if (code != 0 && !quitting) Toast.makeText(this, getString(R.string.game_crashed, code), Toast.LENGTH_LONG).show()
        finish()
    }

    companion object {
        private const val KILL = 9
        fun fullscreen(w: Window) {
            if (Build.VERSION.SDK_INT >= 30) w.insetsController?.apply {
                hide(WindowInsets.Type.systemBars())
                systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            } else @Suppress("DEPRECATION") {
                w.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_FULLSCREEN or
                    View.SYSTEM_UI_FLAG_LAYOUT_STABLE or View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
            }
        }
    }
}
