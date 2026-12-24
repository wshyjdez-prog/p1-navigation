// 与安卓系统无关的部分：接口客户端、导航会话、语音规则。可在电脑上直接测试。
plugins {
    alias(libs.plugins.kotlin.jvm)
    alias(libs.plugins.kotlin.serialization)
}

kotlin { jvmToolchain(17) }

dependencies {
    api(libs.coroutines.core)
    api(libs.serialization.json)
    api(libs.okhttp)
    testImplementation(libs.junit)
    testImplementation(libs.mockwebserver)
}

tasks.test {
    maxParallelForks = 3 // 每个测试类各自启动服务端，互不影响
    // 语音规则与例句只有一份，在仓库的 resources/voice/。
    val voice = rootDir.resolve("../resources/voice")
    inputs.dir(voice)
    systemProperty("p1.voice", voice.absolutePath)
    // 真实服务端：见 docs/android-client.md 的“测试”。没有设置时，相关测试显示为跳过。
    for (name in listOf("P1_BUILD_DIR", "P1_REAL_DATASET_DIR")) inputs.property(name, providers.environmentVariable(name)).optional(true)
    testLogging { events("failed", "skipped"); exceptionFormat = org.gradle.api.tasks.testing.logging.TestExceptionFormat.FULL; showStandardStreams = true }
}
