package com.xer.xerplayer

import android.test.InstrumentationTestCase
import android.util.Log
import com.xer.native.sdk.XerAudioNative
import kotlin.system.measureNanoTime

@Suppress("DEPRECATION")
class PlayerStateTest : InstrumentationTestCase() {
    fun testState() {
        val state = DoubleArray(3)
        assertFalse(XerAudioNative.playerReadState(DoubleArray(2)))
        repeat(100) { assertTrue(XerAudioNative.playerReadState(state)) }
        val singles = measureNanoTime {
            repeat(10000) {
                XerAudioNative.playerGetPosition()
                XerAudioNative.playerGetDuration()
                XerAudioNative.playerIsPlaying()
            }
        }
        val batch = measureNanoTime { repeat(10000) { XerAudioNative.playerReadState(state) } }
        assertTrue(state[0].isFinite() && state[1].isFinite())
        assertTrue(state[2] == 0.0 || state[2] == 1.0)
        Log.i("XER-JNI", "10000 polls, individual ns=$singles, batch ns=$batch")
    }

    fun testReopen() {
        repeat(10) {
            val activity = launchActivity(instrumentation.targetContext.packageName,
                                          MainActivity::class.java, null)
            instrumentation.runOnMainSync { activity.finish() }
            instrumentation.waitForIdleSync()
        }
    }
}
