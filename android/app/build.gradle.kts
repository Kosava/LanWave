import java.util.Properties

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.plugin.compose")
}

// Ključ za potpisivanje nije u repou. Putanja do signing.properties se zadaje sa -PsigningFile=...
val signing = (findProperty("signingFile") as String?)?.let { path ->
    Properties().apply { file(path).inputStream().use { load(it) } }
}

android {
    namespace = "io.github.kosava.lanwave"
    compileSdk { version = release(37) { minorApiLevel = 2 } }
    defaultConfig {
        applicationId = "io.github.kosava.lanwave"
        minSdk = 29          // TLS 1.3 i ALPN su deo sistema od Androida 10
        targetSdk = 36
        versionCode = 2
        versionName = "2.1.1"
        // Telefoni su ARM; za emulator: -Pabi=x86_64
        ndk { abiFilters += (findProperty("abi") as String? ?: "arm64-v8a,armeabi-v7a").split(",") }
    }
    if (signing != null) signingConfigs.create("release") {
        storeFile = file(signing.getProperty("storeFile"))
        storePassword = signing.getProperty("storePassword")
        keyAlias = signing.getProperty("keyAlias")
        keyPassword = signing.getProperty("storePassword")
    }
    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
            signingConfig = signingConfigs.findByName("release")
        }
    }
    buildFeatures { compose = true }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    packaging { resources.excludes += "META-INF/{AL2.0,LGPL2.1}" }
}

dependencies {
    implementation(platform("androidx.compose:compose-bom:2026.12.00"))
    implementation("androidx.compose.material3:material3")
    implementation("androidx.activity:activity-compose:1.13.1")
    implementation("androidx.core:core-ktx:1.20.0")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.11.1")
    implementation("io.github.webrtc-sdk:android:150.7871.10")
    testImplementation("junit:junit:4.13.2")
}
