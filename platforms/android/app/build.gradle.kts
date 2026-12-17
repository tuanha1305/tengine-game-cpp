// App Android cho sample 01_triangle (GameActivity + Vulkan). Native build goi CMake root cua repo.
plugins {
    id("com.android.application")
}

android {
    namespace = "com.tengine.sample"
    compileSdk = 35
    ndkVersion = "27.2.12479018"

    defaultConfig {
        applicationId = "com.tengine.sample.triangle"
        minSdk = 26
        targetSdk = 35
        versionCode = 1
        versionName = "0.1.0"
        ndk { abiFilters += listOf("arm64-v8a") }
        externalNativeBuild {
            cmake {
                arguments += listOf(
                    "-DANDROID_STL=c++_static",
                    "-DTE_ANDROID_GAMEACTIVITY=ON",
                    "-DTE_BUILD_TESTS=OFF",
                    "-DTE_BUILD_TOOLS=OFF",
                    "-DTE_BUILD_SHADERS=OFF" // dung shaders/compiled/*.spv.h da commit
                )
                targets += "te_sample_01_triangle"
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("debug") // chi de test; ky that khi phat hanh
        }
    }

    externalNativeBuild {
        cmake {
            path = file("../../../CMakeLists.txt")
            version = "3.30.5" // cai qua SDK Manager (root CMake can >= 3.28)
        }
    }

    buildFeatures { prefab = true }
    packaging { jniLibs.useLegacyPackaging = false }
}

dependencies {
    implementation("androidx.games:games-activity:3.0.5")
    implementation("androidx.appcompat:appcompat:1.7.0") // GameActivity ke thua AppCompatActivity
}
