// SPDX-License-Identifier: MIT
package io.github.laurorual.powerbomberman

import android.app.Activity
import android.app.AlertDialog
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.DocumentsContract
import android.view.Gravity
import android.view.InputDevice
import android.view.KeyEvent
import android.view.View
import android.view.ViewGroup
import android.view.WindowInsets
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import io.github.laurorual.powerbomberman.Ui.dp
import io.github.laurorual.powerbomberman.Ui.line
import io.github.laurorual.powerbomberman.Ui.put
import io.github.laurorual.powerbomberman.Ui.share

/** The launcher: the three steps of the first start, then a stage with the Play button and the rest below it. */
class MainActivity : Activity(), Job.Watcher {
    private enum class Page { HOME, CONTROLS, PAD, OPTIONS, FILES, UPDATE, HELP }
    private var page = Page.HOME
    private lateinit var s: Settings
    private lateinit var body: LinearLayout
    private lateinit var scroll: ScrollView
    private var bar: ProgressBar? = null
    private var barText: TextView? = null
    private var after: () -> Unit = {}          // what follows the work that is going on
    private var pad: InputDevice? = null
    private var release: Updates.Release? = null
    private var looked = false

    override fun attachBaseContext(c: Context) = super.attachBaseContext(Settings.localized(c))

