package com.xer.native.sdk

import android.app.Activity
import android.net.Uri
import android.provider.OpenableColumns
import java.io.File

object XerFileIo {
    fun copyUriToCache(activity: Activity, uri: Uri): String? {
        val displayName = queryDisplayName(activity, uri) ?: "input.audio"
        val extension = displayName.substringAfterLast('.', "bin")
        val target = File(activity.cacheDir, "xer-input-${uri.toString().hashCode()}.$extension")
        return runCatching {
            activity.contentResolver.openInputStream(uri)?.use { input ->
                target.outputStream().use { output -> input.copyTo(output) }
            } ?: return null
            target.absolutePath
        }.getOrNull()
    }

    fun outputFile(activity: Activity, prefix: String, extension: String): File {
        val directory = activity.getExternalFilesDir(null) ?: activity.filesDir
        return File(directory, "$prefix-${System.currentTimeMillis()}.$extension")
    }

    private fun queryDisplayName(activity: Activity, uri: Uri): String? {
        return runCatching {
            activity.contentResolver.query(uri, null, null, null, null)?.use { cursor ->
                val index = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                if (index >= 0 && cursor.moveToFirst()) cursor.getString(index) else null
            }
        }.getOrNull()
    }
}
