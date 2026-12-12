#include <jni.h>

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_native_sdk_XerAudioNative_nativeLibraryName(JNIEnv* env, jclass) {
    return env->NewStringUTF("AudioConverter");
}
