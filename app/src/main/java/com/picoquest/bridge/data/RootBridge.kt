package com.picoquest.bridge.data

import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import com.picoquest.bridge.xposed.XposedConfigReader
import com.picoquest.bridge.xposed.XposedStatus
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import java.io.BufferedReader
import java.io.File
import java.io.InputStreamReader
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.zip.ZipFile

object RootBridge {
    // App-facing state lives in a world-traversable location. /data/adb is 0700
    // (adb_data_file) and cannot be crossed by untrusted_app or Xposed hooks.
    private const val BASE_DIR = "/data/local/tmp/pico_quest_bridge"
    private const val LEGACY_BASE_DIR = "/data/adb/pico_quest_bridge"
    private const val CONFIG_FILE = "$BASE_DIR/enabled_packages.json"
    private const val LEGACY_CONFIG_FILE = "$LEGACY_BASE_DIR/enabled_packages.json"
    private const val LOGS_DIR = "$BASE_DIR/logs"
    private const val LIVE_LOG_FILE = "$LOGS_DIR/pico_quest_bridge_live.txt"
    private const val FILE_LOG_FLAG = "$BASE_DIR/file_log_enabled"
    const val PUBLIC_LOG_FILE = "/sdcard/Download/PicoQuestBridge_log.txt"
    private const val MODULE_DIR = "/data/adb/modules/pico_quest_bridge"

    private val json = Json {
        prettyPrint = true
        ignoreUnknownKeys = true
        encodeDefaults = true
    }

    private fun runSu(command: String): Pair<Int, String> {
        return try {
            val process = ProcessBuilder("su", "-c", command)
                .redirectErrorStream(true)
                .start()
            val output = BufferedReader(InputStreamReader(process.inputStream)).use { it.readText() }
            val code = process.waitFor()
            code to output.trim()
        } catch (e: Exception) {
            -1 to (e.message ?: "su failed")
        }
    }

    @SuppressLint("WorldReadableFiles")
    @Suppress("DEPRECATION")
    private fun getXposedPrefs(context: Context) = try {
        context.getSharedPreferences(XposedConfigReader.PREFS_NAME, Context.MODE_WORLD_READABLE)
    } catch (_: SecurityException) {
        context.getSharedPreferences(XposedConfigReader.PREFS_NAME, Context.MODE_PRIVATE)
    }

    suspend fun getSystemStatus(): SystemStatus = withContext(Dispatchers.IO) {
        val (idCode, idOut) = runSu("id -u")
        val hasRoot = idCode == 0 && idOut == "0"
        val moduleActive = if (hasRoot) {
            val (mCode, _) = runSu("[ -d $MODULE_DIR ] && [ ! -f $MODULE_DIR/disable ]")
            mCode == 0
        } else false
        val (_, picoVer) = runSu("getprop ro.build.display.id")
        SystemStatus(
            hasRoot = hasRoot,
            zygiskModuleActive = moduleActive,
            xposedModuleActive = XposedStatus.isModuleActive(),
            picoOsVersion = picoVer.ifEmpty { android.os.Build.DISPLAY }
        )
    }

    suspend fun isFileLogEnabled(): Boolean = withContext(Dispatchers.IO) {
        val (code, content) = runSu("cat $FILE_LOG_FLAG 2>/dev/null")
        if (code != 0 || content.isBlank()) return@withContext true
        content.trim() != "0"
    }

    suspend fun setFileLogEnabled(context: Context, enabled: Boolean): Boolean = withContext(Dispatchers.IO) {
        getXposedPrefs(context).edit().putBoolean(XposedConfigReader.KEY_FILE_LOG_ENABLED, enabled).apply()
        val value = if (enabled) "1" else "0"
        val (code, _) = runSu(
            "mkdir -p $BASE_DIR $LOGS_DIR && chmod 0777 $BASE_DIR $LOGS_DIR && " +
                "printf '%s\\n' '$value' > $FILE_LOG_FLAG && chmod 0666 $FILE_LOG_FLAG && " +
                "chcon -R u:object_r:system_file:s0 $BASE_DIR 2>/dev/null || true"
        )
        code == 0
    }

