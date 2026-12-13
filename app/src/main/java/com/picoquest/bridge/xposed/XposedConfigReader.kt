package com.picoquest.bridge.xposed

import android.content.Context
import android.os.SystemClock
import android.provider.Settings
import android.util.Log
import com.picoquest.bridge.data.ConfigContract
import com.picoquest.bridge.data.PackageConfig
import de.robv.android.xposed.XSharedPreferences
import de.robv.android.xposed.XposedHelpers
import java.io.File
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors

object XposedConfigReader {
    private const val TAG = "PicoQuestBridge"
    const val MODULE_PACKAGE = ConfigContract.MODULE_PACKAGE
    const val PREFS_NAME = "pqb_prefs"
    const val KEY_CONFIGS_JSON = "configs_json"
    const val KEY_ENABLED_PACKAGES = "enabled_packages"
    const val KEY_FILE_LOG_ENABLED = "file_log_enabled"
    const val KEY_BRIDGE_DISABLED = "bridge_disabled"

    const val PRIMARY_CONFIG_PATH = ConfigSnapshotResolver.PRIMARY_CONFIG_PATH
    const val FALLBACK_CONFIG_PATH = ConfigSnapshotResolver.FALLBACK_CONFIG_PATH
    const val PRIMARY_FILE_LOG_PATH = ConfigSnapshotResolver.PRIMARY_FILE_LOG_PATH
    const val FALLBACK_FILE_LOG_PATH = ConfigSnapshotResolver.FALLBACK_FILE_LOG_PATH
    const val PRIMARY_DISABLE_PATH = ConfigSnapshotResolver.PRIMARY_DISABLE_PATH
    const val FALLBACK_DISABLE_PATH = ConfigSnapshotResolver.FALLBACK_DISABLE_PATH

    @Volatile var processTag: String = "unknown"
    @Volatile private var cachedPrefs: XSharedPreferences? = null
    @Volatile private var cachedSystemContext: Context? = null
    private val loggedSources = ConcurrentHashMap.newKeySet<String>()
    private val refreshExecutor: ExecutorService by lazy {
        Executors.newSingleThreadExecutor { runnable ->
            Thread(runnable, "pqb-xposed-config").apply {
                isDaemon = true
            }
        }
    }

    private fun systemContext(): Context? {
        cachedSystemContext?.let { return it }
        return try {
            val activityThreadClass = Class.forName("android.app.ActivityThread")
            val currentThread = XposedHelpers.callStaticMethod(activityThreadClass, "currentActivityThread")
            val sysCtx = if (currentThread != null) {
                XposedHelpers.callMethod(currentThread, "getSystemContext") as? Context
            } else {
                null
            }
            val resolved = sysCtx ?: (XposedHelpers.callStaticMethod(activityThreadClass, "currentApplication") as? Context)
            if (resolved != null) {
                cachedSystemContext = resolved
            }
            resolved
        } catch (_: Throwable) {
            null
        }
    }

    private fun readSettingString(key: String): String? {
        return try {
            val ctx = systemContext() ?: return null
            Settings.Global.getString(ctx.contentResolver, key)
        } catch (_: Throwable) {
            null
        }
    }

    private fun getPrefs(): XSharedPreferences? {
        val existing = cachedPrefs
        if (existing != null) {
            try {
                if (existing.hasFileChanged()) {
                    existing.reload()
                }
            } catch (_: Throwable) {
            }
            return existing
        }
        return try {
            val created = XSharedPreferences(MODULE_PACKAGE, PREFS_NAME)
            try {
                created.makeWorldReadable()
            } catch (_: Throwable) {
            }
            created.reload()
            cachedPrefs = created
            created
        } catch (_: Throwable) {
            null
        }
    }

    private fun safeExists(path: String): Boolean = try {
        File(path).exists()
    } catch (_: Throwable) {
        false
    }

    private fun safeReadText(path: String): String? = try {
        val f = File(path)
        if (f.canRead()) f.readText() else null
    } catch (_: Throwable) {
        null
    }

