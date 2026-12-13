package com.picoquest.bridge.ui.screens

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.scale
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import com.picoquest.bridge.data.AppEntry
import com.picoquest.bridge.data.ColorSpaceMode
import com.picoquest.bridge.data.ControllerInputSource
import com.picoquest.bridge.data.ControllerRenderMode
import com.picoquest.bridge.data.InputRemapConfig
import com.picoquest.bridge.data.PackageConfig
import com.picoquest.bridge.data.PassthroughMode
import com.picoquest.bridge.data.SpaceWarpMode
import com.picoquest.bridge.data.SpoofProfile
import com.picoquest.bridge.data.UpscalerMode
import com.picoquest.bridge.ui.components.PicoIcons
import kotlin.math.abs
import kotlin.math.roundToInt

private data class PosePreset(
    val label: String,
    val pitchDeg: Float,
    val yawDeg: Float,
    val rollDeg: Float,
    val posXM: Float,
    val posYM: Float,
    val posZM: Float
)

private val POSE_PRESETS = listOf(
    PosePreset("Neutral", 0f, 0f, 0f, 0f, 0f, 0f),
    PosePreset("Pico -> Touch", -12f, 0f, 0f, 0f, 0f, 0f),
    PosePreset("FPS / Aim", -20f, 0f, 0f, 0f, 0f, 0.02f),
    PosePreset("Saber / Racket", 15f, 0f, 0f, 0f, 0f, 0f)
)

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun GameConfigSheet(
    app: AppEntry,
    onDismiss: () -> Unit,
    onSave: (PackageConfig) -> Unit
) {
    val sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = sheetState
    ) {
        GameConfigSheetContent(
            app = app,
            onDismiss = onDismiss,
            onSave = onSave
        )
    }
}

/**
 * Pure state-driven sheet body, also directly testable without ModalBottomSheet window chrome.
 */
