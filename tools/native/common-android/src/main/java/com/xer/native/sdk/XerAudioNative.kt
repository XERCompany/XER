package com.xer.native.sdk

object XerAudioNative {
    init {
        System.loadLibrary("xer_native_app")
    }

    external fun nativeLibraryName(): String
    external fun probe(path: String): String
    external fun convert(inputPath: String, outputPath: String): String
    external fun applyFx(inputPath: String, outputPath: String, chainSpec: String): String
    external fun supportedEffects(): String
    external fun spatialRender(
        inputPath: String,
        outputPath: String,
        azimuth: Float,
        elevation: Float,
        distance: Float,
        mode: String
    ): String
    external fun supportedSpatialModes(): String
    external fun voiceTransform(inputPath: String, outputPath: String, preset: String): String
    external fun supportedVoicePresets(): String

    external fun playerSeek(seconds: Double): Boolean
    // Reuse a three-element array for position, duration and playing (1 or 0).
    external fun playerReadState(out: DoubleArray): Boolean
    external fun playerGetPosition(): Double
    external fun playerGetDuration(): Double
    external fun playerSetVolume(volume: Float)
    external fun playerSetLooping(looping: Boolean)
    external fun playerPause(): Boolean
    external fun playerResume(): String
    external fun playerIsLoaded(): Boolean

    external fun playerLoad(path: String): String
    external fun playerStart(): String
    external fun playerStop()
    external fun playerIsPlaying(): Boolean
    external fun playerDescribe(): String
    external fun playerSetEffectEnabled(effect: String, enabled: Boolean): Boolean
    external fun playerSetEffectParameter(effect: String, parameter: String, value: Float): Boolean
}
