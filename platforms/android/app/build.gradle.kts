// App Android cho sample 01_triangle (GameActivity + Vulkan). Native build goi CMake root cua repo.
plugins {
    id("com.android.application")
}

android {
    namespace = "com.tengine.sample"
    compileSdk {
        version = release(35)
    }
    ndkVersion = "28.2.13676358"

    defaultConfig {
        applicationId = "com.tengine.sample"
        minSdk = 26
        targetSdk = 35
        versionCode = 1
        versionName = "0.1.0"
        ndk { abiFilters += listOf("arm64-v8a") }
        externalNativeBuild {
            cmake {
                arguments += listOf(
                    "-DANDROID_STL=c++_shared", // prefab Swappy (games-frame-pacing) yeu cau STL shared
                    "-DTE_ANDROID_GAMEACTIVITY=ON",
                    "-DTE_ANDROID_SWAPPY=ON",
                    "-DTE_BUILD_TESTS=OFF",
                    "-DTE_BUILD_TOOLS=OFF",
                    "-DTE_BUILD_SHADERS=OFF" // dung shaders/compiled/*.spv.h da commit
                )
                targets += listOf("te_sample_01_triangle", "te_sample_02_textured_mesh", "te_sample_03_rhi_stress",
                    "te_sample_10_scene_viewer", "te_sample_20_town")
            }
        }
    }

    // Moi sample = 1 flavor (khac applicationId + lib_name). ./gradlew :app:installTriangleDebug / installMeshDebug / installStressDebug
    // / installViewerDebug (flavor viewer dong goi cooked/*.pak cua repo vao assets; pak Reference chi de dev, khong phat hanh).
    flavorDimensions += "sample"
    productFlavors {
        create("triangle") {
            dimension = "sample"
            applicationIdSuffix = ".triangle"
            manifestPlaceholders["teLibName"] = "te_sample_01_triangle"
            manifestPlaceholders["teAppName"] = "TEngine Triangle"
        }
        create("mesh") {
            dimension = "sample"
            applicationIdSuffix = ".mesh"
            manifestPlaceholders["teLibName"] = "te_sample_02_textured_mesh"
            manifestPlaceholders["teAppName"] = "TEngine Mesh"
        }
        create("stress") {
            dimension = "sample"
            applicationIdSuffix = ".stress"
            manifestPlaceholders["teLibName"] = "te_sample_03_rhi_stress"
            manifestPlaceholders["teAppName"] = "TEngine Stress"
        }
        create("viewer") {
            dimension = "sample"
            applicationIdSuffix = ".viewer"
            manifestPlaceholders["teLibName"] = "te_sample_10_scene_viewer"
            manifestPlaceholders["teAppName"] = "TEngine Viewer"
        }
        create("town") {
            // samples/20_town: viewer + dam dong + UI thi tran (chat voi ban phim ao). ./gradlew :app:installTownDebug
            dimension = "sample"
            applicationIdSuffix = ".town"
            manifestPlaceholders["teLibName"] = "te_sample_20_town"
            manifestPlaceholders["teAppName"] = "TEngine Town"
        }
    }

    androidResources {
        noCompress += "pak" // pak da zstd ben trong; de tho trong APK de mmap thang (AAsset_openFileDescriptor64)
    }

    sourceSets {
        getByName("viewer") {
            // Pak da cook (te_cooker --output cooked) -> APK assets/<ten>.pak. Thu muc nam trong .gitignore.
            assets.srcDirs("../../../cooked")
        }
        getByName("town") {
            assets.srcDirs("../../../cooked")
        }
    }

    buildTypes {
        release {
            // Chi de do hieu nang tren may that (CMake Release, -O2): ky bang key debug, KHONG phai ban phat hanh.
            // ./gradlew :app:installViewerRelease
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("debug")
        }
    }

    externalNativeBuild {
        cmake {
            path = file("../../../CMakeLists.txt")
            version = "3.31.6" // cai qua SDK Manager (root CMake can >= 3.28)
        }
    }

    buildFeatures { prefab = true }
    packaging { jniLibs.useLegacyPackaging = false }
}

dependencies {
    implementation("androidx.games:games-activity:3.0.5")
    implementation("androidx.games:games-frame-pacing:2.1.3") // Swappy (prefab swappy_static)
    implementation("androidx.appcompat:appcompat:1.7.0") // GameActivity ke thua AppCompatActivity
}
