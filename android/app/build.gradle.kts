import org.gradle.api.file.FileSystemOperations
import javax.inject.Inject

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.compose)
}

android {
    namespace = "p1.nav.app"
    compileSdk = 37
    buildToolsVersion = "36.0.0"
    defaultConfig {
        applicationId = "org.p1linux.navigation"
        minSdk = 26
        targetSdk = 36
        versionCode = 6
        versionName = "1.5.0"
        ndk { abiFilters += "arm64-v8a" }
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }
    buildTypes {
        release {
            // 课程项目的预览版：不可调试，用构建电脑的调试密钥签名。换一台电脑构建的版本不能覆盖安装。
            signingConfig = signingConfigs.getByName("debug")
        }
    }
    buildFeatures { compose = true }
    // 模型不压缩：载入时直接映射安装包，不用先在内存里解压出约 400 MB。
    androidResources { noCompress += "onnx" }
    // sherpa-onnx 的 C 和 C++ 接口用不到，应用只用 JNI 库。
    packaging { jniLibs.excludes += listOf("**/libsherpa-onnx-c-api.so", "**/libsherpa-onnx-cxx-api.so") }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    testOptions {
        unitTests {
            isIncludeAndroidResources = true
            all { test ->
                test.inputs.property("P1_CAPTURE_DIR", providers.environmentVariable("P1_CAPTURE_DIR")).optional(true)
                // 可选：预先下载好的安卓运行库（android-all-instrumented-*.jar）所在目录；没有时由 Robolectric 自己下载。
                providers.environmentVariable("P1_ROBOLECTRIC_DIR").orNull?.let {
                    test.systemProperty("robolectric.offline", "true")
                    test.systemProperty("robolectric.dependency.dir", it)
                }
            }
        }
    }
    // 可选：手机上的识别测试用的录音，目录中有 wavs/list.txt（每行“编号 文字”）和 wavs/<编号>.wav。
    providers.environmentVariable("P1_VOICE_WAVS").orNull?.let { sourceSets["androidTest"].assets.directories += it }
}

// 语音规则、例句和中文模型在仓库里各只有一份，构建时复制进安装包。
abstract class VoiceAssets @Inject constructor(private val files: FileSystemOperations) : DefaultTask() {
    @get:InputDirectory @get:PathSensitive(PathSensitivity.RELATIVE)
    abstract val rules: DirectoryProperty

    @get:Internal
    abstract val models: DirectoryProperty

    @get:InputFiles @get:PathSensitive(PathSensitivity.RELATIVE)
    val modelFiles get() = models.asFileTree.matching { include("x-asr-zh-en-480ms/**", "sense-voice-small/**") }

    @get:OutputDirectory
    abstract val output: DirectoryProperty

    @TaskAction
    fun copy() {
        if (modelFiles.isEmpty) throw GradleException("没有中文语音模型。请先在仓库根目录运行 tools/fetch-voice-deps.sh")
        files.sync {
            from(rules)
            from(modelFiles)
            into(output)
        }
    }
}

val voiceAssets = tasks.register<VoiceAssets>("voiceAssets") {
    rules = rootDir.resolve("../resources/voice")
    models = rootDir.resolve("../third_party/voice/resources")
}
androidComponents.onVariants { it.sources.assets?.addGeneratedSourceDirectory(voiceAssets, VoiceAssets::output) }

dependencies {
    implementation(project(":core"))
    implementation(libs.coroutines.android)
    implementation(platform(libs.compose.bom))
    implementation(libs.compose.material3)
    implementation(libs.activity.compose)
    implementation(libs.lifecycle.compose)
    implementation(libs.maplibre)
    implementation(files("../../third_party/voice/android/sherpa-onnx-2.0.4.aar")) // 由 tools/fetch-voice-deps.sh 下载并校验
    testImplementation(libs.junit)
    testImplementation(libs.robolectric)
    testImplementation(platform(libs.compose.bom))
    testImplementation(libs.compose.ui.test)
    debugImplementation(libs.compose.ui.test.manifest)
    androidTestImplementation(libs.test.runner)
    androidTestImplementation(libs.test.junit)
}
