package com.xer.audiofxplayer;

import com.xer.nativesdk.XerAudio;
import com.xer.nativesdk.XerNative;
import com.xer.nativesdk.XerNativeException;

/** Small synchronous facade over the typed Java XER audio API. */
final class XerPlayer {
    private XerPlayer() {
    }

    static String engineName() {
        try {
            final String version = XerNative.catalogObject().optString("xerVersion", "");
            return version.isEmpty() ? "XER JNI" : "XER " + version + " JNI";
        } catch (XerNativeException | UnsatisfiedLinkError error) {
            return "XER JNI";
        }
    }

    static String load(String path) {
        try {
            XerAudio.playerLoad(path);
            return "";
        } catch (XerNativeException error) {
            return error.getMessage();
        }
    }

    static String start() {
        try {
            XerAudio.playerStart();
            return "";
        } catch (XerNativeException error) {
            return error.getMessage();
        }
    }

    static void stop() {
        try {
            XerAudio.playerStop();
        } catch (XerNativeException ignored) {
        }
    }

    static boolean isPlaying() {
        try {
            return XerAudio.playerIsPlaying();
        } catch (XerNativeException error) {
            return false;
        }
    }

    static boolean pause() {
        try {
            return XerAudio.playerPause();
        } catch (XerNativeException error) {
            return false;
        }
    }

    static String resume() {
        try {
            XerAudio.playerResume();
            return "";
        } catch (XerNativeException error) {
            return error.getMessage();
        }
    }

    static boolean seek(double seconds) {
        try {
            return XerAudio.playerSeek(seconds);
        } catch (XerNativeException error) {
            return false;
        }
    }

    static double position() {
        try {
            return XerAudio.playerPosition();
        } catch (XerNativeException error) {
            return 0.0;
        }
    }

    static double duration() {
        try {
            return XerAudio.playerDuration();
        } catch (XerNativeException error) {
            return 0.0;
        }
    }

    static void setVolume(float volume) {
        try {
            XerAudio.playerSetVolume(volume);
        } catch (XerNativeException ignored) {
        }
    }

    static void setLooping(boolean looping) {
        try {
            XerAudio.playerSetLooping(looping);
        } catch (XerNativeException ignored) {
        }
    }

    static void setEffectEnabled(String effect, boolean enabled) {
        try {
            XerAudio.playerSetEffectEnabled(effect, enabled);
        } catch (XerNativeException ignored) {
        }
    }

    static void setEffectParameter(String effect, String parameter, float value) {
        try {
            XerAudio.playerSetEffectParameter(effect, parameter, value);
        } catch (XerNativeException ignored) {
        }
    }
}
