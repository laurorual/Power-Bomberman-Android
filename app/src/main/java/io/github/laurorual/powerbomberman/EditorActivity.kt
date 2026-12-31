// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.app.Activity
import android.content.Context
import android.os.Bundle
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.view.ViewGroup
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.SeekBar
import android.widget.TextView
import io.github.laurorual.powerbomberman.Ui.dp
import io.github.laurorual.powerbomberman.Ui.put
import io.github.laurorual.powerbomberman.Ui.share

/** Moves, sizes and hides the touch controls. Everything is kept as it is changed. */
class EditorActivity : Activity() {
    private lateinit var s: Settings
    private lateinit var view: TouchView
    private lateinit var size: SeekBar
    private lateinit var sizeName: TextView
    private lateinit var toggle: TextView

    override fun attachBaseContext(c: Context) = super.attachBaseContext(Settings.localized(c))

    override fun onCreate(b: Bundle?) {
        super.onCreate(b)
        s = Settings(this)
        view = TouchView(this, s.layout, false) {}.apply { editing = true; onChosen = { chosen() } }
        val panel = Ui.card(this) {
            setPadding(dp(14), dp(10), dp(14), dp(12))
            put(Ui.row(context) {
                share(Ui.button(context, getString(R.string.preset_simple)) { preset(Layout.Preset.SIMPLE) })
                share(Ui.button(context, getString(R.string.preset_full)) { preset(Layout.Preset.FULL) })
                share(Ui.button(context, getString(R.string.preset_left)) { preset(Layout.Preset.LEFT) })
            }, 0)
            put(slider(getString(R.string.opacity), 10, 100, view.layout.opacity) { view.layout.opacity = it; view.invalidate() }, 6)
            val (r, bar, name) = sliderParts(getString(R.string.size), 40, 300, 100) { v -> view.chosen?.let { view.resize(it, v / 1000f) } }
            size = bar; sizeName = name
            put(r, 2)
            put(Ui.row(context) {
                toggle = share(Ui.button(context, "") { view.chosen?.let { if (it.id != Layout.MENU) it.on = !it.on; view.invalidate(); chosen() } })
                val stick = Ui.button(context, "") {}
                fun name() { stick.text = getString(if (view.layout.fixed) R.string.stick_fixed else R.string.stick_floating) }
                stick.setOnClickListener { view.layout.fixed = !view.layout.fixed; name() }
                name()
                share(stick)
                share(Ui.button(context, getString(R.string.done)) { finish() })
            }, 6)
        }
        setContentView(FrameLayout(this).apply {
            background = Ui.night
            addView(view)
            addView(panel, FrameLayout.LayoutParams(minOf(dp(430), resources.displayMetrics.run { maxOf(widthPixels, heightPixels) } * 6 / 10), ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP or Gravity.CENTER_HORIZONTAL).apply { topMargin = dp(8) })
            addView(Ui.text(context, getString(R.string.editor_hint), 14f, Ui.SOFT).apply { gravity = Gravity.CENTER },
                FrameLayout.LayoutParams(dp(300), ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL).apply { bottomMargin = dp(10) })
        })
        view.chosen = view.layout["A"]
        chosen()
    }

    private fun slider(name: String, min: Int, max: Int, now: Int, set: (Int) -> Unit) = sliderParts(name, min, max, now, set).first
    private fun sliderParts(name: String, min: Int, max: Int, now: Int, set: (Int) -> Unit): Triple<View, SeekBar, TextView> {
        val label = Ui.text(this, name, 14f)
        val bar = SeekBar(this).apply {
            this.min = min; this.max = max; progress = now
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(b: SeekBar, v: Int, user: Boolean) { if (user) set(v) }
                override fun onStartTrackingTouch(b: SeekBar) {}
                override fun onStopTrackingTouch(b: SeekBar) {}
            })
        }
        return Triple(Ui.row(this) {
            addView(label, LinearLayout.LayoutParams(dp(130), ViewGroup.LayoutParams.WRAP_CONTENT))
            addView(bar, LinearLayout.LayoutParams(0, dp(36), 1f))
        }, bar, label)
    }

    private fun chosen() {
        val i = view.chosen
        val name = when (i?.id) { null -> ""; Layout.STICK -> getString(R.string.stick); Layout.MENU -> getString(R.string.menu); else -> i.id }
        size.isEnabled = i != null
        if (i != null) size.progress = (i.r * 1000).toInt()
        sizeName.text = getString(R.string.size) + if (name.isEmpty()) "" else ": $name"
        toggle.isEnabled = i != null && i.id != Layout.MENU         // the way out stays
        toggle.text = getString(if (i?.on != false) R.string.hide else R.string.show)
    }

    private fun preset(p: Layout.Preset) {
        val l = Layout.preset(p).apply { opacity = view.layout.opacity; fixed = view.layout.fixed }
        view.layout = l
        view.chosen = l["A"]
        view.invalidate()
        chosen()
    }

    // a pad moves the chosen control
    override fun onKeyDown(code: Int, e: KeyEvent): Boolean {
        if (code == KeyEvent.KEYCODE_BUTTON_B) { finish(); return true }
        return super.onKeyDown(code, e)
    }
    override fun onPause() { super.onPause(); s.layout = view.layout }
    override fun onWindowFocusChanged(on: Boolean) { super.onWindowFocusChanged(on); if (on) GameActivity.fullscreen(window) }
}