    override fun onCreate(b: Bundle?) {
        super.onCreate(b)
        // the icon, with the game still open behind it: go back to that
        if (!isTaskRoot && intent.hasCategory(Intent.CATEGORY_LAUNCHER) && b == null) { finish(); return }
        s = Settings(this)
        body = Ui.column(this) {}
        scroll = ScrollView(this).apply {
            isFillViewport = true; clipToPadding = false
            addView(FrameLayout(context).apply { addView(body) })
        }
        setContentView(FrameLayout(this).apply { background = Ui.night; addView(scroll) })
        scroll.setOnApplyWindowInsetsListener { v, i ->
            @Suppress("DEPRECATION")
            if (Build.VERSION.SDK_INT >= 30) i.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout()).let { v.setPadding(it.left, it.top, it.right, it.bottom) }
            else v.setPadding(i.systemWindowInsetLeft, i.systemWindowInsetTop, i.systemWindowInsetRight, i.systemWindowInsetBottom)
            i
        }
        scroll.addOnLayoutChangeListener { _, _, t, _, o, _, t0, _, o0 -> if (o - t != o0 - t0 && page == Page.HOME && wide()) scroll.post { if (!isFinishing) show(page) } }
        if (debuggable() && intent.hasExtra("turn")) requestedOrientation = intent.getIntExtra("turn", -1)
        page = Page.entries[b?.getInt("page") ?: 0].let { if (it == Page.PAD) Page.CONTROLS else it }
        show(page)
        // debug builds, from ADB: "env", settings for the game; "turn", the position; "empty", the page of a new phone
        if (debuggable()) intent.getStringArrayExtra("env")?.let { play(it) }
    }
    private fun debuggable() = applicationInfo.flags and android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE != 0
    override fun onNewIntent(i: Intent) { super.onNewIntent(i); if (debuggable()) i.getStringArrayExtra("env")?.let { play(it) } }
    override fun onSaveInstanceState(b: Bundle) { super.onSaveInstanceState(b); b.putInt("page", page.ordinal) }
    override fun onConfigurationChanged(n: android.content.res.Configuration) {
        super.onConfigurationChanged(n)
        show(page)
    }
    override fun onResume() { super.onResume(); if (isFinishing) return; Job.watcher = this; if (page == Page.HOME || page == Page.CONTROLS) show(page); askAboutFailure()
        if (permission) { permission = false; release?.let { if (page == Page.UPDATE && !Job.running && Updates.allowed(applicationContext)) install(it) } }
        Updates.daily(applicationContext) { release = it; if (page == Page.HOME && !isFinishing) show(page) } }
    override fun onPause() { super.onPause(); if (Job.watcher === this) Job.watcher = null }

    @Deprecated("Deprecated in Java")
    override fun onBackPressed() {
        when (page) {
            Page.HOME -> @Suppress("DEPRECATION") super.onBackPressed()
            Page.PAD -> show(Page.CONTROLS)
            else -> show(Page.HOME)
        }
    }
    // a pad's B goes back; the other buttons are Android's (A chooses)
    override fun onKeyDown(code: Int, e: KeyEvent): Boolean {
        if (page == Page.PAD && learn(code)) return true
        if (code == KeyEvent.KEYCODE_BUTTON_B) { @Suppress("DEPRECATION") onBackPressed(); return true }
        return super.onKeyDown(code, e)
    }

    private fun show(p: Page) {
        val same = page == p
        page = p
        bar = null; barText = null; learning = null
        val y = scroll.scrollY
        body.removeAllViews()
        val home = p == Page.HOME && Game.installed(this) && !(debuggable() && intent.hasExtra("empty")) && !(Job.running && Job.title == R.string.importing)
        body.orientation = LinearLayout.VERTICAL
        body.layoutParams = if (home) FrameLayout.LayoutParams(-1, if (wide() && room() > 0) room() else -1) else FrameLayout.LayoutParams(minOf(dp(600), resources.displayMetrics.widthPixels), -2, Gravity.CENTER_HORIZONTAL or Gravity.TOP)
        if (home || p == Page.HOME) body.setPadding(0, 0, 0, 0) else body.setPadding(dp(16), dp(12), dp(16), dp(28))
        body.run {
            when (p) {
                Page.HOME -> if (home) home() else setup()
                Page.CONTROLS -> controls()
                Page.PAD -> padPage()
                Page.OPTIONS -> options()
                Page.FILES -> files()
                Page.UPDATE -> update()
                Page.HELP -> help()
            }
        }
        if (same) scroll.post { scroll.scrollTo(0, y) } else scroll.scrollTo(0, 0)
        if (!body.isInTouchMode) body.post { (body.findViewWithTag<View>("first") ?: body).requestFocus() }
    }

    private fun wide() = resources.configuration.run { screenWidthDp > screenHeightDp }
    private fun room() = scroll.height - scroll.paddingTop - scroll.paddingBottom

    // ---- parts ----
    /** The bar over a stage, as in the game: the flame, the name, and what is going on. */
    private fun LinearLayout.scoreboard(what: CharSequence) {
        line(Ui.row(context) {
            setBackgroundColor(Ui.NIGHT)
            setPadding(dp(16), dp(12), dp(16), dp(12))
            addView(ImageView(context).apply { background = resources.getDrawable(R.drawable.flame, null).apply { isFilterBitmap = false }; contentDescription = null }, LinearLayout.LayoutParams(dp(48), dp(48)))
            addView(Ui.column(context) {
                setPadding(dp(14), 0, 0, 0)
                addView(Ui.heading(context, getString(R.string.app_name), 31f))
                addView(Ui.text(context, what, 14f, Ui.SOFT))
            })
        })
        addView(View(context).apply { setBackgroundColor(Ui.FLAME) }, LinearLayout.LayoutParams(-1, dp(3)))
    }
    private fun LinearLayout.title(t: Int) {
        addView(Ui.row(context) {
            addView(Ui.button(context, "‹") { @Suppress("DEPRECATION") onBackPressed() }.apply { contentDescription = getString(R.string.back); textSize = 24f; minWidth = 0; minimumWidth = 0; setPadding(0, 0, 0, dp(6)) },
                LinearLayout.LayoutParams(dp(50), dp(50)))
            addView(Ui.heading(context, getString(t), 34f).apply { setPadding(dp(14), 0, 0, 0) })
        })
    }
    private fun LinearLayout.part(t: Int) = put(Ui.heading(context, getString(t), 24f, Ui.SUN), 24)
    private fun LinearLayout.note(t: CharSequence, top: Int = 8) = put(Ui.text(context, t, 15f, Ui.SOFT), top)

    /** The work that is going on, instead of the buttons that start it. */
    private fun LinearLayout.work() {
        put(Ui.card(context) {
            barText = Ui.text(context, getString(Job.title), 16f, bold = true).also { addView(it) }
            bar = put(ProgressBar(context, null, android.R.attr.progressBarStyleHorizontal).apply { max = 100; isIndeterminate = true; progressTintList = android.content.res.ColorStateList.valueOf(Ui.SUN); indeterminateTintList = progressTintList }, 10)
            note(getString(R.string.keep_open))
            put(Ui.button(context, getString(R.string.cancel)) { Job.cancelled = true }.apply { tag = "first" })
        })
    }
    override fun progress(percent: Int) {
        val b = bar ?: return
        b.isIndeterminate = percent < 0
        if (percent >= 0) { b.progress = percent; barText?.text = "${getString(Job.title)} $percent%" }
    }
    override fun done(error: Exception?) {
        window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        val then = after
        after = {}
        if (error == null) then()
        show(page)
        if (error != null) Report.note(this, "${resources.getResourceEntryName(Job.title)}: ${(error as? Problem)?.let { resources.getResourceEntryName(it.text) + it.args.joinToString("") { a -> " $a" } } ?: error}")
        if (error != null && (error as? Problem)?.text != R.string.cancelled) tell(message(error))
    }
    private fun message(e: Exception) = when (e) {
        is Problem -> getString(e.text, *e.args)
        else -> getString(if ("ENOSPC" in e.toString()) R.string.disk_full else R.string.failed, e.message ?: e.javaClass.simpleName)
    }
    private fun work(title: Int, then: () -> Unit = {}, job: () -> Unit) {
        if (Job.running) return
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        after = then
        Job.start(title, job)
        show(page)
    }
    private fun tell(s: CharSequence) { AlertDialog.Builder(this).setMessage(s).setPositiveButton(android.R.string.ok, null).show() }
    private fun ask(s: Int, yes: Int, then: () -> Unit) { AlertDialog.Builder(this).setMessage(s).setPositiveButton(yes) { _, _ -> then() }.setNegativeButton(R.string.cancel, null).show() }
    private fun toast(s: Int) = Toast.makeText(this, s, Toast.LENGTH_SHORT).show()

    // ---- the first start ----
    private fun LinearLayout.setup() {
        scoreboard(getString(R.string.tagline))
        addView(stage(), LinearLayout.LayoutParams(-1, dp(150)))
        val steps = Ui.column(context) { setPadding(dp(16), dp(2), dp(16), dp(28)) }
        line(steps)
        if (Job.running) { steps.work(); return }
        steps.steps()
    }
    private fun LinearLayout.steps() {
        fun step(n: Int, t: Int, sub: Int, more: LinearLayout.() -> Unit) = put(Ui.card(context) {
            addView(Ui.row(context) {
                addView(Ui.heading(context, "$n", 24f, Ui.INK).apply { gravity = Gravity.CENTER; background = Block(dp(3), Ui.SUN, Ui.FLAME, 0) }, LinearLayout.LayoutParams(dp(36), dp(38)))
                addView(Ui.heading(context, getString(t), 25f).apply { setPadding(dp(12), 0, 0, 0) })
            })
            note(getString(sub))
            more()
        }, 14)
        step(1, R.string.step1, R.string.step1_text) { put(Ui.button(context, getString(R.string.open_page)) { page(PAGE) }.apply { tag = "first" }) }
        step(2, R.string.step2, R.string.step2_text) {
            put(Ui.button(context, getString(R.string.choose_file), true) { pick(ARCHIVE) })
            put(Ui.button(context, getString(R.string.choose_folder)) { pick(FOLDER) })
        }
        step(3, R.string.step3, R.string.step3_text) {}
        put(Ui.row(context) {
            share(Ui.button(context, getString(R.string.options)) { show(Page.OPTIONS) })
            share(Ui.button(context, getString(R.string.help)) { show(Page.HELP) })
        }, 16)
    }
    private fun page(url: String) = try { startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url))) } catch (_: ActivityNotFoundException) { tell(url) }

    // ---- home ----
    private fun LinearLayout.home() {
        val wide = wide()
        val new = Updates.known(context)
        val play = Ui.button(context, getString(if (Game.running) R.string.resume else R.string.play), true) { play(null) }.apply { tag = "first"; textSize = 32f }
        val list = Ui.column(context) {
            setPadding(dp(12), dp(12), dp(12), dp(16))
            line(Ui.group(context) {
                fun update() = line(Ui.entry(context, getString(R.string.update), getString(if (new != null) R.string.update_there else R.string.update_sub), new, Pixels.ARROW) { show(Page.UPDATE) })
                if (new != null) update()
                line(Ui.entry(context, getString(R.string.controls), padsLine(), icon = Pixels.PAD) { show(Page.CONTROLS) })
                line(Ui.entry(context, getString(R.string.options), getString(R.string.options_sub), icon = Pixels.GEAR) { show(Page.OPTIONS) })
                line(Ui.entry(context, getString(R.string.files), getString(R.string.files_sub), icon = Pixels.FOLDER) { show(Page.FILES) })
                if (new == null) update()
                line(Ui.entry(context, getString(R.string.help), getString(R.string.help_sub), icon = Pixels.ASK) { show(Page.HELP) })
            })
        }
        val what = getString(R.string.version, Updates.version(context))
        if (wide) {
            orientation = LinearLayout.HORIZONTAL
            addView(Ui.column(context) { scoreboard(what); addView(stage(), LinearLayout.LayoutParams(-1, 0, 1f))
                addView(play, LinearLayout.LayoutParams(-1, dp(68)).apply { setMargins(dp(12), dp(12), dp(12), dp(12)) }) }, LinearLayout.LayoutParams(0, -1, 1f))
            // the stage stays, only the list moves
            addView(ScrollView(context).apply { isFillViewport = true; isVerticalScrollBarEnabled = false; addView(list.apply { gravity = Gravity.CENTER_VERTICAL }) }, LinearLayout.LayoutParams(0, -1, 1f))
        } else {
            scoreboard(what)
            addView(stage().apply { minimumHeight = dp(170) }, LinearLayout.LayoutParams(-1, 0, 1f))
            addView(play, LinearLayout.LayoutParams(-1, dp(72)).apply { setMargins(dp(12), dp(14), dp(12), 0) })
            line(list)
        }
    }
    private fun stage() = View(this).apply { background = Stage() }
    private fun padsLine(): String {
        val n = PadInput.pads()
        return if (n.isEmpty()) getString(R.string.controls_sub) else getString(R.string.controls_pad, n.joinToString { it.name })
    }
    private fun play(env: Array<String>?) = startActivity(Intent(this, GameActivity::class.java).apply { if (env != null) putExtra("env", env) })

    // ---- controls ----
    private fun LinearLayout.controls() {
        title(R.string.controls)
        put(Ui.group(context) { line(Ui.entry(context, getString(R.string.edit_touch), getString(R.string.edit_touch_sub)) { startActivity(Intent(context, EditorActivity::class.java)) }.apply { tag = "first" }) }, 16)
        part(R.string.real_pads)
        val all = PadInput.pads()
        if (all.isEmpty()) note(getString(R.string.no_pads))
        else put(Ui.group(context) { for (d in all) line(Ui.entry(context, d.name, getString(R.string.pad_sub), playerName(PadInput.player(context, d))) { pad = d; show(Page.PAD) }) }, 10)
        put(Ui.button(context, getString(R.string.look_again)) { show(Page.CONTROLS) }, 12)
        note(getString(R.string.pads_note), 14)
    }
    private fun playerName(p: Int) = if (p == 0) getString(R.string.automatic) else getString(R.string.player_n, p)

    private var learning: ArrayDeque<Key>? = null
    private val learnt = LinkedHashMap<Int, Key>()
    private var asking: TextView? = null
    private fun LinearLayout.padPage() {
        val d = pad ?: return controls()
        title(R.string.real_pads)
        note(d.name, 14)
        put(Ui.group(context) { line(Ui.entry(context, getString(R.string.player), getString(R.string.player_sub), playerName(PadInput.player(context, d))) {
            PadInput.setPlayer(context, d, (PadInput.player(context, d) + 1) % 5); show(Page.PAD)
        }.apply { tag = "first" }) }, 14)
        put(Ui.card(context) {
            asking = Ui.text(context, getString(R.string.map_now), 18f, bold = true).also { addView(it) }
            val m = PadInput.map(context, d)
            for (k in Key.entries) note("${getString(k.what)}: " + (m.filterValues { it == k }.keys.joinToString(", ") { keyName(it) }.ifEmpty { "–" }), 4)
        }, 10)
        put(Ui.button(context, getString(R.string.map_change)) {
            learnt.clear(); learning = ArrayDeque(Key.entries); body.requestFocus(); askNext()
        }, 10)
        put(Ui.button(context, getString(R.string.map_usual)) { PadInput.setMap(context, d, null); show(Page.PAD) }, 10)
    }
    private fun keyName(k: Int) = KeyEvent.keyCodeToString(k).removePrefix("KEYCODE_").removePrefix("BUTTON_")
    private fun askNext() {
        val k = learning?.firstOrNull()
        if (k == null) {
            learning = null
            PadInput.setMap(this, pad!!, learnt.toMap())
            toast(R.string.saved); show(Page.PAD); return
        }
        asking?.text = getString(R.string.press_for, getString(k.what))
        asking?.setTextColor(Ui.SUN)
    }
    private fun learn(code: Int): Boolean {
        val q = learning ?: return false
        if (!KeyEvent.isGamepadButton(code) || code == KeyEvent.KEYCODE_BUTTON_MODE) return false
        if (code in learnt) return true
        learnt[code] = q.removeFirst()
        askNext()
        return true
    }

    // ---- options ----
    private fun LinearLayout.options() {
        title(R.string.options)
        fun switch(t: Int, sub: Int, get: () -> Boolean, set: (Boolean) -> Unit, on: Int = R.string.on, off: Int = R.string.off): View {
            lateinit var v: View
            v = Ui.entry(context, getString(t), getString(sub), getString(if (get()) on else off)) { set(!get()); Ui.value(v, getString(if (get()) on else off)) }
            return v
        }
        val names = listOf("" to getString(R.string.automatic), "pt-BR" to "Português", "en" to "English")
        put(Ui.group(context) {
            line(switch(R.string.picture, R.string.picture_sub, { s.fill }, { s.fill = it }, R.string.picture_fill, R.string.picture_original)).tag = "first"
            line(switch(R.string.vibrate, R.string.vibrate_sub, { s.vibrate }, { s.vibrate = it }))
            line(Ui.entry(context, getString(R.string.language), getString(R.string.language_sub), names.first { it.first == s.language }.second) {
                s.language = names[(names.indexOfFirst { it.first == s.language } + 1) % names.size].first
                recreate()
            })
        }, 16)
        note(getString(R.string.volume_note), 14)
    }

    // ---- files ----
    private fun LinearLayout.files() {
        title(R.string.files)
        if (Job.running) { work(); return }
        note(getString(R.string.files_there, Files.bytes(context) / 1_000_000), 14)
        put(Ui.group(context) {
            line(Ui.entry(context, getString(R.string.verify), getString(R.string.verify_sub)) { idle { work(R.string.verifying, { toast(R.string.verified) }) { Files.verify(applicationContext) } } }.apply { tag = "first" })
            line(Ui.entry(context, getString(R.string.change), getString(R.string.change_sub)) { idle { pick(ARCHIVE) } })
            line(Ui.entry(context, getString(R.string.remove), getString(R.string.remove_sub)) { idle { ask(R.string.remove_ask, R.string.remove) { Files.remove(context); show(Page.HOME) } } })
        }, 12)
        part(R.string.progress)
        put(Ui.group(context) {
            line(Ui.entry(context, getString(R.string.export), getString(R.string.export_sub)) { idle { pick(EXPORT) } })
            line(Ui.entry(context, getString(R.string.import_), getString(R.string.import_sub)) { idle { ask(R.string.import_ask, R.string.import_) { pick(IMPORT) } } })
        }, 10)
    }
    private fun idle(then: () -> Unit) { if (Game.running) tell(getString(R.string.game_open)) else then() }

    // ---- updates ----
    private fun LinearLayout.update() {
        title(R.string.update)
        note(getString(R.string.version, Updates.version(context)), 14)
        if (Job.running) { work(); return }
        val r = release
        // found when the app opened, or on another day: its notes come from the page again
        if (r == null && !looked && Updates.known(context) != null) { post { if (page == Page.UPDATE) lookForUpdate() }; return }
        if (r != null) {
            put(Ui.card(context) {
                addView(Ui.heading(context, getString(R.string.update_new, r.version), 25f))
                if (r.notes.isNotBlank()) note(r.notes)
                put(Ui.button(context, getString(R.string.update_install), true) { idle {
                    if (Updates.allowed(applicationContext)) install(r)
                    else { permission = true; startActivity(Intent(android.provider.Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:$packageName"))) }
                } }.apply { tag = "first" })
            })
            note(getString(R.string.update_note), 14)
            return
        }
        if (looked) note(getString(R.string.update_latest))
        put(Ui.button(context, getString(R.string.update_look), true) { lookForUpdate() }.apply { tag = "first" }, 14)
        note(getString(R.string.update_daily), 14)
    }
    /** Android's page for the permission is open; with it given, the update goes on by itself. */
    private var permission = false
    private fun install(r: Updates.Release) = work(R.string.downloading) { Updates.install(applicationContext, r) }
    private fun lookForUpdate() = work(R.string.looking, { looked = true }) { looked = true; release = Updates.look(applicationContext) }

    // ---- help ----
    private fun LinearLayout.help() {
        title(R.string.help)
        val q = resources.getStringArray(R.array.help)
        for (i in q.indices step 2) put(Ui.card(context) { addView(Ui.text(context, q[i], 17f, bold = true)); note(q[i + 1], 6) }.apply { if (i == 0) { tag = "first"; isFocusable = true } }, 12)
        part(R.string.report)
        put(Ui.card(context) {
            addView(Ui.text(context, getString(R.string.report_text), 15f, Ui.SOFT))
            put(Ui.button(context, getString(R.string.share_log)) { shareLog() })
            put(Ui.button(context, getString(R.string.save_log)) { pick(LOG) }, 8)
            put(Ui.button(context, getString(R.string.issues)) { page("https://github.com/${Updates.REPO}/issues") }, 8)
        }, 10)
        part(R.string.about_title)
        put(Ui.card(context) {
            addView(Ui.text(context, getString(R.string.about), 15f, Ui.SOFT))
            put(Ui.button(context, getString(R.string.open_page)) { page(PAGE) })
            put(Ui.button(context, getString(R.string.licences)) { licences() }, 8)
        }, 10)
    }
    private fun licences() {
        fun text(n: String) = assets.open("licences/$n").use { it.readBytes().decodeToString() }
        val all = assets.list("licences")!!.filter { it != "README.txt" }.toTypedArray()
        AlertDialog.Builder(this).setMessage(text("README.txt")).setPositiveButton(android.R.string.ok, null)
            .setNeutralButton(R.string.licence_texts) { _, _ -> AlertDialog.Builder(this).setItems(all) { _, i -> tell(text(all[i])) }.show() }.show()
    }
    private fun shareLog() = startActivity(Intent.createChooser(Report.share(this), getString(R.string.share_log)))
    /** After a crash, once. */
    private fun askAboutFailure() {
        Report.takeFailure(this) ?: return
        AlertDialog.Builder(this).setTitle(R.string.failed_title).setMessage(R.string.failed_text)
            .setPositiveButton(R.string.share_log) { _, _ -> shareLog() }.setNegativeButton(R.string.not_now, null).show()
    }

    // ---- files from outside ----
    private fun pick(what: Int) {
        val i = when (what) {
            FOLDER -> Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
            EXPORT -> Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("application/zip").putExtra(Intent.EXTRA_TITLE, "power-bomberman-progress.zip")
            LOG -> Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("text/plain").putExtra(Intent.EXTRA_TITLE, Report.name())
            IMPORT -> Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*")
            else -> Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*")
        }
        // where browsers put things, instead of the list of recent files
        i.putExtra(DocumentsContract.EXTRA_INITIAL_URI, DocumentsContract.buildDocumentUri("com.android.externalstorage.documents", "primary:Download"))
        try { @Suppress("DEPRECATION") startActivityForResult(i, what) } catch (_: ActivityNotFoundException) { tell(getString(R.string.cant_open)) }
    }

    @Deprecated("Deprecated in Java")
    override fun onActivityResult(what: Int, result: Int, data: Intent?) {
        val u = data?.data
        if (result != RESULT_OK || u == null) return
        val c = applicationContext
        Job.watcher = this
        when (what) {
            ARCHIVE -> work(R.string.importing, { page = Page.HOME; offerDelete(u) }) { Files.fromArchive(c, u) }
            FOLDER -> work(R.string.importing, { page = Page.HOME }) { Files.fromFolder(c, u) }
            EXPORT -> work(R.string.exporting, { toast(R.string.exported) }) { Files.exportProgress(c, u) }
            LOG -> work(R.string.exporting, { toast(R.string.saved) }) { c.contentResolver.openOutputStream(u, "wt")!!.use { it.write(Report.text(c).toByteArray()) } }
            IMPORT -> work(R.string.importing_progress, { toast(R.string.imported) }) { Files.importProgress(c, u) }
        }
    }
    private fun offerDelete(u: Uri) {
        AlertDialog.Builder(this).setTitle(R.string.ready).setMessage(R.string.delete_ask)
            .setPositiveButton(R.string.delete) { _, _ -> if (try { DocumentsContract.deleteDocument(contentResolver, u) } catch (_: Exception) { false }) toast(R.string.deleted) else tell(getString(R.string.cant_delete)) }
            .setNegativeButton(R.string.keep, null).show()
    }

    companion object {
        const val PAGE = "https://www.bombermanboard.com/viewtopic.php?t=1925"
        private const val ARCHIVE = 1
        private const val FOLDER = 2
        private const val EXPORT = 3
        private const val IMPORT = 4
        private const val LOG = 5
    }
}
