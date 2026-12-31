// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageInfo
import android.content.pm.PackageInstaller
import android.content.pm.PackageManager
import android.os.Build
import org.json.JSONObject
import java.io.File
import java.net.HttpURLConnection
import java.net.URL

/** New versions of this app from its releases on GitHub. Android itself takes only an APK with our signature; we look first, for a clear message. */
object Updates {
    private const val DAY = 24 * 3600_000L
    const val REPO = "laurorual/Power-Bomberman-Android"
    class Release(val version: String, val notes: String, val apk: String, val size: Long)

    private fun open(url: String) = (URL(url).openConnection() as HttpURLConnection).apply {
        connectTimeout = 15000; readTimeout = 30000
        setRequestProperty("User-Agent", "pb-android")
        if (responseCode != 200) { disconnect(); throw Problem(if (responseCode == 404) R.string.update_none else R.string.no_network) }
    }

    /** GitHub; in a test build a server of the PC, when files/update-server names one. */
    private fun server(c: Context) = if (testing(c)) File(c.filesDir, "update-server").readText().trim() else "https://api.github.com"
    private fun testing(c: Context) = c.applicationInfo.flags and android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE != 0 && File(c.filesDir, "update-server").exists()

    /** May this app ask Android to install something? A test goes on without, up to Android's own question. */
    fun allowed(c: Context) = c.packageManager.canRequestPackageInstalls() || testing(c)

    /** When the app opens: once a day, or again the next time when there was no answer. `found` comes on the main thread. */
    fun daily(c: Context, found: (Release) -> Unit) {
        val p = Settings(c).prefs
        val since = System.currentTimeMillis() - p.getLong("update.looked", 0)
        if (since in 0 until DAY) return
        kotlin.concurrent.thread(isDaemon = true) {
            try {
                val r = look(c)
                Report.note(c, "looked for an update: ${r?.version ?: "none"}")
                if (r != null) android.os.Handler(android.os.Looper.getMainLooper()).post { found(r) }
            } catch (e: Exception) { Report.note(c, "looked for an update: failed, ${(e as? Problem)?.let { c.resources.getResourceEntryName(it.text) } ?: e}") }
        }
    }
    /** One that was found before and is not installed yet. */
    fun known(c: Context): String? = Settings(c).prefs.getString("update.version", null)?.takeIf { number(it) > number(version(c)) }

    /** The newest release, or null when this is it. */
    fun look(c: Context): Release? {
        val o = try { JSONObject(open("${server(c)}/repos/$REPO/releases/latest").inputStream.use { it.readBytes().decodeToString() }) }
            catch (_: java.io.IOException) { throw Problem(R.string.no_network) }
        val v = o.getString("tag_name").removePrefix("v")
        Settings(c).prefs.edit().putLong("update.looked", System.currentTimeMillis()).putString("update.version", v).apply()
        if (number(v) <= number(version(c))) return null
        val a = o.getJSONArray("assets")
        val apk = (0 until a.length()).map { a.getJSONObject(it) }.firstOrNull { it.getString("name").endsWith(".apk") } ?: return null
        return Release(v, o.optString("body").take(2000), apk.getString("browser_download_url"), apk.getLong("size"))
    }
    fun version(c: Context) = c.packageManager.getPackageInfo(c.packageName, 0).versionName!!
    private fun number(v: String) = v.split('.').take(3).fold(0L) { n, p -> n * 1000 + (p.takeWhile { it.isDigit() }.toLongOrNull() ?: 0) }

    fun install(c: Context, r: Release) {
        val f = File(c.cacheDir, "update.apk")
        try {
            open(r.apk).inputStream.use { i -> f.outputStream().use { o ->
                val b = ByteArray(1 shl 16); var n = 0L
                while (true) { val k = i.read(b); if (k < 0) break; o.write(b, 0, k); n += k; Job.progress(n, r.size) }
            } }
        } catch (_: java.io.IOException) { f.delete(); throw Problem(R.string.no_network) }
        try {
            val new = c.packageManager.getPackageArchiveInfo(f.path, PackageManager.GET_SIGNING_CERTIFICATES)
            val own = c.packageManager.getPackageInfo(c.packageName, PackageManager.GET_SIGNING_CERTIFICATES)
            if (new == null || new.packageName != c.packageName || signers(new) != signers(own)) { Report.note(c, "update: refused, not ours"); throw Problem(R.string.update_bad) }
            val pi = c.packageManager.packageInstaller
            val id = pi.createSession(PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL).apply { setAppPackageName(c.packageName) })
            pi.openSession(id).use { s ->
                s.openWrite("app", 0, f.length()).use { o -> f.inputStream().use { it.copyTo(o) }; s.fsync(o) }
                val flags = PendingIntent.FLAG_UPDATE_CURRENT or if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0
                s.commit(PendingIntent.getBroadcast(c, id, Intent(c, Result::class.java), flags).intentSender)
            }
        } finally { f.delete() }
    }
    private fun signers(p: PackageInfo) = p.signingInfo?.apkContentsSigners?.map { it.toCharsString() }?.toSet() ?: emptySet<String>()

    /** Android's question to the user, when there is one. */
    class Result : BroadcastReceiver() {
        override fun onReceive(c: Context, i: Intent) {
            val status = i.getIntExtra(PackageInstaller.EXTRA_STATUS, 0)
            if (status != PackageInstaller.STATUS_PENDING_USER_ACTION) {
                Report.note(c, "update: Android says $status ${i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE) ?: ""}")
                if (status != PackageInstaller.STATUS_SUCCESS && status != PackageInstaller.STATUS_FAILURE_ABORTED)
                    android.widget.Toast.makeText(c, R.string.update_refused, android.widget.Toast.LENGTH_LONG).show()
                return
            }
            @Suppress("DEPRECATION") val ask = i.getParcelableExtra<Intent>(Intent.EXTRA_INTENT) ?: return
            c.startActivity(ask.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
        }
    }
}
