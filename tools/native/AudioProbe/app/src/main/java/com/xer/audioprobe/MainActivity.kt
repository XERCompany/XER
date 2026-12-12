package com.xer.audioprobe

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import com.xer.native.sdk.XerAudioNative
import com.xer.native.sdk.XerFileIo

class MainActivity : Activity() {
    private val pickAudioRequest = 43
    private var inputPath: String? = null
    private lateinit var reportView: TextView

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
            text = "XER Audio Probe\nSpectrum, levels, duration and BPM"
            textSize = 20f
        })
        val select = Button(this).apply { text = "Select audio" }
        val analyze = Button(this).apply { text = "Analyze with XER DSP" }
        reportView = TextView(this).apply { text = "No file selected" }
        root.addView(select)
        root.addView(analyze)
        root.addView(reportView)

        select.setOnClickListener {
            startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type = "audio/*"
            }, pickAudioRequest)
        }
        analyze.setOnClickListener {
            val input = inputPath
            if (input == null) {
                reportView.text = "Select an input file first"
                return@setOnClickListener
            }
            reportView.text = "Analyzing..."
            Thread {
                val report = XerAudioNative.probe(input)
                runOnUiThread { reportView.text = report }
            }.start()
        }
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != pickAudioRequest || resultCode != RESULT_OK) return
        val uri: Uri = data?.data ?: return
        inputPath = XerFileIo.copyUriToCache(this, uri)
        reportView.text = if (inputPath != null) "Input: $inputPath" else "Could not copy selected file"
    }
}
