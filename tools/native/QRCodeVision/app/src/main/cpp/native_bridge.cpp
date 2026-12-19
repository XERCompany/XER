#include <jni.h>

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_qrcodevision_XerVisionNative_nativeLibraryName(JNIEnv* env, jclass) {
    return env->NewStringUTF("QRCodeVision");
}
