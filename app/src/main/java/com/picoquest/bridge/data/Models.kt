package com.picoquest.bridge.data

import androidx.compose.runtime.Immutable
import kotlinx.serialization.Serializable

@Serializable
enum class SpoofProfile(val label: String) {
    QUEST_3("Quest 3 (eureka)"),
    QUEST_2("Quest 2 (hollywood)"),
    QUEST_1("Quest 1 (monterey)"),
    DISABLED("Disabled")
}

@Serializable
enum class ControllerRenderMode(val label: String) {
    NATIVE_ONLY("Native game only"),
    FB_RENDER_MODEL("System Model (XR_FB_render_model)"),
    OVERLAY_3D("System 3D Overlay (xrEndFrame)"),
    BOTH("Both (FB + 3D Overlay)")
}

@Serializable
enum class ControllerInputSource(val label: String) {
    DEFAULT("Default"),
    TRIGGER("Trigger"),
    GRIP("Grip"),
    PRIMARY_AX("A / X"),
    SECONDARY_BY("B / Y"),
    THUMBSTICK_CLICK("Thumbstick Click"),
    MENU("Menu")
}

@Immutable
@Serializable
data class InputRemapConfig(
    val swapHands: Boolean = false,
    val swapThumbsticks: Boolean = false,
    val invertThumbstickY: Boolean = false,
    val triggerSource: ControllerInputSource = ControllerInputSource.DEFAULT,
    val gripSource: ControllerInputSource = ControllerInputSource.DEFAULT,
    val primaryAxSource: ControllerInputSource = ControllerInputSource.DEFAULT,
    val secondaryBySource: ControllerInputSource = ControllerInputSource.DEFAULT,
    val thumbstickClickSource: ControllerInputSource = ControllerInputSource.DEFAULT,
    val menuSource: ControllerInputSource = ControllerInputSource.DEFAULT,
    val bridgeTriggerToTouch: Boolean = false
)

@Immutable
@Serializable
data class PackageConfig(
    val enabled: Boolean = false,
    val spoofProfile: SpoofProfile = SpoofProfile.QUEST_2,
    val swapGripTrigger: Boolean = false,
    val controllerPitchOffsetDeg: Float = 0f,
    val controllerYawOffsetDeg: Float = 0f,
    val controllerRollOffsetDeg: Float = 0f,
    val controllerPosXOffsetM: Float = 0f,
    val controllerPosYOffsetM: Float = 0f,
    val controllerPosZOffsetM: Float = 0f,
    val targetRefreshRate: Int = 0,
    val emulateFoveation: Boolean = true,
    val ignoreUnsupportedFbExt: Boolean = true,
    val simulateMetaServices: Boolean = true,
    val spoofOculusAudio: Boolean = true,
    val fixVulkanLoadOp: Boolean = false,
    val controllerRenderMode: ControllerRenderMode = ControllerRenderMode.NATIVE_ONLY,
    val inputRemap: InputRemapConfig = InputRemapConfig()
)

@Immutable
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

@Immutable
data class LogEntry(
    val timestamp: String,
    val level: LogLevel,
    val tag: String,
    val message: String,
    val raw: String,
    val id: String = raw
)

@Immutable
data class SystemStatus(
    val hasRoot: Boolean = false,
    val zygiskModuleActive: Boolean = false,
    val xposedModuleActive: Boolean = false,
    val picoOsVersion: String = "Unknown",
    val deviceModel: String = android.os.Build.MODEL,
    val settingsSyncGeneration: String = ""
)
