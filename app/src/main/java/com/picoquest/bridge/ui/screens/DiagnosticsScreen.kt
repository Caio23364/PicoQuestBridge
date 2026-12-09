package com.picoquest.bridge.ui.screens

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.scaleOut
import androidx.compose.foundation.background
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.scale
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.picoquest.bridge.data.LogEntry
import com.picoquest.bridge.data.LogLevel
import com.picoquest.bridge.data.RootBridge
import com.picoquest.bridge.data.SystemStatus
import com.picoquest.bridge.ui.components.PicoIcons
import com.picoquest.bridge.ui.components.lazyVerticalScrollbar
import com.picoquest.bridge.ui.components.rememberLazyScrollbarAlpha
import kotlinx.coroutines.launch

@Composable
fun DiagnosticsScreen(
    status: SystemStatus,
    logs: List<LogEntry>,
    fileLogEnabled: Boolean,
    onToggleFileLog: (Boolean) -> Unit,
    onRefresh: () -> Unit,
    onClearLogs: () -> Unit,
    onLogsCopied: (Int) -> Unit = {},
    isExportingBundle: Boolean = false,
    onExportBundle: () -> Unit = {}
) {
    var selectedLevel by remember { mutableStateOf<LogLevel?>(null) }
    val clipboard = LocalClipboardManager.current
    val listState = rememberLazyListState()
    val scrollbarAlpha = rememberLazyScrollbarAlpha(listState)
    val scope = rememberCoroutineScope()

    val showScrollToTop by remember {
        derivedStateOf { listState.firstVisibleItemIndex > 5 }
    }

    val levelCounts = remember(logs) {
        val counts = HashMap<LogLevel, Int>(LogLevel.entries.size)
        for (entry in logs) {
            counts[entry.level] = (counts[entry.level] ?: 0) + 1
        }
        counts
    }

    val filteredLogs = remember(logs, selectedLevel) {
        if (selectedLevel == null) logs else logs.filter { it.level == selectedLevel }
    }

    Box(modifier = Modifier.fillMaxSize()) {
        LazyColumn(
            state = listState,
            modifier = Modifier
                .fillMaxSize()
                .lazyVerticalScrollbar(
                    state = listState,
                    alphaProvider = { scrollbarAlpha.value }
                )
                .padding(start = 10.dp, end = 16.dp, top = 6.dp, bottom = 10.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            item(key = "status_card", contentType = "card") {
                SystemStatusCard(status = status)
            }

            item(key = "scope_card", contentType = "card") {
                Card(
                    modifier = Modifier.fillMaxWidth(),
                    shape = RoundedCornerShape(8.dp)
                ) {
                    Column(
                        modifier = Modifier.padding(10.dp),
                        verticalArrangement = Arrangement.spacedBy(4.dp)
                    ) {
                        Text("Vector Scope (required for VR)", style = MaterialTheme.typography.titleSmall)
                        Text(
                            "Enable in Vector/LSPosed: android, com.picovr.systemext, com.picoxr.xrshell, com.pvr.vrshell, com.pvr.appmanager, com.picoquest.bridge, and the target game package. Without 'android', the app launches in 2D.",
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                }
            }

            item(key = "file_log_card", contentType = "card") {
                Card(
                    modifier = Modifier.fillMaxWidth(),
                    shape = RoundedCornerShape(8.dp)
                ) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = 10.dp, vertical = 6.dp),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text(
                                text = "Write Local .txt Log (${if (fileLogEnabled) "ON" else "OFF"})",
                                style = MaterialTheme.typography.titleSmall
                            )
                            Text(
                                text = RootBridge.PUBLIC_LOG_FILE,
                                style = MaterialTheme.typography.labelSmall,
                                color = MaterialTheme.colorScheme.primary,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis
                            )
                        }
                        Switch(
                            checked = fileLogEnabled,
                            onCheckedChange = onToggleFileLog,
                            modifier = Modifier
                                .scale(0.8f)
                                .testTag("file_log_switch")
                        )
                    }
                }
            }

            item(key = "controls", contentType = "controls") {
                Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .horizontalScroll(rememberScrollState()),
                        horizontalArrangement = Arrangement.spacedBy(6.dp),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        FilterChip(
                            selected = selectedLevel == null,
                            onClick = { selectedLevel = null },
                            label = { Text("ALL (${logs.size})", style = MaterialTheme.typography.labelSmall) },
                            modifier = Modifier.height(30.dp)
                        )
                        LogLevel.entries.forEach { level ->
                            val count = levelCounts[level] ?: 0
                            FilterChip(
                                selected = selectedLevel == level,
                                onClick = { selectedLevel = level },
                                label = {
                                    Text("${level.name} ($count)", style = MaterialTheme.typography.labelSmall)
                                },
                                modifier = Modifier.height(30.dp)
                            )
                        }
                    }

                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .horizontalScroll(rememberScrollState()),
                        horizontalArrangement = Arrangement.spacedBy(6.dp),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        OutlinedButton(
                            onClick = onRefresh,
                            contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
                            modifier = Modifier.height(32.dp)
                        ) {
                            Icon(PicoIcons.Refresh, contentDescription = null, modifier = Modifier.size(14.dp))
                            Spacer(Modifier.width(4.dp))
                            Text("Refresh", style = MaterialTheme.typography.labelSmall)
                        }
                        OutlinedButton(
                            onClick = {
                                val text = filteredLogs.joinToString("\n") { it.raw }
                                clipboard.setText(AnnotatedString(text))
                                onLogsCopied(filteredLogs.size)
                            },
                            enabled = filteredLogs.isNotEmpty(),
                            contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
                            modifier = Modifier.height(32.dp)
                        ) {
                            Icon(PicoIcons.ContentCopy, contentDescription = null, modifier = Modifier.size(14.dp))
                            Spacer(Modifier.width(4.dp))
                            Text("Copy", style = MaterialTheme.typography.labelSmall)
                        }
                        OutlinedButton(
                            onClick = onClearLogs,
                            contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
                            modifier = Modifier.height(32.dp)
                        ) {
                            Icon(PicoIcons.Delete, contentDescription = null, modifier = Modifier.size(14.dp))
                            Spacer(Modifier.width(4.dp))
                            Text("Clear", style = MaterialTheme.typography.labelSmall)
                        }
                        OutlinedButton(
                            onClick = onExportBundle,
                            enabled = !isExportingBundle,
                            contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp),
                            modifier = Modifier.height(32.dp)
                        ) {
                            if (isExportingBundle) {
                                CircularProgressIndicator(
                                    modifier = Modifier.size(14.dp),
                                    strokeWidth = 1.5.dp
                                )
                            } else {
                                Icon(PicoIcons.Download, contentDescription = null, modifier = Modifier.size(14.dp))
                            }
                            Spacer(Modifier.width(4.dp))
                            Text("Export .zip", style = MaterialTheme.typography.labelSmall)
                        }
                    }
                }
            }

            if (filteredLogs.isEmpty()) {
                item(key = "empty_logs", contentType = "empty") {
                    Box(
                        modifier = Modifier
                            .fillMaxWidth()
                            .background(Color(0xFF0A0D12), RoundedCornerShape(8.dp))
                            .padding(16.dp),
                        contentAlignment = Alignment.Center
                    ) {
                        Text(
                            text = if (logs.isEmpty()) {
                                "No logs recorded yet. Enable the game here and in Vector scope to view live Zygisk + Xposed logs."
                            } else {
                                "No logs match the selected level filter."
                            },
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                }
            } else {
                items(
                    items = filteredLogs,
                    key = { it.id },
                    contentType = { "log_entry" }
                ) { entry ->
                    LogEntryRow(entry = entry)
                }
            }
        }

        AnimatedVisibility(
            visible = showScrollToTop,
            enter = scaleIn(tween(150)) + fadeIn(tween(150)),
            exit = scaleOut(tween(120)) + fadeOut(tween(120)),
            modifier = Modifier
                .align(Alignment.BottomEnd)
                .padding(end = 22.dp, bottom = 12.dp)
        ) {
            SmallFloatingActionButton(
                onClick = { scope.launch { listState.animateScrollToItem(0) } },
                containerColor = MaterialTheme.colorScheme.primaryContainer,
                contentColor = MaterialTheme.colorScheme.onPrimaryContainer
            ) {
                Icon(
                    PicoIcons.KeyboardArrowUp,
                    contentDescription = "Scroll to top",
                    modifier = Modifier.size(18.dp)
                )
            }
        }
    }
}

