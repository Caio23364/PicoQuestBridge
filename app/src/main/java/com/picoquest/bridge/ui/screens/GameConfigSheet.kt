package com.picoquest.bridge.ui.screens

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.animateContentSize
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
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.scale
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.unit.dp
import com.picoquest.bridge.data.AppEntry
import com.picoquest.bridge.data.ControllerInputSource
import com.picoquest.bridge.data.ControllerRenderMode
import com.picoquest.bridge.data.InputRemapConfig
import com.picoquest.bridge.data.PackageConfig
import com.picoquest.bridge.data.SpoofProfile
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
            .verticalScroll(rememberScrollState())
            .animateContentSize(animationSpec = tween(180)),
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

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text("Controller Pose Offsets", style = MaterialTheme.typography.titleSmall)
            TextButton(
                onClick = {
                    config = config.copy(
                        controllerPitchOffsetDeg = 0f,
                        controllerYawOffsetDeg = 0f,
                        controllerRollOffsetDeg = 0f,
                        controllerPosXOffsetM = 0f,
                        controllerPosYOffsetM = 0f,
                        controllerPosZOffsetM = 0f
                    )
                },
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
                val selected = abs(config.controllerPitchOffsetDeg - preset.pitchDeg) <= 0.5f &&
                    abs(config.controllerYawOffsetDeg - preset.yawDeg) <= 0.5f &&
                    abs(config.controllerRollOffsetDeg - preset.rollDeg) <= 0.5f &&
                    abs(config.controllerPosXOffsetM - preset.posXM) <= 0.002f &&
                    abs(config.controllerPosYOffsetM - preset.posYM) <= 0.002f &&
                    abs(config.controllerPosZOffsetM - preset.posZM) <= 0.002f
                FilterChip(
                    selected = selected,
                    onClick = {
                        config = config.copy(
                            controllerPitchOffsetDeg = preset.pitchDeg,
                            controllerYawOffsetDeg = preset.yawDeg,
                            controllerRollOffsetDeg = preset.rollDeg,
                            controllerPosXOffsetM = preset.posXM,
                            controllerPosYOffsetM = preset.posYM,
                            controllerPosZOffsetM = preset.posZM
                        )
                    },
                    label = { Text(preset.label, style = MaterialTheme.typography.labelSmall) },
                    modifier = Modifier.height(28.dp)
                )
            }
        }

        Text("Pitch Rotation: ${config.controllerPitchOffsetDeg.roundToInt()}°", style = MaterialTheme.typography.bodySmall)
        Slider(
            value = config.controllerPitchOffsetDeg,
            onValueChange = { config = config.copy(controllerPitchOffsetDeg = it) },
            valueRange = -45f..45f
        )

        Text("Yaw Rotation: ${config.controllerYawOffsetDeg.roundToInt()}°", style = MaterialTheme.typography.bodySmall)
        Slider(
            value = config.controllerYawOffsetDeg,
            onValueChange = { config = config.copy(controllerYawOffsetDeg = it) },
            valueRange = -45f..45f
        )

        Text("Roll Rotation: ${config.controllerRollOffsetDeg.roundToInt()}° (mirrored L)", style = MaterialTheme.typography.bodySmall)
        Slider(
            value = config.controllerRollOffsetDeg,
            onValueChange = { config = config.copy(controllerRollOffsetDeg = it) },
            valueRange = -45f..45f
        )

        Text("X Position: ${(config.controllerPosXOffsetM * 100f).roundToInt()} cm (mirrored L)", style = MaterialTheme.typography.bodySmall)
        Slider(
            value = config.controllerPosXOffsetM,
            onValueChange = { config = config.copy(controllerPosXOffsetM = it) },
            valueRange = -0.10f..0.10f
        )

        Text("Y Position: ${(config.controllerPosYOffsetM * 100f).roundToInt()} cm", style = MaterialTheme.typography.bodySmall)
        Slider(
            value = config.controllerPosYOffsetM,
            onValueChange = { config = config.copy(controllerPosYOffsetM = it) },
            valueRange = -0.10f..0.10f
        )

        Text("Z Position: ${(config.controllerPosZOffsetM * 100f).roundToInt()} cm", style = MaterialTheme.typography.bodySmall)
        Slider(
            value = config.controllerPosZOffsetM,
            onValueChange = { config = config.copy(controllerPosZOffsetM = it) },
            valueRange = -0.10f..0.10f
        )

        Text(
            text = "Pose offsets hot-reload live (~1s) while the game is running.",
            style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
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
private fun RemapToggleRow(
    title: String,
    subtitle: String? = null,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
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
            onCheckedChange = onCheckedChange,
            modifier = Modifier.scale(0.8f)
        )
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
