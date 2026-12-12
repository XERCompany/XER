package com.xer.fxlab

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.widget.ArrayAdapter
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.Spinner
import android.widget.TextView
import com.xer.native.sdk.XerAudioNative
import com.xer.native.sdk.XerFileIo

class MainActivity : Activity() {
    private val pickAudioRequest = 44
    private var inputPath: String? = null
    private lateinit var statusView: TextView
    private lateinit var chainEdit: EditText
    private lateinit var formatSpinner: Spinner
    private lateinit var spatialModeSpinner: Spinner
    private lateinit var voicePresetSpinner: Spinner
    private lateinit var azimuthEdit: EditText
    private lateinit var elevationEdit: EditText
    private lateinit var distanceEdit: EditText

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(32, 32, 32, 32)
        }
        val scroll = ScrollView(this)
        scroll.addView(root)
        setContentView(scroll)

        root.addView(TextView(this).apply {
            text = "XER FxLab\nOffline effect-chain rendering"
            textSize = 20f
        })
        val select = Button(this).apply { text = "Select input audio" }
        chainEdit = EditText(this).apply {
            setText("compressor;distortion:drive=2.5;chorus:mix=0.35;reverb:room=0.65,mix=0.35")
        }
        formatSpinner = Spinner(this)
        formatSpinner.adapter = ArrayAdapter(
            this,
            android.R.layout.simple_spinner_dropdown_item,
            listOf("wav", "mp3", "ogg")
        )
        val render = Button(this).apply { text = "Render output file" }
        spatialModeSpinner = Spinner(this)
        spatialModeSpinner.adapter = ArrayAdapter(
            this,
            android.R.layout.simple_spinner_dropdown_item,
            XerAudioNative.supportedSpatialModes().split(";")
        )
        voicePresetSpinner = Spinner(this)
        voicePresetSpinner.adapter = ArrayAdapter(
            this,
            android.R.layout.simple_spinner_dropdown_item,
            XerAudioNative.supportedVoicePresets().split(";")
        )
        azimuthEdit = EditText(this).apply { setText("45") }
        elevationEdit = EditText(this).apply { setText("15") }
        distanceEdit = EditText(this).apply { setText("2.5") }
        val spatialRender = Button(this).apply { text = "Render 3D Panorama WAV" }
        val voiceRender = Button(this).apply { text = "Render voice effect" }
        statusView = TextView(this).apply {
            text = "Effects: " + XerAudioNative.supportedEffects()
        }
        root.addView(select)
        root.addView(TextView(this).apply { text = "Chain: effect;effect:param=value,param=value" })
        root.addView(chainEdit)
        root.addView(formatSpinner)
        root.addView(render)
        root.addView(TextView(this).apply { text = "3D Panorama: azimuth / elevation / distance meters / output mode" })
        root.addView(azimuthEdit)
        root.addView(elevationEdit)
        root.addView(distanceEdit)
        root.addView(spatialModeSpinner)
        root.addView(spatialRender)
        root.addView(TextView(this).apply { text = "Voice preset" })
        root.addView(voicePresetSpinner)
        root.addView(voiceRender)
        root.addView(statusView)

        select.setOnClickListener {
            startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type = "audio/*"
            }, pickAudioRequest)
        }
        render.setOnClickListener {
            val input = inputPath
            if (input == null) {
                statusView.text = "Select an input file first"
                return@setOnClickListener
            }
            val extension = formatSpinner.selectedItem.toString()
            val output = XerFileIo.outputFile(this, "xer-fxlab", extension)
            val chain = chainEdit.text.toString()
            statusView.text = "Rendering..."
            Thread {
                val error = XerAudioNative.applyFx(input, output.absolutePath, chain)
                runOnUiThread {
                    statusView.text = if (error.isEmpty()) {
                        "Saved: ${output.absolutePath}"
                    } else {
                        "Render failed: $error"
                    }
                }
            }.start()
        }
        spatialRender.setOnClickListener {
            val input = inputPath
            if (input == null) {
                statusView.text = "Select an input file first"
                return@setOnClickListener
            }
            val output = XerFileIo.outputFile(this, "xer-spatial", "wav")
            val azimuth = azimuthEdit.text.toString().toFloatOrNull() ?: 0f
            val elevation = elevationEdit.text.toString().toFloatOrNull() ?: 0f
            val distance = distanceEdit.text.toString().toFloatOrNull() ?: 1f
            val mode = spatialModeSpinner.selectedItem.toString()
            statusView.text = "Rendering 3D Panorama..."
            Thread {
                val error = XerAudioNative.spatialRender(input, output.absolutePath, azimuth, elevation, distance, mode)
                runOnUiThread {
                    statusView.text = if (error.isEmpty()) "Saved: ${output.absolutePath}" else "3D render failed: $error"
                }
            }.start()
        }
        voiceRender.setOnClickListener {
            val input = inputPath
            if (input == null) {
                statusView.text = "Select an input file first"
                return@setOnClickListener
            }
            val extension = formatSpinner.selectedItem.toString()
            val output = XerFileIo.outputFile(this, "xer-voice", extension)
            val preset = voicePresetSpinner.selectedItem.toString()
            statusView.text = "Rendering voice effect..."
            Thread {
                val error = XerAudioNative.voiceTransform(input, output.absolutePath, preset)
                runOnUiThread {
                    statusView.text = if (error.isEmpty()) "Saved: ${output.absolutePath}" else "Voice render failed: $error"
                }
            }.start()
        }
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != pickAudioRequest || resultCode != RESULT_OK) return
        val uri: Uri = data?.data ?: return
        inputPath = XerFileIo.copyUriToCache(this, uri)
        statusView.text = if (inputPath != null) "Input: $inputPath" else "Could not copy selected file"
    }
}