@Composable
internal fun GameConfigSheetContent(
    app: AppEntry,
    onDismiss: () -> Unit,
    onSave: (PackageConfig) -> Unit
) {
    var config by remember(app.packageName) { mutableStateOf(app.config) }
    var showButtonRemap by remember(app.packageName) {
        val r = app.config.inputRemap
        mutableStateOf(
            r.triggerSource != ControllerInputSource.DEFAULT ||
                r.gripSource != ControllerInputSource.DEFAULT ||
                r.primaryAxSource != ControllerInputSource.DEFAULT ||
                r.secondaryBySource != ControllerInputSource.DEFAULT ||
                r.thumbstickClickSource != ControllerInputSource.DEFAULT ||
                r.menuSource != ControllerInputSource.DEFAULT
        )
    }
    var showGraphics by remember(app.packageName) { mutableStateOf(false) }
    var showMixedReality by remember(app.packageName) { mutableStateOf(false) }
    var showTracking by remember(app.packageName) { mutableStateOf(false) }
    var showPlatform by remember(app.packageName) { mutableStateOf(false) }

    val activeButtonRemaps = remember(config.inputRemap) {
        listOf(
            config.inputRemap.triggerSource,
            config.inputRemap.gripSource,
            config.inputRemap.primaryAxSource,
            config.inputRemap.secondaryBySource,
            config.inputRemap.thumbstickClickSource,
            config.inputRemap.menuSource
        ).count { it != ControllerInputSource.DEFAULT }
    }

    val chevronRotation = animateFloatAsState(
        targetValue = if (showButtonRemap) 180f else 0f,
        animationSpec = tween(200),
        label = "buttonRemapChevron"
    )

    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 16.dp)
            .padding(bottom = 20.dp)
            .verticalScroll(rememberScrollState()),
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Text(text = app.appName, style = MaterialTheme.typography.titleLarge)
        Text(
            text = app.packageName,
            style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )

        HorizontalDivider()

        Text("Spoofing Profile (Vector/Xposed + Native)", style = MaterialTheme.typography.titleSmall)
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .horizontalScroll(rememberScrollState()),
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            SpoofProfile.entries.forEach { profile ->
                FilterChip(
                    selected = config.spoofProfile == profile,
                    onClick = { config = config.copy(spoofProfile = profile) },
                    label = { Text(profile.label, style = MaterialTheme.typography.labelSmall) },
                    modifier = Modifier.height(30.dp)
                )
            }
        }

        HorizontalDivider()

        Text("Controllers (Oculus Touch -> Pico Neo 3)", style = MaterialTheme.typography.titleSmall)
        Text("3D Controller Model", style = MaterialTheme.typography.bodySmall)
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .horizontalScroll(rememberScrollState()),
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            ControllerRenderMode.entries.forEach { mode ->
                FilterChip(
                    selected = config.controllerRenderMode == mode,
                    onClick = { config = config.copy(controllerRenderMode = mode) },
                    label = { Text(mode.label, style = MaterialTheme.typography.labelSmall) },
                    modifier = Modifier.height(30.dp)
                )
            }
        }
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text("Swap Grip & Trigger", style = MaterialTheme.typography.bodySmall)
            Switch(
                checked = config.swapGripTrigger,
                onCheckedChange = { config = config.copy(swapGripTrigger = it) },
                modifier = Modifier.scale(0.8f)
            )
        }

        HorizontalDivider()

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text("Input Remapping", style = MaterialTheme.typography.titleSmall)
            TextButton(
                onClick = {
                    config = config.copy(
                        swapGripTrigger = false,
                        inputRemap = InputRemapConfig()
                    )
                },
                contentPadding = PaddingValues(horizontal = 8.dp, vertical = 0.dp),
                modifier = Modifier.testTag("reset_input_remap_button")
            ) {
                Text("Reset", style = MaterialTheme.typography.labelSmall)
            }
        }

        RemapToggleRow(
            title = "Interaction Bridge (Trigger/A -> Click + Stick -> WASD)",
            subtitle = "Enable for hybrid/gaze games that do not use 3D hand rays",
            checked = config.inputRemap.bridgeTriggerToTouch,
            onCheckedChange = {
                config = config.copy(inputRemap = config.inputRemap.copy(bridgeTriggerToTouch = it))
            }
        )
        RemapToggleRow(
            title = "Swap Left <-> Right Hand",
            checked = config.inputRemap.swapHands,
            onCheckedChange = {
                config = config.copy(inputRemap = config.inputRemap.copy(swapHands = it))
            }
        )
        RemapToggleRow(
            title = "Swap Thumbsticks (L <-> R)",
            checked = config.inputRemap.swapThumbsticks,
            onCheckedChange = {
                config = config.copy(inputRemap = config.inputRemap.copy(swapThumbsticks = it))
            }
        )
        RemapToggleRow(
            title = "Invert Thumbstick Y-Axis",
            checked = config.inputRemap.invertThumbstickY,
            onCheckedChange = {
                config = config.copy(inputRemap = config.inputRemap.copy(invertThumbstickY = it))
            }
        )

        Surface(
            shape = RoundedCornerShape(8.dp),
            color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.4f),
            modifier = Modifier
                .fillMaxWidth()
                .clickable { showButtonRemap = !showButtonRemap }
                .testTag("per_button_remap_toggle")
        ) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 10.dp, vertical = 8.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text(
                    text = if (activeButtonRemaps > 0) {
                        "Per-Button Mapping ($activeButtonRemaps active)"
                    } else {
                        "Per-Button Mapping"
                    },
                    style = MaterialTheme.typography.bodySmall
                )
                Icon(
                    PicoIcons.ExpandMore,
                    contentDescription = if (showButtonRemap) "Collapse button mapping" else "Expand button mapping",
                    modifier = Modifier
                        .size(18.dp)
                        .graphicsLayer { rotationZ = chevronRotation.value }
                )
            }
        }

        AnimatedVisibility(
            visible = showButtonRemap,
            enter = expandVertically(tween(200)) + fadeIn(tween(200)),
            exit = shrinkVertically(tween(160)) + fadeOut(tween(140))
        ) {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                RemapSourceRow(
                    label = "Trigger receives:",
                    selected = config.inputRemap.triggerSource,
                    onSelect = {
                        config = config.copy(inputRemap = config.inputRemap.copy(triggerSource = it))
                    }
                )
                RemapSourceRow(
                    label = "Grip (Squeeze) receives:",
                    selected = config.inputRemap.gripSource,
                    onSelect = {
                        config = config.copy(inputRemap = config.inputRemap.copy(gripSource = it))
                    }
                )
                RemapSourceRow(
                    label = "A / X Button receives:",
                    selected = config.inputRemap.primaryAxSource,
                    onSelect = {
                        config = config.copy(inputRemap = config.inputRemap.copy(primaryAxSource = it))
                    }
                )
                RemapSourceRow(
                    label = "B / Y Button receives:",
                    selected = config.inputRemap.secondaryBySource,
                    onSelect = {
                        config = config.copy(inputRemap = config.inputRemap.copy(secondaryBySource = it))
                    }
                )
                RemapSourceRow(
                    label = "Thumbstick Click receives:",
                    selected = config.inputRemap.thumbstickClickSource,
                    onSelect = {
                        config = config.copy(inputRemap = config.inputRemap.copy(thumbstickClickSource = it))
                    }
                )
                RemapSourceRow(
                    label = "Menu Button receives:",
                    selected = config.inputRemap.menuSource,
                    onSelect = {
                        config = config.copy(inputRemap = config.inputRemap.copy(menuSource = it))
                    }
                )
            }
        }

        HorizontalDivider()

        PoseOffsetsSection(
            pitchDeg = config.controllerPitchOffsetDeg,
            yawDeg = config.controllerYawOffsetDeg,
            rollDeg = config.controllerRollOffsetDeg,
            posXM = config.controllerPosXOffsetM,
            posYM = config.controllerPosYOffsetM,
            posZM = config.controllerPosZOffsetM,
            onPitchChange = { config = config.copy(controllerPitchOffsetDeg = it) },
            onYawChange = { config = config.copy(controllerYawOffsetDeg = it) },
            onRollChange = { config = config.copy(controllerRollOffsetDeg = it) },
            onPosXChange = { config = config.copy(controllerPosXOffsetM = it) },
            onPosYChange = { config = config.copy(controllerPosYOffsetM = it) },
            onPosZChange = { config = config.copy(controllerPosZOffsetM = it) },
            onApplyPreset = { preset ->
                config = config.copy(
                    controllerPitchOffsetDeg = preset.pitchDeg,
                    controllerYawOffsetDeg = preset.yawDeg,
                    controllerRollOffsetDeg = preset.rollDeg,
                    controllerPosXOffsetM = preset.posXM,
                    controllerPosYOffsetM = preset.posYM,
                    controllerPosZOffsetM = preset.posZM
                )
            },
            onReset = {
                config = config.copy(
                    controllerPitchOffsetDeg = 0f,
                    controllerYawOffsetDeg = 0f,
                    controllerRollOffsetDeg = 0f,
                    controllerPosXOffsetM = 0f,
                    controllerPosYOffsetM = 0f,
                    controllerPosZOffsetM = 0f
                )
            }
        )

        HorizontalDivider()

        Text("OpenXR (Zygisk Runtime Hooks)", style = MaterialTheme.typography.titleSmall)
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .horizontalScroll(rememberScrollState()),
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            listOf(0 to "Default", 72 to "72 Hz", 90 to "90 Hz", 120 to "120 Hz").forEach { (hz, label) ->
                FilterChip(
                    selected = config.targetRefreshRate == hz,
                    onClick = { config = config.copy(targetRefreshRate = hz) },
                    label = { Text(label, style = MaterialTheme.typography.labelSmall) },
                    modifier = Modifier.height(30.dp)
                )
            }
        }

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text("Emulate Foveated Rendering", style = MaterialTheme.typography.bodySmall)
            Switch(
                checked = config.emulateFoveation,
                onCheckedChange = { config = config.copy(emulateFoveation = it) },
                modifier = Modifier.scale(0.8f)
            )
        }

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text("Ignore unsupported XR_FB_* extensions", style = MaterialTheme.typography.bodySmall)
            Switch(
                checked = config.ignoreUnsupportedFbExt,
                onCheckedChange = { config = config.copy(ignoreUnsupportedFbExt = it) },
                modifier = Modifier.scale(0.8f)
            )
        }

        RemapToggleRow(
            title = "Simulate Meta / Horizon OS Services",
            subtitle = "Emulates Horizon, OVRService, HzPlatformService, OCMS, providers, features, and Quest 2 OS permissions",
            checked = config.simulateMetaServices,
            onCheckedChange = { config = config.copy(simulateMetaServices = it) }
        )

        RemapToggleRow(
            title = "Oculus Spatial Audio Spoof (libovraudio64.so)",
            subtitle = "Spoofs device properties inside Oculus Audio SDK plugins so spatial audio initializes on Pico",
            checked = config.spoofOculusAudio,
            onCheckedChange = { config = config.copy(spoofOculusAudio = it) }
        )

        RemapToggleRow(
            title = "Fix Vulkan Adreno RenderPass Artifacts",
            subtitle = "Replaces VK_ATTACHMENT_LOAD_OP_DONT_CARE with LOAD on color attachments to fix tiled UI corruption (e.g. Roblox)",
            checked = config.fixVulkanLoadOp,
            onCheckedChange = { config = config.copy(fixVulkanLoadOp = it) }
        )

        ConfigSectionHeader(
            title = "Graphics & Upscaling",
            expanded = showGraphics,
            onClick = { showGraphics = !showGraphics },
            testTag = "config_section_graphics"
        )
        AnimatedVisibility(visible = showGraphics) {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                EnumChoiceRow(
                    label = "Color Space",
                    values = ColorSpaceMode.entries,
                    selected = config.colorSpaceMode,
                    labelOf = { it.label },
                    testTag = "config_color_space",
                    onSelect = { config = config.copy(colorSpaceMode = it) }
                )
                RemapToggleRow(
                    title = "Emulate Composition Layers",
                    checked = config.emulateCompositionLayers,
                    onCheckedChange = { config = config.copy(emulateCompositionLayers = it) },
                    modifier = Modifier.testTag("config_composition_layers")
                )
                EnumChoiceRow(
                    label = "Upscaler",
                    values = UpscalerMode.entries,
                    selected = config.upscalerMode,
                    labelOf = { it.label },
                    testTag = "config_upscaler",
                    onSelect = { config = config.copy(upscalerMode = it) }
                )
                UpscalerSlidersSection(
                    upscalerActive = config.upscalerMode != UpscalerMode.OFF,
                    resolutionScale = config.resolutionScale,
                    upscalerSharpness = config.upscalerSharpness,
                    onResolutionScaleChange = { config = config.copy(resolutionScale = it) },
                    onSharpnessChange = { config = config.copy(upscalerSharpness = it) }
                )
                EnumChoiceRow(
                    label = "Space Warp",
                    values = SpaceWarpMode.entries,
                    selected = config.spaceWarpMode,
                    labelOf = { it.label },
                    testTag = "config_space_warp",
                    onSelect = { config = config.copy(spaceWarpMode = it) }
                )
            }
        }

        ConfigSectionHeader(
            title = "Mixed Reality",
            expanded = showMixedReality,
            onClick = { showMixedReality = !showMixedReality },
            testTag = "config_section_mixed_reality"
        )
        AnimatedVisibility(visible = showMixedReality) {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                EnumChoiceRow(
                    label = "Passthrough",
                    values = PassthroughMode.entries,
                    selected = config.passthroughMode,
                    labelOf = { it.label },
                    testTag = "config_passthrough_mode",
                    onSelect = { config = config.copy(passthroughMode = it) }
                )
                RemapToggleRow(
                    title = "Enable Spatial Scene",
                    checked = config.enableSpatialScene,
                    onCheckedChange = { config = config.copy(enableSpatialScene = it) },
                    modifier = Modifier.testTag("config_enable_spatial_scene")
                )
            }
        }

        ConfigSectionHeader(
            title = "Tracking & Haptics",
            expanded = showTracking,
            onClick = { showTracking = !showTracking },
            testTag = "config_section_tracking"
        )
        AnimatedVisibility(visible = showTracking) {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                RemapToggleRow(
                    title = "Emulate Hand Tracking",
                    checked = config.emulateHandTrackingExt,
                    onCheckedChange = { config = config.copy(emulateHandTrackingExt = it) },
                    modifier = Modifier.testTag("config_hand_tracking")
                )
                RemapToggleRow(
                    title = "Controller-to-Hand Fallback",
                    checked = config.controllerHandFallback,
                    onCheckedChange = { config = config.copy(controllerHandFallback = it) },
                    modifier = Modifier.testTag("config_controller_hand_fallback")
                )
                RemapToggleRow(
                    title = "Emulate PCM Haptics",
                    checked = config.emulateHapticPcm,
                    onCheckedChange = { config = config.copy(emulateHapticPcm = it) },
                    modifier = Modifier.testTag("config_haptic_pcm")
                )
                RemapToggleRow(
                    title = "Emulate Social Tracking",
                    checked = config.emulateSocialTracking,
                    onCheckedChange = { config = config.copy(emulateSocialTracking = it) },
                    modifier = Modifier.testTag("config_social_tracking")
                )
            }
        }

        ConfigSectionHeader(
            title = "Meta Platform SDK",
            expanded = showPlatform,
            onClick = { showPlatform = !showPlatform },
            testTag = "config_section_platform"
        )
        AnimatedVisibility(visible = showPlatform) {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                RemapToggleRow(
                    title = "Offline Platform Data Shim",
                    subtitle = "Stores supported non-entitlement Platform SDK data locally",
                    checked = config.enableOvrPlatformShim,
                    onCheckedChange = { config = config.copy(enableOvrPlatformShim = it) },
                    modifier = Modifier.testTag("config_ovr_platform_shim")
                )
            }
        }

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.End,
            verticalAlignment = Alignment.CenterVertically
        ) {
            TextButton(onClick = onDismiss) { Text("Cancel") }
            Spacer(Modifier.width(8.dp))
            Button(onClick = { onSave(config) }) { Text("Save") }
        }
    }
}

