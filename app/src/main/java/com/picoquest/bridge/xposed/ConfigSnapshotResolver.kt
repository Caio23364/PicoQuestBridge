package com.picoquest.bridge.xposed

import com.picoquest.bridge.data.ConfigContract
import com.picoquest.bridge.data.PackageConfig
import java.util.concurrent.atomic.AtomicBoolean

data class ConfigSnapshot(
    val generationKey: String,
    val configs: Map<String, PackageConfig>,
    val bridgeDisabled: Boolean,
    val fileLogEnabled: Boolean,
    val source: String,
    val activePackages: Set<String> = if (bridgeDisabled) {
        emptySet()
    } else {
        configs.entries.asSequence().filter { it.value.enabled }.map { it.key }.toSet()
    }
)

interface ConfigSources {
    fun readSettingsGeneration(): String?
    fun readSettingsConfig(): String?
    fun readSettingsDisabled(): Boolean?
    fun readSettingsFileLog(): Boolean?
    fun readXposedPrefsConfig(): String?
    fun readXposedPrefsEnabledSet(): Set<String>?
    fun readXposedPrefsDisabled(): Boolean?
    fun readXposedPrefsFileLog(): Boolean?
    fun readFileConfig(path: String): String?
    fun fileExists(path: String): Boolean
    fun readFileText(path: String): String?
}

