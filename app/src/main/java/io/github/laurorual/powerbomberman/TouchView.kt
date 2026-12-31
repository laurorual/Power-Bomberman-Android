// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Typeface
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.min

/** The touch controls over the game's picture, for pad 0. With `editing` the fingers move them instead. */
@SuppressLint("ViewConstructor")
open class TouchView(c: Context, var layout: Layout, private val vibrate: Boolean, private val menu: () -> Unit) : View(c) {
    var editing = false
    var chosen: Layout.Item? = null
    var onChosen: () -> Unit = {}
    /** Out of the way while a real pad is in use; the first touch brings it back. */
    var hidden = false
        set(v) { if (field != v) { field = v; if (v) releaseAll(); invalidate() } }

    private val pen = Paint(Paint.ANTI_ALIAS_FLAG).apply { textAlign = Paint.Align.CENTER; typeface = Typeface.create("sans-serif", Typeface.BOLD) }
    private val path = Path()
    private val fingers = HashMap<Int, Layout.Item?>()          // which button a finger is on
    private var stick = -1
    private var sx = 0f; private var sy = 0f
    private var dx = 0; private var dy = 0
    private var grabX = 0f; private var grabY = 0f

    private val unit get() = min(height.toFloat(), 440 * resources.displayMetrics.density)
    private fun cx(i: Layout.Item) = if (i.x >= 0) i.x * unit else width + i.x * unit
    private fun cy(i: Layout.Item) = if (i.y >= 0) height - i.y * unit else -i.y * unit
    private fun held(i: Layout.Item) = fingers.containsValue(i)
    private val pad get() = layout[Layout.STICK]

    // ---- drawing ----
    override fun onDraw(g: Canvas) {
        if (hidden) return
        val a = layout.opacity * 255 / 100
        for (i in layout.items) {
            if (!i.on && !editing) continue
            val dim = if (i.on) a else a / 4
            if (i.id == Layout.STICK) stick(g, i, dim) else button(g, i, dim)
            if (editing && i === chosen) {
                pen.style = Paint.Style.STROKE; pen.strokeWidth = unit * .008f; pen.color = Color.WHITE
                g.drawCircle(cx(i), cy(i), i.r * unit * 1.08f, pen)
                pen.style = Paint.Style.FILL
            }
        }
    }

    private fun shade(color: Int, alpha: Int) = Color.argb(alpha.coerceIn(0, 255), Color.red(color), Color.green(color), Color.blue(color))

    private fun button(g: Canvas, i: Layout.Item, a: Int) {
        val x = cx(i); val y = cy(i); val r = i.r * unit
        val key = Key.entries.find { it.label == i.id }
        val color = key?.color ?: 0xffb9c0d0.toInt()
        val on = held(i)
        pen.style = Paint.Style.FILL
        pen.color = Color.argb(a * 2 / 5, 0, 0, 0)
        g.drawCircle(x, y, r, pen)
        if (on) { pen.color = shade(color, a); g.drawCircle(x, y, r, pen) }
        pen.style = Paint.Style.STROKE; pen.strokeWidth = r * .09f
        pen.color = shade(color, a + 40)
        g.drawCircle(x, y, r * .955f, pen)
        pen.style = Paint.Style.FILL
        pen.color = if (on) Color.argb(a + 60, 255, 255, 255).let { if (a + 60 > 255) Color.WHITE else it } else shade(Color.WHITE, a + 40)
        if (i.id == Layout.MENU) {
            for (n in -1..1) g.drawRoundRect(x - r * .42f, y + n * r * .3f - r * .06f, x + r * .42f, y + n * r * .3f + r * .06f, r * .06f, r * .06f, pen)
        } else {
            pen.textSize = r * if (i.id.length > 1) .5f else .95f
            g.drawText(i.id, x, y + pen.textSize * .36f, pen)
        }
    }

    private fun stick(g: Canvas, i: Layout.Item, a: Int) {
        val x = if (stick >= 0) sx else cx(i)
        val y = if (stick >= 0) sy else cy(i)
        val r = i.r * unit
        pen.style = Paint.Style.FILL
        pen.color = Color.argb(a * 2 / 5, 0, 0, 0)
        g.drawCircle(x, y, r, pen)
        pen.style = Paint.Style.STROKE; pen.strokeWidth = r * .04f; pen.color = shade(Color.WHITE, a * 3 / 4)
        g.drawCircle(x, y, r * .98f, pen)
        pen.style = Paint.Style.FILL
        for ((vx, vy) in listOf(0 to -1, 1 to 0, 0 to 1, -1 to 0)) {
            val on = dx == vx && dy == vy && (dx != 0 || dy != 0)
            pen.color = if (on) shade(0xffffc93c.toInt(), a + 90) else shade(Color.WHITE, a * 3 / 4)
            val far = r * .84f; val near = r * .60f; val half = r * .2f
            path.rewind()
            path.moveTo(x + vx * far, y + vy * far)
            path.lineTo(x + vx * near - vy * half, y + vy * near + vx * half)
            path.lineTo(x + vx * near + vy * half, y + vy * near - vx * half)
            path.close()
            g.drawPath(path, pen)
        }
        pen.color = shade(Color.WHITE, a * 3 / 4)
        g.drawCircle(x + dx * r * .22f, y + dy * r * .22f, r * .36f, pen)
    }

