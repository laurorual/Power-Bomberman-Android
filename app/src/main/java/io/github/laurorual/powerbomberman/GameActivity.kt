// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.app.Activity
import android.os.Bundle
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.Toast
import kotlin.math.max
import kotlin.math.min

class GameActivity : Activity(), SurfaceHolder.Callback, Game.Screen {
    private lateinit var picture: SurfaceView
    private lateinit var text: TextCatcher

    override fun onCreate(b: Bundle?) {
        super.onCreate(b)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        window.attributes = window.attributes.apply { layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES }
        picture = SurfaceView(this).apply { holder.addCallback(this@GameActivity) }
        text = TextCatcher(this)
        setContentView(FrameLayout(this).apply { addView(picture); addView(text, 1, 1); addView(TouchView(context)) })
        Game.screen = this
    }

    override fun onDestroy() { if (Game.screen === this) Game.screen = null; super.onDestroy() }
    override fun onResume() { super.onResume(); Native.signal(CONT) }
    override fun onPause() { super.onPause(); Pads.releaseAll() }
    override fun onStop() { super.onStop(); if (Game.running && !isFinishing) Native.signal(STOP) }

    override fun onWindowFocusChanged(on: Boolean) {
        super.onWindowFocusChanged(on)
        if (!on) return
        if (android.os.Build.VERSION.SDK_INT >= 30) window.insetsController?.apply {
            hide(WindowInsets.Type.systemBars())
            systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        } else @Suppress("DEPRECATION") {
            window.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_FULLSCREEN
        }
    }

    override fun surfaceCreated(h: SurfaceHolder) {}
    override fun surfaceDestroyed(h: SurfaceHolder) = Native.surface(null, 0, 0, 0, 0)
    override fun surfaceChanged(h: SurfaceHolder, f: Int, w: Int, ht: Int) {
        if (w < ht) return              // still upright: another change follows
        Native.surface(h.surface, 0, 0, w, ht)
        val lines = min(1080, min(w, ht))
        val extra = intent.getStringArrayExtra("env")?.associate { it.substringBefore('=') to it.substringAfter('=') } ?: emptyMap()
        if (!Game.start(this, max(w, ht) * lines / min(w, ht) and 1.inv(), lines, extra)) { Toast.makeText(this, R.string.no_game, Toast.LENGTH_LONG).show(); finish() }
    }

    override fun wantText(on: Boolean, chat: Boolean) = text.open(on)
    override fun ended(code: Int) {
        if (code != 0) Toast.makeText(this, getString(R.string.game_crashed, code), Toast.LENGTH_LONG).show()
        finish()
    }

    private companion object { const val CONT = 18; const val STOP = 19 }
}
