package com.picoquest.bridge.xposed

import com.picoquest.bridge.data.PackageConfig
import de.robv.android.xposed.XSharedPreferences
import kotlinx.serialization.json.Json
import java.io.File

object XposedConfigReader {
    const val PREFS_NAME = "pqb_xposed_prefs"
    const val KEY_CONFIGS_JSON = "configs_json"
    const val KEY_FILE_LOG_ENABLED = "file_log_enabled"

    // Primary path lives in a world-traversable location for untrusted_app.
    // /data/adb is 0700 (adb_data_file) and cannot be crossed by sandboxed
    // hooks, so it is only a last-resort fallback.
    const val PRIMARY_CONFIG_PATH = "/data/local/tmp/pico_quest_bridge/enabled_packages.json"
    const val FALLBACK_CONFIG_PATH = "/data/adb/pico_quest_bridge/enabled_packages.json"
    const val PRIMARY_FILE_LOG_PATH = "/data/local/tmp/pico_quest_bridge/file_log_enabled"
    const val FALLBACK_FILE_LOG_PATH = "/data/adb/pico_quest_bridge/file_log_enabled"
    const val PRIMARY_DISABLE_PATH = "/data/local/tmp/pico_quest_bridge/disable"
    const val FALLBACK_DISABLE_PATH = "/data/adb/pico_quest_bridge/disable"

    private val json = Json {
        ignoreUnknownKeys = true
        encodeDefaults = true
    }

    fun loadForPackage(packageName: String): PackageConfig? {
        val map = loadAll() ?: return null
        return map[packageName]?.takeIf { it.enabled }
    }

    fun loadAll(): Map<String, PackageConfig>? {
        val raw = readRawJson() ?: return null
        return try {
            json.decodeFromString<Map<String, PackageConfig>>(raw)
        } catch (_: Throwable) {
            null
        }
    }

    fun enabledPackages(): Set<String> =
        loadAll()?.filterValues { it.enabled }?.keys ?: emptySet()

    fun isModuleDisabled(): Boolean =
        File(PRIMARY_DISABLE_PATH).exists() || File(FALLBACK_DISABLE_PATH).exists()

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
            val prefs = XSharedPreferences("com.picoquest.bridge", PREFS_NAME)
            prefs.reload()
            prefs.getBoolean(KEY_FILE_LOG_ENABLED, true)
        } catch (_: Throwable) {
            true
        }
    }

    private fun readRawJson(): String? {
        try {
            val prefs = XSharedPreferences("com.picoquest.bridge", PREFS_NAME)
            prefs.reload()
            val fromPrefs = prefs.getString(KEY_CONFIGS_JSON, null)
            if (!fromPrefs.isNullOrBlank()) return fromPrefs
        } catch (_: Throwable) {
        }
        for (path in listOf(PRIMARY_CONFIG_PATH, FALLBACK_CONFIG_PATH)) {
            try {
                val f = File(path)
                if (f.canRead()) {
                    val content = f.readText()
                    if (content.isNotBlank()) return content
                }
            } catch (_: Throwable) {
            }
        }
        return null
    }
}
