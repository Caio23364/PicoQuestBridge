package com.picoquest.bridge

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import com.picoquest.bridge.data.AppEntry
import com.picoquest.bridge.data.LogEntry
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
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val snackbarHostState = remember { SnackbarHostState() }

    var selectedTab by remember { mutableIntStateOf(0) }
    var apps by remember { mutableStateOf<List<AppEntry>>(emptyList()) }
    var configs by remember { mutableStateOf<Map<String, PackageConfig>>(emptyMap()) }
    var isLoading by remember { mutableStateOf(true) }
    var editingPackageName by remember { mutableStateOf<String?>(null) }
    var systemStatus by remember { mutableStateOf(SystemStatus()) }
    var logs by remember { mutableStateOf<List<LogEntry>>(emptyList()) }
    var fileLogEnabled by remember { mutableStateOf(true) }
    var bridgeEnabled by remember { mutableStateOf(true) }
    var isExportingBundle by remember { mutableStateOf(false) }

    val editingApp = remember(apps, editingPackageName) {
        editingPackageName?.let { pkg -> apps.firstOrNull { it.packageName == pkg } }
    }

    fun showMessage(message: String) {
        scope.launch {
            snackbarHostState.currentSnackbarData?.dismiss()
            snackbarHostState.showSnackbar(message = message, duration = SnackbarDuration.Short)
        }
    }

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
        snackbarHost = {
            SnackbarHost(hostState = snackbarHostState) { data ->
                Snackbar(
                    snackbarData = data,
                    containerColor = MaterialTheme.colorScheme.surfaceVariant,
                    contentColor = MaterialTheme.colorScheme.onSurface,
                    shape = RoundedCornerShape(8.dp)
                )
            }
        },
        topBar = {
            Surface(tonalElevation = 2.dp) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .statusBarsPadding()
                        .height(42.dp)
                        .padding(horizontal = 12.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween
                ) {
                    Text("PicoQuestBridge", style = MaterialTheme.typography.titleMedium)
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        StatusPill(
                            label = if (systemStatus.zygiskModuleActive) "Zygisk ON" else "Zygisk OFF",
                            active = systemStatus.zygiskModuleActive
                        )
                        StatusPill(
                            label = if (systemStatus.xposedModuleActive) "Vector ON" else "Vector OFF",
                            active = systemStatus.xposedModuleActive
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
                        if (selectedTab != 1) {
                            selectedTab = 1
                            scope.launch {
                                systemStatus = RootBridge.getSystemStatus(context)
                                fileLogEnabled = RootBridge.isFileLogEnabled()
                            }
                        }
                    },
                    icon = { Icon(PicoIcons.BugReport, contentDescription = null, modifier = Modifier.size(18.dp)) },
                    label = { Text("Debug", style = MaterialTheme.typography.labelSmall) }
                )
            }
        }
    ) { padding ->
        AnimatedContent(
            targetState = selectedTab,
            modifier = Modifier
                .fillMaxSize()
                .padding(padding),
            transitionSpec = {
                fadeIn(animationSpec = tween(180)) togetherWith fadeOut(animationSpec = tween(140))
            },
            label = "mainTabContent"
        ) { tab ->
            if (tab == 0) {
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
                                showMessage("Failed to update global bridge state (check root)")
                            } else {
                                if (!enabled) {
                                    RootBridge.forceStopPackages(configs.filterValues { it.enabled }.keys)
                                }
                                showMessage(if (enabled) "Bridge enabled" else "Bridge disabled")
                            }
                            logs = RootBridge.readLogs(exportSnapshot = false)
                        }
                    },
                    onToggleApp = { app, enabled ->
                        PicoHaptics.toggle(enabled)
                        val prevCfg = app.config
                        val updatedCfg = prevCfg.copy(enabled = enabled)
                        val newConfigs = configs + (app.packageName to updatedCfg)
                        configs = newConfigs
                        apps = apps.map {
                            if (it.packageName == app.packageName) it.copy(config = updatedCfg) else it
                        }
                        scope.launch {
                            val saved = RootBridge.saveConfigs(context, newConfigs)
                            if (!saved) {
                                configs = configs + (app.packageName to prevCfg)
                                apps = apps.map {
                                    if (it.packageName == app.packageName) it.copy(config = prevCfg) else it
                                }
                                showMessage("Failed to save config for ${app.appName}")
                            } else {
                                if (!enabled) {
                                    RootBridge.forceStopPackage(app.packageName)
                                }
                                RootBridge.appendLocalLog(
                                    context,
                                    "INFO",
                                    "Bridge ${if (enabled) "ENABLED" else "DISABLED"} for ${app.packageName} (spoof=${updatedCfg.spoofProfile.name})"
                                )
                            }
                        }
                    },
                    onOpenConfig = { editingPackageName = it.packageName },
                    onLaunchApp = { app ->
                        PicoHaptics.click()
                        scope.launch {
                            val result = RootBridge.launchQuestApp(
                                context,
                                app.packageName,
                                useVrLaunch = bridgeEnabled && app.config.enabled
                            )
                            showMessage(result)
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
                            val ok = RootBridge.setFileLogEnabled(context, enabled)
                            if (!ok) {
                                fileLogEnabled = !enabled
                                showMessage("Failed to update file logging")
                            } else if (enabled) {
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
                            showMessage("Diagnostics refreshed")
                        }
                    },
                    onClearLogs = {
                        scope.launch {
                            RootBridge.clearLogs(context)
                            logs = emptyList()
                            showMessage("Logs cleared")
                        }
                    },
                    onLogsCopied = { count ->
                        showMessage("Copied $count log entries")
                    },
                    isExportingBundle = isExportingBundle,
                    onExportBundle = {
                        if (!isExportingBundle) {
                            isExportingBundle = true
                            scope.launch {
                                try {
                                    RootBridge.exportDiagnosticBundle(context, systemStatus, apps)
                                        .onSuccess { file ->
                                            showMessage("Exported ${file.absolutePath}")
                                        }
                                        .onFailure { err ->
                                            showMessage("Export failed: ${err.message}")
                                        }
                                } finally {
                                    isExportingBundle = false
                                }
                            }
                        }
                    }
                )
            }
        }
    }

    editingApp?.let { app ->
        GameConfigSheet(
            app = app,
            onDismiss = { editingPackageName = null },
            onSave = { newCfg ->
                PicoHaptics.click()
                val prevCfg = app.config
                val newConfigs = configs + (app.packageName to newCfg)
                configs = newConfigs
                apps = apps.map {
                    if (it.packageName == app.packageName) it.copy(config = newCfg) else it
                }
                editingPackageName = null
                scope.launch {
                    val saved = RootBridge.saveConfigs(context, newConfigs)
                    if (!saved) {
                        configs = configs + (app.packageName to prevCfg)
                        apps = apps.map {
                            if (it.packageName == app.packageName) it.copy(config = prevCfg) else it
                        }
                        showMessage("Failed to save config for ${app.appName}")
                    } else {
                        RootBridge.appendLocalLog(
                            context,
                            "INFO",
                            "Config saved for ${app.packageName}: spoof=${newCfg.spoofProfile.name}, hz=${newCfg.targetRefreshRate}"
                        )
                        showMessage("Saved ${app.appName}")
                    }
                }
            }
        )
    }
}

@Composable
private fun StatusPill(label: String, active: Boolean) {
    val contentColor by animateColorAsState(
        targetValue = if (active) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.error,
        animationSpec = tween(220),
        label = "statusPillColor"
    )
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(4.dp),
        modifier = Modifier
            .background(
                color = contentColor.copy(alpha = 0.12f),
                shape = RoundedCornerShape(999.dp)
            )
            .padding(horizontal = 8.dp, vertical = 3.dp)
    ) {
        Box(
            modifier = Modifier
                .size(6.dp)
                .clip(CircleShape)
                .background(contentColor)
        )
        Text(
            text = label,
            style = MaterialTheme.typography.labelSmall,
            color = contentColor
        )
    }
}
