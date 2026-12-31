// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.content.Context
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.os.StatFs
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import java.io.BufferedInputStream
import java.io.File
import java.io.FilterInputStream
import java.io.IOException
import java.io.InputStream
import java.util.zip.CRC32
import java.util.zip.GZIPInputStream
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream

/** A failure with a text for the user. */
class Problem(val text: Int, vararg val args: Any) : Exception()

/** One long piece of work at a time, away from the screen; it goes on when the screen is made again. */
object Job {
    interface Watcher { fun progress(percent: Int); fun done(error: Exception?) }

    var watcher: Watcher? = null
    @Volatile var running = false
        private set
    @Volatile var cancelled = false
    /** What it says it is doing. */
    var title = 0
        private set
    private val main = Handler(Looper.getMainLooper())
    @Volatile private var last = -1

    fun start(title: Int, work: () -> Unit) {
        if (running) return
        running = true; cancelled = false; last = -1; this.title = title
        Thread({
            var e: Exception? = null
            try { work() } catch (x: Exception) { e = x; android.util.Log.w("pbapp", "job", x) }
            main.post { running = false; watcher?.done(e) }
        }, "job").start()
    }
    fun progress(part: Long, whole: Long) {
        if (cancelled) throw Problem(R.string.cancelled)
        val p = if (whole > 0) (part * 100 / whole).toInt().coerceIn(0, 100) else -1
        if (p != last) { last = p; main.post { watcher?.progress(p) } }
    }
}

/** The game's files: out of the official archive or a folder, checked, removed. */
object Files {
    const val SIZE = 689_000_000L           // unpacked
    private const val PROGRAM = "pb"
    private const val DATA = "assets/game.unx"

    private fun list(c: Context) = File(c.filesDir, "game.list")

    private class Counting(i: InputStream) : FilterInputStream(i) {
        var n = 0L
        override fun read() = super.read().also { if (it >= 0) n++ }
        override fun read(b: ByteArray, o: Int, l: Int) = super.read(b, o, l).also { if (it > 0) n += it }
    }

    fun size(c: Context, u: Uri): Long = c.contentResolver.query(u, arrayOf(OpenableColumns.SIZE), null, null, null)?.use {
        if (it.moveToFirst() && !it.isNull(0)) it.getLong(0) else -1L
    } ?: -1L

    private fun room(c: Context) {
        val free = StatFs(c.filesDir.path).availableBytes
        if (free < SIZE + 100_000_000) throw Problem(R.string.no_room, (SIZE + 100_000_000 - free) / 1_000_000 + 1)
    }

    /** `write` fills a new folder; when that holds the right game it takes the old one's place. */
    private fun replace(c: Context, write: (File, StringBuilder) -> Unit) {
        val new = File(c.filesDir, "game.new")
        new.deleteRecursively()
        try {
            room(c)
            if (!new.mkdirs()) throw IOException("no folder")
            val sums = StringBuilder()
            write(new, sums)
            val program = new.walkTopDown().maxDepth(4).firstOrNull { it.name == PROGRAM && it.isFile } ?: throw Problem(R.string.not_the_game)
            val top = program.parentFile!!
            if (program.length() != Game.PB_SIZE) throw Problem(R.string.other_version)
            if (!File(top, DATA).exists()) throw Problem(R.string.not_whole)
            program.setExecutable(true)
            val old = File(c.filesDir, "game.old")
            old.deleteRecursively()
            Game.dir(c).renameTo(old)
            if (!top.renameTo(Game.dir(c))) { old.renameTo(Game.dir(c)); throw IOException("rename") }
            val prefix = top.relativeTo(new).path.let { if (it.isEmpty()) "" else "$it/" }
            list(c).writeText(sums.lines().filter { it.isNotEmpty() }.joinToString("\n") { it.substringBeforeLast('\t') + "\t" + it.substringAfterLast('\t').removePrefix(prefix) })
            old.deleteRecursively()
        } finally { new.deleteRecursively() }
    }

    private fun save(i: InputStream, to: File, name: String, sums: StringBuilder, buffer: ByteArray, tell: (Int) -> Unit) {
        val crc = CRC32()
        var n = 0L
        to.parentFile!!.mkdirs()
        to.outputStream().use { o ->
            while (true) { val k = i.read(buffer); if (k < 0) break; o.write(buffer, 0, k); crc.update(buffer, 0, k); n += k; tell(k) }
        }
        sums.append(n).append('\t').append(crc.value).append('\t').append(name).append('\n')
    }

