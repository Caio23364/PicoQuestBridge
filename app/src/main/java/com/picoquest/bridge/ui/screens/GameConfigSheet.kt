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

            Text("Perfil de Spoofing (Vector/Xposed + Nativo)", style = MaterialTheme.typography.titleSmall)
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

            Text("Controles (Oculus Touch -> Pico Neo 3)", style = MaterialTheme.typography.titleSmall)
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text("Inverter Grip e Trigger", style = MaterialTheme.typography.bodySmall)
                Switch(
                    checked = config.swapGripTrigger,
                    onCheckedChange = { config = config.copy(swapGripTrigger = it) },
                    modifier = Modifier.scale(0.8f)
                )
            }

            Text("Rotação Pitch: ${config.controllerPitchOffsetDeg.roundToInt()}°", style = MaterialTheme.typography.bodySmall)
            Slider(
                value = config.controllerPitchOffsetDeg,
                onValueChange = { config = config.copy(controllerPitchOffsetDeg = it) },
                valueRange = -45f..45f
            )

            Text("Rotação Yaw: ${config.controllerYawOffsetDeg.roundToInt()}°", style = MaterialTheme.typography.bodySmall)
            Slider(
                value = config.controllerYawOffsetDeg,
                onValueChange = { config = config.copy(controllerYawOffsetDeg = it) },
                valueRange = -45f..45f
            )

            Text("Posição Y: ${(config.controllerPosYOffsetM * 100f).roundToInt()} cm", style = MaterialTheme.typography.bodySmall)
            Slider(
                value = config.controllerPosYOffsetM,
                onValueChange = { config = config.copy(controllerPosYOffsetM = it) },
                valueRange = -0.10f..0.10f
            )

            Text("Posição Z: ${(config.controllerPosZOffsetM * 100f).roundToInt()} cm", style = MaterialTheme.typography.bodySmall)
            Slider(
                value = config.controllerPosZOffsetM,
                onValueChange = { config = config.copy(controllerPosZOffsetM = it) },
                valueRange = -0.10f..0.10f
            )

            HorizontalDivider()

            Text("OpenXR (Zygisk API Layer)", style = MaterialTheme.typography.titleSmall)
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .horizontalScroll(rememberScrollState()),
                horizontalArrangement = Arrangement.spacedBy(6.dp)
            ) {
                listOf(0 to "Padrão", 72 to "72 Hz", 90 to "90 Hz").forEach { (hz, label) ->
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
                Text("Emular Foveated Rendering", style = MaterialTheme.typography.bodySmall)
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
                Text("Ignorar extensões XR_FB_* não suportadas", style = MaterialTheme.typography.bodySmall)
                Switch(
                    checked = config.ignoreUnsupportedFbExt,
                    onCheckedChange = { config = config.copy(ignoreUnsupportedFbExt = it) },
                    modifier = Modifier.scale(0.8f)
                )
            }

            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.End,
                verticalAlignment = Alignment.CenterVertically
            ) {
                TextButton(onClick = onDismiss) { Text("Cancelar") }
                Spacer(Modifier.width(8.dp))
                Button(onClick = { onSave(config) }) { Text("Salvar") }
            }
        }
    }
}