@Composable
private fun PoseOffsetsSection(
    pitchDeg: Float,
    yawDeg: Float,
    rollDeg: Float,
    posXM: Float,
    posYM: Float,
    posZM: Float,
    onPitchChange: (Float) -> Unit,
    onYawChange: (Float) -> Unit,
    onRollChange: (Float) -> Unit,
    onPosXChange: (Float) -> Unit,
    onPosYChange: (Float) -> Unit,
    onPosZChange: (Float) -> Unit,
    onApplyPreset: (PosePreset) -> Unit,
    onReset: () -> Unit
) {
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text("Controller Pose Offsets", style = MaterialTheme.typography.titleSmall)
            TextButton(
                onClick = onReset,
                contentPadding = PaddingValues(horizontal = 8.dp, vertical = 0.dp),
                modifier = Modifier.testTag("reset_pose_offsets_button")
            ) {
                Text("Reset Offsets", style = MaterialTheme.typography.labelSmall)
            }
        }

        Row(
            modifier = Modifier
                .fillMaxWidth()
                .horizontalScroll(rememberScrollState()),
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            POSE_PRESETS.forEach { preset ->
                val selected = abs(pitchDeg - preset.pitchDeg) <= 0.5f &&
                    abs(yawDeg - preset.yawDeg) <= 0.5f &&
                    abs(rollDeg - preset.rollDeg) <= 0.5f &&
                    abs(posXM - preset.posXM) <= 0.002f &&
                    abs(posYM - preset.posYM) <= 0.002f &&
                    abs(posZM - preset.posZM) <= 0.002f
                FilterChip(
                    selected = selected,
                    onClick = { onApplyPreset(preset) },
                    label = { Text(preset.label, style = MaterialTheme.typography.labelSmall) },
                    modifier = Modifier.height(28.dp)
                )
            }
        }

        LabeledSlider(
            label = "Pitch Rotation: ${pitchDeg.roundToInt()}°",
            value = pitchDeg,
            valueRange = -45f..45f,
            onValueChange = onPitchChange
        )
        LabeledSlider(
            label = "Yaw Rotation: ${yawDeg.roundToInt()}°",
            value = yawDeg,
            valueRange = -45f..45f,
            onValueChange = onYawChange
        )
        LabeledSlider(
            label = "Roll Rotation: ${rollDeg.roundToInt()}° (mirrored L)",
            value = rollDeg,
            valueRange = -45f..45f,
            onValueChange = onRollChange
        )
        LabeledSlider(
            label = "X Position: ${(posXM * 100f).roundToInt()} cm (mirrored L)",
            value = posXM,
            valueRange = -0.10f..0.10f,
            onValueChange = onPosXChange
        )
        LabeledSlider(
            label = "Y Position: ${(posYM * 100f).roundToInt()} cm",
            value = posYM,
            valueRange = -0.10f..0.10f,
            onValueChange = onPosYChange
        )
        LabeledSlider(
            label = "Z Position: ${(posZM * 100f).roundToInt()} cm",
            value = posZM,
            valueRange = -0.10f..0.10f,
            onValueChange = onPosZChange
        )

        Text(
            text = "Pose offsets hot-reload live (~1s) while the game is running.",
            style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
    }
}

