package com.picoquest.bridge.ui.screens

import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.animateColor
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.animateContentSize
import androidx.compose.animation.core.tween
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.scaleOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.animation.togetherWith
import androidx.compose.animation.core.updateTransition
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.scale
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.picoquest.bridge.data.AppEntry
import com.picoquest.bridge.data.SystemStatus
import com.picoquest.bridge.ui.components.PicoIcons
import com.picoquest.bridge.ui.components.lazyVerticalScrollbar
import com.picoquest.bridge.ui.components.rememberLazyScrollbarAlpha
import kotlinx.coroutines.launch

private enum class AppListPhase {
    LOADING,
    EMPTY,
    CONTENT
}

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
    var onlyEnabledApps by remember { mutableStateOf(false) }
    val listState = rememberLazyListState()
    val scrollbarAlpha = rememberLazyScrollbarAlpha(listState)
    val scope = rememberCoroutineScope()

    val showScrollToTop by remember {
        derivedStateOf { listState.firstVisibleItemIndex > 3 }
    }

    val (questCount, enabledCount) = remember(apps) {
        var q = 0
        var e = 0
        for (app in apps) {
            if (app.isQuestApp) q++
            if (app.config.enabled) e++
        }
        q to e
    }

    val filtered = remember(apps, searchQuery, onlyQuestApps, onlyEnabledApps) {
        apps.filter { app ->
            val matchesQuery = searchQuery.isBlank() ||
                app.appName.contains(searchQuery, ignoreCase = true) ||
                app.packageName.contains(searchQuery, ignoreCase = true)
            val matchesQuest = !onlyQuestApps || app.isQuestApp
            val matchesEnabled = !onlyEnabledApps || app.config.enabled
            matchesQuery && matchesQuest && matchesEnabled
        }
    }

    val phase = when {
        isLoading -> AppListPhase.LOADING
        filtered.isEmpty() -> AppListPhase.EMPTY
        else -> AppListPhase.CONTENT
    }

    Box(modifier = Modifier.fillMaxSize()) {
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(horizontal = 10.dp, vertical = 6.dp)
        ) {
            BridgeStatusBanner(
                bridgeEnabled = bridgeEnabled,
                onToggleBridge = onToggleBridge
            )
            Spacer(Modifier.height(6.dp))

            AnimatedVisibility(
                visible = !status.xposedModuleActive,
                enter = expandVertically(tween(200)) + fadeIn(tween(200)),
                exit = shrinkVertically(tween(180)) + fadeOut(tween(150))
            ) {
                Column {
                    Card(
                        modifier = Modifier.fillMaxWidth(),
                        shape = RoundedCornerShape(6.dp),
                        colors = CardDefaults.cardColors(
                            containerColor = MaterialTheme.colorScheme.tertiary.copy(alpha = 0.16f)
                        )
                    ) {
                        Text(
                            text = "Vector/Xposed inactive: enable PicoQuestBridge in Vector and select target games in its scope to enable Java/Entitlement spoofing.",
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.tertiary,
                            modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp)
                        )
                    }
                    Spacer(Modifier.height(6.dp))
                }
            }

            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(6.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                CompactSearchField(
                    query = searchQuery,
                    onQueryChange = { searchQuery = it },
                    modifier = Modifier.weight(1f)
                )
                FilterChip(
                    selected = onlyQuestApps,
                    onClick = { onlyQuestApps = !onlyQuestApps },
                    label = { Text("Quest ($questCount)", style = MaterialTheme.typography.labelSmall) },
                    modifier = Modifier.height(34.dp)
                )
                FilterChip(
                    selected = onlyEnabledApps,
                    onClick = { onlyEnabledApps = !onlyEnabledApps },
                    label = { Text("Active ($enabledCount)", style = MaterialTheme.typography.labelSmall) },
                    modifier = Modifier.height(34.dp)
                )
            }

            Spacer(Modifier.height(6.dp))

            AnimatedContent(
                targetState = phase,
                modifier = Modifier.fillMaxSize(),
                transitionSpec = {
                    fadeIn(tween(180)) togetherWith fadeOut(tween(120))
                },
                label = "appListPhase"
            ) { targetPhase ->
                when (targetPhase) {
                    AppListPhase.LOADING -> {
                        Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                            CircularProgressIndicator(modifier = Modifier.size(28.dp), strokeWidth = 2.5.dp)
                        }
                    }

                    AppListPhase.EMPTY -> {
                        Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                            Column(
                                horizontalAlignment = Alignment.CenterHorizontally,
                                verticalArrangement = Arrangement.spacedBy(8.dp)
                            ) {
                                Text(
                                    text = if (apps.isEmpty()) "No apps found." else "No apps match your current filters.",
                                    style = MaterialTheme.typography.bodyMedium,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant
                                )
                                if (searchQuery.isNotBlank() || onlyQuestApps || onlyEnabledApps) {
                                    OutlinedButton(
                                        onClick = {
                                            searchQuery = ""
                                            onlyQuestApps = false
                                            onlyEnabledApps = false
                                        },
                                        contentPadding = PaddingValues(horizontal = 12.dp, vertical = 4.dp),
                                        modifier = Modifier.height(32.dp)
                                    ) {
                                        Text("Clear filters", style = MaterialTheme.typography.labelSmall)
                                    }
                                }
                            }
                        }
                    }

                    AppListPhase.CONTENT -> {
                        LazyColumn(
                            state = listState,
                            modifier = Modifier
                                .fillMaxSize()
                                .lazyVerticalScrollbar(
                                    state = listState,
                                    alphaProvider = { scrollbarAlpha.value }
                                )
                                .padding(end = 10.dp),
                            verticalArrangement = Arrangement.spacedBy(5.dp),
                            contentPadding = PaddingValues(bottom = 24.dp)
                        ) {
                            items(
                                items = filtered,
                                key = { it.packageName },
                                contentType = { if (it.isQuestApp) "quest" else "other" }
                            ) { app ->
                                val itemOpenConfig = remember(app.packageName, onOpenConfig) {
                                    { onOpenConfig(app) }
                                }
                                val itemLaunch = remember(app.packageName, onLaunchApp) {
                                    { onLaunchApp(app) }
                                }
                                val itemToggle = remember(app.packageName, onToggleApp) {
                                    { enabled: Boolean -> onToggleApp(app, enabled) }
                                }

                                AppListItem(
                                    app = app,
                                    bridgeEnabled = bridgeEnabled,
                                    onOpenConfig = itemOpenConfig,
                                    onLaunchApp = itemLaunch,
                                    onToggleApp = itemToggle,
                                    modifier = Modifier.animateItem(
                                        fadeInSpec = tween(160),
                                        fadeOutSpec = tween(120)
                                    )
                                )
                            }
                        }
                    }
                }
            }
        }

        AnimatedVisibility(
            visible = showScrollToTop,
            enter = scaleIn(tween(150)) + fadeIn(tween(150)),
            exit = scaleOut(tween(120)) + fadeOut(tween(120)),
            modifier = Modifier
                .align(Alignment.BottomEnd)
                .padding(end = 18.dp, bottom = 12.dp)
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
private fun BridgeStatusBanner(
    bridgeEnabled: Boolean,
    onToggleBridge: (Boolean) -> Unit
) {
    val transition = updateTransition(targetState = bridgeEnabled, label = "bridgeBanner")
    val containerColor by transition.animateColor(
        transitionSpec = { tween(220) },
        label = "bridgeContainerColor"
    ) { active ->
        if (active) {
            MaterialTheme.colorScheme.secondaryContainer.copy(alpha = 0.35f)
        } else {
            MaterialTheme.colorScheme.errorContainer.copy(alpha = 0.35f)
        }
    }
    val titleColor by transition.animateColor(
        transitionSpec = { tween(220) },
        label = "bridgeTitleColor"
    ) { active ->
        if (active) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.error
    }

    Card(
        modifier = Modifier
            .fillMaxWidth()
            .animateContentSize(animationSpec = tween(180)),
        shape = RoundedCornerShape(6.dp),
        colors = CardDefaults.cardColors(containerColor = containerColor)
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 10.dp, vertical = 6.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = if (bridgeEnabled) "Bridge ACTIVE" else "Bridge DISABLED",
                    style = MaterialTheme.typography.titleSmall,
                    color = titleColor
                )
                Text(
                    text = if (bridgeEnabled)
                        "Hooks allowed. Turning off does not alter system files: it only prevents new hooks."
                    else
                        "No hooks are applied. Reversible at any time.",
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            Switch(
                checked = bridgeEnabled,
                onCheckedChange = onToggleBridge,
                modifier = Modifier
                    .scale(0.8f)
                    .testTag("bridge_master_switch")
            )
        }
    }
}

