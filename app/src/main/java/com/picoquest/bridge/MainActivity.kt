package com.picoquest.bridge

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import com.picoquest.bridge.data.AppEntry
import com.picoquest.bridge.data.PackageConfig
import com.picoquest.bridge.data.RootBridge
import com.picoquest.bridge.data.SystemStatus
import com.picoquest.bridge.ui.PicoHaptics
import com.picoquest.bridge.ui.components.PicoIcons
import com.picoquest.bridge.ui.screens.AppListScreen
import com.picoquest.bridge.ui.screens.DiagnosticsScreen
import com.picoquest.bridge.ui.screens.GameConfigSheet
import com.picoquest.bridge.ui.theme.PicoQuestBridgeTheme
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            PicoQuestBridgeTheme {
                PicoQuestBridgeApp()
            }
        }
    }
}

@Composable
fun PicoQuestBridgeApp() {
    val context = androidx.compose.ui.platform.LocalContext.current
    val scope = rememberCoroutineScope()

    var selectedTab by remember { mutableIntStateOf(0) }
    var apps by remember { mutableStateOf<List<AppEntry>>(emptyList()) }
    var configs by remember { mutableStateOf<Map<String, PackageConfig>>(emptyMap()) }
    var isLoading by remember { mutableStateOf(true) }
    var editingApp by remember { mutableStateOf<AppEntry?>(null) }
    var systemStatus by remember { mutableStateOf(SystemStatus()) }
    var logs by remember { mutableStateOf(emptyList<com.picoquest.bridge.data.LogEntry>()) }
    var fileLogEnabled by remember { mutableStateOf(true) }
    var bridgeEnabled by remember { mutableStateOf(true) }

    LaunchedEffect(Unit) {
        isLoading = true
        RootBridge.syncLibDir(context)
        val loadedConfigs = RootBridge.loadConfigs(context)
        configs = loadedConfigs
        RootBridge.syncXposedPrefs(context, loadedConfigs)
        fileLogEnabled = RootBridge.isFileLogEnabled()
        bridgeEnabled = RootBridge.isBridgeEnabled()
        RootBridge.syncSettingsMirror(context, loadedConfigs, bridgeEnabled, fileLogEnabled)
        apps = RootBridge.loadInstalledApps(context, loadedConfigs)
        systemStatus = RootBridge.getSystemStatus(context)
        logs = RootBridge.readLogs(exportSnapshot = false)
        RootBridge.appendLocalLog(
            context,
            "INFO",
            "Manager opened (root=${systemStatus.hasRoot}, zygisk=${systemStatus.zygiskModuleActive}, vector=${systemStatus.xposedModuleActive})"
        )
        isLoading = false
    }

    LaunchedEffect(selectedTab, context) {
        if (selectedTab != 1) return@LaunchedEffect
        val owner = context as? LifecycleOwner
        if (owner != null) {
            owner.repeatOnLifecycle(Lifecycle.State.RESUMED) {
                while (true) {
                    logs = RootBridge.readLogs(exportSnapshot = false)
                    delay(2500L)
                }
            }
        } else {
            while (selectedTab == 1) {
                logs = RootBridge.readLogs(exportSnapshot = false)
                delay(2500L)
            }
        }
    }

    Scaffold(
        topBar = {
            Surface(tonalElevation = 2.dp) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .statusBarsPadding()
                        .height(40.dp)
                        .padding(horizontal = 12.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween
                ) {
                    Text("PicoQuestBridge", style = MaterialTheme.typography.titleMedium)
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        Text(
                            text = if (systemStatus.zygiskModuleActive) "Zygisk ON" else "Zygisk OFF",
                            style = MaterialTheme.typography.labelSmall,
                            color = if (systemStatus.zygiskModuleActive)
                                MaterialTheme.colorScheme.secondary
                            else
                                MaterialTheme.colorScheme.error
                        )
                        Text(
                            text = if (systemStatus.xposedModuleActive) "Vector ON" else "Vector OFF",
                            style = MaterialTheme.typography.labelSmall,
                            color = if (systemStatus.xposedModuleActive)
                                MaterialTheme.colorScheme.secondary
                            else
                                MaterialTheme.colorScheme.error
                        )
                    }
                }
            }
        },
        bottomBar = {
            NavigationBar(modifier = Modifier.height(54.dp)) {
                NavigationBarItem(
                    selected = selectedTab == 0,
                    onClick = { selectedTab = 0 },
                    icon = { Icon(PicoIcons.Apps, contentDescription = null, modifier = Modifier.size(18.dp)) },
                    label = { Text("Apps", style = MaterialTheme.typography.labelSmall) }
                )
                NavigationBarItem(
                    selected = selectedTab == 1,
                    onClick = {
                        selectedTab = 1
                        scope.launch {
                            systemStatus = RootBridge.getSystemStatus(context)
                            fileLogEnabled = RootBridge.isFileLogEnabled()
                            logs = RootBridge.readLogs(exportSnapshot = false)
                        }
                    },
                    icon = { Icon(PicoIcons.BugReport, contentDescription = null, modifier = Modifier.size(18.dp)) },
                    label = { Text("Debug", style = MaterialTheme.typography.labelSmall) }
                )
            }
        }
    ) { padding ->
        Box(modifier = Modifier.padding(padding)) {
            if (selectedTab == 0) {
                AppListScreen(
                    apps = apps,
                    status = systemStatus,
                    isLoading = isLoading,
                    bridgeEnabled = bridgeEnabled,
                    onToggleBridge = { enabled ->
                        PicoHaptics.toggle(enabled)
                        bridgeEnabled = enabled
                        scope.launch {
                            if (!RootBridge.setBridgeEnabled(context, enabled)) {
                                bridgeEnabled = !enabled
                            } else if (!enabled) {
                                RootBridge.forceStopPackages(configs.filterValues { it.enabled }.keys)
                            }
                            logs = RootBridge.readLogs(exportSnapshot = false)
                        }
                    },
                    onToggleApp = { app, enabled ->
                        PicoHaptics.toggle(enabled)
                        val updatedCfg = app.config.copy(enabled = enabled)
                        val newConfigs = configs.toMutableMap().apply { put(app.packageName, updatedCfg) }
                        configs = newConfigs
                        apps = apps.map {
                            if (it.packageName == app.packageName) it.copy(config = updatedCfg) else it
                        }
                        scope.launch {
                            RootBridge.saveConfigs(context, newConfigs)
                            if (!enabled) {
                                RootBridge.forceStopPackage(app.packageName)
                            }
                            RootBridge.appendLocalLog(
                                context,
                                "INFO",
                                "Bridge ${if (enabled) "ENABLED" else "DISABLED"} for ${app.packageName} (spoof=${updatedCfg.spoofProfile.name})"
                            )
                        }
                    },
                    onOpenConfig = { editingApp = it },
                    onLaunchApp = { app ->
                        PicoHaptics.click()
                        scope.launch {
                            RootBridge.launchQuestApp(
                                context,
                                app.packageName,
                                useVrLaunch = bridgeEnabled && app.config.enabled
                            )
                        }
                    }
                )
            } else {
                DiagnosticsScreen(
                    status = systemStatus,
                    logs = logs,
                    fileLogEnabled = fileLogEnabled,
                    onToggleFileLog = { enabled ->
                        fileLogEnabled = enabled
                        scope.launch {
                            RootBridge.setFileLogEnabled(context, enabled)
                            if (enabled) {
                                RootBridge.appendLocalLog(context, "INFO", "Local .txt logging ENABLED")
                                logs = RootBridge.readLogs(exportSnapshot = true)
                            }
                        }
                    },
                    onRefresh = {
                        scope.launch {
                            systemStatus = RootBridge.getSystemStatus(context)
                            fileLogEnabled = RootBridge.isFileLogEnabled()
                            logs = RootBridge.readLogs(exportSnapshot = fileLogEnabled)
                        }
                    },
                    onClearLogs = {
                        scope.launch {
                            RootBridge.clearLogs(context)
                            logs = emptyList()
                        }
                    }
                )
            }
        }
    }

    editingApp?.let { app ->
        GameConfigSheet(
            app = app,
            onDismiss = { editingApp = null },
            onSave = { newCfg ->
                PicoHaptics.click()
                val newConfigs = configs.toMutableMap().apply { put(app.packageName, newCfg) }
                configs = newConfigs
                apps = apps.map {
                    if (it.packageName == app.packageName) it.copy(config = newCfg) else it
                }
                editingApp = null
                scope.launch {
                    RootBridge.saveConfigs(context, newConfigs)
                    RootBridge.appendLocalLog(
                        context,
                        "INFO",
                        "Config saved for ${app.packageName}: spoof=${newCfg.spoofProfile.name}, hz=${newCfg.targetRefreshRate}"
                    )
                }
            }
        )
    }
}
