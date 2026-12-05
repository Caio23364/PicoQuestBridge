package com.picoquest.bridge.data

import kotlinx.serialization.Serializable

@Serializable
enum class SpoofProfile(val label: String) {
    QUEST_2("Quest 2 (hollywood)"),
    QUEST_1("Quest 1 (monterey)"),
    DISABLED("Desativado")
}

@Serializable
data class PackageConfig(
    val enabled: Boolean = false,
    val spoofProfile: SpoofProfile = SpoofProfile.QUEST_2,
    val swapGripTrigger: Boolean = false,
    val controllerPitchOffsetDeg: Float = 0f,
    val controllerYawOffsetDeg: Float = 0f,
    val controllerPosYOffsetM: Float = 0f,
    val controllerPosZOffsetM: Float = 0f,
    val targetRefreshRate: Int = 0,
    val emulateFoveation: Boolean = true,
    val ignoreUnsupportedFbExt: Boolean = true
)

data class AppEntry(
    val packageName: String,
    val appName: String,
    val versionName: String,
    val isQuestApp: Boolean,
    val detectedLibs: List<String>,
    val config: PackageConfig
)

enum class LogLevel {
    INFO,
    HOOK,
    MISSING_SYMBOL,
    ERROR
}

data class LogEntry(
    val timestamp: String,
    val level: LogLevel,
    val tag: String,
    val message: String,
    val raw: String
)

data class SystemStatus(
    val hasRoot: Boolean = false,
    val zygiskModuleActive: Boolean = false,
    val xposedModuleActive: Boolean = false,
    val picoOsVersion: String = "Desconhecido",
    val deviceModel: String = android.os.Build.MODEL
)
