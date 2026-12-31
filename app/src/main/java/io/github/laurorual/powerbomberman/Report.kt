// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.app.ActivityManager
import android.app.Application
import android.content.ContentProvider
import android.content.ContentValues
import android.content.Context
import android.content.Intent
import android.database.MatrixCursor
import android.net.Uri
import android.os.Build
import android.os.ParcelFileDescriptor
import android.provider.OpenableColumns
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * What happened, for whoever looks into a problem: the app's own notes and what the game wrote in its last three starts,
 * put together into one text file when the user asks for it. Nothing is ever sent by itself.
 */
object Report {
    private const val GAMES = 3
    private const val NOTES = 60_000L
    private fun notes(c: Context) = File(c.filesDir, "app.log")
    private fun game(c: Context, n: Int) = if (n == 0) Game.log(c) else File(c.filesDir, "log-$n.txt")
    private fun time(f: String, t: Long = System.currentTimeMillis()) = SimpleDateFormat(f, Locale.ROOT).format(Date(t))

    @Synchronized fun note(c: Context, s: String) = try {
        val f = notes(c)
        if (f.length() > NOTES) f.writeText(f.readText().takeLast((NOTES / 2).toInt()).substringAfter('\n'))
        f.appendText("${time("MM-dd HH:mm:ss")} $s\n")
    } catch (_: java.io.IOException) {}

    /** Before a start: the game writes a new log, the older ones move up. */
    fun turn(c: Context) { for (n in GAMES - 1 downTo 1) game(c, n - 1).let { if (it.exists()) it.renameTo(game(c, n)) } }

    /** Something ended that should not have: the launcher asks about it once. */
    fun failed(c: Context, what: String) { note(c, "FAILED: $what"); Settings(c).prefs.edit().putString("failed", what).commit() }
    fun takeFailure(c: Context): String? = Settings(c).prefs.run { getString("failed", null)?.also { edit().remove("failed").apply() } }

    fun text(c: Context): String = buildString {
        fun part(name: String, body: () -> String) { append("\n==== $name ====\n"); append(try { body() } catch (e: Exception) { "($e)" }.trimEnd()); append('\n') }
        append("Power Bomberman for Android ${Updates.version(c)}, ${time("yyyy-MM-dd HH:mm:ss Z")}\n")
        append("${Build.MANUFACTURER} ${Build.MODEL}, Android ${Build.VERSION.RELEASE} (${Build.VERSION.SDK_INT}), ")
        append(if (Build.VERSION.SDK_INT >= 31) "${Build.SOC_MANUFACTURER} ${Build.SOC_MODEL}" else Build.HARDWARE).append('\n')
        val m = ActivityManager.MemoryInfo().also { c.getSystemService(ActivityManager::class.java).getMemoryInfo(it) }
        append("memory ${m.availMem shr 20} of ${m.totalMem shr 20} MB free, storage ${c.filesDir.usableSpace shr 20} MB free, pages of ${android.system.Os.sysconf(android.system.OsConstants._SC_PAGESIZE)}\n")
        append("game installed: ${Game.installed(c)}, stages prepared: ${Files.stages(c)} of ${Files.STAGES}\n")
        part("settings") { Settings(c).prefs.all.filterKeys { it != "failed" }.entries.sortedBy { it.key }.joinToString("\n") { "${it.key} = ${it.value}" } }
        part("pads") { PadInput.pads().joinToString("\n") { "${it.name} (${"%04x:%04x".format(it.vendorId, it.productId)})" } }
        part("app") { notes(c).readText() }
        if (Build.VERSION.SDK_INT >= 30) part("how Android says the app ended") {
            c.getSystemService(ActivityManager::class.java).getHistoricalProcessExitReasons(null, 0, 6)
                .joinToString("\n") { "${time("MM-dd HH:mm:ss", it.timestamp)} reason ${it.reason}, status ${it.status}, ${it.description ?: ""}" }
        }
        for (n in 0 until GAMES) game(c, n).let { f -> if (f.exists()) part("game, ${if (n == 0) "last start" else "$n before"}, until ${time("MM-dd HH:mm:ss", f.lastModified())}") { short(f) } }
    }
    /** The beginning tells what the phone can do, the end what went wrong; equal lines in between are counted. */
    private fun short(f: File): String {
        val out = ArrayList<String>()
        var last = ""; var times = 0
        fun close() { if (times > 1) out += "    ($times times)" }
        f.forEachLine { l ->
            if (l.isBlank() || l == "[  ]" || l.contains("password", true)) return@forEachLine
            if (l == last) times++ else { close(); out += l.take(300); last = l; times = 1 }
        }
        close()
        return (if (out.size <= 900) out else out.take(250) + "    (${out.size - 850} lines left out)" + out.takeLast(600)).joinToString("\n")
    }

    /** A file of its own in the cache, for the share sheet. */
    fun file(c: Context): Uri {
        val d = File(c.cacheDir, "report").apply { deleteRecursively(); mkdirs() }
        val f = File(d, name()).apply { writeText(text(c)) }
        return Uri.parse("content://${c.packageName}.report/${f.name}")
    }
    fun name() = "power-bomberman-log-${time("yyyyMMdd-HHmm")}.txt"
    fun share(c: Context): Intent = file(c).let { u ->
        Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_SUBJECT, "Power Bomberman for Android: log").putExtra(Intent.EXTRA_STREAM, u)
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION).apply { clipData = android.content.ClipData.newRawUri(null, u) }
    }

    /** Lends that one file, only to the app the user chose. */
    class Provider : ContentProvider() {
        private fun file(u: Uri) = File(File(context!!.cacheDir, "report"), File(u.lastPathSegment ?: "").name)
        override fun onCreate() = true
        override fun openFile(u: Uri, mode: String): ParcelFileDescriptor {
            if (mode != "r") throw SecurityException()
            return ParcelFileDescriptor.open(file(u), ParcelFileDescriptor.MODE_READ_ONLY)
        }
        override fun getType(u: Uri) = "text/plain"
        override fun query(u: Uri, p: Array<String>?, s: String?, a: Array<String>?, o: String?) =
            MatrixCursor(arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE)).apply { addRow(arrayOf(file(u).name, file(u).length())) }
        override fun insert(u: Uri, v: ContentValues?): Uri? = null
        override fun update(u: Uri, v: ContentValues?, s: String?, a: Array<String>?) = 0
        override fun delete(u: Uri, s: String?, a: Array<String>?) = 0
    }
}

class App : Application() {
    override fun onCreate() {
        super.onCreate()
        val usual = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { t, e ->
            Report.failed(this, "app: " + android.util.Log.getStackTraceString(e).take(4000))
            usual?.uncaughtException(t, e)
        }
        Report.note(this, "app ${Updates.version(this)} opens")
    }
}