    suspend fun appendLocalLog(context: Context, level: String, message: String) = withContext(Dispatchers.IO) {
        if (!isFileLogEnabled()) return@withContext
        val ts = SimpleDateFormat("HH:mm:ss.SSS", Locale.US).format(Date())
        val line = "$ts [$level] [Manager] $message\n"
        try {
            val fallback = File(context.getExternalFilesDir(null) ?: context.filesDir, "PicoQuestBridge_log.txt")
            fallback.appendText(line)
        } catch (_: Exception) {
        }
        val escaped = line.replace("'", "'\\''")
        runSu(
            "mkdir -p $LOGS_DIR /sdcard/Download && chmod 0777 $BASE_DIR $LOGS_DIR 2>/dev/null; " +
                "printf '%s' '$escaped' >> $LIVE_LOG_FILE && printf '%s' '$escaped' >> $PUBLIC_LOG_FILE"
        )
    }

    suspend fun loadConfigs(): Map<String, PackageConfig> = withContext(Dispatchers.IO) {
        var (code, content) = runSu("cat $CONFIG_FILE 2>/dev/null")
        if (code != 0 || content.isBlank()) {
            val (legacyCode, legacyContent) = runSu("cat $LEGACY_CONFIG_FILE 2>/dev/null")
            if (legacyCode == 0 && legacyContent.isNotBlank()) {
                code = legacyCode
                content = legacyContent
            }
        }
        if (code != 0 || content.isBlank()) return@withContext emptyMap()
        return@withContext try {
            json.decodeFromString<Map<String, PackageConfig>>(content)
        } catch (_: Exception) {
            emptyMap()
        }
    }

    suspend fun syncLibDir(context: Context) = withContext(Dispatchers.IO) {
        val libDir = context.applicationInfo.nativeLibraryDir ?: return@withContext
        val escaped = libDir.replace("'", "'\\''")
        runSu(
            "mkdir -p $BASE_DIR && chmod 0777 $BASE_DIR && " +
                "printf '%s' '$escaped' > $BASE_DIR/lib_dir.txt && chmod 0644 $BASE_DIR/lib_dir.txt"
        )
    }

    // Resolve the Activity to launch: LAUNCHER first, then the Quest/OpenXR VR
    // categories, then a declared-activity fallback (UnityPlayerActivity or the
    // first exported activity). Without this the Intent often targets nothing.
    private fun resolveLauncherComponent(pm: PackageManager, packageName: String): String? {
        pm.getLaunchIntentForPackage(packageName)?.component?.let {
            return it.flattenToShortString()
        }

        for (category in listOf(
            "com.oculus.intent.category.VR",
            "org.khronos.openxr.intent.category.IMMERSIVE_HMD",
            "android.intent.category.LAUNCHER",
            "android.intent.category.DEFAULT"
        )) {
            val queryIntent = android.content.Intent(android.content.Intent.ACTION_MAIN).apply {
                setPackage(packageName)
                addCategory(category)
            }
            val resolved = pm.queryIntentActivities(queryIntent, 0).firstOrNull()
            if (resolved?.activityInfo != null) {
                val ai = resolved.activityInfo
                return "${ai.packageName}/${ai.name}"
            }
        }

        try {
            val pi = pm.getPackageInfo(packageName, PackageManager.GET_ACTIVITIES)
            val activities = pi.activities
            if (!activities.isNullOrEmpty()) {
                val preferred = activities.firstOrNull {
                    it.name.contains("UnityPlayerActivity", ignoreCase = true)
                } ?: activities.firstOrNull {
                    it.name.contains("Unity", ignoreCase = true) ||
                        it.name.contains("GameActivity", ignoreCase = true) ||
                        it.name.contains("MainActivity", ignoreCase = true)
                } ?: activities.firstOrNull { it.exported } ?: activities.firstOrNull()
                if (preferred != null) {
                    return "${preferred.packageName}/${preferred.name}"
                }
            }
        } catch (_: Exception) {
        }
        return null
    }

