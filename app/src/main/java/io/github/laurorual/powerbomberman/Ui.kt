// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.content.Context
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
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
    const val NIGHT = 0xff10142b.toInt()
    const val CARD = 0xff1f2750.toInt()
    const val LINE = 0xff35407a.toInt()
    const val SUN = 0xffffc93c.toInt()
    const val INK = 0xff1a1530.toInt()
    const val SOFT = 0xffb5bde0.toInt()
    const val RED = 0xffff7b6e.toInt()

    fun Context.dp(v: Int) = (v * resources.displayMetrics.density + .5f).toInt()

    val night get() = GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, intArrayOf(0xff1b2350.toInt(), NIGHT))

    private fun shape(c: Context, fill: Int, edge: Int, width: Int, radius: Int) =
        GradientDrawable().apply { setColor(fill); cornerRadius = c.dp(radius).toFloat(); if (width > 0) setStroke(c.dp(width), edge) }

    fun back(c: Context, fill: Int, radius: Int = 16, edge: Int = 0) = RippleDrawable(ColorStateList.valueOf(0x40ffffff), StateListDrawable().apply {
        addState(intArrayOf(android.R.attr.state_focused), shape(c, fill, Color.WHITE, 3, radius))
        addState(intArrayOf(), shape(c, fill, edge, if (edge != 0) 1 else 0, radius))
    }, null)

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

    fun button(c: Context, s: CharSequence, main: Boolean = false, tap: () -> Unit) = Button(c).apply {
        text = s; isAllCaps = false; stateListAnimator = null
        textSize = if (main) 22f else 16f
        typeface = Typeface.create("sans-serif", Typeface.BOLD)
        setTextColor(ColorStateList(arrayOf(intArrayOf(-android.R.attr.state_enabled), intArrayOf()), intArrayOf(0x80ffffff.toInt(), if (main) INK else Color.WHITE)))
        background = back(c, if (main) SUN else CARD, if (main) 20 else 16, if (main) 0 else LINE)
        minHeight = c.dp(if (main) 72 else 52)
        setPadding(c.dp(16), c.dp(8), c.dp(16), c.dp(8))
        setOnClickListener { tap() }
    }

    /** A title with a line under it, all of it one button. */
    fun entry(c: Context, title: CharSequence, sub: CharSequence?, value: CharSequence? = null, tap: () -> Unit) = row(c) {
        background = back(c, CARD, 16, LINE)
        isFocusable = true; isClickable = true
        minimumHeight = c.dp(64)
        setPadding(c.dp(18), c.dp(12), c.dp(18), c.dp(12))
        addView(column(c) {
            addView(text(c, title, 17f, bold = true))
            if (sub != null) addView(text(c, sub, 14f, SOFT).apply { tag = "sub" })
        }, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        if (value != null) addView(text(c, value, 16f, SUN, true).apply { gravity = Gravity.END; tag = "value"; setPadding(c.dp(12), 0, 0, 0) })
        setOnClickListener { tap() }
    }
    fun value(entry: View, s: CharSequence) { entry.findViewWithTag<TextView>("value").text = s }

    fun card(c: Context, build: LinearLayout.() -> Unit) = column(c) {
        background = shape(c, CARD, LINE, 1, 18)
        setPadding(c.dp(18), c.dp(16), c.dp(18), c.dp(18))
        build()
    }
}
