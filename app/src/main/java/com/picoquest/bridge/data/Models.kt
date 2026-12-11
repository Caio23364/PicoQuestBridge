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

@Serializable
enum class PassthroughMode(val label: String) {
    AUTO("Auto"),
    FORCE_ON("Force On"),
    DISABLED("Disabled")
}

@Serializable
enum class ColorSpaceMode(val label: String) {
    AUTO_GAME("Auto (Game)"),
    REC709("Rec.709"),
    QUEST_2("Quest 2"),
    P3("Display P3"),
    SRGB_LINEAR("Linear"),
    VIVID_BOOST("Vivid Boost")
}

@Serializable
enum class UpscalerMode(val label: String) {
    OFF("Off"),
    SGSR_V1("SGSR v1 (Adreno)"),
    FSR_1_EASU_RCAS("FSR 1.0 (EASU+RCAS)"),
    FSR_1_EASU_ONLY("FSR 1.0 (Fast)")
}

@Serializable
enum class SpaceWarpMode(val label: String) {
    DISABLED("Disabled"),
    NATIVE_PASSTHROUGH("Native"),
    COMPAT_EMULATE("Compat Emulate")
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
    val inputRemap: InputRemapConfig = InputRemapConfig(),
    val passthroughMode: PassthroughMode = PassthroughMode.AUTO,
    val enableSpatialScene: Boolean = true,
    val colorSpaceMode: ColorSpaceMode = ColorSpaceMode.AUTO_GAME,
    val emulateCompositionLayers: Boolean = true,
    val upscalerMode: UpscalerMode = UpscalerMode.OFF,
    val resolutionScale: Float = 1.0f,
    val upscalerSharpness: Float = 0.50f,
    val spaceWarpMode: SpaceWarpMode = SpaceWarpMode.DISABLED,
    val emulateHandTrackingExt: Boolean = true,
    val controllerHandFallback: Boolean = false,
    val emulateHapticPcm: Boolean = true,
    val emulateSocialTracking: Boolean = true,
    val enableOvrPlatformShim: Boolean = true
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
