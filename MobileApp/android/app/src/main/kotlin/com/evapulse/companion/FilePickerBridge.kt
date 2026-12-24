package com.evapulse.companion

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.provider.OpenableColumns
import android.webkit.MimeTypeMap
import java.io.File
import java.io.FileOutputStream
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicReference

/**
 * Storage Access Framework picker. The UI thread launches ACTION_OPEN_DOCUMENT;
 * the Rust worker thread blocks on a latch until the user picks or cancels.
 */
class FilePickerBridge(private val activity: Activity) {
    private val lock = Any()
    private var pending: PendingPick? = null

    fun pickFile(mimeFilter: String): String? {
        val latch = CountDownLatch(1)
        val result = AtomicReference<String?>(null)
        val error = AtomicReference<String?>(null)
        synchronized(lock) {
            pending?.latch?.countDown()
            pending = PendingPick(latch, result, error)
        }
        activity.runOnUiThread {
            try {
                val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                    addCategory(Intent.CATEGORY_OPENABLE)
                    type = primaryMime(mimeFilter)
                    val extras = extraMimes(mimeFilter)
                    if (extras.isNotEmpty()) {
                        putExtra(Intent.EXTRA_MIME_TYPES, extras)
                    }
                    addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                }
                @Suppress("DEPRECATION")
                activity.startActivityForResult(intent, REQUEST_CODE)
            } catch (ex: Exception) {
                error.set(ex.message ?: "Unable to open the file picker")
                latch.countDown()
            }
        }
        if (!latch.await(5, TimeUnit.MINUTES)) {
            throw RuntimeException("File picker timed out")
        }
        error.get()?.let { throw RuntimeException(it) }
        return result.get()
    }

    fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        if (requestCode != REQUEST_CODE) {
            return
        }
        val current = synchronized(lock) { pending } ?: return
        try {
            if (resultCode != Activity.RESULT_OK || data?.data == null) {
                current.result.set(null)
            } else {
                current.result.set(copyToCache(data.data!!))
            }
        } catch (ex: Exception) {
            current.error.set(ex.message ?: "Failed to copy the selected file")
        } finally {
            current.latch.countDown()
            synchronized(lock) {
                if (pending === current) {
                    pending = null
                }
            }
        }
    }

    private fun copyToCache(uri: Uri): String {
        val displayName = queryDisplayName(uri) ?: fallbackName(uri)
        val safeName = displayName.replace(Regex("[^A-Za-z0-9._-]"), "_").ifBlank { "picked.bin" }
        val dest = File(activity.cacheDir, "pick_${System.currentTimeMillis()}_$safeName")
        activity.contentResolver.openInputStream(uri).use { input ->
            if (input == null) {
                throw RuntimeException("Unable to read the selected file")
            }
            FileOutputStream(dest).use { output ->
                input.copyTo(output, 64 * 1024)
            }
        }
        return dest.absolutePath
    }

    private fun queryDisplayName(uri: Uri): String? {
        activity.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
            ?.use { cursor ->
                if (cursor.moveToFirst()) {
                    val idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                    if (idx >= 0) {
                        return cursor.getString(idx)
                    }
                }
            }
        return uri.lastPathSegment
    }

    private fun fallbackName(uri: Uri): String {
        val mime = activity.contentResolver.getType(uri)
        val ext = mime?.let { MimeTypeMap.getSingleton().getExtensionFromMimeType(it) } ?: "bin"
        return "picked.$ext"
    }

    private fun primaryMime(filter: String): String {
        val parts = splitFilter(filter)
        return if (parts.size == 1) parts[0] else "*/*"
    }

    private fun extraMimes(filter: String): Array<String> {
        val parts = splitFilter(filter)
        return if (parts.size <= 1) emptyArray() else parts.toTypedArray()
    }

    private fun splitFilter(filter: String): List<String> {
        val raw = filter.trim().ifBlank { "*/*" }
        return raw.split('|', ',', ';')
            .map { it.trim() }
            .filter { it.isNotEmpty() }
            .ifEmpty { listOf("*/*") }
    }

    private data class PendingPick(
        val latch: CountDownLatch,
        val result: AtomicReference<String?>,
        val error: AtomicReference<String?>,
    )

    companion object {
        const val REQUEST_CODE = 0x4556
    }
}
