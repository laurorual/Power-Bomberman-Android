// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.view.MotionEvent
import android.view.View
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.min

/** The touch controls over the game's picture, for pad 0. */
@SuppressLint("ViewConstructor")
class TouchView(c: Context) : View(c) {
    private class Key(val name: String, val code: Int, val x: Float, val y: Float, val r: Float) { var by = -1 }

    // place and size in parts of the height, from the right edge (x) and the bottom (y)
    private val keys = listOf(
        Key("A", Pads.A, .20f, .22f, .115f), Key("B", Pads.B, .45f, .15f, .08f), Key("C", Pads.C, .42f, .37f, .07f),
        Key("D", Pads.D, .22f, .46f, .07f), Key("L", Pads.L, .62f, .10f, .06f), Key("R", Pads.R, .60f, .28f, .06f),
        Key("START", Pads.START, .16f, .92f, .055f), Key("CHAT", Pads.CHAT, .32f, .92f, .055f))
    private val pen = Paint(Paint.ANTI_ALIAS_FLAG).apply { textAlign = Paint.Align.CENTER }
    private var stick = -1
    private var sx = 0f; private var sy = 0f
    private var dx = 0; private var dy = 0

    private fun cx(k: Key) = width - k.x * height
    private fun cy(k: Key) = height - k.y * height

    override fun onDraw(g: Canvas) {
        val h = height.toFloat()
        val x = if (stick >= 0) sx else .32f * h
        val y = if (stick >= 0) sy else h - .32f * h
        pen.color = Color.argb(50, 255, 255, 255)
        g.drawCircle(x, y, .2f * h, pen)
        pen.color = Color.argb(120, 255, 255, 255)
        g.drawCircle(x + dx * .11f * h, y + dy * .11f * h, .085f * h, pen)
        for (k in keys) {
            pen.color = Color.argb(if (k.by >= 0) 150 else 70, 255, 255, 255)
            g.drawCircle(cx(k), cy(k), k.r * h, pen)
            pen.color = Color.argb(200, 0, 0, 0)
            pen.textSize = k.r * h * if (k.name.length > 1) .6f else 1f
            g.drawText(k.name, cx(k), cy(k) + pen.textSize * .36f, pen)
        }
    }

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        val i = e.actionIndex
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> down(e.getPointerId(i), e.getX(i), e.getY(i))
            MotionEvent.ACTION_MOVE -> for (n in 0 until e.pointerCount) if (e.getPointerId(n) == stick) steer(e.getX(n), e.getY(n))
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> up(e.getPointerId(i))
            MotionEvent.ACTION_CANCEL -> { up(stick); keys.forEach { up(it.by) } }
        }
        invalidate()
        return true
    }

    private fun down(id: Int, x: Float, y: Float) {
        val k = keys.filter { it.by < 0 }.minByOrNull { hypot(x - cx(it), y - cy(it)) / it.r }
        if (k != null && hypot(x - cx(k), y - cy(k)) < k.r * height * 1.25f) { k.by = id; Pads.button(0, k.code, true) }
        else if (stick < 0 && x < width * .45f) { stick = id; sx = x; sy = y }
    }

    private fun up(id: Int) {
        if (id < 0) return
        if (id == stick) { stick = -1; dx = 0; dy = 0; Pads.direction(0, 0, 0) }
        keys.filter { it.by == id }.forEach { it.by = -1; Pads.button(0, it.code, false) }
    }

    private fun steer(x: Float, y: Float) {
        val vx = x - sx; val vy = y - sy
        val far = hypot(vx, vy); val reach = .13f * height
        if (far < .035f * height) { if (dx != 0 || dy != 0) { dx = 0; dy = 0; Pads.direction(0, 0, 0) } }
        else {
            // four clear directions; the one held is kept a little past the diagonal
            val bias = if (dx != 0) 1.25f else if (dy != 0) .8f else 1f
            val level = abs(vx) * bias > abs(vy)
            dx = if (level) (if (vx > 0) 1 else -1) else 0
            dy = if (level) 0 else if (vy > 0) 1 else -1
            Pads.direction(0, dx, dy)
        }
        // the centre follows the finger, so that turning back never needs a long way
        if (far > reach) { val k = min(1f, (far - reach) / far); sx += vx * k; sy += vy * k }
    }
}
