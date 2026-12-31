// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.content.Context
import android.hardware.input.InputManager
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import org.json.JSONObject
import kotlin.math.abs

/** Real pads (Bluetooth or USB) and a keyboard: which player each one is, and what its buttons do. */
class PadInput(private val c: Context, private val used: () -> Unit, private val menu: () -> Unit, private val gone: (Boolean) -> Unit) : InputManager.InputDeviceListener {
    private val manager = c.getSystemService(InputManager::class.java)
    private val slot = HashMap<Int, Int>()                      // device -> pad
    private val maps = HashMap<Int, Map<Int, Key>>()
    private val keysDown = HashMap<Int, HashSet<Int>>()         // the direction keys that are held, per device

    fun start() { manager.registerInputDeviceListener(this, null); look() }
    fun stop() = manager.unregisterInputDeviceListener(this)
    override fun onInputDeviceAdded(id: Int) = look()
    override fun onInputDeviceRemoved(id: Int) = look()
    override fun onInputDeviceChanged(id: Int) = look()

    /** What is there now against what was. A USB pad goes in steps (first its buttons, "changed", then itself), so no single notice can be trusted. */
    private fun look() {
        val before = HashMap(slot)
        slot.clear(); maps.clear()
        val all = pads()
        val taken = HashSet<Int>()
        for (d in all) { val p = player(c, d); if (p > 0) { slot[d.id] = p - 1; taken += p - 1 } }
        for (d in all) if (d.id !in slot) { val p = (0..3).firstOrNull { it !in taken } ?: 3; slot[d.id] = p; taken += p }
        for (d in all) maps[d.id] = map(c, d)
        for (p in 1..3) Pads.plug(p, p in taken)
        val lost = before.keys - slot.keys
        lost.forEach { keysDown.remove(it) }
        if (lost.any { before[it] == 0 }) Pads.releaseAll()
        // one that is part of the phone does not count: nobody holds it
        if (all.any { it.id !in before && it.isExternal }) used()
        if (lost.isNotEmpty()) gone(slot.isEmpty())
    }

    /** True when the event was for the game. */
    fun key(e: KeyEvent): Boolean {
        val d = e.device ?: return false
        val pad = slot[d.id]
        if (pad == null) return keyboard(e)
        val down = e.action == KeyEvent.ACTION_DOWN
        if (e.keyCode == KeyEvent.KEYCODE_BUTTON_MODE) { if (down && e.repeatCount == 0) menu(); return true }
        if (e.keyCode in DIRECTIONS) { used(); direction(d.id, pad, e.keyCode, down); return true }
        val k = maps[d.id]?.get(e.keyCode) ?: return KeyEvent.isGamepadButton(e.keyCode)
        used()
        if (e.repeatCount == 0) Pads.button(pad, k, down)
        return true
    }

    fun motion(e: MotionEvent): Boolean {
        val pad = slot[e.deviceId] ?: return false
        if (!e.isFromSource(InputDevice.SOURCE_JOYSTICK) || e.action != MotionEvent.ACTION_MOVE) return false
        // several movements can come as one: a short tap would be lost without the earlier ones
        for (h in 0 until e.historySize) stick(e, pad) { e.getHistoricalAxisValue(it, h) }
        stick(e, pad) { e.getAxisValue(it) }
        // triggers that are only axes; those that are buttons too come as keys
        val has = e.device?.hasKeys(KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_BUTTON_R2)
        for ((n, axes) in TRIGGERS.withIndex()) if (has?.get(n) != true) {
            val key = maps[e.deviceId]?.get(if (n == 0) KeyEvent.KEYCODE_BUTTON_L2 else KeyEvent.KEYCODE_BUTTON_R2) ?: continue
            val v = axes.maxOf { e.getAxisValue(it) }
            if (v > .5f) used()
            Pads.button(pad, key, v > .5f)
        }
        return true
    }

    private fun stick(e: MotionEvent, pad: Int, at: (Int) -> Float) {
        val hx = at(MotionEvent.AXIS_HAT_X); val hy = at(MotionEvent.AXIS_HAT_Y)
        val sx = at(MotionEvent.AXIS_X); val sy = at(MotionEvent.AXIS_Y)
        var x = if (abs(hx) > .5f) (if (hx > 0) 1 else -1) else 0
        var y = if (abs(hy) > .5f) (if (hy > 0) 1 else -1) else 0
        if (x == 0 && y == 0 && maxOf(abs(sx), abs(sy)) > .5f) { if (abs(sx) > abs(sy)) x = if (sx > 0) 1 else -1 else y = if (sy > 0) 1 else -1 }
        if (x != 0 || y != 0) used()
        if (keysDown[e.deviceId].isNullOrEmpty()) Pads.direction(pad, x, y)
    }