class ConfigSnapshotResolver(
    private val sources: ConfigSources,
    private val elapsedRealtimeMs: () -> Long,
    private val probeIntervalMs: Long = 400L,
    private val onSourceChanged: (String, Int, Boolean) -> Unit = { _, _, _ -> },
    private val onStaleRetained: () -> Unit = {},
    private val refreshExecutor: ((Runnable) -> Unit)? = null
) {
    private val writerLock = Any()
    private val refreshInFlight = AtomicBoolean(false)
    private val inRefresh = object : ThreadLocal<Boolean>() {
        override fun initialValue(): Boolean = false
    }
    @Volatile private var lastSnapshot: ConfigSnapshot? = null
    @Volatile private var lastProbeMs: Long = Long.MIN_VALUE
    private var lastSettingsGen: String? = null
    private var lastRawForHash: String = ""
    private var staleReportedInStreak: Boolean = false
    private var lastReportedSource: String? = null
    private var lastReportedCount: Int = -1
    private var lastReportedDisabled: Boolean? = null

    fun snapshot(): ConfigSnapshot {
        if (inRefresh.get() == true) {
            return lastSnapshot ?: EMPTY_SNAPSHOT
        }
        val nowFast = elapsedRealtimeMs()
        val fastSnap = lastSnapshot
        val fastProbe = lastProbeMs
        if (fastSnap != null && fastProbe != Long.MIN_VALUE && (nowFast - fastProbe) in 0 until probeIntervalMs) {
            return fastSnap
        }

        val executor = refreshExecutor
        if (executor != null) {
            scheduleBackgroundRefresh(executor)
            return fastSnap ?: EMPTY_SNAPSHOT
        }

        return refreshSynchronized()
    }

    /**
     * Triggers an asynchronous warm-up when no snapshot has been loaded yet.
     */
    fun prefetchAsync() {
        if (lastSnapshot != null) return
        val executor = refreshExecutor
        if (executor != null) {
            scheduleBackgroundRefresh(executor)
        } else {
            snapshot()
        }
    }

    /**
     * Loads synchronously only on cold start (when [lastSnapshot] is still null),
     * then delegates to the normal non-blocking [snapshot] path once warm.
     */
    fun snapshotBlockingIfCold(): ConfigSnapshot {
        if (inRefresh.get() == true) {
            return lastSnapshot ?: EMPTY_SNAPSHOT
        }
        if (lastSnapshot != null) {
            return snapshot()
        }
        return refreshSynchronized()
    }

    private fun scheduleBackgroundRefresh(executor: (Runnable) -> Unit) {
        if (!refreshInFlight.compareAndSet(false, true)) return
        try {
            executor.invoke(Runnable {
                try {
                    synchronized(writerLock) {
                        val now = elapsedRealtimeMs()
                        val cached = lastSnapshot
                        if (cached == null || lastProbeMs == Long.MIN_VALUE || (now - lastProbeMs) !in 0 until probeIntervalMs) {
                            inRefresh.set(true)
                            try {
                                performRefreshLocked(now)
                            } finally {
                                inRefresh.set(false)
                            }
                        }
                    }
                } finally {
                    refreshInFlight.set(false)
                }
            })
        } catch (_: Throwable) {
            refreshInFlight.set(false)
        }
    }

    private fun refreshSynchronized(): ConfigSnapshot = synchronized(writerLock) {
        val now = elapsedRealtimeMs()
        val cached = lastSnapshot
        if (cached != null && lastProbeMs != Long.MIN_VALUE && (now - lastProbeMs) in 0 until probeIntervalMs) {
            return@synchronized cached
        }
        inRefresh.set(true)
        try {
            performRefreshLocked(now)
        } finally {
            inRefresh.set(false)
        }
    }

    private fun performRefreshLocked(now: Long): ConfigSnapshot {
        val cached = lastSnapshot
        lastProbeMs = now

        val currentGen = sources.readSettingsGeneration()?.trim()?.takeIf { it.isNotEmpty() && it != "null" }
        val bridgeDisabled = resolveBridgeDisabled()
        val fileLogEnabled = resolveFileLogEnabled()

        // Fast generation-matched path: skip reading and re-parsing Settings.Global JSON when generation is unchanged.
        if (cached != null &&
            cached.source == SOURCE_SETTINGS_GLOBAL &&
            currentGen != null &&
            currentGen == lastSettingsGen
        ) {
            if (cached.bridgeDisabled == bridgeDisabled && cached.fileLogEnabled == fileLogEnabled) {
                return cached
            }
            val activeSet = if (bridgeDisabled) {
                emptySet()
            } else {
                cached.configs.entries.asSequence().filter { it.value.enabled }.map { it.key }.toSet()
            }
            val updated = cached.copy(
                generationKey = formatGenerationKey(currentGen, bridgeDisabled, cached.source, lastRawForHash),
                bridgeDisabled = bridgeDisabled,
                fileLogEnabled = fileLogEnabled,
                activePackages = activeSet
            )
            lastSnapshot = updated
            notifySourceIfChanged(updated)
            return updated
        }

        val resolvedConfigs = resolveConfigs()
        if (resolvedConfigs == null) {
            if (cached != null) {
                if (!staleReportedInStreak) {
                    staleReportedInStreak = true
                    onStaleRetained()
                }
                val updated = if (cached.bridgeDisabled != bridgeDisabled ||
                    cached.fileLogEnabled != fileLogEnabled ||
                    currentGen != lastSettingsGen
                ) {
                    lastSettingsGen = currentGen
                    val activeSet = if (bridgeDisabled) {
                        emptySet()
                    } else {
                        cached.configs.entries.asSequence().filter { it.value.enabled }.map { it.key }.toSet()
                    }
                    cached.copy(
                        generationKey = formatGenerationKey(currentGen ?: "", bridgeDisabled, cached.source, "stale"),
                        bridgeDisabled = bridgeDisabled,
                        fileLogEnabled = fileLogEnabled,
                        activePackages = activeSet
                    ).also {
                        lastSnapshot = it
                        notifySourceIfChanged(it)
                    }
                } else {
                    cached
                }
                return updated
            }
            lastSettingsGen = currentGen
            lastRawForHash = ""
            val emptySnap = ConfigSnapshot(
                generationKey = formatGenerationKey(currentGen ?: "", bridgeDisabled, "none", ""),
                configs = emptyMap(),
                bridgeDisabled = bridgeDisabled,
                fileLogEnabled = fileLogEnabled,
                source = "none",
                activePackages = emptySet()
            )
            lastSnapshot = emptySnap
            notifySourceIfChanged(emptySnap)
            return emptySnap
        }

        staleReportedInStreak = false
        val (configs, source, rawForHash) = resolvedConfigs
        lastSettingsGen = currentGen
        lastRawForHash = rawForHash
        val snap = ConfigSnapshot(
            generationKey = formatGenerationKey(currentGen ?: "", bridgeDisabled, source, rawForHash),
            configs = configs,
            bridgeDisabled = bridgeDisabled,
            fileLogEnabled = fileLogEnabled,
            source = source
        )
        lastSnapshot = snap
        notifySourceIfChanged(snap)
        return snap
    }

    fun invalidate() = synchronized(writerLock) {
        lastSnapshot = null
        lastProbeMs = Long.MIN_VALUE
        lastSettingsGen = null
        lastRawForHash = ""
        staleReportedInStreak = false
        lastReportedSource = null
        lastReportedCount = -1
        lastReportedDisabled = null
    }

    private fun resolveBridgeDisabled(): Boolean {
        // Boot-loop kill-switch files must unconditionally override Settings.Global and XSharedPreferences.
        if (sources.fileExists(PRIMARY_DISABLE_PATH) || sources.fileExists(FALLBACK_DISABLE_PATH)) {
            return true
        }
        sources.readSettingsDisabled()?.let { return it }
        return sources.readXposedPrefsDisabled() ?: false
    }

    private fun resolveFileLogEnabled(): Boolean {
        sources.readSettingsFileLog()?.let { return it }
        for (path in listOf(PRIMARY_FILE_LOG_PATH, FALLBACK_FILE_LOG_PATH)) {
            val content = sources.readFileText(path)?.trim()
            if (!content.isNullOrEmpty()) {
                return content != "0"
            }
        }
        return sources.readXposedPrefsFileLog() ?: true
    }

    private fun resolveConfigs(): Triple<Map<String, PackageConfig>, String, String>? {
        val settingsRaw = sources.readSettingsConfig()
        ConfigContract.decodeValidated(settingsRaw)?.let { decoded ->
            return Triple(decoded, SOURCE_SETTINGS_GLOBAL, settingsRaw ?: "")
        }

        val prefsRaw = sources.readXposedPrefsConfig()
        ConfigContract.decodeValidated(prefsRaw)?.let { decoded ->
            return Triple(decoded, SOURCE_XPOSED_PREFS, prefsRaw ?: "")
        }

        val prefsSet = sources.readXposedPrefsEnabledSet()
        if (prefsSet != null) {
            val mapped = LinkedHashMap<String, PackageConfig>()
            for (pkg in prefsSet) {
                if (pkg != ConfigContract.MODULE_PACKAGE && ConfigContract.isValidPackageName(pkg)) {
                    mapped[pkg] = PackageConfig(enabled = true)
                    if (mapped.size >= ConfigContract.MAX_PACKAGES) break
                }
            }
            return Triple(mapped, SOURCE_XPOSED_PREFS, prefsSet.sorted().joinToString(","))
        }

        for (path in listOf(PRIMARY_CONFIG_PATH, FALLBACK_CONFIG_PATH)) {
            val fileRaw = sources.readFileConfig(path)
            ConfigContract.decodeValidated(fileRaw)?.let { decoded ->
                return Triple(decoded, path, fileRaw ?: "")
            }
        }

        return null
    }

    private fun formatGenerationKey(gen: String, bridgeDisabled: Boolean, source: String, rawForHash: String): String {
        val rawHash = rawForHash.hashCode().toUInt().toString(16)
        return "$gen:$bridgeDisabled:$source:$rawHash"
    }

    private fun notifySourceIfChanged(snap: ConfigSnapshot) {
        if (snap.source != lastReportedSource ||
            snap.configs.size != lastReportedCount ||
            snap.bridgeDisabled != lastReportedDisabled
        ) {
            lastReportedSource = snap.source
            lastReportedCount = snap.configs.size
            lastReportedDisabled = snap.bridgeDisabled
            onSourceChanged(snap.source, snap.configs.size, snap.bridgeDisabled)
        }
    }

    companion object {
        const val SOURCE_SETTINGS_GLOBAL = "Settings.Global"
        const val SOURCE_XPOSED_PREFS = "XSharedPreferences"
        const val PRIMARY_CONFIG_PATH = "/data/local/tmp/pico_quest_bridge/enabled_packages.json"
        const val FALLBACK_CONFIG_PATH = "/data/adb/pico_quest_bridge/enabled_packages.json"
        const val PRIMARY_FILE_LOG_PATH = "/data/local/tmp/pico_quest_bridge/file_log_enabled"
        const val FALLBACK_FILE_LOG_PATH = "/data/adb/pico_quest_bridge/file_log_enabled"
        const val PRIMARY_DISABLE_PATH = "/data/local/tmp/pico_quest_bridge/disable"
        const val FALLBACK_DISABLE_PATH = "/data/adb/pico_quest_bridge/disable"

        private val EMPTY_SNAPSHOT = ConfigSnapshot(
            generationKey = "::none:0",
            configs = emptyMap(),
            bridgeDisabled = false,
            fileLogEnabled = false,
            source = "none",
            activePackages = emptySet()
        )
    }
}
