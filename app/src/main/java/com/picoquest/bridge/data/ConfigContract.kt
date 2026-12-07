package com.picoquest.bridge.data

import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json

object ConfigContract {
    const val SETTING_CONFIG = "pico_quest_bridge_config"
    const val SETTING_GENERATION = "pico_quest_bridge_generation"
    const val SETTING_DISABLED = "pico_quest_bridge_disabled"
    const val SETTING_FILE_LOG = "pico_quest_bridge_file_log"

    const val MAX_CONFIG_BYTES = 256 * 1024
    const val MAX_PACKAGES = 500
    const val MODULE_PACKAGE = "com.picoquest.bridge"

    private val packageNamePattern = Regex("^[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z0-9_]+)*$")

    private val compactJson = Json {
        prettyPrint = false
        ignoreUnknownKeys = true
        encodeDefaults = true
    }

    private val prettyJson = Json {
        prettyPrint = true
        ignoreUnknownKeys = true
        encodeDefaults = true
    }

    fun isValidPackageName(name: String): Boolean =
        name.length in 3..255 && packageNamePattern.matches(name)

    fun sanitizeAll(configs: Map<String, PackageConfig>): Map<String, PackageConfig> {
        val result = LinkedHashMap<String, PackageConfig>()
        // Prioritize enabled entries first so disabled entries can never evict active games at MAX_PACKAGES.
        for ((pkg, cfg) in configs) {
            if (!cfg.enabled) continue
            if (pkg == MODULE_PACKAGE || !isValidPackageName(pkg)) continue
            result[pkg] = cfg
            if (result.size >= MAX_PACKAGES) return result
        }
        for ((pkg, cfg) in configs) {
            if (cfg.enabled) continue
            if (pkg == MODULE_PACKAGE || !isValidPackageName(pkg)) continue
            result[pkg] = cfg
            if (result.size >= MAX_PACKAGES) break
        }
        return result
    }

    fun sanitizeEnabled(configs: Map<String, PackageConfig>): Map<String, PackageConfig> {
        val result = LinkedHashMap<String, PackageConfig>()
        for ((pkg, cfg) in configs) {
            if (!cfg.enabled) continue
            if (pkg == MODULE_PACKAGE) continue
            if (!isValidPackageName(pkg)) continue
            result[pkg] = cfg
            if (result.size >= MAX_PACKAGES) break
        }
        return result
    }

    fun encodeCompact(configs: Map<String, PackageConfig>): String =
        compactJson.encodeToString(configs)

    fun encodePretty(configs: Map<String, PackageConfig>): String =
        prettyJson.encodeToString(configs)

    fun decodeValidated(raw: String?): Map<String, PackageConfig>? {
        if (raw.isNullOrBlank()) return null
        if (raw.toByteArray(Charsets.UTF_8).size > MAX_CONFIG_BYTES) return null
        val parsed = try {
            compactJson.decodeFromString<Map<String, PackageConfig>>(raw)
        } catch (_: Throwable) {
            return null
        }
        if (parsed.size > MAX_PACKAGES) return null
        val filtered = LinkedHashMap<String, PackageConfig>(parsed.size)
        for ((pkg, cfg) in parsed) {
            if (pkg == MODULE_PACKAGE) continue
            if (!isValidPackageName(pkg)) continue
            filtered[pkg] = cfg
        }
        return filtered
    }

    fun parseVirtualDisplayPackage(name: String?): String? {
        if (name.isNullOrBlank()) return null
        if (!name.startsWith("NS_APP[") || !name.endsWith("]")) return null
        val pkg = name.substring("NS_APP[".length, name.length - 1)
        if (pkg.isEmpty() || !isValidPackageName(pkg)) return null
        return pkg
    }
}
