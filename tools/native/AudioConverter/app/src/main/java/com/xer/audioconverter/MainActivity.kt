package com.xer.audioconverter

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.widget.ArrayAdapter
import android.widget.Button
import android.widget.LinearLayout
import android.widget.Spinner
import android.widget.TextView
import com.xer.native.sdk.XerAudioNative
import com.xer.native.sdk.XerFileIo

class MainActivity : Activity() {
    private val pickAudioRequest = 42
    private var inputPath: String? = null
    private lateinit var statusView: TextView
    private lateinit var formatSpinner: Spinner

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(32, 32, 32, 32)
        }
        setContentView(root)

        root.addView(TextView(this).apply {
            text = "XER Audio Converter\nwav/mp3/ogg through XER::Audio::CodecIO"
            textSize = 20f
        })
        val select = Button(this).apply { text = "Select input audio" }
        formatSpinner = Spinner(this)
        formatSpinner.adapter = ArrayAdapter(
            this,
            android.R.layout.simple_spinner_dropdown_item,
            listOf("wav", "mp3", "ogg")
        )
        val convert = Button(this).apply { text = "Convert" }
        statusView = TextView(this).apply { text = "No file selected" }
        root.addView(select)
        root.addView(formatSpinner)
        root.addView(convert)
        root.addView(statusView)

        select.setOnClickListener {
            startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type = "audio/*"
            }, pickAudioRequest)
        }
        convert.setOnClickListener {
            val input = inputPath
            if (input == null) {
                statusView.text = "Select an input file first"
                return@setOnClickListener
            }
            val extension = formatSpinner.selectedItem.toString()
            val output = XerFileIo.outputFile(this, "xer-converted", extension)
            statusView.text = "Converting..."
            Thread {
                val error = XerAudioNative.convert(input, output.absolutePath)
                runOnUiThread {
                    statusView.text = if (error.isEmpty()) {
                        "Saved: ${output.absolutePath}"
                    } else {
                        "Conversion failed: $error"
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
