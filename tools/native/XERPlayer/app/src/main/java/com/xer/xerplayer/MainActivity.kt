package com.xer.xerplayer

import android.app.Activity
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.OpenableColumns
import android.view.Gravity
import android.view.View
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.TextView
import com.xer.native.sdk.XerAudioNative
import java.io.File
import java.io.FileOutputStream

// XER Player — a dark-themed music player on the XER realtime chain.
//
// The audio path is the project JNI SDK: files decode through XER
// CodecIO, pump through AAudio, and pass the XER effect chain on every
// block. Transport logic lives here: playlist, seek, repeat modes,
// shuffle permutation, gapless-ish auto-advance (the next decode
// overlaps the tail of the current track by a few hundred ms at most).

private object Theme {
    val bg = Color.parseColor("#101014")
    val surface = Color.parseColor("#1B1B23")
    val surfaceHigh = Color.parseColor("#26262F")
    val accent = Color.parseColor("#35D07F")
    val text = Color.parseColor("#EDEEF2")
    val muted = Color.parseColor("#8A8F9E")
}

private data class Track(
    val uri: Uri,
    val name: String,
    var cachedFile: File? = null,
)

class MainActivity : Activity() {
    private val pickAudioRequest = 42

    private val tracks = mutableListOf<Track>()
    private var currentIndex = -1
    private var shuffleOn = false
    private var shuffleOrder = mutableListOf<Int>()
    // 0 = repeat all, 1 = repeat one, 2 = repeat off — same cycle as the
    // desktop player, so the two apps read identically.
    private var repeatMode = 0

    private lateinit var playlistBox: LinearLayout
    private lateinit var nowPlaying: TextView
    private lateinit var timeLabel: TextView
    private lateinit var seekBar: SeekBar
    private lateinit var playButton: Button
    private lateinit var repeatButton: Button
    private lateinit var shuffleButton: Button
    private lateinit var volumeBar: SeekBar
    private lateinit var statusView: TextView

    private var userSeeking = false
    private var pausedByUser = false
    private val handler = Handler(Looper.getMainLooper())
    private val ticker = object : Runnable {
        override fun run() {
            tick()
            handler.postDelayed(this, 250)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        XerAudioNative.playerSetLooping(false)

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Theme.bg)
            setPadding(dp(16), dp(12), dp(16), dp(12))
        }
        setContentView(root)

        // ---- header ----
        val header = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val title = TextView(this).apply {
            text = "XER PLAYER"
            textSize = 18f
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(Theme.text)
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
        }
        val openBtn = makeButton("Open") { openPicker() }
        header.addView(title)
        header.addView(openBtn)
        root.addView(header)

        nowPlaying = TextView(this).apply {
            text = "Drop files with Open — they become the playlist"
            textSize = 13f
            setTextColor(Theme.muted)
            setPadding(0, dp(4), 0, dp(8))
        }
        root.addView(nowPlaying)

