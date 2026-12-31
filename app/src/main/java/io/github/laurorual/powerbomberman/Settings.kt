// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.content.Context
import android.content.SharedPreferences
import android.content.res.Configuration
import java.util.Locale

/** What the user chose. */
class Settings(c: Context) {
    val prefs: SharedPreferences = c.getSharedPreferences("settings", Context.MODE_PRIVATE)

    /** Picture over the whole screen, stretched, instead of 16:9 with bars. */
    var fill: Boolean
        get() = prefs.getBoolean("fill", false)
        set(v) = prefs.edit().putBoolean("fill", v).apply()
    var vibrate: Boolean
        get() = prefs.getBoolean("vibrate", true)
        set(v) = prefs.edit().putBoolean("vibrate", v).apply()
    /** "" is the phone's language. */
    var language: String
        get() = prefs.getString("language", "")!!
        set(v) = prefs.edit().putString("language", v).apply()
    var layout: Layout
        get() = Layout.parse(prefs.getString("layout", null)) ?: Layout.preset(Layout.Preset.FULL)
        set(v) = prefs.edit().putString("layout", v.toString()).apply()

    companion object {
        /** For attachBaseContext: the texts in the chosen language. */
        fun localized(c: Context): Context {
            val l = Settings(c).language
            if (l.isEmpty()) return c
            return c.createConfigurationContext(Configuration(c.resources.configuration).apply { setLocale(Locale.forLanguageTag(l)) })
        }
    }
}
