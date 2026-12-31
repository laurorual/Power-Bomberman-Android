// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.content.Context
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.Drawable
import android.graphics.drawable.RippleDrawable
import android.graphics.drawable.StateListDrawable
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.TextView

/** The app's look: a few building blocks, all of which a gamepad can reach (the one in focus has a bright edge). */
object Ui {
    // the flame's yellow, orange and dark brown are those of the game's icon; the greens are the stage's floor, by night
    const val NIGHT = 0xff0d2720.toInt()
    const val CARD = 0xff174034.toInt()
    const val LINE = 0xff28594a.toInt()
    const val SUN = 0xfff8c800.toInt()
    const val FLAME = 0xfff87800.toInt()
    const val INK = 0xff701800.toInt()
    const val SOFT = 0xffb4cfc4.toInt()
    const val RED = 0xffff9a7a.toInt()

    fun Context.dp(v: Int) = (v * resources.displayMetrics.density + .5f).toInt()

    /** The floor of a stage with the lights off. */
    val night: Drawable get() = Floor(48, NIGHT, 0xff102d25.toInt())

    fun letters(c: Context): Typeface = face ?: c.resources.getFont(R.font.jersey).also { face = it }
    private var face: Typeface? = null

    fun back(c: Context, fill: Int, edge: Int = 0, step: Int = 3) = RippleDrawable(ColorStateList.valueOf(0x40ffffff), StateListDrawable().apply {
        addState(intArrayOf(android.R.attr.state_focused), Block(c.dp(step), fill, edge, Color.WHITE))
        addState(intArrayOf(), Block(c.dp(step), fill, edge, 0))
    }, Block(c.dp(step), Color.WHITE, 0, 0))

    fun column(c: Context, build: LinearLayout.() -> Unit) = LinearLayout(c).apply { orientation = LinearLayout.VERTICAL; build() }
    fun row(c: Context, build: LinearLayout.() -> Unit) = LinearLayout(c).apply { orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL; build() }

    /** Below the last one, over the whole width. */
    fun <T : View> LinearLayout.put(v: T, top: Int = 12, height: Int = ViewGroup.LayoutParams.WRAP_CONTENT): T {
        addView(v, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, height).apply { topMargin = context.dp(top) })
        return v
    }
    /** Beside the last one, with an equal share of the width. */
    fun <T : View> LinearLayout.share(v: T, gap: Int = 10): T {
        addView(v, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f).apply { if (childCount > 0) marginStart = context.dp(gap) })
        return v
    }

    fun text(c: Context, s: CharSequence, size: Float = 16f, color: Int = Color.WHITE, bold: Boolean = false) = TextView(c).apply {
        text = s; textSize = size; setTextColor(color); setLineSpacing(0f, 1.12f)
        if (bold) typeface = Typeface.create("sans-serif", Typeface.BOLD)
    }
    /** Names of pages and of groups, in the letters of a scoreboard. */
    fun heading(c: Context, s: CharSequence, size: Float = 26f, color: Int = Color.WHITE) = TextView(c).apply {
        text = s; textSize = size; setTextColor(color); typeface = letters(c); includeFontPadding = false
    }

    fun button(c: Context, s: CharSequence, main: Boolean = false, tap: () -> Unit) = Button(c).apply {
        text = s; isAllCaps = false; stateListAnimator = null
        textSize = if (main) 27f else 16f
        typeface = if (main) letters(c) else Typeface.create("sans-serif", Typeface.BOLD)
        setTextColor(ColorStateList(arrayOf(intArrayOf(-android.R.attr.state_enabled), intArrayOf()), intArrayOf(0x80ffffff.toInt(), if (main) INK else Color.WHITE)))
        background = back(c, if (main) SUN else LINE, if (main) FLAME else 0xff1c4639.toInt())
        minHeight = c.dp(if (main) 60 else 50)
        setPadding(c.dp(16), c.dp(6), c.dp(16), c.dp(9))
        setOnClickListener { tap() }
    }

    /** Things that belong together, one below the other on one panel. */
    fun group(c: Context, build: LinearLayout.() -> Unit) = column(c) {
        background = Block(c.dp(3), CARD, 0, 0)
        build()
        for (n in childCount - 1 downTo 1) addView(View(c).apply { setBackgroundColor(LINE) }, n,
            LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, c.dp(1)).apply { marginStart = c.dp(16); marginEnd = c.dp(16) })
    }
    fun <T : View> LinearLayout.line(v: T): T { addView(v, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT)); return v }

    /** A title with a line under it, all of it one button; for a group. */
    fun entry(c: Context, title: CharSequence, sub: CharSequence?, value: CharSequence? = null, icon: Array<String>? = null, tap: () -> Unit) = row(c) {
        background = back(c, CARD)
        isFocusable = true; isClickable = true
        minimumHeight = c.dp(62)
        setPadding(c.dp(16), c.dp(10), c.dp(16), c.dp(10))
        if (icon != null) addView(View(c).apply { background = Pixels(icon) }, LinearLayout.LayoutParams(c.dp(28), c.dp(28)).apply { marginEnd = c.dp(16) })
        addView(column(c) {
            addView(text(c, title, 17f, bold = true))
            if (sub != null) addView(text(c, sub, 14f, SOFT).apply { tag = "sub" })
        }, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        if (value != null) addView(text(c, value, 16f, SUN, true).apply { gravity = Gravity.END; tag = "value"; setPadding(c.dp(12), 0, 0, 0) })
        setOnClickListener { tap() }
    }
    fun value(entry: View, s: CharSequence) { entry.findViewWithTag<TextView>("value").text = s }

    fun card(c: Context, build: LinearLayout.() -> Unit) = column(c) {
        background = Block(c.dp(3), CARD, 0, 0)
        setPadding(c.dp(18), c.dp(16), c.dp(18), c.dp(18))
        build()
    }
}