    private val resolver = ConfigSnapshotResolver(
        sources = object : ConfigSources {
            override fun readSettingsGeneration(): String? =
                readSettingString(ConfigContract.SETTING_GENERATION)

            override fun readSettingsConfig(): String? =
                readSettingString(ConfigContract.SETTING_CONFIG)

            override fun readSettingsDisabled(): Boolean? {
                val raw = readSettingString(ConfigContract.SETTING_DISABLED)?.trim() ?: return null
                return when (raw) {
                    "1", "true" -> true
                    "0", "false" -> false
                    else -> null
                }
            }

            override fun readSettingsFileLog(): Boolean? {
                val raw = readSettingString(ConfigContract.SETTING_FILE_LOG)?.trim() ?: return null
                return when (raw) {
                    "0", "false" -> false
                    "1", "true" -> true
                    else -> null
                }
            }

            override fun readXposedPrefsConfig(): String? = try {
                getPrefs()?.getString(KEY_CONFIGS_JSON, null)
            } catch (_: Throwable) {
                null
            }

            override fun readXposedPrefsEnabledSet(): Set<String>? = try {
                getPrefs()?.getStringSet(KEY_ENABLED_PACKAGES, null)
            } catch (_: Throwable) {
                null
            }

            override fun readXposedPrefsDisabled(): Boolean? = try {
                val prefs = getPrefs()
                if (prefs != null && prefs.contains(KEY_BRIDGE_DISABLED)) {
                    prefs.getBoolean(KEY_BRIDGE_DISABLED, false)
                } else {
                    null
                }
            } catch (_: Throwable) {
                null
            }

            override fun readXposedPrefsFileLog(): Boolean? = try {
                val prefs = getPrefs()
                if (prefs != null && prefs.contains(KEY_FILE_LOG_ENABLED)) {
                    prefs.getBoolean(KEY_FILE_LOG_ENABLED, true)
                } else {
                    null
                }
            } catch (_: Throwable) {
                null
            }

            override fun readFileConfig(path: String): String? = safeReadText(path)

            override fun fileExists(path: String): Boolean = safeExists(path)

            override fun readFileText(path: String): String? = safeReadText(path)
        },
        elapsedRealtimeMs = { SystemClock.elapsedRealtime() },
        probeIntervalMs = 400L,
        onSourceChanged = { source, count, disabled ->
            val key = "$processTag/$source/$count/$disabled"
            if (loggedSources.add(key)) {
                if (source == "none") {
                    Log.w(TAG, "[Xposed][Config] proc=$processTag no config source readable")
                } else {
                    Log.i(TAG, "[Xposed][Config] proc=$processTag source=$source enabled=$count disabled=$disabled")
                }
            }
        },
        onStaleRetained = {
            Log.w(TAG, "[Xposed][Config] proc=$processTag all sources failed; retaining stale snapshot")
        },
        refreshExecutor = { runnable -> refreshExecutor.execute(runnable) }
    )

    fun prefetchAsync() = resolver.prefetchAsync()

    fun snapshot(): ConfigSnapshot = resolver.snapshot()

    fun loadForPackage(packageName: String): PackageConfig? {
        if (packageName == MODULE_PACKAGE) return null
        val snap = resolver.snapshotBlockingIfCold()
        if (snap.bridgeDisabled) return null
        return snap.configs[packageName]?.takeIf { it.enabled }
    }

    fun loadAll(): Map<String, PackageConfig>? {
        val snap = resolver.snapshot()
        if (snap.source == "none") return null
        return snap.configs
    }

    fun enabledPackages(): Set<String> = resolver.snapshot().activePackages

    fun isModuleDisabled(): Boolean = resolver.snapshotBlockingIfCold().bridgeDisabled

    fun isFileLogEnabled(): Boolean = resolver.snapshot().fileLogEnabled

    fun isPackageActive(packageName: String): Boolean {
        if (packageName == MODULE_PACKAGE) return false
        return packageName in resolver.snapshot().activePackages
    }

    fun currentGenerationKey(): String = resolver.snapshot().generationKey
}
