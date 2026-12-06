package com.picoquest.bridge.xposed

import android.util.Log
import com.picoquest.bridge.data.PackageConfig
import de.robv.android.xposed.XSharedPreferences
import kotlinx.serialization.json.Json
import java.io.File
import java.util.concurrent.ConcurrentHashMap

object XposedConfigReader {
    private const val TAG = "PicoQuestBridge"
    const val MODULE_PACKAGE = "com.picoquest.bridge"
    const val PREFS_NAME = "pqb_prefs"
    const val KEY_CONFIGS_JSON = "configs_json"
    const val KEY_ENABLED_PACKAGES = "enabled_packages"
    const val KEY_FILE_LOG_ENABLED = "file_log_enabled"
    const val KEY_BRIDGE_DISABLED = "bridge_disabled"

    const val PRIMARY_CONFIG_PATH = "/data/local/tmp/pico_quest_bridge/enabled_packages.json"
    const val FALLBACK_CONFIG_PATH = "/data/adb/pico_quest_bridge/enabled_packages.json"
    const val PRIMARY_FILE_LOG_PATH = "/data/local/tmp/pico_quest_bridge/file_log_enabled"
    const val FALLBACK_FILE_LOG_PATH = "/data/adb/pico_quest_bridge/file_log_enabled"
    const val PRIMARY_DISABLE_PATH = "/data/local/tmp/pico_quest_bridge/disable"
    const val FALLBACK_DISABLE_PATH = "/data/adb/pico_quest_bridge/disable"

    @Volatile var processTag: String = "unknown"
    @Volatile private var cachedPrefs: XSharedPreferences? = null
    private val loggedSources = ConcurrentHashMap.newKeySet<String>()

    private val json = Json {
        ignoreUnknownKeys = true
        encodeDefaults = true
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

    fun loadForPackage(packageName: String): PackageConfig? {
        val map = loadAll() ?: return null
        return map[packageName]?.takeIf { it.enabled }
    }

    fun loadAll(): Map<String, PackageConfig>? = readConfigMap()

    fun enabledPackages(): Set<String> =
        loadAll()?.filterValues { it.enabled }?.keys ?: emptySet()

    fun isModuleDisabled(): Boolean {
        if (safeExists(PRIMARY_DISABLE_PATH) || safeExists(FALLBACK_DISABLE_PATH)) return true
        return try {
            getPrefs()?.getBoolean(KEY_BRIDGE_DISABLED, false) ?: false
        } catch (_: Throwable) {
            false
        }
    }

    fun isFileLogEnabled(): Boolean {
        for (path in listOf(PRIMARY_FILE_LOG_PATH, FALLBACK_FILE_LOG_PATH)) {
            try {
                val f = File(path)
                if (f.canRead()) {
                    val content = f.readText().trim()
                    if (content.isNotEmpty()) return content != "0"
                }
            } catch (_: Throwable) {
            }
        }
        return try {
            getPrefs()?.getBoolean(KEY_FILE_LOG_ENABLED, true) ?: true
        } catch (_: Throwable) {
            true
        }
    }

    private fun safeExists(path: String): Boolean = try {
        File(path).exists()
    } catch (_: Throwable) {
        false
    }

    private fun decode(raw: String): Map<String, PackageConfig>? = try {
        json.decodeFromString<Map<String, PackageConfig>>(raw)
    } catch (_: Throwable) {
        null
    }

    private fun reportSource(source: String, count: Int) {
        if (loggedSources.add("$processTag/$source")) {
            Log.i(TAG, "[Xposed][Config] proc=$processTag source=$source enabled=$count")
        }
    }

    private fun readConfigMap(): Map<String, PackageConfig>? {
        try {
            val prefs = getPrefs()
            if (prefs != null) {
                val fromJson = prefs.getString(KEY_CONFIGS_JSON, null)
                if (!fromJson.isNullOrBlank()) {
                    val map = decode(fromJson)
                    if (map != null) {
                        reportSource("XSharedPreferences(pqb_prefs)", map.size)
                        return map
                    }
                }
                val set = prefs.getStringSet(KEY_ENABLED_PACKAGES, null)
                if (!set.isNullOrEmpty()) {
                    val map = set.associateWith { PackageConfig(enabled = true) }
                    reportSource("XSharedPreferences(pqb_prefs:set)", map.size)
                    return map
                }
            }
        } catch (_: Throwable) {
        }
        for (path in listOf(PRIMARY_CONFIG_PATH, FALLBACK_CONFIG_PATH)) {
            try {
                val f = File(path)
                if (f.canRead()) {
                    val content = f.readText()
                    if (content.isNotBlank()) {
                        val map = decode(content)
                        if (map != null) {
                            reportSource(path, map.size)
                            return map
                        }
                    }
                }
            } catch (_: Throwable) {
            }
        }
        if (loggedSources.add("$processTag/none")) {
            Log.w(TAG, "[Xposed][Config] proc=$processTag no config source readable")
        }
        return null
    }
}
