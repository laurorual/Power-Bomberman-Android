// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.animation.ValueAnimator
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorFilter
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PixelFormat
import android.graphics.drawable.Drawable
import android.view.animation.DecelerateInterpolator
import android.widget.Button
import io.github.laurorual.powerbomberman.Ui.dp
import kotlin.math.abs
import kotlin.math.ceil
import kotlin.math.min

// The launcher's drawings. All made here, in the game's manner (tiles of 16 pixels), none taken from it.

abstract class Flat : Drawable() {
    protected val pen = Paint()
    override fun setAlpha(a: Int) { pen.alpha = a }
    override fun setColorFilter(f: ColorFilter?) { pen.colorFilter = f }
    @Deprecated("Deprecated in Java") override fun getOpacity() = PixelFormat.TRANSLUCENT
    protected fun Canvas.box(x: Float, y: Float, w: Float, h: Float, c: Int) { pen.color = c; drawRect(x, y, x + w, y + h, pen) }
}

/** A panel with corners in steps of one pixel; `edge` is the shade along its foot, `ring` the frame of the one in focus. */
class Block(private val u: Int, private val fill: Int, private val edge: Int, private val ring: Int) : Flat() {
    private val path = Path()
    private fun shape(i: Float) {
        val p = u.toFloat(); val b = bounds
        val l = b.left + i; val t = b.top + i; val r = b.right - i; val o = b.bottom - i
        path.reset()
        path.moveTo(l, t + 2 * p); path.lineTo(l + p, t + 2 * p); path.lineTo(l + p, t + p); path.lineTo(l + 2 * p, t + p); path.lineTo(l + 2 * p, t)
        path.lineTo(r - 2 * p, t); path.lineTo(r - 2 * p, t + p); path.lineTo(r - p, t + p); path.lineTo(r - p, t + 2 * p); path.lineTo(r, t + 2 * p)
        path.lineTo(r, o - 2 * p); path.lineTo(r - p, o - 2 * p); path.lineTo(r - p, o - p); path.lineTo(r - 2 * p, o - p); path.lineTo(r - 2 * p, o)
        path.lineTo(l + 2 * p, o); path.lineTo(l + 2 * p, o - p); path.lineTo(l + p, o - p); path.lineTo(l + p, o - 2 * p); path.lineTo(l, o - 2 * p)
        path.close()
    }
    override fun draw(g: Canvas) {
        shape(0f)
        pen.style = Paint.Style.FILL
        pen.color = fill; g.drawPath(path, pen)
        if (edge != 0) {
            g.save(); g.clipRect(bounds.left, bounds.bottom - 2 * u, bounds.right, bounds.bottom)
            pen.color = edge; g.drawPath(path, pen); g.restore()
        }
        if (ring != 0) {
            shape(u / 2f)
            pen.style = Paint.Style.STROKE; pen.strokeWidth = u.toFloat(); pen.color = ring; g.drawPath(path, pen)
        }
    }
}

class Floor(private val tile: Int, private val a: Int, private val b: Int) : Flat() {
    override fun draw(g: Canvas) {
        g.drawColor(a)
        val t = tile * android.content.res.Resources.getSystem().displayMetrics.density
        for (y in 0..(bounds.height() / t).toInt()) for (x in 0..(bounds.width() / t).toInt()) if ((x + y) % 2 == 0) g.box(x * t, y * t, t, t, b)
    }
}

/** A small picture out of characters: # yellow, o orange, - brown, w white, k black, g grey, . nothing. */
class Pixels(private val rows: Array<String>) : Flat() {
    override fun draw(g: Canvas) = paint(g, bounds.left.toFloat(), bounds.top.toFloat(), min(bounds.width() / rows[0].length, bounds.height() / rows.size).coerceAtLeast(1).toFloat())
    fun paint(g: Canvas, x: Float, y: Float, u: Float) {
        for ((r, s) in rows.withIndex()) for ((c, k) in s.withIndex()) if (k != '.') g.box(x + c * u, y + r * u, u, u, when (k) {
            '#' -> Ui.SUN; 'o' -> Ui.FLAME; '-' -> Ui.INK; 'w' -> Color.WHITE; 'k' -> 0xff20243a.toInt(); 'g' -> 0xff566080.toInt(); else -> Color.MAGENTA })
    }

    companion object {
        val PAD = arrayOf("............", "............", ".##########.", "############", "##-######o##", "#---####o#o#", "##-######o##", "############", "####....####", "###......###", ".#........#.", "............")
        val GEAR = arrayOf(".....##.....", ".#..####..#.", ".##########.", "..########..", ".###-..-###.", "###-....-###", "###-....-###", ".###-..-###.", "..########..", ".##########.", ".#..####..#.", ".....##.....")
        val FOLDER = arrayOf("............", ".####.......", "######......", "###########.", "###########.", "oooooooooooo", "############", "############", "############", "############", "############", "............")
        val ARROW = arrayOf("....####....", "....####....", "....####....", "....####....", "############", ".##########.", "..########..", "...######...", "....####....", ".....##.....", "............", "oooooooooooo")
        val ASK = arrayOf("..########..", ".####..####.", ".###....###.", ".###....###.", "........###.", ".......###..", "......###...", ".....###....", ".....###....", "............", ".....###....", ".....###....")
        val BOMB = arrayOf(
            "..........oo....", ".........o##o...", "........gow#o...", "........g.oo....", ".....kkkgk......", "...kkkkkkkkk....", "..kkwwkkkkkkk...", "..kwwkkkkkkkk...",
            ".kkwkkkkkkkkkk..", ".kkkkkkkkkkkkk..", ".kkkkkkkkkkkkk..", ".kkkkkkkkkkkkk..", "..kkkkkkkkkgk...", "..kkkkkkkkggk...", "...kkkkkkkkk....", ".....kkkkk......")
    }
}