        // ---- playlist ----
        val playlistScroll = ScrollView(this).apply {
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f)
        }
        playlistBox = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        playlistScroll.addView(playlistBox)
        root.addView(playlistScroll)

        // ---- seek cluster ----
        timeLabel = TextView(this).apply {
            text = "0:00 / 0:00"
            textSize = 12f
            setTextColor(Theme.muted)
            gravity = Gravity.CENTER
            setPadding(0, dp(8), 0, 0)
        }
        root.addView(timeLabel)

        seekBar = SeekBar(this).apply {
            max = 1000
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, progress: Int, fromUser: Boolean) {
                    if (fromUser) {
                        val dur = XerAudioNative.playerGetDuration()
                        if (dur > 0.0) {
                            timeLabel.text = fmtTime(dur * progress / 1000.0) + " / " + fmtTime(dur)
                        }
                    }
                }
                override fun onStartTrackingTouch(sb: SeekBar?) { userSeeking = true }
                override fun onStopTrackingTouch(sb: SeekBar?) {
                    val dur = XerAudioNative.playerGetDuration()
                    if (dur > 0.0) {
                        XerAudioNative.playerSeek(dur * (sb?.progress ?: 0) / 1000.0)
                    }
                    userSeeking = false
                }
            })
        }
        root.addView(seekBar)

        // ---- transport ----
        val transport = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
            setPadding(0, dp(8), 0, 0)
        }
        transport.addView(makeButton("|<<") { stepTrack(-1) })
        playButton = makeButton("Play") { togglePlay() }
        transport.addView(playButton)
        transport.addView(makeButton("Stop") {
            XerAudioNative.playerStop()
            XerAudioNative.playerSeek(0.0)
            playButton.text = "Play"
        })
        transport.addView(makeButton(">>|") { stepTrack(1) })
        root.addView(transport)

        // ---- modes row ----
        val modes = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
        }
        repeatButton = makeButton("RPT all") { cycleRepeat() }
        shuffleButton = makeButton("SHF off") { toggleShuffle() }
        modes.addView(repeatButton)
        modes.addView(shuffleButton)
        root.addView(modes)

        // ---- volume ----
        val volRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val volLabel = TextView(this).apply {
            text = "VOL"
            textSize = 11f
            setTextColor(Theme.muted)
            setPadding(dp(8), 0, dp(8), 0)
        }
        volumeBar = SeekBar(this).apply {
            max = 100
            progress = 80
            layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, progress: Int, fromUser: Boolean) {
                    XerAudioNative.playerSetVolume(progress / 100f)
                }
                override fun onStartTrackingTouch(sb: SeekBar?) = Unit
                override fun onStopTrackingTouch(sb: SeekBar?) = Unit
            })
        }
        volRow.addView(volLabel)
        volRow.addView(volumeBar)
        root.addView(volRow)

        statusView = TextView(this).apply {
            text = ""
            textSize = 11f
            setTextColor(Theme.muted)
            gravity = Gravity.CENTER
        }
        root.addView(statusView)

        XerAudioNative.playerSetVolume(0.8f)
        handler.post(ticker)
    }

    override fun onDestroy() {
        handler.removeCallbacks(ticker)
        XerAudioNative.playerStop()
        super.onDestroy()
    }

    // ------------------------------------------------------------------
    // Playback logic

    private fun tick() {
        if (!userSeeking) {
            val pos = XerAudioNative.playerGetPosition()
            val dur = XerAudioNative.playerGetDuration()
            timeLabel.text = fmtTime(pos) + " / " + fmtTime(dur)
            if (dur > 0.0) {
                seekBar.progress = (pos / dur * 1000.0).toInt().coerceIn(0, 1000)
            }
        }
        val playing = XerAudioNative.playerIsPlaying()
        playButton.text = if (playing) "Pause" else "Play"

        // Auto-advance: the native side pins position == duration and
        // drops playing at the file end (looping is off). Detecting the
        // pair is race-free because both are pinned before the flag.
        // A user pause near the end must not masquerade as a track end —
        // otherwise pausing the last seconds skips the track.
        if (!playing && !pausedByUser && currentIndex >= 0) {
            val dur = XerAudioNative.playerGetDuration()
            val pos = XerAudioNative.playerGetPosition()
            if (dur > 0.0 && pos >= dur - 0.05) {
                advanceAfterEnd()
            }
        }
    }

    private fun advanceAfterEnd() {
        when (repeatMode) {
            1 -> loadAndPlay(currentIndex)           // repeat one
            2 -> {                                    // repeat off
                val next = nextIndex()
                if (next >= 0) loadAndPlay(next)
            }
            else -> {                                 // repeat all
                val next = nextIndex()
                if (next >= 0) loadAndPlay(next)
            }
        }
    }

    private fun nextIndex(): Int {
        if (tracks.isEmpty() || currentIndex < 0) return -1
        if (!shuffleOn) {
            val next = (currentIndex + 1) % tracks.size
            if (repeatMode == 2 && next == 0) return -1
            return next
        }
        val pos = shuffleOrder.indexOf(currentIndex)
        if (pos < 0) return (currentIndex + 1) % tracks.size
        if (pos + 1 < shuffleOrder.size) return shuffleOrder[pos + 1]
        return if (repeatMode == 2) -1 else shuffleOrder[0]
    }

    private fun stepTrack(delta: Int) {
        if (tracks.isEmpty()) return
        val next = if (shuffleOn && delta > 0) {
            nextIndex().takeIf { it >= 0 } ?: shuffleOrder.firstOrNull() ?: 0
        } else {
            ((currentIndex + delta) % tracks.size + tracks.size) % tracks.size
        }
        loadAndPlay(next)
    }

    private fun togglePlay() {
        if (currentIndex < 0) {
            if (tracks.isNotEmpty()) loadAndPlay(0)
            return
        }
        if (XerAudioNative.playerIsPlaying()) {
            XerAudioNative.playerPause()
            pausedByUser = true
        } else {
            pausedByUser = false
            val result = XerAudioNative.playerResume()
            if (result.isNotEmpty()) {
                statusView.text = result
                // A dead stream is rebuilt from scratch at the current
                // position — the user hears a continuation, not a reset.
                loadAndPlay(currentIndex)
            }
        }
    }

    private fun loadAndPlay(index: Int) {
        if (index < 0 || index >= tracks.size) return
        val track = tracks[index]
        val file = ensureCached(track)
        if (file == null) {
            statusView.text = "cannot read " + track.name
            return
        }
        val err = XerAudioNative.playerLoad(file.absolutePath)
        if (err.isNotEmpty()) {
            statusView.text = err
            return
        }
        currentIndex = index
        pausedByUser = false
        val startErr = XerAudioNative.playerStart()
        if (startErr.isNotEmpty()) {
            statusView.text = startErr
        } else {
            statusView.text = ""
        }
        nowPlaying.text = track.name
        nowPlaying.setTextColor(Theme.text)
        refreshPlaylist()
    }

    // SAF uris are streams, not paths — the native decoder needs a real
    // file. Copy once into the app cache and reuse across replays.
    private fun ensureCached(track: Track): File? {
        track.cachedFile?.let { if (it.exists()) return it }
        return try {
            val out = File(cacheDir, "track_" + track.uri.toString().hashCode() + ".audio")
            contentResolver.openInputStream(track.uri)?.use { input ->
                FileOutputStream(out).use { output -> input.copyTo(output) }
            }
            track.cachedFile = out
            out
        } catch (e: Exception) {
            null
        }
    }

    // ------------------------------------------------------------------
    // Playlist UI

    private fun refreshPlaylist() {
        playlistBox.removeAllViews()
        for (i in tracks.indices) {
            val selected = i == currentIndex
            val row = TextView(this).apply {
                text = "%02d  %s".format(i + 1, tracks[i].name)
                textSize = 14f
                setTextColor(if (selected) Theme.accent else Theme.text)
                setPadding(dp(12), dp(10), dp(12), dp(10))
                background = GradientDrawable().apply {
                    setColor(if (selected) Theme.surfaceHigh else Theme.surface)
                    cornerRadius = dp(6).toFloat()
                }
                val params = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT)
                params.setMargins(0, 0, 0, dp(4))
                layoutParams = params
                setOnClickListener { loadAndPlay(i) }
            }
            playlistBox.addView(row)
        }
    }

    // ------------------------------------------------------------------
    // Modes

    private fun cycleRepeat() {
        repeatMode = (repeatMode + 1) % 3
        repeatButton.text = when (repeatMode) {
            1 -> "RPT one"
            2 -> "RPT off"
            else -> "RPT all"
        }
    }

    private fun toggleShuffle() {
        shuffleOn = !shuffleOn
        shuffleButton.text = if (shuffleOn) "SHF on" else "SHF off"
        if (shuffleOn) buildShuffleOrder()
    }

    private fun buildShuffleOrder() {
        shuffleOrder = tracks.indices.toMutableList()
        shuffleOrder.shuffle()
        // Pin the current track at the head of its cycle — same rule as
        // the desktop player, so "next" never teleports mid-play.
        val pos = shuffleOrder.indexOf(currentIndex)
        if (pos > 0) {
            val tmp = shuffleOrder[0]
            shuffleOrder[0] = shuffleOrder[pos]
            shuffleOrder[pos] = tmp
        }
    }

    // ------------------------------------------------------------------
    // Picking

    private fun openPicker() {
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "audio/*"
            putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
        }
        startActivityForResult(intent, pickAudioRequest)
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != pickAudioRequest || resultCode != RESULT_OK || data == null) return

        val uris = mutableListOf<Uri>()
        data.clipData?.let { clip ->
            for (i in 0 until clip.itemCount) uris.add(clip.getItemAt(i).uri)
        }
        data.data?.let { if (!uris.contains(it)) uris.add(it) }
        if (uris.isEmpty()) return

        tracks.clear()
        for (uri in uris) {
            tracks.add(Track(uri, displayName(uri)))
        }
        tracks.sortBy { it.name }
        if (shuffleOn) buildShuffleOrder()
        refreshPlaylist()
        if (tracks.isNotEmpty()) loadAndPlay(0)
    }

    private fun displayName(uri: Uri): String {
        var name = uri.lastPathSegment ?: "track"
        try {
            contentResolver.query(uri, null, null, null, null)?.use { cursor ->
                val column = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                if (column >= 0 && cursor.moveToFirst()) {
                    name = cursor.getString(column) ?: name
                }
            }
        } catch (e: Exception) {
            // The fallback path segment still names the file.
        }
        return name
    }

    // ------------------------------------------------------------------
    // Helpers

    private fun makeButton(label: String, onClick: () -> Unit): Button {
        return Button(this).apply {
            text = label
            textSize = 13f
            setTextColor(Theme.text)
            isAllCaps = false
            background = GradientDrawable().apply {
                setColor(Theme.surfaceHigh)
                cornerRadius = dp(8).toFloat()
            }
            val params = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT)
            params.setMargins(dp(4), 0, dp(4), 0)
            layoutParams = params
            setOnClickListener { onClick() }
        }
    }

    private fun dp(value: Int): Int =
        (value * resources.displayMetrics.density).toInt()

    private fun fmtTime(seconds: Double): String {
        val total = seconds.toInt().coerceAtLeast(0)
        return "%d:%02d".format(total / 60, total % 60)
    }
}