    fun fromArchive(c: Context, u: Uri) = replace(c) { to, sums ->
        val whole = size(c, u)
        val raw = Counting(c.contentResolver.openInputStream(u) ?: throw Problem(R.string.cant_open))
        BufferedInputStream(raw, 1 shl 16).use { b ->
            b.mark(8)
            val m1 = b.read(); val m2 = b.read()
            b.reset()
            if (m1 == 'P'.code && m2 == 'K'.code) throw Problem(R.string.windows_version)
            if (m1 != 0x1f || m2 != 0x8b) throw Problem(R.string.not_the_game)
            try { untar(GZIPInputStream(b, 1 shl 16), to, sums) { Job.progress(raw.n, whole) } }
            catch (_: java.io.EOFException) { throw Problem(R.string.not_whole) }
            catch (_: java.util.zip.ZipException) { throw Problem(R.string.not_whole) }
        }
    }

    /** Enough of tar for the official archive: files, folders, long names. Links are left out. */
    private fun untar(i: InputStream, to: File, sums: StringBuilder, tell: () -> Unit) {
        val h = ByteArray(512); val buffer = ByteArray(1 shl 16)
        val root = to.canonicalPath + "/"
        fun fill(b: ByteArray, n: Int): Boolean {
            var got = 0
            while (got < n) { val k = i.read(b, got, n - got); if (k < 0) { if (got == 0) return false; throw java.io.EOFException() }; got += k }
            return true
        }
        fun text(o: Int, l: Int) = String(h, o, l, Charsets.UTF_8).substringBefore('\u0000')
        var long: String? = null
        var any = false
        while (fill(h, 512)) {
            if (h.all { it == 0.toByte() }) return
            if (text(257, 5) != "ustar" && !any) throw Problem(R.string.not_the_game)
            any = true
            val size = if (h[124] < 0) h.slice(125..135).fold(0L) { n, b -> n shl 8 or (b.toLong() and 255) }
                else text(124, 12).trim().ifEmpty { "0" }.toLongOrNull(8) ?: throw Problem(R.string.not_whole)
            val type = h[156].toInt().toChar()
            val prefix = if (text(257, 8) == "ustar") text(345, 155) else ""
            val name = long ?: if (prefix.isEmpty()) text(0, 100) else prefix + "/" + text(0, 100)
            var left = size
            val body = object : InputStream() {
                override fun read(): Int = throw UnsupportedOperationException()
                override fun read(b: ByteArray, o: Int, l: Int): Int {
                    if (left == 0L) return -1
                    val k = i.read(b, o, minOf(l.toLong(), left).toInt())
                    if (k < 0) throw java.io.EOFException()
                    left -= k
                    return k
                }
            }
            long = null
            when (type) {
                'L' -> long = String(body.readAll(), Charsets.UTF_8).trimEnd('\u0000')
                'x' -> long = pax(body.readAll())
                '0', '\u0000', '7' -> {
                    val f = File(to, name)
                    if (!f.canonicalPath.startsWith(root)) throw Problem(R.string.not_the_game)      // never outside our folder
                    if (!name.endsWith("/")) save(body, f, name.removePrefix("./"), sums, buffer) { tell() }
                }
            }
            while (left > 0) body.read(buffer, 0, buffer.size)
            val pad = ((512 - size % 512) % 512).toInt()
            if (pad > 0 && !fill(buffer, pad)) throw java.io.EOFException()
        }
        if (!any) throw Problem(R.string.not_the_game)
    }
    private fun InputStream.readAll(): ByteArray {
        val o = java.io.ByteArrayOutputStream(); val b = ByteArray(4096)
        while (true) { val k = read(b, 0, b.size); if (k < 0) return o.toByteArray(); if (o.size() > 1 shl 20) throw Problem(R.string.not_the_game); o.write(b, 0, k) }
    }
    private fun pax(b: ByteArray): String? = String(b, Charsets.UTF_8).lines().firstNotNullOfOrNull { l -> l.substringAfter(' ').takeIf { it.startsWith("path=") }?.substring(5) }

