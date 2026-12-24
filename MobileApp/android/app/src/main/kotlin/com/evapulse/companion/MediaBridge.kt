package com.evapulse.companion

import android.graphics.Bitmap
import android.media.MediaExtractor
import android.media.MediaFormat
import android.media.MediaMetadataRetriever
import android.os.Build
import org.json.JSONObject
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.nio.ByteBuffer
import kotlin.math.max
import kotlin.math.roundToInt

/**
 * Hardware-backed media helpers for the Samsung Galaxy A21s.
 * Frames are decoded one at a time and immediately scaled so 1080p bitmaps
 * never accumulate in the 3 GB RAM budget.
 */
class MediaBridge {
    fun probeVideo(path: String): String {
        val retriever = MediaMetadataRetriever()
        return try {
            retriever.setDataSource(path)
            val width = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_VIDEO_WIDTH)
                ?.toIntOrNull() ?: 0
            val height = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_VIDEO_HEIGHT)
                ?.toIntOrNull() ?: 0
            val durationMs = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_DURATION)
                ?.toLongOrNull() ?: 0L
            val hasAudio = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_HAS_AUDIO)
                ?.equals("yes", ignoreCase = true) == true
            val mime = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_MIMETYPE) ?: ""
            val kind = when {
                mime.startsWith("audio") -> "audio"
                mime.startsWith("image") -> "image"
                else -> "video"
            }
            JSONObject()
                .put("kind", kind)
                .put("width", width)
                .put("height", height)
                .put("duration_sec", durationMs / 1000.0)
                .put("has_audio", hasAudio)
                .toString()
        } finally {
            retriever.releaseQuietly()
        }
    }

    fun extractPreviewRgb(path: String, maxDim: Int): ByteArray {
        val retriever = MediaMetadataRetriever()
        var bitmap: Bitmap? = null
        var scaled: Bitmap? = null
        return try {
            retriever.setDataSource(path)
            val targetDim = max(16, maxDim)
            bitmap = fetchFrame(retriever, 0, MediaMetadataRetriever.OPTION_CLOSEST_SYNC, targetDim)
                ?: retriever.frameAtTime
                ?: throw RuntimeException("Unable to decode a preview frame")
            scaled = scaleToMax(bitmap, targetDim)
            packRgb(scaled)
        } finally {
            recycle(scaled)
            if (scaled !== bitmap) {
                recycle(bitmap)
            }
            retriever.releaseQuietly()
        }
    }

    fun decodeFrameRgb(path: String, timeUs: Long, maxDim: Int): ByteArray {
        val retriever = MediaMetadataRetriever()
        var bitmap: Bitmap? = null
        var scaled: Bitmap? = null
        return try {
            retriever.setDataSource(path)
            val targetDim = max(16, maxDim)
            bitmap = fetchFrame(retriever, timeUs, MediaMetadataRetriever.OPTION_CLOSEST, targetDim)
                ?: fetchFrame(retriever, timeUs, MediaMetadataRetriever.OPTION_CLOSEST_SYNC, targetDim)
                ?: throw RuntimeException("Unable to decode frame at ${timeUs}us")
            scaled = scaleToMax(bitmap, targetDim)
            packRgb(scaled)
        } finally {
            recycle(scaled)
            if (scaled !== bitmap) {
                recycle(bitmap)
            }
            retriever.releaseQuietly()
        }
    }

    private fun fetchFrame(
        retriever: MediaMetadataRetriever,
        timeUs: Long,
        option: Int,
        maxDim: Int,
    ): Bitmap? {
        return if (Build.VERSION.SDK_INT >= 27) {
            retriever.getScaledFrameAtTime(timeUs, option, maxDim, maxDim)
        } else {
            retriever.getFrameAtTime(timeUs, option)
        }
    }

    fun extractMp3Audio(
        path: String,
        outPath: String,
        trimStart: Double,
        trimEnd: Double,
        bitrateKbps: Int,
        sampleRateHz: Int,
    ) {
        val source = File(path)
        if (!source.isFile) {
            throw RuntimeException("Audio source not found: $path")
        }
        if (isMp3(source)) {
            source.copyTo(File(outPath), overwrite = true)
            return
        }
        extractRawMp3Track(path, outPath, trimStart, trimEnd, bitrateKbps, sampleRateHz)
    }

    private fun extractRawMp3Track(
        path: String,
        outPath: String,
        trimStart: Double,
        trimEnd: Double,
        bitrateKbps: Int,
        sampleRateHz: Int,
    ) {
        val extractor = MediaExtractor()
        try {
            extractor.setDataSource(path)
            var audioTrack = -1
            var mime = ""
            for (i in 0 until extractor.trackCount) {
                val format = extractor.getTrackFormat(i)
                val trackMime = format.getString(MediaFormat.KEY_MIME) ?: continue
                if (trackMime.startsWith("audio/")) {
                    audioTrack = i
                    mime = trackMime
                    break
                }
            }
            if (audioTrack < 0) {
                throw RuntimeException("No audio track found in $path")
            }
            if (mime != "audio/mpeg" && mime != "audio/mp3") {
                throw RuntimeException(
                    "Android cannot transcode $mime to MP3 on-device. " +
                        "Convert the file to MP3 first (requested ${bitrateKbps} kbps / ${sampleRateHz} Hz).",
                )
            }
            extractor.selectTrack(audioTrack)
            val startUs = (trimStart.coerceAtLeast(0.0) * 1_000_000.0).toLong()
            val endUs = if (trimEnd > 0.0) (trimEnd * 1_000_000.0).toLong() else Long.MAX_VALUE
            if (startUs > 0) {
                extractor.seekTo(startUs, MediaExtractor.SEEK_TO_CLOSEST_SYNC)
            }
            FileOutputStream(outPath).use { output ->
                val buffer = ByteBuffer.allocate(64 * 1024)
                while (true) {
                    val sampleTime = extractor.sampleTime
                    if (sampleTime < 0 || sampleTime > endUs) {
                        break
                    }
                    buffer.clear()
                    val size = extractor.readSampleData(buffer, 0)
                    if (size < 0) {
                        break
                    }
                    if (sampleTime >= startUs) {
                        val bytes = ByteArray(size)
                        buffer.position(0)
                        buffer.get(bytes, 0, size)
                        output.write(bytes)
                    }
                    if (!extractor.advance()) {
                        break
                    }
                }
            }
        } finally {
            extractor.release()
        }
    }

    private fun isMp3(file: File): Boolean {
        if (file.extension.equals("mp3", ignoreCase = true)) {
            return true
        }
        FileInputStream(file).use { input ->
            val header = ByteArray(3)
            val read = input.read(header)
            if (read >= 3 && header[0] == 'I'.code.toByte() && header[1] == 'D'.code.toByte() && header[2] == '3'.code.toByte()) {
                return true
            }
            if (read >= 2 && header[0] == 0xFF.toByte() && (header[1].toInt() and 0xE0) == 0xE0) {
                return true
            }
        }
        return false
    }

    private fun scaleToMax(src: Bitmap, maxDim: Int): Bitmap {
        val w = src.width
        val h = src.height
        val longest = max(w, h)
        if (longest <= maxDim) {
            return if (src.config == Bitmap.Config.ARGB_8888) src else src.copy(Bitmap.Config.ARGB_8888, false)
        }
        val scale = maxDim.toFloat() / longest.toFloat()
        val nw = max(1, (w * scale).roundToInt())
        val nh = max(1, (h * scale).roundToInt())
        return Bitmap.createScaledBitmap(src, nw, nh, true)
    }

    private fun packRgb(bitmap: Bitmap): ByteArray {
        val w = bitmap.width
        val h = bitmap.height
        val pixels = IntArray(w * h)
        bitmap.getPixels(pixels, 0, w, 0, 0, w, h)
        val out = ByteArray(8 + w * h * 3)
        writeIntLE(out, 0, w)
        writeIntLE(out, 4, h)
        var o = 8
        for (pixel in pixels) {
            out[o++] = ((pixel shr 16) and 0xFF).toByte()
            out[o++] = ((pixel shr 8) and 0xFF).toByte()
            out[o++] = (pixel and 0xFF).toByte()
        }
        return out
    }

    private fun writeIntLE(dest: ByteArray, offset: Int, value: Int) {
        dest[offset] = (value and 0xFF).toByte()
        dest[offset + 1] = ((value shr 8) and 0xFF).toByte()
        dest[offset + 2] = ((value shr 16) and 0xFF).toByte()
        dest[offset + 3] = ((value shr 24) and 0xFF).toByte()
    }

    private fun recycle(bitmap: Bitmap?) {
        if (bitmap != null && !bitmap.isRecycled) {
            bitmap.recycle()
        }
    }

    private fun MediaMetadataRetriever.releaseQuietly() {
        try {
            release()
        } catch (_: Exception) {
        }
    }
}
