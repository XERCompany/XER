plugins {
    id("com.android.application")
    kotlin("android")
}

android {
    namespace = "com.xer.audioconverter"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.xer.audioconverter"
        minSdk = 26
        targetSdk = 35
        versionCode = 1
        versionName = "1.0"

        ndk {
            abiFilters += (System.getenv("XER_ANDROID_ABIS") ?: "arm64-v8a,armeabi-v7a,x86_64")
                .split(",")
                .map { it.trim() }
                .filter { it.isNotEmpty() }
        }
        externalNativeBuild {
            cmake {
                val depsPrefix = System.getenv("XER_DEPS_PREFIX") ?: ""
                arguments += "-DXER_DEPS_PREFIX=$depsPrefix"
                cppFlags += "-std=c++23"
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            isShrinkResources = false
            signingConfig = signingConfigs.getByName("debug")
        }
    }

    sourceSets["main"].java.srcDir("../../common-android/src/main/java")

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

kotlin {
    compilerOptions {
        jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17)
    }
}

dependencies {
    implementation(kotlin("stdlib"))
}