    suspend fun launchQuestApp(context: Context, packageName: String): String = withContext(Dispatchers.IO) {
        val pm = context.packageManager
        val componentName = resolveLauncherComponent(pm, packageName)

        if (componentName == null) {
            appendLocalLog(context, "ERROR", "Nenhuma Activity encontrada para $packageName")
            return@withContext "Activity não encontrada"
        }

        val abiInfo = try {
            val appInfo = pm.getApplicationInfo(packageName, 0)
            val libs = mutableListOf<String>()
            ZipFile(appInfo.sourceDir).use { zip ->
                val entries = zip.entries()
                while (entries.hasMoreElements()) {
                    val name = entries.nextElement().name
                    if (name.startsWith("lib/") && name.endsWith(".so")) libs.add(name)
                }
            }
            val abis = libs.map { it.split("/").getOrNull(1) ?: "" }.distinct().joinToString(",")
            val keyLibs = libs.map { it.substringAfterLast('/') }.filter {
                it.contains("openxr", true) || it.contains("ovr", true) || it.contains("vrapi", true) || it.contains("oculus", true) || it.contains("unity", true)
            }.distinct().joinToString(",")
            "ABI=[$abis] libs=[$keyLibs]"
        } catch (_: Exception) {
            "ABI=unknown"
        }
        appendLocalLog(context, "INFO", "Launch $packageName ($abiInfo)")

        val (code, out) = runSu("am force-stop '$packageName' && sleep 0.2 && am start -W -n '$componentName'")
        appendLocalLog(context, if (code == 0) "INFO" else "ERROR", "am start $componentName -> rc=$code $out")
        dumpLogcatToFile(packageName)
        if (code == 0) "Iniciado: $componentName" else "Erro ($code): $out"
    }

    private fun dumpLogcatToFile(focusPkg: String? = null) {
        val grepPattern = if (!focusPkg.isNullOrBlank()) {
            "PicoQuestBridge|overport|openxr|ovrplatform|vrapi|OculusUnity|AndroidRuntime|FATAL|SIGSEGV|dlopen|linker|$focusPkg"
        } else {
            "PicoQuestBridge|overport|openxr|ovrplatform|vrapi|OculusUnity|AndroidRuntime|FATAL|SIGSEGV|dlopen"
        }
        runSu(
            "mkdir -p /sdcard/Download && logcat -d 2>/dev/null | grep -iE '$grepPattern' | tail -n 300 > /sdcard/Download/PicoQuestBridge_logcat.txt 2>/dev/null || true"
        )
    }

    suspend fun saveConfigs(context: Context, configs: Map<String, PackageConfig>): Boolean = withContext(Dispatchers.IO) {
        val enabledOnly = configs.filterValues { it.enabled }
        val serialized = json.encodeToString(enabledOnly)

        getXposedPrefs(context).edit()
            .putString(XposedConfigReader.KEY_CONFIGS_JSON, serialized)
            .commit()

        val libDir = (context.applicationInfo.nativeLibraryDir ?: "").replace("'", "'\\''")
        val escaped = serialized.replace("'", "'\\''")

        val overportCmds = StringBuilder()
        for ((pkg, _) in enabledOnly) {
            val ovrJson = """{"version":1,"disable_controller_offset":0,"force_passthrough":0,"disable_space_warp":1,"verbose_logging":1}"""
            val targetDir = "/sdcard/Android/data/$pkg/files"
            overportCmds.append("mkdir -p '$targetDir' && printf '%s' '$ovrJson' > '$targetDir/overport.config' && chmod 0666 '$targetDir/overport.config'; ")
        }

        val cmd = """
            mkdir -p $BASE_DIR $LOGS_DIR $LEGACY_BASE_DIR &&
            chmod 0777 $BASE_DIR $LOGS_DIR 2>/dev/null;
            printf '%s' '$escaped' > $CONFIG_FILE &&
            printf '%s' '$escaped' > $LEGACY_CONFIG_FILE &&
            printf '%s' '$libDir' > $BASE_DIR/lib_dir.txt &&
            chmod 0666 $CONFIG_FILE &&
            chmod 0644 $LEGACY_CONFIG_FILE $BASE_DIR/lib_dir.txt &&
            chcon -R u:object_r:system_file:s0 $BASE_DIR 2>/dev/null;
            chmod 0644 /data/data/com.picoquest.bridge/shared_prefs/${XposedConfigReader.PREFS_NAME}.xml 2>/dev/null || true;
            $overportCmds
        """.trimIndent()
        val (code, _) = runSu(cmd)
        code == 0
    }