@Composable
private fun UpscalerSlidersSection(
    upscalerActive: Boolean,
    resolutionScale: Float,
    upscalerSharpness: Float,
    onResolutionScaleChange: (Float) -> Unit,
    onSharpnessChange: (Float) -> Unit
) {
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        if (!upscalerActive) {
            Text(
                text = "Resolution Scale and Sharpness apply only when an upscaler (SGSR or FSR 1.0) is active.",
                style = MaterialTheme.typography.labelSmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
        LabeledSlider(
            label = "Resolution Scale: ${(resolutionScale * 100f).roundToInt()}%",
            value = resolutionScale,
            valueRange = 0.5f..1.25f,
            enabled = upscalerActive,
            modifier = Modifier.testTag("config_resolution_scale"),
            onValueChange = onResolutionScaleChange
        )
        LabeledSlider(
            label = "Upscaler Sharpness: ${(upscalerSharpness * 100f).roundToInt()}%",
            value = upscalerSharpness,
            valueRange = 0f..1f,
            enabled = upscalerActive,
            modifier = Modifier.testTag("config_upscaler_sharpness"),
            onValueChange = onSharpnessChange
        )
    }
}

@Composable
private fun LabeledSlider(
    label: String,
    value: Float,
    valueRange: ClosedFloatingPointRange<Float>,
    enabled: Boolean = true,
    modifier: Modifier = Modifier,
    onValueChange: (Float) -> Unit
) {
    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodySmall,
            color = if (enabled) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.onSurfaceVariant
        )
        Slider(
            value = value,
            onValueChange = onValueChange,
            valueRange = valueRange,
            enabled = enabled,
            modifier = modifier
        )
    }
}

