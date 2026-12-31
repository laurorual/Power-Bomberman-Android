plugins { id("com.android.application") }

val v = (findProperty("pbVersion") as String?) ?: rootProject.file("VERSION").readText().trim()

android {
    namespace = "io.github.laurorual.powerbomberman"
    compileSdk = 36
    defaultConfig {
        applicationId = "io.github.laurorual.powerbomberman"
        minSdk = 29
        targetSdk = 36
        versionName = v
        versionCode = v.split(".").fold(0) { n, p -> n * 1000 + p.toInt() }
        ndk { abiFilters += "arm64-v8a" }
    }
    // debug.keystore stays in the project folder (not in Git): another key means uninstalling, with the game and the progress
    signingConfigs {
        getByName("debug") { storeFile = rootProject.file("debug.keystore"); storePassword = "android"; keyAlias = "androiddebugkey"; keyPassword = "android" }
    }
    buildTypes {
        release { isMinifyEnabled = false }
    }
    // box64 is a program: it has to be a file in nativeLibraryDir, the only place an app may start one from
    packaging { jniLibs { useLegacyPackaging = true; keepDebugSymbols += "**/*.so" } }
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
    lint { abortOnError = false; checkReleaseBuilds = false }
}