    private fun direction(device: Int, pad: Int, code: Int, down: Boolean) {
        val s = keysDown.getOrPut(device) { HashSet() }
        if (down) s += code else s -= code
        val x = (if (KeyEvent.KEYCODE_DPAD_RIGHT in s) 1 else 0) - (if (KeyEvent.KEYCODE_DPAD_LEFT in s) 1 else 0)
        val y = (if (KeyEvent.KEYCODE_DPAD_DOWN in s) 1 else 0) - (if (KeyEvent.KEYCODE_DPAD_UP in s) 1 else 0)
        Pads.direction(pad, x, y)
    }

    private fun keyboard(e: KeyEvent): Boolean {
        if (e.isSystem || e.device?.isVirtual == true) return false
        val down = e.action == KeyEvent.ACTION_DOWN
        if (e.keyCode in DIRECTIONS) { used(); direction(e.deviceId, 0, e.keyCode, down); return true }
        val k = KEYBOARD[e.keyCode] ?: return false
        used()
        if (e.repeatCount == 0) Pads.button(0, k, down)
        return true
    }

    companion object {
        private val DIRECTIONS = setOf(KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT)
        private val TRIGGERS = listOf(intArrayOf(MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE), intArrayOf(MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS))
        private val USUAL = mapOf(
            KeyEvent.KEYCODE_BUTTON_A to Key.A, KeyEvent.KEYCODE_BUTTON_B to Key.B, KeyEvent.KEYCODE_BUTTON_Y to Key.C, KeyEvent.KEYCODE_BUTTON_X to Key.D,
            KeyEvent.KEYCODE_BUTTON_L1 to Key.L, KeyEvent.KEYCODE_BUTTON_R1 to Key.R, KeyEvent.KEYCODE_BUTTON_L2 to Key.L, KeyEvent.KEYCODE_BUTTON_R2 to Key.R,
            KeyEvent.KEYCODE_BUTTON_START to Key.START, KeyEvent.KEYCODE_BUTTON_SELECT to Key.CHAT)
        private val KEYBOARD = mapOf(
            KeyEvent.KEYCODE_Z to Key.A, KeyEvent.KEYCODE_SPACE to Key.A, KeyEvent.KEYCODE_X to Key.B, KeyEvent.KEYCODE_C to Key.C, KeyEvent.KEYCODE_V to Key.D,
            KeyEvent.KEYCODE_A to Key.L, KeyEvent.KEYCODE_S to Key.R, KeyEvent.KEYCODE_ENTER to Key.START, KeyEvent.KEYCODE_T to Key.CHAT)

        fun pads(): List<InputDevice> = InputDevice.getDeviceIds().toList().mapNotNull { id -> InputDevice.getDevice(id) }.filter {
            !it.isVirtual && (it.supportsSource(InputDevice.SOURCE_GAMEPAD) || it.supportsSource(InputDevice.SOURCE_JOYSTICK)) &&
                it.hasKeys(KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_1).any { b -> b }
        }.sortedBy { it.id }

        /** 1 to 4, or 0: by itself. */
        fun player(c: Context, d: InputDevice) = Settings(c).prefs.getInt("player:" + d.descriptor, 0)
        fun setPlayer(c: Context, d: InputDevice, p: Int) = Settings(c).prefs.edit().putInt("player:" + d.descriptor, p).apply()

        fun map(c: Context, d: InputDevice): Map<Int, Key> = try {
            val o = JSONObject(Settings(c).prefs.getString("map:" + d.descriptor, null)!!)
            o.keys().asSequence().associate { it.toInt() to Key.valueOf(o.getString(it)) }
        } catch (_: Exception) { USUAL }
        fun setMap(c: Context, d: InputDevice, m: Map<Int, Key>?) = Settings(c).prefs.edit().run {
            if (m == null) remove("map:" + d.descriptor) else putString("map:" + d.descriptor, JSONObject().apply { m.forEach { (k, v) -> put(k.toString(), v.name) } }.toString())
        }.apply()
    }
}
