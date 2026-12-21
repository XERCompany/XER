plugins {
    id("com.android.application")
    kotlin("android")
}

val xerVersionName = System.getenv("XER_VERSION")?.takeIf { it.isNotBlank() }
    ?: rootDir.parentFile.parentFile.parentFile.resolve("XER_VERSION.txt").readText().trim()
val xerVersionParts = xerVersionName.split(".").map { it.toInt() }
require(xerVersionParts.size == 3) { "VERSION must use MAJOR.MINOR.PATCH: $xerVersionName" }
val xerVersionCode = System.getenv("XER_VERSION_CODE")?.toIntOrNull()
    ?: (xerVersionParts[0] * 10000 + xerVersionParts[1] * 100 + xerVersionParts[2])

android {
    namespace = "com.xer.qrcodevision"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.xer.qrcodevision"
        minSdk = 26
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
        targetSdk = 35
        versionCode = xerVersionCode
        versionName = xerVersionName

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
    testOptions.unitTests.isIncludeAndroidResources = true

    buildFeatures {
        buildConfig = true
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    packaging {
        jniLibs {
            useLegacyPackaging = true
        }
    }
}

kotlin {
    compilerOptions {
        jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17)
    }
}

dependencies {
    implementation(kotlin("stdlib"))
    implementation("androidx.appcompat:appcompat:1.7.0")
    implementation("com.google.android.material:material:1.12.0")
    implementation("androidx.core:core:1.13.1")
    implementation("androidx.activity:activity:1.9.3")
    implementation("androidx.exifinterface:exifinterface:1.3.7")
    implementation("androidx.camera:camera-core:1.3.4")
    implementation("androidx.camera:camera-camera2:1.3.4")
    implementation("androidx.camera:camera-lifecycle:1.3.4")
    implementation("androidx.camera:camera-view:1.3.4")
    testImplementation("junit:junit:4.13.2")
    testImplementation("org.robolectric:robolectric:4.14.1")
    testImplementation("org.json:json:20240303")
    androidTestImplementation("androidx.test:runner:1.6.2")
    androidTestImplementation("junit:junit:4.13.2")
}
