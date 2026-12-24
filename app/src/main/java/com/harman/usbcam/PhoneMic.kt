package com.harman.usbcam

import android.media.AudioFormat
import android.media.AudioRecord
import android.media.AudioTimestamp
import android.media.MediaRecorder
import android.util.Log
import java.io.DataOutputStream
import java.net.InetAddress
import java.net.ServerSocket
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Phone microphone for lip sync, loopback port 5004. Records only while the PC is connected.
 * Packet: [4B length][8B capture time of first sample, us, monotonic][48 kHz mono PCM16 little-endian].
 */
class PhoneMic(private val enabled: () -> Boolean) {
    @Volatile private var running = true
    private var ss: ServerSocket? = null

    fun start() { Thread({ loop() }, "mic").start() }
    fun stop() { running = false; try { ss?.close() } catch (_: Exception) {} }

    private fun loop() {
        try {
            val s = ServerSocket(5004, 1, InetAddress.getByName("127.0.0.1"))
            ss = s
            while (running) {
                val c = try { s.accept() } catch (_: Exception) { break }
                try { c.tcpNoDelay = true; if (enabled()) record(DataOutputStream(c.getOutputStream())) }
                catch (e: Exception) { Log.i("UsbCam", "mic client ended: ${e.message}") }
                try { c.close() } catch (_: Exception) {}
            }
        } catch (e: Exception) { Log.e("UsbCam", "mic server error: ${e.message}") }
    }

    private fun record(out: DataOutputStream) {
        val rate = 48000
        val n = rate / 100 // 10 ms
        val min = AudioRecord.getMinBufferSize(rate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT)
        val rec = AudioRecord(MediaRecorder.AudioSource.MIC, rate, AudioFormat.CHANNEL_IN_MONO,
            AudioFormat.ENCODING_PCM_16BIT, maxOf(min * 2, n * 8)) // throws SecurityException without permission
        try {
            rec.startRecording()
            val pcm = ByteArray(n * 2)
            val ts = AudioTimestamp()
            var frames = 0L
            while (running && enabled()) {
                var got = 0
                while (got < pcm.size) {
                    val k = rec.read(pcm, got, pcm.size - got)
                    if (k <= 0) return
                    got += k
                }
                val ns = if (rec.getTimestamp(ts, AudioTimestamp.TIMEBASE_MONOTONIC) == AudioRecord.SUCCESS)
                    ts.nanoTime + (frames - ts.framePosition) * 1_000_000_000L / rate
                else System.nanoTime() - 10_000_000L
                frames += n
                val h = ByteBuffer.allocate(12).order(ByteOrder.BIG_ENDIAN).putInt(pcm.size).putLong(ns / 1000).array()
                out.write(h); out.write(pcm)
            }
        } finally { rec.release() }
    }
}