@Composable
private fun RemapToggleRow(
    title: String,
    subtitle: String? = null,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
    modifier: Modifier = Modifier
) {
    Row(
        modifier = modifier
            .fillMaxWidth()
            .toggleable(
                value = checked,
                role = Role.Switch,
                onValueChange = onCheckedChange
            )
            .padding(vertical = 2.dp),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Column(modifier = Modifier.weight(1f).padding(end = 8.dp)) {
            Text(title, style = MaterialTheme.typography.bodySmall)
            if (!subtitle.isNullOrBlank()) {
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
        Switch(
            checked = checked,
            onCheckedChange = null,
            modifier = Modifier.scale(0.8f)
        )
    }
}

@Composable
private fun ConfigSectionHeader(
    title: String,
    expanded: Boolean,
    onClick: () -> Unit,
    testTag: String
) {
    Surface(
        shape = RoundedCornerShape(8.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.4f),
        modifier = Modifier.fillMaxWidth().clickable(onClick = onClick).testTag(testTag)
    ) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(horizontal = 10.dp, vertical = 9.dp),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text(title, style = MaterialTheme.typography.titleSmall)
            Icon(
                PicoIcons.ExpandMore,
                contentDescription = if (expanded) "Collapse $title" else "Expand $title",
                modifier = Modifier.size(18.dp).graphicsLayer { rotationZ = if (expanded) 180f else 0f }
            )
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun <T> EnumChoiceRow(
    label: String,
    values: List<T>,
    selected: T,
    labelOf: (T) -> String,
    testTag: String,
    onSelect: (T) -> Unit
) {
    Column(verticalArrangement = Arrangement.spacedBy(4.dp), modifier = Modifier.testTag(testTag)) {
        Text(label, style = MaterialTheme.typography.bodySmall)
        FlowRow(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            values.forEach { value ->
                FilterChip(
                    selected = selected == value,
                    onClick = { onSelect(value) },
                    label = { Text(labelOf(value), style = MaterialTheme.typography.labelSmall) },
                    modifier = Modifier
                        .height(30.dp)
                        .testTag("${testTag}_${value.toString().lowercase()}")
                )
            }
        }
    }
}

@Composable
private fun RemapSourceRow(
    label: String,
    selected: ControllerInputSource,
    onSelect: (ControllerInputSource) -> Unit
) {
    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(label, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .horizontalScroll(rememberScrollState()),
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            ControllerInputSource.entries.forEach { src ->
                FilterChip(
                    selected = selected == src,
                    onClick = { onSelect(src) },
                    label = { Text(src.label, style = MaterialTheme.typography.labelSmall) },
                    modifier = Modifier.height(28.dp)
                )
            }
        }
    }
}
