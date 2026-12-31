// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.content.Context
import android.os.Handler
import android.os.Looper
import java.io.File

/** The game's files and its process. One for the whole app: the process outlives an activity that is made again. */
object Game : Native.Listener {
    private const val STOP = 19
    private const val CONT = 18
    const val PB_SIZE = 46801464L       // pb of 0.7.8c for Linux: the shim's patches fit only this one

    interface Screen {
        fun wantText(on: Boolean, chat: Boolean)
        fun ended(code: Int)
    }

    var screen: Screen? = null
    @Volatile var running = false
        private set
    /** The game has a connection to a server. */
    @Volatile var online = false
        private set
    private var frozen = false
    private var app: Context? = null
    private var turn = 0
    @Volatile private var ended = false
    private val main = Handler(Looper.getMainLooper())

    fun freeze(on: Boolean) {
        if (!running || on == frozen) return
        frozen = on
        app?.let { Report.note(it, if (on) "game waits" else "game goes on") }
        val n = ++turn
        if (!on) Native.signal(CONT)
        Native.send(Native.HOLD, if (on) 1 else 0, n, 0, 0)     // the game closes its sound first, and says so
        if (on) main.postDelayed({ stop(n) }, 1000)
    }
    private fun stop(n: Int) { if (running && frozen && n == turn) Native.signal(STOP) }

    fun dir(c: Context) = File(c.filesDir, "game")
    fun home(c: Context) = File(c.filesDir, "home")
    fun log(c: Context) = File(c.filesDir, "log.txt")
    fun installed(c: Context) = File(dir(c), "pb").length() == PB_SIZE && File(dir(c), "assets/game.unx").exists()

    /** pbshim and the libraries it brings, out of the APK; again after each update of the app. */
    private fun libs(c: Context): File {
        val to = File(c.filesDir, "libs.x64")
        val stamp = File(to, ".stamp")
        val now = c.packageManager.getPackageInfo(c.packageName, 0).lastUpdateTime.toString()
        if (stamp.exists() && stamp.readText() == now) return to
        to.deleteRecursively()
        to.mkdirs()
        for (n in c.assets.list("libs.x64")!!) c.assets.open("libs.x64/$n").use { i -> File(to, n).outputStream().use { i.copyTo(it) } }
        stamp.writeText(now)
        return to
    }

    fun start(c: Context, width: Int, height: Int, extra: Map<String, String> = emptyMap()): Boolean {
        if (running) return true
        if (!installed(c)) return false
        online = false; frozen = false; ended = false; app = c.applicationContext
        Pads.forget(); Pads.typing = null
        val native = c.applicationInfo.nativeLibraryDir
        val libs = libs(c)
        val cache = File(c.filesDir, "box64").apply { mkdirs() }
        home(c).mkdirs()
        val env = System.getenv() + mapOf(
            "HOME" to home(c).path,
            "TMPDIR" to c.cacheDir.path,
            "LD_LIBRARY_PATH" to native,
            "BOX64_LD_LIBRARY_PATH" to "$libs:${dir(c)}/lib",
            "BOX64_LD_PRELOAD" to "$libs/pbshim.so",
            "BOX64_EMULATED_LIBS" to "libX11.so.6:libXext.so.6:libXfixes.so.3:libXrandr.so.2:libXxf86vm.so.1:libGL.so.1:libGLU.so.1:" +
                "libpulse.so.0:libcurl-gnutls.so.4",
            "BOX64_DYNACACHE" to "1",
            "BOX64_DYNACACHE_FOLDER" to cache.path,
            "BOX64_NORCFILES" to "1",
            "PB_HOST_FD" to "3",
            "PB_PADS" to "${Pads.count()}",
            "PB_W" to "$width",
            "PB_H" to "$height",
            "PBSHIM_PACE" to "1",
            // android.c's pads: the buttons in the order of their codes
            "SDL_GAMECONTROLLERCONFIG" to "03000000091200004250000001000000,PB Android pad,a:b0,b:b1,x:b2,y:b3,leftshoulder:b4,rightshoulder:b5," +
                "lefttrigger:b6,righttrigger:b7,back:b8,start:b9,leftx:a0,lefty:a1,platform:Linux,",
        ) + extra
        c.cacheDir.listFiles { f -> f.name.startsWith("GameMaker.") }?.forEach { it.deleteRecursively() } // the runner leaves one per start
        Report.turn(c)
        Report.note(c, "game starts, ${width}x$height")
        running = Native.start(arrayOf("$native/libbox64.so", "./pb"), env.map { "${it.key}=${it.value}" }.toTypedArray(), dir(c).path, log(c).path, this) != 0
        return running
    }

    override fun onMessage(type: Int, a: Int, b: Int, text: String) {
        if (type == Native.WANT_TEXT) main.post { screen?.wantText(a != 0, b != 0) }
        if (type == Native.NOTE && a == Native.NOTE_ONLINE) { online = text == "1"; app?.let { Report.note(it, if (online) "online" else "not online any more") } }
        if (type == Native.NOTE && a == Native.NOTE_END) ended = true
        if (type == Native.NOTE && a == Native.NOTE_HELD) main.post { stop(b) }
    }

    override fun onExit(code: Int) {
        running = false
        app?.let { Report.note(it, "game ended, code $code${if (ended) ", by itself, saved" else ""}") }
        main.post { screen?.ended(if (ended) 0 else code) }
    }
}