    suspend fun loadInstalledApps(context: Context, configs: Map<String, PackageConfig>): List<AppEntry> =
        withContext(Dispatchers.IO) {
            val pm = context.packageManager
            val packages = pm.getInstalledPackages(PackageManager.GET_META_DATA)
            packages.mapNotNull { pkgInfo ->
                val appInfo = pkgInfo.applicationInfo ?: return@mapNotNull null
                val pkgName = pkgInfo.packageName
                if (pkgName == context.packageName) return@mapNotNull null

                val detected = mutableListOf<String>()
                val meta = appInfo.metaData
                if (meta != null) {
                    if (meta.containsKey("com.oculus.supportedDevices") ||
                        meta.containsKey("com.oculus.ossplash") ||
                        meta.containsKey("com.oculus.vr.focusaware")
                    ) {
                        detected.add("com.oculus.metadata")
                    }
                }

                try {
                    val apkPath = appInfo.sourceDir
                    if (apkPath != null) {
                        ZipFile(apkPath).use { zip ->
                            val entries = zip.entries()
                            while (entries.hasMoreElements()) {
                                val name = entries.nextElement().name
                                if (name.endsWith("libovrplatformloader.so")) detected.add("libovrplatformloader.so")
                                else if (name.endsWith("libvrapi.so")) detected.add("libvrapi.so")
                                else if (name.endsWith("libopenxr_loader.so")) detected.add("libopenxr_loader.so")
                            }
                        }
                    }
                } catch (_: Exception) {
                }

                val uniqueLibs = detected.distinct()
                val isQuest = uniqueLibs.isNotEmpty()
                val label = appInfo.loadLabel(pm).toString()
                AppEntry(
                    packageName = pkgName,
                    appName = label,
                    versionName = pkgInfo.versionName ?: "1.0",
                    isQuestApp = isQuest,
                    detectedLibs = uniqueLibs,
                    config = configs[pkgName] ?: PackageConfig()
                )
            }.sortedWith(compareByDescending<AppEntry> { it.isQuestApp }.thenBy { it.appName.lowercase() })
        }

    suspend fun readLogs(): List<LogEntry> = withContext(Dispatchers.IO) {
        val (_, fileOut) = runSu("tail -n 200 $LIVE_LOG_FILE 2>/dev/null")
        val (_, logcatOut) = runSu(
            "logcat -d -s PicoQuestBridge:V overport:V overportOXR:V overportOPL:V AndroidRuntime:E DEBUG:F linker:E 2>/dev/null | tail -n 200"
        )

        if (isFileLogEnabled()) {
            dumpLogcatToFile()
        }

        val lines = LinkedHashSet<String>()
        if (fileOut.isNotBlank()) {
            fileOut.lines().forEach { if (it.isNotBlank()) lines.add(it) }
        }
        if (logcatOut.isNotBlank()) {
            logcatOut.lines().forEach { line ->
                if (line.isNotBlank() && !line.startsWith("---------")) {
                    val cleaned = line.trim()
                    if (cleaned.isNotBlank()) lines.add(cleaned)
                }
            }
        }

        lines.map { line ->
            val level = when {
                line.contains("[MISSING_SYMBOL]") -> LogLevel.MISSING_SYMBOL
                line.contains("[HOOK]") || line.contains("overportOXR") || line.contains("overportOPL") -> LogLevel.HOOK
                line.contains("[ERROR]") || line.contains("AndroidRuntime") || line.contains("FATAL") || line.contains("SIGSEGV") -> LogLevel.ERROR
                else -> LogLevel.INFO
            }
            val tag = when {
                line.contains("[Xposed]") -> "Xposed"
                line.contains("overport") -> "OVRPort"
                line.contains("[Zygisk]") || line.contains("[NativeHooks]") -> "Zygisk"
                else -> "System"
            }
            LogEntry(
                timestamp = line.substringBefore(' ', ""),
                level = level,
                tag = tag,
                message = line.substringAfter(' ', line),
                raw = line
            )
        }.reversed()
    }

    suspend fun clearLogs(context: Context): Boolean = withContext(Dispatchers.IO) {
        try {
            File(context.getExternalFilesDir(null) ?: context.filesDir, "PicoQuestBridge_log.txt").writeText("")
        } catch (_: Exception) {
        }
        val (code, _) = runSu("rm -f $LIVE_LOG_FILE $PUBLIC_LOG_FILE $LOGS_DIR/*.log && logcat -c 2>/dev/null || true")
        code == 0
    }
}
