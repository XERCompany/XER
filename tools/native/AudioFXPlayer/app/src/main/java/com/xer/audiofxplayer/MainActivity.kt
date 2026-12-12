package com.xer.audiofxplayer

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.widget.Button
import android.widget.CheckBox
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.TextView
import com.xer.native.sdk.XerAudioNative
import com.xer.native.sdk.XerFileIo

private data class FxControl(
    val id: String,
    val label: String,
    val parameter: String,
    val minValue: Float,
    val maxValue: Float,
    val defaultValue: Float,
)

class MainActivity : Activity() {
    private val pickAudioRequest = 41
    private var inputPath: String? = null
    private lateinit var statusView: TextView

    private val controls = listOf(
        FxControl("compressor", "Compressor", "threshold", -36f, 0f, -14f),
        FxControl("distortion", "Tube distortion", "drive", 0.5f, 8f, 2f),
        FxControl("bitcrush", "Bitcrusher", "bits", 3f, 16f, 10f),
        FxControl("gate", "Noise gate", "threshold", -72f, -12f, -46f),
        FxControl("expander", "Expander", "ratio", 1f, 5f, 1.8f),
        FxControl("graphic_eq", "Graphic EQ", "gain", -12f, 12f, 0f),
        FxControl("parametric_eq", "Parametric EQ", "gain", -12f, 12f, 0f),
        FxControl("autotune", "AutoTune pitch correct", "amount", 0f, 1f, 0.88f),
        FxControl("tremolo", "Tremolo", "mix", 0f, 1f, 1f),
        FxControl("phaser", "Phaser", "mix", 0f, 1f, 0.5f),
        FxControl("chorus", "Chorus", "mix", 0f, 1f, 0.45f),
        FxControl("flanger", "Flanger", "mix", 0f, 1f, 0.5f),
        FxControl("reverb", "Algorithmic reverb", "mix", 0f, 1f, 0.32f),
    )

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(32, 32, 32, 32)
        }
        val scroll = ScrollView(this)
        scroll.addView(root)
        setContentView(scroll)

        val title = TextView(this).apply {
            text = "XER AudioFX Player\nRealtime JNI/AAudio chain: " + XerAudioNative.nativeLibraryName()
            textSize = 20f
        }
        root.addView(title)

        val select = Button(this).apply { text = "Select audio (wav/mp3/ogg)" }
        val play = Button(this).apply { text = "Play through XER FX" }
        val stop = Button(this).apply { text = "Stop" }
        statusView = TextView(this).apply { text = "No file selected" }
        root.addView(select)
        root.addView(play)
        root.addView(stop)
        root.addView(statusView)

        for (control in controls) {
            val rowTitle = TextView(this).apply { text = control.label; textSize = 16f }
            val enabled = CheckBox(this).apply { text = "enabled" }
            val seek = SeekBar(this).apply { max = 1000 }
            val initialProgress = ((control.defaultValue - control.minValue) /
                (control.maxValue - control.minValue) * 1000f).toInt().coerceIn(0, 1000)
            seek.progress = initialProgress

            fun pushState() {
                XerAudioNative.playerSetEffectEnabled(control.id, enabled.isChecked)
                val value = control.minValue + (control.maxValue - control.minValue) * seek.progress / 1000f
                XerAudioNative.playerSetEffectParameter(control.id, control.parameter, value)
            }
            enabled.setOnCheckedChangeListener { _, _ -> pushState() }
            seek.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(seekBar: SeekBar?, progress: Int, fromUser: Boolean) = pushState()
                override fun onStartTrackingTouch(seekBar: SeekBar?) = Unit
                override fun onStopTrackingTouch(seekBar: SeekBar?) = Unit
            })
            root.addView(rowTitle)
            root.addView(enabled)
            root.addView(seek)
        }

        select.setOnClickListener {
            startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type = "audio/*"
            }, pickAudioRequest)
        }
        play.setOnClickListener {
            val path = inputPath
            if (path == null) {
                statusView.text = "Select an audio file first"
                return@setOnClickListener
            }
            Thread {
                val loadError = XerAudioNative.playerLoad(path)
                val startError = if (loadError.isEmpty()) XerAudioNative.playerStart() else ""
                runOnUiThread {
                    statusView.text = when {
                        loadError.isNotEmpty() -> "Load failed: $loadError"
                        startError.isNotEmpty() -> "Start failed: $startError"
                        else -> "Playing: " + XerAudioNative.playerDescribe()
                    }
                }
            }.start()
        }
        stop.setOnClickListener {
            XerAudioNative.playerStop()
            statusView.text = "Stopped"
        }
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != pickAudioRequest || resultCode != RESULT_OK) return
        val uri: Uri = data?.data ?: return
        inputPath = XerFileIo.copyUriToCache(this, uri)
        statusView.text = if (inputPath != null) "Loaded input: $inputPath" else "Could not copy selected file"
    }

    override fun onDestroy() {
        XerAudioNative.playerStop()
        super.onDestroy()
    }
}