    // ---- fingers ----
    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        val n = e.actionIndex
        if (editing) return edit(e)
        hidden = false
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> down(e.getPointerId(n), e.getX(n), e.getY(n))
            MotionEvent.ACTION_MOVE -> for (k in 0 until e.pointerCount) move(e.getPointerId(k), e.getX(k), e.getY(k))
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> up(e.getPointerId(n))
            MotionEvent.ACTION_CANCEL -> releaseAll()
        }
        invalidate()
        return true
    }

    /** The button whose edge is nearest, within some slack. */
    private fun at(x: Float, y: Float, slack: Float) = layout.items.filter { it.on && it.id != Layout.STICK }
        .minByOrNull { hypot(x - cx(it), y - cy(it)) / it.r }?.takeIf { hypot(x - cx(it), y - cy(it)) < it.r * unit * slack }

    private fun down(id: Int, x: Float, y: Float) {
        val b = at(x, y, 1.3f)
        if (b != null) {
            if (b.id == Layout.MENU) { buzz(); releaseAll(); menu(); return }
            fingers[id] = b; press(b, true)
        } else if (stick < 0 && pad.on) {
            val left = pad.x >= 0
            val near = hypot(x - cx(pad), y - cy(pad)) < pad.r * unit * 1.4f
            // floating: anywhere on its half of the screen, and the centre is where the finger came down
            if (near || (!layout.fixed && (if (left) x < width * .45f else x > width * .55f) && y > height * .2f)) {
                stick = id
                if (layout.fixed || near) { sx = cx(pad); sy = cy(pad) } else { sx = x; sy = y }
                steer(x, y)
            }
        } else fingers[id] = null
    }

    private fun move(id: Int, x: Float, y: Float) {
        if (id == stick) { steer(x, y); return }
        if (!fingers.containsKey(id)) return
        // a thumb can slide or roll from one button to the next
        val was = fingers[id]
        val b = at(x, y, 1f) ?: return
        if (b === was || b.id == Layout.MENU) return
        fingers[id] = b
        if (was != null && !held(was)) press(was, false)
        press(b, true)
    }

    private fun up(id: Int) {
        if (id == stick) { stick = -1; dx = 0; dy = 0; Pads.direction(0, 0, 0) }
        val b = fingers.remove(id)
        if (b != null && !held(b)) press(b, false)
    }

    fun releaseAll() {
        up(stick)
        fingers.keys.toList().forEach { up(it) }
        invalidate()
    }

    private fun press(i: Layout.Item, down: Boolean) {
        if (down) buzz()
        Key.entries.find { it.label == i.id }?.let { Pads.button(0, it, down) }
    }
    private fun buzz() { if (vibrate) performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY) }

    private fun steer(x: Float, y: Float) {
        val vx = x - sx; val vy = y - sy
        val far = hypot(vx, vy); val r = pad.r * unit
        var nx = 0; var ny = 0
        if (far >= r * .2f) {
            // four clear directions; the one held is kept a little past the diagonal
            val bias = if (dx != 0) 1.25f else if (dy != 0) .8f else 1f
            if (abs(vx) * bias > abs(vy)) nx = if (vx > 0) 1 else -1 else ny = if (vy > 0) 1 else -1
        }
        if (nx != dx || ny != dy) {
            if (vibrate && (nx != 0 || ny != 0)) performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK)
            dx = nx; dy = ny
            Pads.direction(0, dx, dy)
        }
        // the centre follows the finger, so that turning back never needs a long way
        val reach = r * .7f
        if (!layout.fixed && far > reach) { val k = (far - reach) / far; sx += vx * k; sy += vy * k }
    }

    // ---- the editor ----
    private fun edit(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                val i = layout.items.minByOrNull { hypot(e.x - cx(it), e.y - cy(it)) - it.r * unit }?.takeIf { hypot(e.x - cx(it), e.y - cy(it)) < it.r * unit * 1.25f }
                chosen = i
                if (i != null) { grabX = cx(i) - e.x; grabY = cy(i) - e.y }
                onChosen()
            }
            MotionEvent.ACTION_MOVE -> chosen?.let { place(it, e.x + grabX, e.y + grabY) }
        }
        invalidate()
        return true
    }

    /** Whole within the screen, measured from the nearest edges: so it is in the same corner on another screen. */
    fun place(i: Layout.Item, px: Float, py: Float) {
        val r = min(i.r * unit, min(width, height) / 2f)
        val x = px.coerceIn(r, width - r); val y = py.coerceIn(r, height - r)
        i.x = (if (x <= width / 2f) x else x - width) / unit
        i.y = (if (y >= height / 2f) height - y else -y) / unit
        invalidate()
    }
    fun resize(i: Layout.Item, r: Float) { val x = cx(i); val y = cy(i); i.r = r; place(i, x, y) }
    fun nudge(i: Layout.Item, x: Int, y: Int) = place(i, cx(i) + x * unit * .02f, cy(i) + y * unit * .02f)
}
