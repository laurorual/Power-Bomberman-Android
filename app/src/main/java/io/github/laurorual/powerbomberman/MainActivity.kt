// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.app.Activity
import android.content.Intent
import android.os.Bundle
import android.widget.Button

class MainActivity : Activity() {
    override fun onCreate(b: Bundle?) {
        super.onCreate(b)
        // debug builds: extras go on to the game, to test with other settings from ADB
        val extra = intent.getStringArrayExtra("env")
        val play = Intent(this, GameActivity::class.java).apply { if (extra != null) putExtra("env", extra) }
        setContentView(Button(this).apply { text = getString(R.string.play); setOnClickListener { startActivity(play) } })
        if (extra != null) startActivity(play)
    }
}