    /** A folder with the game already unpacked. */
    fun fromFolder(c: Context, tree: Uri) = replace(c) { to, sums ->
        class Doc(val id: String, val name: String, val dir: Boolean, val size: Long)
        fun children(id: String): List<Doc> {
            val out = ArrayList<Doc>()
            c.contentResolver.query(DocumentsContract.buildChildDocumentsUriUsingTree(tree, id), arrayOf(DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_SIZE), null, null, null)?.use {
                while (it.moveToNext()) out += Doc(it.getString(0), it.getString(1), it.getString(2) == DocumentsContract.Document.MIME_TYPE_DIR, it.getLong(3))
            }
            return out
        }
        // the folder itself, or the one that holds it
        fun find(id: String, deep: Int): String? {
            val l = children(id)
            if (l.any { it.name == PROGRAM && !it.dir } && l.any { it.name == "assets" && it.dir }) return id
            return if (deep == 0) null else l.filter { it.dir }.firstNotNullOfOrNull { find(it.id, deep - 1) }
        }
        val top = find(DocumentsContract.getTreeDocumentId(tree), 2) ?: throw Problem(R.string.not_the_game)
        val buffer = ByteArray(1 shl 16)
        var n = 0L
        fun copy(id: String, path: String) {
            for (d in children(id)) {
                if (d.name == "." || d.name == ".." || '/' in d.name) continue
                if (d.dir) copy(d.id, "$path${d.name}/")
                else (c.contentResolver.openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree, d.id)) ?: throw Problem(R.string.cant_open)).use {
                    save(it, File(to, path + d.name), path + d.name, sums, buffer) { k -> n += k; Job.progress(n, SIZE) }
                }
            }
        }
        copy(top, "")
    }

    /** Every file against its checksum from the import. */
    fun verify(c: Context) {
        val l = list(c)
        if (!Game.installed(c)) throw Problem(R.string.not_whole)
        if (!l.exists()) return
        val files = l.readLines().map { it.split('\t', limit = 3) }.filter { it.size == 3 && it[2] !in OURS }
        val whole = files.sumOf { it[0].toLong() }
        var n = 0L
        val b = ByteArray(1 shl 16)
        for ((size, sum, name) in files) {
            val f = File(Game.dir(c), name)
            if (f.length() != size.toLong()) throw Problem(R.string.damaged, name)
            val crc = CRC32()
            f.inputStream().use { while (true) { val k = it.read(b); if (k < 0) break; crc.update(b, 0, k); n += k; Job.progress(n, whole) } }
            if (crc.value != sum.toLong()) throw Problem(R.string.damaged, name)
        }
    }
    private val OURS = setOf("assets/gamecontrollerdb.txt")         // pbshim writes this one

    fun remove(c: Context) { Game.dir(c).deleteRecursively(); list(c).delete(); File(c.filesDir, "box64").deleteRecursively() }
    fun bytes(c: Context) = Game.dir(c).walkTopDown().filter { it.isFile }.sumOf { it.length() }

    // ---- the progress ----
    private fun saves(c: Context) = File(Game.home(c), ".config/pb")
    // the previews of the stages are made again by themselves
    private fun kept(name: String) = !name.startsWith("layoutprev2/") && name != "build-code"

    fun exportProgress(c: Context, to: Uri) {
        val dir = saves(c)
        val files = dir.walkTopDown().filter { it.isFile && kept(it.relativeTo(dir).path) }.toList()
        if (files.isEmpty()) throw Problem(R.string.no_progress)
        ZipOutputStream(c.contentResolver.openOutputStream(to, "wt") ?: throw Problem(R.string.cant_open)).use { z ->
            for (f in files) { z.putNextEntry(ZipEntry(f.relativeTo(dir).path)); f.inputStream().use { it.copyTo(z) }; z.closeEntry() }
        }
    }

    fun importProgress(c: Context, from: Uri) {
        val new = File(c.cacheDir, "progress").apply { deleteRecursively(); mkdirs() }
        val root = new.canonicalPath + "/"
        var n = 0L
        try {
            ZipInputStream(c.contentResolver.openInputStream(from) ?: throw Problem(R.string.cant_open)).use { z ->
                val b = ByteArray(1 shl 16)
                while (true) {
                    val e = z.nextEntry ?: break
                    val f = File(new, e.name)
                    if (!f.canonicalPath.startsWith(root)) throw Problem(R.string.not_progress)
                    if (e.isDirectory || !kept(e.name)) continue
                    f.parentFile!!.mkdirs()
                    f.outputStream().use { o -> while (true) { val k = z.read(b); if (k < 0) break; n += k; if (n > 200_000_000) throw Problem(R.string.not_progress); o.write(b, 0, k) } }
                }
            }
            if (!File(new, "config.ini").exists()) throw Problem(R.string.not_progress)
            val dir = saves(c).apply { mkdirs() }
            dir.listFiles()!!.filter { kept(it.name) && it.name != "layoutprev2" }.forEach { it.deleteRecursively() }
            new.copyRecursively(dir, overwrite = true)
        } finally { new.deleteRecursively() }
    }

    /** How many of the stages the game has gone through: it does that once, at its first start. */
    const val STAGES = 819
    fun stages(c: Context) = File(saves(c), "layoutprev2").list()?.size ?: 0
}
