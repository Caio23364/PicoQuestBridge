package com.picoquest.bridge.xposed

import com.picoquest.bridge.data.ConfigContract
import com.picoquest.bridge.data.PackageConfig

data class ConfigSnapshot(
    val generationKey: String,
    val configs: Map<String, PackageConfig>,
    val bridgeDisabled: Boolean,
    val fileLogEnabled: Boolean,
    val source: String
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
    private val onStaleRetained: () -> Unit = {}
) {
    private val lock = Any()
    private var lastSnapshot: ConfigSnapshot? = null
    private var lastProbeMs: Long = Long.MIN_VALUE
    private var staleReportedInStreak: Boolean = false
    private var lastReportedSource: String? = null
    private var lastReportedCount: Int = -1
    private var lastReportedDisabled: Boolean? = null

    fun snapshot(): ConfigSnapshot = synchronized(lock) {
        val now = elapsedRealtimeMs()
        val cached = lastSnapshot
        if (cached != null && lastProbeMs != Long.MIN_VALUE && (now - lastProbeMs) in 0 until probeIntervalMs) {
            return@synchronized cached
        }
        lastProbeMs = now

        val bridgeDisabled = resolveBridgeDisabled()
        val fileLogEnabled = resolveFileLogEnabled()
        val resolvedConfigs = resolveConfigs()

        if (resolvedConfigs == null) {
            if (cached != null) {
                if (!staleReportedInStreak) {
                    staleReportedInStreak = true
                    onStaleRetained()
                }
                val updated = if (cached.bridgeDisabled != bridgeDisabled || cached.fileLogEnabled != fileLogEnabled) {
                    cached.copy(
                        generationKey = buildGenerationKey(bridgeDisabled, cached.source, "stale"),
                        bridgeDisabled = bridgeDisabled,
                        fileLogEnabled = fileLogEnabled
                    ).also {
                        lastSnapshot = it
                        notifySourceIfChanged(it)
                    }
                } else {
                    cached
                }
                return@synchronized updated
            }
            val emptySnap = ConfigSnapshot(
                generationKey = buildGenerationKey(bridgeDisabled, "none", ""),
                configs = emptyMap(),
                bridgeDisabled = bridgeDisabled,
                fileLogEnabled = fileLogEnabled,
                source = "none"
            )
            lastSnapshot = emptySnap
            notifySourceIfChanged(emptySnap)
            return@synchronized emptySnap
        }

        staleReportedInStreak = false
        val (configs, source, rawForHash) = resolvedConfigs
        val snap = ConfigSnapshot(
            generationKey = buildGenerationKey(bridgeDisabled, source, rawForHash),
            configs = configs,
            bridgeDisabled = bridgeDisabled,
            fileLogEnabled = fileLogEnabled,
            source = source
        )
        lastSnapshot = snap
        notifySourceIfChanged(snap)
        return@synchronized snap
    }

    fun invalidate() = synchronized(lock) {
        lastSnapshot = null
        lastProbeMs = Long.MIN_VALUE
        staleReportedInStreak = false
        lastReportedSource = null
        lastReportedCount = -1
        lastReportedDisabled = null
    }

    private fun resolveBridgeDisabled(): Boolean {
        sources.readSettingsDisabled()?.let { return it }
        if (sources.fileExists(PRIMARY_DISABLE_PATH) || sources.fileExists(FALLBACK_DISABLE_PATH)) {
            return true
        }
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

    private fun buildGenerationKey(bridgeDisabled: Boolean, source: String, rawForHash: String): String {
        val gen = sources.readSettingsGeneration()?.trim()?.takeIf { it.isNotEmpty() && it != "null" } ?: ""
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
    }
}