/**
 * A stage seen from above. With the game installed the blast across it is the button that starts the game; before
 * that a bomb waits in the middle, and there is nothing to press.
 */
class Stage(c: Context, private val lit: Boolean, label: CharSequence, tap: () -> Unit) : Button(c) {
    private val pen = Paint()
    private var reach = 1f
    private val bomb = Pixels(Pixels.BOMB)

    init {
        text = label; isAllCaps = false; stateListAnimator = null; background = null
        typeface = Ui.letters(c)
        if (lit) setOnClickListener { tap() } else { isEnabled = false; isFocusable = false }
    }
    /** Once, when the app opens. Android's "remove animations" makes it end at once. */
    fun explode() {
        ValueAnimator.ofFloat(.08f, 1f).apply { duration = 420; startDelay = 120; interpolator = DecelerateInterpolator(1.6f); addUpdateListener { reach = it.animatedValue as Float; invalidate() } }.start()
        reach = .08f
    }
    private fun Canvas.box(x: Float, y: Float, w: Float, h: Float, c: Int) { pen.color = c; drawRect(x, y, x + w, y + h, pen) }

    override fun onDraw(g: Canvas) {
        val w = width.toFloat(); val h = height.toFloat()
        val u = ceil(min(w / 5, context.dp(92).toFloat()) / 16)      // one of the stage's pixels
        val t = 16 * u; val cx = w / 2; val cy = h / 2
        val nx = ceil((w / t - 1) / 2).toInt(); val ny = ceil((h / t - 1) / 2).toInt()
        for (r in -ny..ny) for (q in -nx..nx) {
            val x = cx + (q - .5f) * t; val y = cy + (r - .5f) * t
            g.box(x, y, t, t, if ((q + r) and 1 == 0) 0xff43a047.toInt() else 0xff3a9240.toInt())
            if (q and 1 != 0 && r and 1 != 0) pillar(g, x, y, u)
            else if (r and 1 == 0 && q and 1 != 0) g.box(x, y, t, 3 * u, 0xff2b7534.toInt())     // the pillar's shadow
        }
        if (!lit) { bomb.paint(g, cx - 8 * u, cy - 9 * u, u); return }
        val grow = if (isPressed) 1 else 0
        arm(g, cx, cy, w / 2, u, grow, false); arm(g, cx, cy, h / 2, u, grow, true)
        // the middle, where the two meet
        g.box(cx - 7 * u, cy - 7 * u, 14 * u, 14 * u, Ui.FLAME); g.box(cx - 6 * u, cy - 6 * u, 12 * u, 12 * u, Ui.SUN)
        core(g, cx, cy, w / 2, u)
        pen.color = Ui.INK; pen.typeface = typeface; pen.textAlign = Paint.Align.CENTER; pen.isAntiAlias = true
        pen.textSize = 11 * u
        val room = w - 6 * u
        val wide = pen.measureText(text.toString()); if (wide > room) pen.textSize *= room / wide
        g.drawText(text.toString(), cx, cy - (pen.ascent() + pen.descent()) / 2, pen)
        if (isFocused && !isInTouchMode) { g.box(0f, cy - 9 * u, w, u, Color.WHITE); g.box(0f, cy + 8 * u, w, u, Color.WHITE) }
    }
    private fun pillar(g: Canvas, x: Float, y: Float, u: Float) {
        g.box(x, y, 16 * u, 16 * u, 0xff39424c.toInt())
        g.box(x, y, 15 * u, 14 * u, 0xffdfe5ea.toInt())
        g.box(x + u, y + u, 14 * u, 13 * u, 0xff8b98a5.toInt())
        g.box(x + 2 * u, y + 2 * u, 11 * u, 10 * u, 0xffa9b5c0.toInt())
        g.box(x + 3 * u, y + 11 * u, 10 * u, u, 0xff74818e.toInt()); g.box(x + 12 * u, y + 3 * u, u, 9 * u, 0xff74818e.toInt())
    }
    /** From the middle to both sides, one pixel's width after the other, with the uneven edge of a flame. */
    private fun arm(g: Canvas, cx: Float, cy: Float, half: Float, u: Float, grow: Int, up: Boolean) {
        val n = (half * reach / u).toInt() + 1
        for ((k, c) in BANDS.withIndex()) for (i in -n..n) {
            val end = n - abs(i)
            var r = WIDE[k] + grow + WAVE[(abs(i) + k * 3) % WAVE.size]
            if (reach < 1f && end < 5) r -= 5 - end          // a round tip while it is on its way
            if (r <= 0) continue
            if (up) g.box(cx - r * u, cy + (i - .5f) * u, 2 * r * u, u + 1, c) else g.box(cx + (i - .5f) * u, cy - r * u, u + 1, 2 * r * u, c)
        }
    }
    private fun core(g: Canvas, cx: Float, cy: Float, half: Float, u: Float) {
        val n = (half * reach / u).toInt()
        g.box(cx - n * u, cy - 4 * u, 2 * n * u, 8 * u, 0xfffff2b0.toInt())
        for (i in -n..n) if (WAVE[(abs(i) + 1) % WAVE.size] > 0) g.box(cx + (i - .5f) * u, cy - 5 * u, u + 1, 10 * u, 0xfffff2b0.toInt())
    }

    private companion object {
        val BANDS = intArrayOf(Ui.INK, Ui.FLAME, Ui.SUN)
        val WIDE = intArrayOf(8, 7, 5)
        val WAVE = intArrayOf(0, 0, 0, -1, -1, 0, 0, 0, 0, -1, 0)
    }
}