@Composable
private fun CompactSearchField(
    query: String,
    onQueryChange: (String) -> Unit,
    modifier: Modifier = Modifier
) {
    Surface(
        modifier = modifier.height(36.dp),
        shape = RoundedCornerShape(8.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.6f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.28f))
    ) {
        Row(
            modifier = Modifier
                .fillMaxSize()
                .padding(horizontal = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            Icon(
                PicoIcons.Search,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.size(16.dp)
            )
            Box(
                modifier = Modifier.weight(1f),
                contentAlignment = Alignment.CenterStart
            ) {
                if (query.isEmpty()) {
                    Text(
                        text = "Search app or package...",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
                BasicTextField(
                    value = query,
                    onValueChange = onQueryChange,
                    singleLine = true,
                    textStyle = MaterialTheme.typography.bodySmall.copy(
                        color = MaterialTheme.colorScheme.onSurface
                    ),
                    cursorBrush = SolidColor(MaterialTheme.colorScheme.primary),
                    modifier = Modifier
                        .fillMaxWidth()
                        .testTag("app_search_input")
                )
            }
            AnimatedVisibility(
                visible = query.isNotEmpty(),
                enter = fadeIn(tween(120)) + scaleIn(tween(120)),
                exit = fadeOut(tween(100)) + scaleOut(tween(100))
            ) {
                IconButton(
                    onClick = { onQueryChange("") },
                    modifier = Modifier
                        .size(22.dp)
                        .testTag("clear_search_button")
                ) {
                    Icon(
                        PicoIcons.Close,
                        contentDescription = "Clear search",
                        tint = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.size(14.dp)
                    )
                }
            }
        }
    }
}

@Composable
private fun AppListItem(
    app: AppEntry,
    bridgeEnabled: Boolean,
    onOpenConfig: () -> Unit,
    onLaunchApp: () -> Unit,
    onToggleApp: (Boolean) -> Unit,
    modifier: Modifier = Modifier
) {
    val isActive = app.config.enabled && bridgeEnabled
    val borderColor by animateColorAsState(
        targetValue = if (isActive) {
            MaterialTheme.colorScheme.secondary.copy(alpha = 0.55f)
        } else {
            MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.4f)
        },
        animationSpec = tween(180),
        label = "appCardBorder"
    )
    val containerColor = if (app.isQuestApp) {
        MaterialTheme.colorScheme.primaryContainer.copy(alpha = 0.45f)
    } else {
        MaterialTheme.colorScheme.surface
    }

    Card(
        modifier = modifier
            .fillMaxWidth()
            .clickable(onClick = onOpenConfig),
        shape = RoundedCornerShape(8.dp),
        border = BorderStroke(1.dp, borderColor),
        colors = CardDefaults.cardColors(containerColor = containerColor)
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
                    if (app.config.targetRefreshRate > 0) {
                        Text(
                            text = "${app.config.targetRefreshRate}Hz",
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.secondary,
                            modifier = Modifier
                                .background(
                                    MaterialTheme.colorScheme.secondary.copy(alpha = 0.14f),
                                    RoundedCornerShape(4.dp)
                                )
                                .padding(horizontal = 4.dp, vertical = 1.dp)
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
                onClick = onOpenConfig,
                modifier = Modifier.size(32.dp)
            ) {
                Icon(
                    PicoIcons.Settings,
                    contentDescription = "Configure ${app.appName}",
                    modifier = Modifier.size(18.dp)
                )
            }
            IconButton(
                onClick = onLaunchApp,
                modifier = Modifier.size(32.dp)
            ) {
                Icon(
                    PicoIcons.PlayArrow,
                    contentDescription = "Launch ${app.appName}",
                    modifier = Modifier.size(18.dp)
                )
            }
            Switch(
                checked = app.config.enabled,
                onCheckedChange = onToggleApp,
                modifier = Modifier
                    .scale(0.76f)
                    .testTag("switch_${app.packageName}")
            )
        }
    }
}
