import java.io.FileInputStream
import java.util.Properties

plugins {
    id("com.android.application")
}

val releaseKeystoreProps = Properties().apply {
    val propPath = System.getenv("WARLOK_KEYSTORE_PROPERTIES")
    val propFile = if (!propPath.isNullOrBlank()) file(propPath) else rootProject.file("keystore.properties")
    if (propFile.isFile) {
        FileInputStream(propFile).use { load(it) }
    }
}
val releaseStorePath: String? = System.getenv("WARLOK_KEYSTORE_PATH")
    ?: releaseKeystoreProps.getProperty("storeFile")
val hasReleaseKeystore = !releaseStorePath.isNullOrBlank() && file(releaseStorePath).isFile

android {
    namespace = "com.crispcode.warlokchessxr"
    compileSdk = 35
    buildToolsVersion = "37.0.0"
    ndkVersion = "28.2.13676358"

    defaultConfig {
        applicationId = "com.crispcode.warlokchessxr"
        minSdk = 29
        targetSdk = 35
        versionCode = 3
        versionName = "1.0.3"

        ndk {
            abiFilters += "arm64-v8a"
        }

        externalNativeBuild {
            cmake {
                targets += "warlok_xr_app"
                cppFlags += "-std=c++20"
                arguments += listOf(
                    "-DANDROID_STL=c++_shared",
                    "-DWARLOK_BUILD_TESTS=OFF",
                    "-DWARLOK_BUILD_TOOLS=OFF",
                    "-DWARLOK_BUILD_RUNTIME=ON"
                )
            }
        }
    }

    flavorDimensions += "store"
    productFlavors {
        create("universal") {
            dimension = "store"
            applicationId = "com.crispcode.warlokchessxr"
            minSdk = 29
        }
        create("galaxyxr") {
            dimension = "store"
            applicationId = "com.crispcode.warlokchessxr"
            minSdk = 34
        }
        create("pico") {
            dimension = "store"
            applicationId = "com.crispcode.warlokchessxr.pico"
            minSdk = 29
            externalNativeBuild {
                cmake {
                    arguments += "-DWARLOK_USE_PICO_OPENXR_LOADER=ON"
                }
            }
        }
    }

    sourceSets {
        getByName("pico") {
            // Package PICO's official OpenXR SDK 6.0.0 loader (engine/third_party/pico_openxr/libs/arm64-v8a/libopenxr_loader.so)
            jniLibs.srcDirs("../../third_party/pico_openxr/libs")
        }
    }

    signingConfigs {
        if (hasReleaseKeystore) {
            create("release") {
                storeFile = file(releaseStorePath!!)
                storePassword = System.getenv("WARLOK_KEYSTORE_PASSWORD")
                    ?: releaseKeystoreProps.getProperty("storePassword")
                keyAlias = System.getenv("WARLOK_KEY_ALIAS")
                    ?: releaseKeystoreProps.getProperty("keyAlias")
                keyPassword = System.getenv("WARLOK_KEY_PASSWORD")
                    ?: releaseKeystoreProps.getProperty("keyPassword")
                enableV1Signing = true
                enableV2Signing = true
                enableV3Signing = true
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = if (hasReleaseKeystore) {
                signingConfigs.getByName("release")
            } else {
                // Local sideload fallback when no release keystore is configured
                signingConfigs.getByName("debug")
            }
        }
        debug {
            isJniDebuggable = true
        }
    }

    buildFeatures {
        prefab = true
    }

    // Zero decompression latency on cold start (< 2s): mmap directly via AAssetManager
    androidResources {
        noCompress += listOf("glb", "ktx2", "opus", "wav", "ttf", "po")
    }

    packaging {
        jniLibs {
            useLegacyPackaging = true
        }
    }

    externalNativeBuild {
        cmake {
            path = file("../../CMakeLists.txt")
            version = "3.22.1"
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

dependencies {
    // Khronos Android OpenXR Loader for Galaxy XR & Universal builds;
    // the pico flavor links & packages PICO's official OpenXR SDK 6.0.0 loader from engine/third_party/pico_openxr/.
    "universalImplementation"("org.khronos.openxr:openxr_loader_for_android:1.1.43")
    "galaxyxrImplementation"("org.khronos.openxr:openxr_loader_for_android:1.1.43")
}
