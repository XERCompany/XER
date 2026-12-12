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
        statusView = TextView(this).apply {
            text = "Effects: " + XerAudioNative.supportedEffects()
        }
        root.addView(select)
        root.addView(TextView(this).apply { text = "Chain: effect;effect:param=value,param=value" })
        root.addView(chainEdit)
        root.addView(formatSpinner)
        root.addView(render)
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
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != pickAudioRequest || resultCode != RESULT_OK) return
        val uri: Uri = data?.data ?: return
        inputPath = XerFileIo.copyUriToCache(this, uri)
        statusView.text = if (inputPath != null) "Input: $inputPath" else "Could not copy selected file"
    }
}
