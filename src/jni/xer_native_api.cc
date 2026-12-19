#include <jni.h>

#include "xer_jni_modules.h"

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_nativesdk_XerNative_catalog(JNIEnv* env, jclass) {
    return XER::Jni::ToJString(env, XER::Jni::CatalogJson());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_nativesdk_XerNative_invoke(JNIEnv* env, jclass, jstring module, jstring operation, jstring payload) {
    return XER::Jni::ToJString(env, XER::Jni::InvokeJson(
        XER::Jni::ToStdString(env, module),
        XER::Jni::ToStdString(env, operation),
        XER::Jni::ToStdString(env, payload)));
}
