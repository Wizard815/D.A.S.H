plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.android)
    alias(libs.plugins.kotlin.compose)
}

android {
    namespace = "dash.app"
    compileSdk = 36

    defaultConfig {
        applicationId = "dash.app"
        minSdk = 26
        targetSdk = 36
        // CI sets both from the run number, so every release is newer than the last
        // (Obtainium and Android compare them). Local builds stay 1 / 0.1.0.
        versionCode = (System.getenv("DASH_VERSION_CODE") ?: "1").toInt()
        versionName = System.getenv("DASH_VERSION_NAME") ?: "0.1.0"
    }

    // The one permanent release key (docs/app/README.md, "Signing key"). CI decodes the
    // DASH_KEYSTORE_B64 secret to a file and sets DASH_KEYSTORE. Without it, release
    // builds are signed with the debug key: they install, but can't update a signed one.
    signingConfigs {
        create("release") {
            val ks = System.getenv("DASH_KEYSTORE")
            if (!ks.isNullOrBlank()) {
                storeFile = file(ks)
                storePassword = System.getenv("DASH_KEYSTORE_PASSWORD")
                keyAlias = System.getenv("DASH_KEY_ALIAS")?.takeIf { it.isNotBlank() } ?: "dash"
                keyPassword = System.getenv("DASH_KEYSTORE_PASSWORD")
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName(if (System.getenv("DASH_KEYSTORE").isNullOrBlank()) "debug" else "release")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    buildFeatures { compose = true }
}

kotlin {
    compilerOptions { jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17) }
}

dependencies {
    implementation(project(":core"))
    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.activity.compose)
    implementation(libs.androidx.lifecycle.viewmodel.compose)
    implementation(libs.androidx.lifecycle.runtime.compose)
    implementation(platform(libs.compose.bom))
    implementation(libs.compose.ui)
    implementation(libs.compose.foundation)
    implementation(libs.compose.material3)
    implementation(libs.compose.ui.tooling.preview)
    implementation(libs.kotlinx.coroutines.android)
    testImplementation(libs.junit)
}

// The app's unit tests include core's: frames, glance, fob status, signing.
tasks.matching { it.name == "testDebugUnitTest" }.configureEach {
    dependsOn(":core:test")
}
