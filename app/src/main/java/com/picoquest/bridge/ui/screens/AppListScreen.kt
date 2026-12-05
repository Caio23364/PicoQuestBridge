package com.picoquest.bridge.ui.screens

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.scale
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.picoquest.bridge.data.AppEntry
import com.picoquest.bridge.data.SystemStatus
import com.picoquest.bridge.ui.components.lazyVerticalScrollbar

@Composable
fun AppListScreen(
    apps: List<AppEntry>,
    status: SystemStatus,
    isLoading: Boolean,
    bridgeEnabled: Boolean,
    onToggleBridge: (Boolean) -> Unit,
    onToggleApp: (AppEntry, Boolean) -> Unit,
    onOpenConfig: (AppEntry) -> Unit,
    onLaunchApp: (AppEntry) -> Unit
) {
    var searchQuery by remember { mutableStateOf("") }
    var onlyQuestApps by remember { mutableStateOf(false) }
    val listState = rememberLazyListState()

    val filtered = remember(apps, searchQuery, onlyQuestApps) {
        apps.filter { app ->
            val matchesQuery = searchQuery.isBlank() ||
                app.appName.contains(searchQuery, ignoreCase = true) ||
                app.packageName.contains(searchQuery, ignoreCase = true)
            val matchesQuest = !onlyQuestApps || app.isQuestApp
            matchesQuery && matchesQuest
        }
    }

    Column(
        modifier = Modifier
            .fillMaxSize()
            .padding(horizontal = 10.dp, vertical = 6.dp)
    ) {
        Card(
            modifier = Modifier.fillMaxWidth(),
            shape = RoundedCornerShape(6.dp),
            colors = CardDefaults.cardColors(
                containerColor = if (bridgeEnabled)
                    MaterialTheme.colorScheme.secondaryContainer.copy(alpha = 0.35f)
                else
                    MaterialTheme.colorScheme.errorContainer.copy(alpha = 0.35f)
            )
        ) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 10.dp, vertical = 6.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = if (bridgeEnabled) "Bridge ATIVA" else "Bridge DESATIVADA",
                        style = MaterialTheme.typography.titleSmall,
                        color = if (bridgeEnabled)
                            MaterialTheme.colorScheme.secondary
                        else
                            MaterialTheme.colorScheme.error
                    )
                    Text(
                        text = if (bridgeEnabled)
                            "Hooks permitidos. Desligar nao altera nada no sistema: apenas impede novos hooks."
                        else
                            "Nenhum hook e aplicado. Reversivel a qualquer momento.",
                        style = MaterialTheme.typography.labelSmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
                Switch(
                    checked = bridgeEnabled,
                    onCheckedChange = onToggleBridge,
                    modifier = Modifier.scale(0.8f)
                )
            }
        }
        Spacer(Modifier.height(6.dp))

        if (!status.xposedModuleActive) {
            Card(
                modifier = Modifier.fillMaxWidth(),
                shape = RoundedCornerShape(6.dp),
                colors = CardDefaults.cardColors(
                    containerColor = MaterialTheme.colorScheme.tertiary.copy(alpha = 0.16f)
                )
            ) {
                Text(
                    text = "Vector/Xposed inativo: ative o PicoQuestBridge no Vector e marque os jogos desejados no escopo para ativar o spoof Java/Entitlement.",
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.tertiary,
                    modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp)
                )
            }
            Spacer(Modifier.height(6.dp))
        }

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            OutlinedTextField(
                value = searchQuery,
                onValueChange = { searchQuery = it },
                placeholder = { Text("Buscar app ou pacote...", style = MaterialTheme.typography.bodySmall) },
                singleLine = true,
                textStyle = MaterialTheme.typography.bodySmall,
                modifier = Modifier
                    .weight(1f)
                    .height(46.dp)
            )
            FilterChip(
                selected = onlyQuestApps,
                onClick = { onlyQuestApps = !onlyQuestApps },
                label = { Text("Quest (${apps.count { it.isQuestApp }})", style = MaterialTheme.typography.labelSmall) },
                modifier = Modifier.height(34.dp)
            )
        }

        Spacer(Modifier.height(6.dp))

        if (isLoading) {
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                CircularProgressIndicator(modifier = Modifier.size(28.dp), strokeWidth = 2.5.dp)
            }
        } else {
            LazyColumn(
                state = listState,
                modifier = Modifier
                    .fillMaxSize()
                    .lazyVerticalScrollbar(listState)
                    .padding(end = 10.dp),
                verticalArrangement = Arrangement.spacedBy(5.dp),
                contentPadding = PaddingValues(bottom = 12.dp)
            ) {
                items(filtered, key = { it.packageName }) { app ->
                    Card(
                        modifier = Modifier
                            .fillMaxWidth()
                            .clickable { onOpenConfig(app) },
                        shape = RoundedCornerShape(8.dp),
                        colors = CardDefaults.cardColors(
                            containerColor = if (app.isQuestApp)
                                MaterialTheme.colorScheme.primaryContainer.copy(alpha = 0.45f)
                            else
                                MaterialTheme.colorScheme.surface
                        )
                    ) {
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(horizontal = 10.dp, vertical = 6.dp),
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Column(modifier = Modifier.weight(1f)) {
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(6.dp)
                                ) {
                                    Text(
                                        text = app.appName,
                                        style = MaterialTheme.typography.titleSmall,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis,
                                        modifier = Modifier.weight(1f, fill = false)
                                    )
                                    if (app.isQuestApp) {
                                        Text(
                                            text = "QUEST",
                                            style = MaterialTheme.typography.labelSmall,
                                            color = MaterialTheme.colorScheme.onPrimary,
                                            modifier = Modifier
                                                .background(
                                                    MaterialTheme.colorScheme.primary,
                                                    RoundedCornerShape(4.dp)
                                                )
                                                .padding(horizontal = 5.dp, vertical = 1.dp)
                                        )
                                    }
                                }
                                Text(
                                    text = app.packageName,
                                    style = MaterialTheme.typography.labelSmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis
                                )
                                if (app.detectedLibs.isNotEmpty()) {
                                    Text(
                                        text = app.detectedLibs.joinToString(" • "),
                                        style = MaterialTheme.typography.labelSmall,
                                        color = MaterialTheme.colorScheme.primary,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis
                                    )
                                }
                            }

                            IconButton(
                                onClick = { onOpenConfig(app) },
                                modifier = Modifier.size(32.dp)
                            ) {
                                Icon(
                                    Icons.Default.Settings,
                                    contentDescription = "Configurar",
                                    modifier = Modifier.size(18.dp)
                                )
                            }
                            IconButton(
                                onClick = { onLaunchApp(app) },
                                modifier = Modifier.size(32.dp)
                            ) {
                                Icon(
                                    Icons.Default.PlayArrow,
                                    contentDescription = "Abrir em VR",
                                    modifier = Modifier.size(18.dp)
                                )
                            }
                            Switch(
                                checked = app.config.enabled,
                                onCheckedChange = { onToggleApp(app, it) },
                                modifier = Modifier.scale(0.76f)
                            )
                        }
                    }
                }
            }
        }
    }
}
