import java.security.KeyStore
import java.security.MessageDigest

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.compose.compiler)
    alias(libs.plugins.kotlin.serialization)
}

android {
    namespace = "com.ghostdesk.android"
    compileSdk = 36
    ndkVersion = "28.2.13676358"

    defaultConfig {
        applicationId = "com.ghostdesk.android"
        minSdk = 26
        targetSdk = 36
        versionCode = 31
        versionName = "3.6.0"
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"

        ndk {
            abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64")
        }
    }

    // liblo.so: the shared reach library and its JNI (src/main/cpp).
    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.31.6"
        }
    }

    signingConfigs {
        create("release") {
            storeFile = file("keystore/release.keystore")
            storePassword = providers.environmentVariable("KEYSTORE_PASSWORD")
                .orElse(providers.gradleProperty("KEYSTORE_PASSWORD"))
                .getOrElse("ghostdesk")
            keyAlias = providers.environmentVariable("KEY_ALIAS")
                .orElse(providers.gradleProperty("KEY_ALIAS"))
                .getOrElse("ghostdesk")
            keyPassword = providers.environmentVariable("KEY_PASSWORD")
                .orElse(providers.gradleProperty("KEY_PASSWORD"))
                .getOrElse("ghostdesk")
            enableV1Signing = true
            enableV2Signing = true
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            signingConfig = signingConfigs.getByName("release")
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
        }
        debug {
            // A separate app: tests that install and remove it never touch the real one's data.
            applicationIdSuffix = ".debug"
            signingConfig = signingConfigs.getByName("release")
        }
    }

    lint {
        checkReleaseBuilds = false
        abortOnError = true
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    buildFeatures {
        compose = true
        aidl = false
        buildConfig = false
        shaders = false
    }

    sourceSets {
        // Run on this computer and on a phone, whose TLS and Java libraries behave differently.
        for (tests in listOf(getByName("test"), getByName("androidTest"))) {
            tests.kotlin.srcDir("src/sharedTest/java")
            tests.resources.srcDir("../../tests/fixtures") // shared with the Linux tests
        }
        // The browser player of a cast, shared with the Linux host; `castAssets` adds what lives in web/.
        getByName("main").assets.srcDir("../../web/cast")
        getByName("main").assets.srcDir(layout.buildDirectory.dir("generated/castAssets").get().asFile)
        // The viewer's own gamepad, shown by the remote.
        getByName("main").assets.srcDir(layout.buildDirectory.dir("generated/padAssets").get().asFile)
        // The compiled master list (R16), shared with relay/.
        getByName("main").assets.srcDir(layout.buildDirectory.dir("generated/mastersAssets").get().asFile)
    }

    testOptions {
        unitTests.isReturnDefaultValues = true
    }

    packaging {
        resources {
            excludes += "/META-INF/{AL2.0,LGPL2.1}"
        }
    }
}

val castAssets by tasks.registering(Copy::class) {
    from("../../web/ghost.js", "../../web/ghost.css")
    into(layout.buildDirectory.dir("generated/castAssets"))
}
val padAssets by tasks.registering(Sync::class) {
    from("../../web") {
        include("pad/**", "gamepad*.js", "gamepad*.css", "tokens.css", "i18n.js", "i18n/**/*.json")
    }
    into(layout.buildDirectory.dir("generated/padAssets/padroot"))
}
val mastersAssets by tasks.registering(Copy::class) {
    from("../../relay/masters.json")
    into(layout.buildDirectory.dir("generated/mastersAssets"))
}
tasks.named("preBuild") { dependsOn(castAssets, padAssets, mastersAssets) }

kotlin {
    jvmToolchain(17)
}

dependencies {
    val composeBom = platform(libs.androidx.compose.bom)
    implementation(composeBom)

    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.lifecycle.runtime.ktx)
    implementation(libs.androidx.lifecycle.runtime.compose)
    implementation(libs.androidx.lifecycle.viewmodel.compose)
    implementation(libs.androidx.activity.compose)

    implementation(libs.androidx.compose.ui)
    implementation(libs.androidx.compose.ui.tooling.preview)
    implementation(libs.androidx.compose.material3)
    implementation(libs.androidx.compose.material.icons.extended)
    debugImplementation(libs.androidx.compose.ui.tooling)

    implementation(libs.androidx.navigation3.ui)
    implementation(libs.androidx.navigation3.runtime)
    implementation(libs.androidx.lifecycle.viewmodel.navigation3)

    implementation(libs.androidx.camera.core)
    implementation(libs.androidx.camera.camera2)
    implementation(libs.androidx.camera.lifecycle)
    implementation(libs.androidx.camera.view)

    implementation(libs.androidx.media3.exoplayer)
    implementation(libs.androidx.media3.exoplayer.hls)
    implementation(libs.androidx.media3.ui)

    implementation(libs.kotlinx.serialization.json)
    implementation(libs.zxing.core) // QR codes: reading and writing
    implementation(libs.webrtc) // calls: sound and pictures

    testImplementation(libs.junit)
    testImplementation(libs.kotlinx.coroutines.test)
    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.junit)
}

// One permanent signing key (icm/_rules/05-security-and-secrets.md §6): refuse to sign with any other.
val signingKey = android.signingConfigs.getByName("release")
val verifySigningKey by tasks.registering {
    val store = signingKey.storeFile!!
    val password = signingKey.storePassword!!
    val alias = signingKey.keyAlias!!
    val pinned = rootProject.file("signing-cert.sha256")
    doLast {
        if (!store.isFile) throw GradleException("Signing key missing: $store. Restore the permanent key, never create one.")
        val cert = KeyStore.getInstance(store, password.toCharArray()).getCertificate(alias)
            ?: throw GradleException("Signing key $store has no alias '$alias'.")
        val actual = MessageDigest.getInstance("SHA-256").digest(cert.encoded).joinToString("") { "%02x".format(it) }
        if (actual != pinned.readText().trim()) {
            throw GradleException("Signing key $store is not the permanent GhostDesk key ($actual).")
        }
    }
}
tasks.matching { it.name.startsWith("validateSigning") }.configureEach { dependsOn(verifySigningKey) }