@Composable
private fun SystemStatusCard(status: SystemStatus) {
    Card(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(8.dp)
    ) {
        Column(
            modifier = Modifier.padding(10.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text("System Status", style = MaterialTheme.typography.titleSmall)
                val synced = status.settingsSyncGeneration.isNotBlank()
                Text(
                    text = "Sync: ${if (synced) "OK (${status.settingsSyncGeneration.takeLast(6)})" else "PENDING"}",
                    style = MaterialTheme.typography.labelSmall,
                    color = if (synced) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.tertiary
                )
            }
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                Text(
                    text = "Root: ${if (status.hasRoot) "OK" else "NO"}",
                    style = MaterialTheme.typography.bodySmall,
                    color = if (status.hasRoot) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.error,
                    modifier = Modifier.weight(1f)
                )
                Text(
                    text = "Zygisk: ${if (status.zygiskModuleActive) "ACTIVE" else "INACTIVE"}",
                    style = MaterialTheme.typography.bodySmall,
                    color = if (status.zygiskModuleActive) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.error,
                    modifier = Modifier.weight(1f)
                )
                Text(
                    text = "Vector: ${if (status.xposedModuleActive) "ACTIVE" else "INACTIVE"}",
                    style = MaterialTheme.typography.bodySmall,
                    color = if (status.xposedModuleActive) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.error,
                    modifier = Modifier.weight(1f)
                )
            }
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(12.dp)
            ) {
                Text(
                    text = "OS: ${status.picoOsVersion}",
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f)
                )
                Text(
                    text = "Model: ${status.deviceModel}",
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f)
                )
            }
        }
    }
}

@Composable
private fun LogEntryRow(entry: LogEntry) {
    val color = when (entry.level) {
        LogLevel.ERROR -> MaterialTheme.colorScheme.error
        LogLevel.MISSING_SYMBOL -> MaterialTheme.colorScheme.tertiary
        LogLevel.HOOK -> MaterialTheme.colorScheme.primary
        LogLevel.INFO -> MaterialTheme.colorScheme.onSurface
    }
    Box(
        modifier = Modifier
            .fillMaxWidth()
            .background(Color(0xFF0A0D12), RoundedCornerShape(4.dp))
            .padding(horizontal = 8.dp, vertical = 4.dp)
    ) {
        Text(
            text = entry.raw,
            color = color,
            fontSize = 10.sp,
            lineHeight = 13.sp,
            fontFamily = FontFamily.Monospace
        )
    }
}
