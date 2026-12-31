// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import io.github.laurorual.powerbomberman.R as Res
import org.json.JSONArray
import org.json.JSONObject

/** The game's buttons, with the colours that the game's own hints give them. */
enum class Key(val label: String, val code: Int, val color: Int, val what: Int) {
    A("A", 0x130, 0xffe5433d.toInt(), Res.string.key_a),
    B("B", 0x131, 0xfff2a02c.toInt(), Res.string.key_b),
    C("C", 0x134, 0xff3fae49.toInt(), Res.string.key_c),
    D("D", 0x133, 0xff3f86e0.toInt(), Res.string.key_d),
    L("L", 0x136, 0xffb9c0d0.toInt(), Res.string.key_l),
    R("R", 0x137, 0xffb9c0d0.toInt(), Res.string.key_r),
    START("START", 0x13b, 0xffb9c0d0.toInt(), Res.string.key_start),
    CHAT("CHAT", 0x13a, 0xffb9c0d0.toInt(), Res.string.key_chat),
}

/**
 * Where the touch controls are. Places and radii are in units of the screen's height (at most 440 dp, so that they stay within
 * the thumbs' reach on a tablet): x from the left edge, or from the right one when negative; y from the bottom, or from the top.
 */
class Layout(val items: List<Item>, var opacity: Int, var fixed: Boolean) {
    class Item(val id: String, var x: Float, var y: Float, var r: Float, var on: Boolean = true)
    enum class Preset { SIMPLE, FULL, LEFT }

    operator fun get(id: String) = items.first { it.id == id }

    override fun toString() = JSONObject().put("opacity", opacity).put("fixed", fixed).put("items", JSONArray().apply {
        items.forEach { put(JSONObject().put("id", it.id).put("x", it.x.toDouble()).put("y", it.y.toDouble()).put("r", it.r.toDouble()).put("on", it.on)) }
    }).toString()

    companion object {
        const val STICK = "STICK"
        const val MENU = "MENU"

        fun preset(p: Preset): Layout {
            val m = if (p == Preset.LEFT) -1 else 1
            val more = p != Preset.SIMPLE
            return Layout(listOf(
                Item(STICK, m * .35f, .35f, .2f),
                Item("A", m * -.20f, .24f, .12f), Item("B", m * -.45f, .17f, .088f),
                Item("C", m * -.44f, .41f, .078f), Item("D", m * -.21f, .52f, .078f),
                Item("L", m * .15f, .73f, .062f, more), Item("R", m * -.13f, .73f, .062f, more),
                Item("START", -.12f, -.10f, .056f), Item("CHAT", -.29f, -.10f, .056f, more),
                Item(MENU, .12f, -.10f, .05f)), 55, false)
        }

        fun parse(s: String?): Layout? = try {
            val o = JSONObject(s!!)
            val a = o.getJSONArray("items")
            val was = (0 until a.length()).map { a.getJSONObject(it) }.associateBy { it.getString("id") }
            // one that a later version of the app has added takes its usual place
            Layout(preset(Preset.FULL).items.map { d ->
                was[d.id]?.let { Item(d.id, it.getDouble("x").toFloat(), it.getDouble("y").toFloat(), it.getDouble("r").toFloat(), it.getBoolean("on")) } ?: d
            }, o.getInt("opacity"), o.getBoolean("fixed"))
        } catch (_: Exception) { null }
    }
}
