plugins {
    id("com.android.application") version "8.9.2" apply false
    id("org.jetbrains.kotlin.android") version "2.0.21" apply false
    // Kotlin 2.0 起 Compose 编译器是独立插件，版本必须和 Kotlin 一致
    id("org.jetbrains.kotlin.plugin.compose") version "2.0.21" apply false
}
