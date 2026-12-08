package com.picoquest.bridge.ui.screens

import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.scale
import androidx.compose.ui.unit.dp
import com.picoquest.bridge.data.AppEntry
import com.picoquest.bridge.data.ControllerInputSource
import com.picoquest.bridge.data.ControllerRenderMode
import com.picoquest.bridge.data.InputRemapConfig
import com.picoquest.bridge.data.PackageConfig
import com.picoquest.bridge.data.SpoofProfile
import kotlin.math.roundToInt

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun GameConfigSheet(
    app: AppEntry,
    onDismiss: () -> Unit,
    onSave: (PackageConfig) -> Unit
) {
    var config by remember(app) { mutableStateOf(app.config) }

    ModalBottomSheet(onDismissRequest = onDismiss) {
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
                    contentPadding = PaddingValues(horizontal = 8.dp, vertical = 0.dp)
                ) {
                    Text("Reset", style = MaterialTheme.typography.labelSmall)
                }
            }

            RemapToggleRow(
                title = "Interaction Bridge (Trigger/A → Click + Stick → WASD)",
                subtitle = "Enable for hybrid/gaze games that do not use 3D hand rays",
                checked = config.inputRemap.bridgeTriggerToTouch,
                onCheckedChange = {
                    config = config.copy(inputRemap = config.inputRemap.copy(bridgeTriggerToTouch = it))
                }
            )
            RemapToggleRow(
                title = "Swap Left ↔ Right Hand",
                checked = config.inputRemap.swapHands,
                onCheckedChange = {
                    config = config.copy(inputRemap = config.inputRemap.copy(swapHands = it))
                }
            )
            RemapToggleRow(
                title = "Swap Thumbsticks (L ↔ R)",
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

            HorizontalDivider()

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

            HorizontalDivider()

            Text("OpenXR (Zygisk Runtime Hooks)", style = MaterialTheme.typography.titleSmall)
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .horizontalScroll(rememberScrollState()),
                horizontalArrangement = Arrangement.spacedBy(6.dp)
            ) {
                listOf(0 to "Default", 72 to "72 Hz", 90 to "90 Hz").forEach { (hz, label) ->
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
