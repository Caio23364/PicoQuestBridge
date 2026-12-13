package com.picoquest.bridge.data

import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.ApplicationInfo
import android.content.pm.PackageManager
import android.provider.Settings
import com.picoquest.bridge.xposed.XposedConfigReader
import com.picoquest.bridge.xposed.XposedStatus
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.BufferedReader
import java.io.File
import java.io.InputStreamReader
import java.io.RandomAccessFile
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.TimeUnit
import java.util.zip.ZipFile

object RootBridge {
    private const val BASE_DIR = "/data/local/tmp/pico_quest_bridge"
    private const val LEGACY_BASE_DIR = "/data/adb/pico_quest_bridge"
    private const val CONFIG_FILE = "$BASE_DIR/enabled_packages.json"
    private const val ALL_CONFIG_FILE = "$BASE_DIR/all_packages.json"
    private const val LEGACY_CONFIG_FILE = "$LEGACY_BASE_DIR/enabled_packages.json"
    private const val LOCAL_ALL_CONFIG_NAME = "all_packages.json"
    private const val LOGS_DIR = "$BASE_DIR/logs"
    private const val LIVE_LOG_FILE = "$LOGS_DIR/pico_quest_bridge_live.txt"
    private const val FILE_LOG_FLAG = "$BASE_DIR/file_log_enabled"
    private const val DISABLE_FLAG = "$BASE_DIR/disable"
    private const val LEGACY_DISABLE_FLAG = "$LEGACY_BASE_DIR/disable"
    private const val LIB_DIR_FILE = "$BASE_DIR/lib_dir.txt"
    const val PUBLIC_LOG_FILE = "/sdcard/Download/PicoQuestBridge_log.txt"
    private const val MODULE_DIR = "/data/adb/modules/pico_quest_bridge"
    private const val HEARTBEAT_FILE = "$BASE_DIR/zygisk_loaded"

    private val QUEST_PROBE_ABIS = arrayOf("arm64-v8a", "armeabi-v7a")
    private val QUEST_PROBE_LIBS = arrayOf(
        "libovrplatformloader.so",
        "libovrplatformloader_meta.so",
        "libovrplatformloader_meta_q1.so",
        "libOVRPlugin.so",
        "libvrapi.so",
        "libopenxr_loader.so"
    )
    private val LAUNCH_DIAG_LIBS = arrayOf(
        "libUnityOpenXR.so",
        "libopenxr_loader.so",
        "libovrplatformloader.so",
        "libOVRPlugin.so",
        "libOculusXRPlugin.so",
        "libvrapi.so",
        "libunity.so",
        "libil2cpp.so",
        "libUE4.so",
        "libUnreal.so",
        "libovraudio64.so",
        "libAudioPluginOculusSpatializer.so"
    )
    private val TIMESTAMP_PREFIX = Regex("^(\\d{2}:\\d{2}:\\d{2}\\.\\d{3}|\\d{2}-\\d{2}\\s+\\d{2}:\\d{2}:\\d{2}\\.\\d{3})\\s+.*")

    private val writeMutex = Mutex()
    private val logMutex = Mutex()
    private const val MAX_LOCAL_LOG_BYTES = 512L * 1024L

    private fun isValidPackageName(name: String): Boolean = ConfigContract.isValidPackageName(name)

    private fun sh(value: String): String = "'" + value.replace("'", "'\\''") + "'"

    private fun safeReadDirect(path: String): String? = try {
        val f = File(path)
        if (f.isFile && f.canRead()) f.readText() else null
    } catch (_: Throwable) {
        null
    }

    private fun safeWriteDirectAtomic(dir: File, name: String, content: String) {
        try {
            if (!dir.exists()) dir.mkdirs()
            val tmp = File(dir, "$name.tmp")
            val dst = File(dir, name)
            tmp.writeText(content)
            if (!tmp.renameTo(dst)) {
                dst.writeText(content)
                tmp.delete()
            }
        } catch (_: Throwable) {
        }
    }

    private fun readTailDirect(path: String, maxLines: Int, maxBytes: Long = 65536L): String? {
        return try {
            val f = File(path)
            if (!f.isFile || !f.canRead()) return null
            val chunk = RandomAccessFile(f, "r").use { raf ->
                val len = raf.length()
                if (len <= 0L) return ""
                val start = (len - maxBytes).coerceAtLeast(0L)
                raf.seek(start)
                val buf = ByteArray((len - start).toInt())
                raf.readFully(buf)
                val text = String(buf, Charsets.UTF_8)
                if (start > 0L) {
                    val firstNewline = text.indexOf('\n')
                    if (firstNewline >= 0 && firstNewline + 1 < text.length) {
                        text.substring(firstNewline + 1)
                    } else {
                        text
                    }
                } else {
                    text
                }
            }
            val lines = chunk.lines()
            if (lines.size <= maxLines) {
                lines.joinToString("\n")
            } else {
                lines.subList(lines.size - maxLines, lines.size).joinToString("\n")
            }
        } catch (_: Throwable) {
            null
        }
    }

    private fun runSu(command: String, timeoutSeconds: Long = 15L): Pair<Int, String> {
        var process: Process? = null
        return try {
            process = ProcessBuilder("su", "-c", command)
                .redirectErrorStream(true)
                .start()
            val outputBuilder = StringBuilder()
            val readerThread = Thread {
                try {
                    BufferedReader(InputStreamReader(process.inputStream)).use { reader ->
                        val buf = CharArray(4096)
                        var n: Int
                        while (reader.read(buf).also { n = it } != -1) {
                            outputBuilder.append(buf, 0, n)
                        }
                    }
                } catch (_: Exception) {
                }
            }.apply {
                isDaemon = true
                start()
            }
            val finished = process.waitFor(timeoutSeconds, TimeUnit.SECONDS)
            if (!finished) {
                process.destroyForcibly()
                readerThread.join(500)
                return -1 to "su timed out after ${timeoutSeconds}s"
            }
            readerThread.join(1000)
            process.exitValue() to outputBuilder.toString().trim()
        } catch (e: Exception) {
            -1 to (e.message ?: "su failed")
        } finally {
            try {
                if (process != null && process.isAlive) {
                    process.destroyForcibly()
                }
            } catch (_: Throwable) {
            }
        }
    }

    private fun runSuSilent(command: String, timeoutSeconds: Long = 15L): Boolean {
        var process: Process? = null
        return try {
            val builder = ProcessBuilder("su", "-c", command)
            val devNull = File("/dev/null")
            if (devNull.exists()) {
                builder.redirectOutput(devNull)
                builder.redirectError(devNull)
            } else {
                builder.redirectErrorStream(true)
            }
            process = builder.start()
            val drainThread = if (!devNull.exists()) {
                Thread {
                    try {
                        process.inputStream.use { input ->
                            val buf = ByteArray(4096)
                            while (input.read(buf) != -1) {
                                // discard
                            }
                        }
                    } catch (_: Exception) {
                    }
                }.apply {
                    isDaemon = true
                    start()
                }
            } else {
                null
            }
            val finished = process.waitFor(timeoutSeconds, TimeUnit.SECONDS)
            if (!finished) {
                process.destroyForcibly()
                drainThread?.join(500)
                return false
            }
            drainThread?.join(1000)
            process.exitValue() == 0
        } catch (_: Exception) {
            false
        } finally {
            try {
                if (process != null && process.isAlive) {
                    process.destroyForcibly()
                }
            } catch (_: Throwable) {
            }
        }
    }

    private fun runSuScriptViaStdin(script: String, timeoutSeconds: Long = 15L): Boolean {
        var process: Process? = null
        return try {
            val builder = ProcessBuilder("su")
            val devNull = File("/dev/null")
            if (devNull.exists()) {
                builder.redirectOutput(devNull)
                builder.redirectError(devNull)
            } else {
                builder.redirectErrorStream(true)
            }
            process = builder.start()
            val drainThread = if (!devNull.exists()) {
                Thread {
                    try {
                        process.inputStream.use { input ->
                            val buf = ByteArray(4096)
                            while (input.read(buf) != -1) {
                                // discard
                            }
                        }
                    } catch (_: Exception) {
                    }
                }.apply {
                    isDaemon = true
                    start()
                }
            } else {
                null
            }
            process.outputStream.bufferedWriter(Charsets.UTF_8).use { writer ->
                writer.write(script)
                if (!script.endsWith('\n')) {
                    writer.write("\n")
                }
                writer.flush()
            }
            val finished = process.waitFor(timeoutSeconds, TimeUnit.SECONDS)
            if (!finished) {
                process.destroyForcibly()
                drainThread?.join(500)
                return false
            }
            drainThread?.join(1000)
            process.exitValue() == 0
        } catch (_: Exception) {
            false
        } finally {
            try {
                if (process != null && process.isAlive) {
                    process.destroyForcibly()
                }
            } catch (_: Throwable) {
            }
        }
    }

    @SuppressLint("WorldReadableFiles")
    @Suppress("DEPRECATION")
    private fun getXposedPrefs(context: Context) = try {
        context.getSharedPreferences(XposedConfigReader.PREFS_NAME, Context.MODE_WORLD_READABLE)
    } catch (_: SecurityException) {
        context.getSharedPreferences(XposedConfigReader.PREFS_NAME, Context.MODE_PRIVATE)
    }

    suspend fun getSystemStatus(context: Context? = null): SystemStatus = withContext(Dispatchers.IO) {
        val inProcessGen = runCatching {
            context?.contentResolver?.let { Settings.Global.getString(it, ConfigContract.SETTING_GENERATION) }
        }.getOrNull()?.trim()?.takeIf { it.isNotEmpty() && it != "null" }

        val probeCmd = buildString {
            append("id -u; ")
            append("if [ -d $MODULE_DIR ] && [ ! -f $MODULE_DIR/disable ]; then echo 1; else echo 0; fi; ")
            append("if [ -f $HEARTBEAT_FILE ]; then echo 1; else echo 0; fi; ")
            append("getprop ro.build.display.id")
            if (inProcessGen == null) {
                append("; settings get global ${ConfigContract.SETTING_GENERATION} 2>/dev/null || true")
            }
        }
        val (rc, out) = runSu(probeCmd)
        val lines = if (rc == 0 && out.isNotEmpty()) out.lines() else emptyList()
        val hasRoot = lines.getOrNull(0)?.trim() == "0"
        val modDirOk = lines.getOrNull(1)?.trim() == "1"
        val hbOk = lines.getOrNull(2)?.trim() == "1" || runCatching { File(HEARTBEAT_FILE).exists() }.getOrDefault(false)
        val picoVer = lines.getOrNull(3)?.trim().orEmpty()
        val fallbackGen = lines.getOrNull(4)?.trim()?.takeIf { it.isNotEmpty() && it != "null" }.orEmpty()

        SystemStatus(
            hasRoot = hasRoot,
            zygiskModuleActive = hasRoot && modDirOk && hbOk,
            xposedModuleActive = XposedStatus.isModuleActive(),
            picoOsVersion = picoVer.ifEmpty { android.os.Build.DISPLAY },
            settingsSyncGeneration = inProcessGen ?: fallbackGen
        )
    }

    private fun isFileLogEnabledSync(): Boolean {
        safeReadDirect(FILE_LOG_FLAG)?.trim()?.takeIf { it.isNotEmpty() }?.let {
            return it != "0"
        }
        val (code, content) = runSu("cat $FILE_LOG_FLAG 2>/dev/null")
        if (code != 0 || content.isBlank()) return true
        return content.trim() != "0"
    }

    suspend fun isFileLogEnabled(): Boolean = withContext(Dispatchers.IO) {
        isFileLogEnabledSync()
    }

    suspend fun isBridgeEnabled(): Boolean = withContext(Dispatchers.IO) {
        try {
            val base = File(BASE_DIR)
            if (base.isDirectory && base.canExecute()) {
                return@withContext !File(DISABLE_FLAG).exists()
            }
        } catch (_: Throwable) {
        }
        val (code, _) = runSu("[ -f $DISABLE_FLAG ]")
        code != 0
    }

    suspend fun setBridgeEnabled(context: Context, enabled: Boolean): Boolean = withContext(Dispatchers.IO) {
        val ok = writeMutex.withLock {
            getXposedPrefs(context).edit()
                .putBoolean(XposedConfigReader.KEY_BRIDGE_DISABLED, !enabled)
                .commit()
            val disabledVal = if (enabled) "0" else "1"
            val gen = System.currentTimeMillis().toString()
            val command = if (enabled) {
                """
                rm -f $DISABLE_FLAG $LEGACY_DISABLE_FLAG
                rc=$?
                settings put global ${ConfigContract.SETTING_DISABLED} $disabledVal >/dev/null 2>&1 || true
                settings put global ${ConfigContract.SETTING_GENERATION} ${sh(gen)} >/dev/null 2>&1 || true
                exit ${'$'}rc
                """.trimIndent()
            } else {
                """
                mkdir -p $BASE_DIR $LEGACY_BASE_DIR &&
                (chmod 1777 $BASE_DIR 2>/dev/null || true) &&
                printf '1\n' > $DISABLE_FLAG.tmp.$$ &&
                (chown 0:0 $DISABLE_FLAG.tmp.$$ 2>/dev/null || true) &&
                chmod 0644 $DISABLE_FLAG.tmp.$$ &&
                mv -f $DISABLE_FLAG.tmp.$$ $DISABLE_FLAG
                rc=$?
                printf '1\n' > $LEGACY_DISABLE_FLAG.tmp.$$ 2>/dev/null &&
                chmod 0644 $LEGACY_DISABLE_FLAG.tmp.$$ 2>/dev/null &&
                mv -f $LEGACY_DISABLE_FLAG.tmp.$$ $LEGACY_DISABLE_FLAG 2>/dev/null || true
                chcon -R u:object_r:system_file:s0 $BASE_DIR 2>/dev/null || true
                settings put global ${ConfigContract.SETTING_DISABLED} $disabledVal >/dev/null 2>&1 || true
                settings put global ${ConfigContract.SETTING_GENERATION} ${sh(gen)} >/dev/null 2>&1 || true
                exit ${'$'}rc
                """.trimIndent()
            }
            runSuScriptViaStdin(command)
        }
        if (ok) {
            appendLocalLog(
                context,
                "INFO",
                if (enabled) "GLOBAL Bridge ENABLED (hooks reapply within 400ms / next launch)"
                else "GLOBAL Bridge DISABLED (active hooks stop within 400ms)"
            )
        }
        ok
    }

    suspend fun setFileLogEnabled(context: Context, enabled: Boolean): Boolean = withContext(Dispatchers.IO) {
        writeMutex.withLock {
            getXposedPrefs(context).edit().putBoolean(XposedConfigReader.KEY_FILE_LOG_ENABLED, enabled).apply()
            val value = if (enabled) "1" else "0"
            runSuSilent(
                "mkdir -p $BASE_DIR $LOGS_DIR && chmod 1777 $BASE_DIR 2>/dev/null && chmod 0777 $LOGS_DIR 2>/dev/null && " +
                    "printf '%s\\n' '$value' > $FILE_LOG_FLAG.tmp.$$ && chown 0:0 $FILE_LOG_FLAG.tmp.$$ 2>/dev/null; " +
                    "chmod 0644 $FILE_LOG_FLAG.tmp.$$ && mv -f $FILE_LOG_FLAG.tmp.$$ $FILE_LOG_FLAG && " +
                    "chcon -R u:object_r:system_file:s0 $BASE_DIR 2>/dev/null || true; " +
                    "settings put global ${ConfigContract.SETTING_FILE_LOG} $value >/dev/null 2>&1 || true"
            )
        }
    }

    suspend fun appendLocalLog(context: Context, level: String, message: String) = withContext(Dispatchers.IO) {
        if (!isFileLogEnabledSync()) return@withContext
        val ts = SimpleDateFormat("HH:mm:ss.SSS", Locale.US).format(Date())
        val line = "$ts [$level] [Manager] $message\n"
        logMutex.withLock {
            try {
                val fallback = File(context.getExternalFilesDir(null) ?: context.filesDir, "PicoQuestBridge_log.txt")
                if (fallback.exists() && fallback.length() > MAX_LOCAL_LOG_BYTES) {
                    val rotated = File(fallback.parentFile, "${fallback.name}.old")
                    rotated.delete()
                    if (!fallback.renameTo(rotated)) {
                        fallback.writeText("")
                    }
                }
                fallback.appendText(line)
            } catch (_: Exception) {
            }
            val escaped = sh(line)
            val script = """
                mkdir -p $LOGS_DIR /sdcard/Download &&
                (chmod 1777 $BASE_DIR 2>/dev/null || true) &&
                (chmod 0777 $LOGS_DIR 2>/dev/null || true)
                for f in $LIVE_LOG_FILE $PUBLIC_LOG_FILE; do
                  if [ -f "${'$'}f" ]; then
                    sz=${'$'}(wc -c < "${'$'}f" 2>/dev/null || echo 0)
                    if [ "${'$'}sz" -gt $MAX_LOCAL_LOG_BYTES ] 2>/dev/null; then
                      mv -f "${'$'}f" "${'$'}f.old" 2>/dev/null || : > "${'$'}f"
                    fi
                  fi
                done
                printf '%s' $escaped >> $LIVE_LOG_FILE &&
                printf '%s' $escaped >> $PUBLIC_LOG_FILE
            """.trimIndent()
            runSuScriptViaStdin(script)
        }
    }

    suspend fun loadConfigs(context: Context? = null): Map<String, PackageConfig> = withContext(Dispatchers.IO) {
        val localAllRaw = context?.let { safeReadDirect(File(it.filesDir, LOCAL_ALL_CONFIG_NAME).absolutePath) }
        val sharedAllRaw = safeReadDirect(ALL_CONFIG_FILE)
        var enabledRaw = safeReadDirect(CONFIG_FILE)

        if (enabledRaw.isNullOrBlank()) {
            val (_, suContent) = runSu("cat $CONFIG_FILE 2>/dev/null || cat $LEGACY_CONFIG_FILE 2>/dev/null || true")
            if (suContent.isNotBlank()) {
                enabledRaw = suContent
            }
        }

        val allDecoded = ConfigContract.decodeValidated(localAllRaw)
            ?: ConfigContract.decodeValidated(sharedAllRaw)
        val enabledDecoded = ConfigContract.decodeValidated(enabledRaw)

        if (allDecoded == null && enabledDecoded == null) {
            return@withContext emptyMap()
        }

        // Merge saved inactive/custom configs with authoritative active state from enabled_packages.json.
        val merged = LinkedHashMap<String, PackageConfig>()
        if (allDecoded != null) {
            val hasExplicitEnabledFile = enabledDecoded != null
            for ((pkg, cfg) in allDecoded) {
                merged[pkg] = if (hasExplicitEnabledFile && !enabledDecoded!!.containsKey(pkg)) {
                    cfg.copy(enabled = false)
                } else {
                    cfg
                }
            }
        }
        if (enabledDecoded != null) {
            for ((pkg, cfg) in enabledDecoded) {
                merged[pkg] = cfg.copy(enabled = true)
            }
        }
        ConfigContract.sanitizeAll(merged)
    }

    suspend fun syncLibDir(context: Context) = withContext(Dispatchers.IO) {
        val libDir = context.applicationInfo.nativeLibraryDir ?: return@withContext
        if (safeReadDirect(LIB_DIR_FILE)?.trim() == libDir) {
            return@withContext
        }
        val escaped = sh(libDir)
        runSuSilent(
            "mkdir -p $BASE_DIR && chmod 1777 $BASE_DIR 2>/dev/null && " +
                "printf '%s' $escaped > $LIB_DIR_FILE && chmod 0644 $LIB_DIR_FILE"
        )
    }

    private fun resolveLauncherComponent(pm: PackageManager, packageName: String): String? {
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

        pm.getLaunchIntentForPackage(packageName)?.component?.let {
            return it.flattenToShortString()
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

    private fun collectApkPaths(appInfo: ApplicationInfo): List<String> {
        val paths = LinkedHashSet<String>()
        appInfo.sourceDir?.takeIf { it.isNotBlank() }?.let { paths.add(it) }
        appInfo.splitSourceDirs?.forEach { split ->
            if (!split.isNullOrBlank()) paths.add(split)
        }
        return paths.toList()
    }

    private fun inspectAppNativeLibsFast(appInfo: ApplicationInfo): Pair<List<String>, List<String>> {
        val abis = LinkedHashSet<String>()
        val keyLibs = LinkedHashSet<String>()

        val nativeDir = appInfo.nativeLibraryDir
        if (!nativeDir.isNullOrBlank()) {
            val dir = File(nativeDir)
            val files = runCatching { dir.list() }.getOrNull()
            if (!files.isNullOrEmpty()) {
                if (nativeDir.contains("64")) abis.add("arm64-v8a") else abis.add("armeabi-v7a")
                for (f in files) {
                    if (f in LAUNCH_DIAG_LIBS || f in QUEST_PROBE_LIBS) {
                        keyLibs.add(f)
                    }
                }
            }
        }

        if (keyLibs.isEmpty()) {
            for (apkPath in collectApkPaths(appInfo)) {
                runCatching {
                    ZipFile(apkPath).use { zip ->
                        for (abi in QUEST_PROBE_ABIS) {
                            for (lib in LAUNCH_DIAG_LIBS) {
                                if (zip.getEntry("lib/$abi/$lib") != null) {
                                    abis.add(abi)
                                    keyLibs.add(lib)
                                }
                            }
                        }
                    }
                }
            }
        }
        return abis.toList() to keyLibs.toList()
    }

    suspend fun launchQuestApp(
        context: Context,
        packageName: String,
        useVrLaunch: Boolean = true
    ): String = withContext(Dispatchers.IO) {
        val pm = context.packageManager
        val componentName = resolveLauncherComponent(pm, packageName)

        if (componentName == null) {
            appendLocalLog(context, "ERROR", "No Activity found for $packageName")
            return@withContext "Activity not found"
        }

        val abiInfo = try {
            val appInfo = pm.getApplicationInfo(packageName, 0)
            val (abis, keyLibs) = inspectAppNativeLibsFast(appInfo)
            "ABI=[${abis.joinToString(",")}] libs=[${keyLibs.joinToString(",")}]"
        } catch (_: Exception) {
            "ABI=unknown"
        }

        val launchCmd = if (useVrLaunch) {
            appendLocalLog(context, "INFO", "Launch $packageName ($abiInfo)")
            "am force-stop ${sh(packageName)} && sleep 0.2 && " +
                "(am start --display 0 --user 0 --activity-clear-task -W -a android.intent.action.MAIN -c com.oculus.intent.category.VR -n ${sh(componentName)} " +
                "|| am start --display 0 --user 0 --activity-clear-task -W -n ${sh(componentName)})"
        } else {
            appendLocalLog(context, "INFO", "Launch $packageName (mode=NORMAL/2D, bridge/app OFF, $abiInfo)")
            "am force-stop ${sh(packageName)} && sleep 0.2 && " +
                "am start --user 0 --activity-clear-task -W -n ${sh(componentName)}"
        }

        val (code, out) = runSu(launchCmd)
        appendLocalLog(context, if (code == 0) "INFO" else "ERROR", "am start $componentName -> rc=$code $out")
        dumpLogcatToFile(packageName)
        if (code == 0) "Launched: $componentName" else "Error ($code): $out"
    }

    private fun dumpLogcatToFile(focusPkg: String? = null) {
        val filterSpecs = "PicoQuestBridge:V overport:V overportOXR:V overportOPL:V AndroidRuntime:E DEBUG:F linker:E *:S"
        val cmd = if (!focusPkg.isNullOrBlank() && isValidPackageName(focusPkg)) {
            val pkgEsc = sh("PicoQuestBridge|overport|openxr|ovrplatform|vrapi|OculusUnity|FATAL|SIGSEGV|dlopen|linker|${Regex.escape(focusPkg)}")
            val noiseEsc = sh("Using default boot image|Leaving lock profiling enabled|NOTE: attach of thread")
            "mkdir -p /sdcard/Download && logcat -d -v time 2>/dev/null | grep -iE $pkgEsc | grep -vE $noiseEsc " +
                "| tail -n 300 > /sdcard/Download/PicoQuestBridge_logcat.txt 2>/dev/null || true"
        } else {
            "mkdir -p /sdcard/Download && logcat -d -v time $filterSpecs 2>/dev/null " +
                "| tail -n 300 > /sdcard/Download/PicoQuestBridge_logcat.txt 2>/dev/null || true"
        }
        runSuSilent(cmd)
    }

    private fun syncXposedPrefsDirect(context: Context, configs: Map<String, PackageConfig>) {
        val sanitized = ConfigContract.sanitizeEnabled(configs)
        val serialized = ConfigContract.encodeCompact(sanitized)
        getXposedPrefs(context).edit()
            .putString(XposedConfigReader.KEY_CONFIGS_JSON, serialized)
            .putStringSet(XposedConfigReader.KEY_ENABLED_PACKAGES, sanitized.keys.toSet())
            .commit()
    }

    suspend fun syncXposedPrefs(context: Context, configs: Map<String, PackageConfig>) = withContext(Dispatchers.IO) {
        syncXposedPrefsDirect(context, configs)
    }

    suspend fun syncSettingsMirror(
        context: Context,
        configs: Map<String, PackageConfig>,
        bridgeEnabled: Boolean,
        fileLogEnabled: Boolean
    ): Boolean = withContext(Dispatchers.IO) {
        writeMutex.withLock {
            val sanitized = ConfigContract.sanitizeEnabled(configs)
            val compact = ConfigContract.encodeCompact(sanitized)
            if (compact.toByteArray(Charsets.UTF_8).size > ConfigContract.MAX_CONFIG_BYTES) {
                return@withLock false
            }
            val disabledVal = if (bridgeEnabled) "0" else "1"
            val fileLogVal = if (fileLogEnabled) "1" else "0"

            val alreadySynced = runCatching {
                val cr = context.contentResolver
                val curCfg = Settings.Global.getString(cr, ConfigContract.SETTING_CONFIG)
                val curDis = Settings.Global.getString(cr, ConfigContract.SETTING_DISABLED)
                val curLog = Settings.Global.getString(cr, ConfigContract.SETTING_FILE_LOG)
                val curGen = Settings.Global.getString(cr, ConfigContract.SETTING_GENERATION)
                curCfg == compact && curDis == disabledVal && curLog == fileLogVal &&
                    !curGen.isNullOrBlank() && curGen != "null"
            }.getOrDefault(false)

            if (alreadySynced) {
                return@withLock true
            }

            val gen = System.currentTimeMillis().toString()
            val cmd = """
                settings put global ${ConfigContract.SETTING_CONFIG} ${sh(compact)} >/dev/null 2>&1 || true
                settings put global ${ConfigContract.SETTING_DISABLED} $disabledVal >/dev/null 2>&1 || true
                settings put global ${ConfigContract.SETTING_FILE_LOG} $fileLogVal >/dev/null 2>&1 || true
                settings put global ${ConfigContract.SETTING_GENERATION} ${sh(gen)} >/dev/null 2>&1 || true
            """.trimIndent()
            runSuScriptViaStdin(cmd)
        }
    }

    suspend fun saveConfigs(
        context: Context,
        configs: Map<String, PackageConfig>,
        fileLogEnabled: Boolean? = null
    ): Boolean = withContext(Dispatchers.IO) {
        writeMutex.withLock {
            val allSanitized = ConfigContract.sanitizeAll(configs)
            val sanitized = ConfigContract.sanitizeEnabled(allSanitized)
            val allCompact = ConfigContract.encodeCompact(allSanitized)
            val compact = ConfigContract.encodeCompact(sanitized)
            if (compact.toByteArray(Charsets.UTF_8).size > ConfigContract.MAX_CONFIG_BYTES ||
                allCompact.toByteArray(Charsets.UTF_8).size > ConfigContract.MAX_CONFIG_BYTES
            ) {
                return@withLock false
            }
            val prettyCandidate = ConfigContract.encodePretty(sanitized)
            val enabledPayload = if (prettyCandidate.toByteArray(Charsets.UTF_8).size <= ConfigContract.MAX_CONFIG_BYTES) {
                prettyCandidate
            } else {
                compact
            }

            safeWriteDirectAtomic(context.filesDir, LOCAL_ALL_CONFIG_NAME, allCompact)
            syncXposedPrefsDirect(context, sanitized)

            val libDir = context.applicationInfo.nativeLibraryDir ?: ""
            val escapedAllCompact = sh(allCompact)
            val escapedEnabled = sh(enabledPayload)
            val escapedLibDir = sh(libDir)
            val gen = System.currentTimeMillis().toString()
            val verboseLogging = if (fileLogEnabled ?: isFileLogEnabledSync()) 1 else 0

            val overportCmds = StringBuilder()
            for ((pkg, cfg) in allSanitized) {
                val targetDir = "/sdcard/Android/data/$pkg/files"
                val cfgPath = "$targetDir/overport.config"
                if (cfg.enabled) {
                    val forcePassthrough = if (cfg.passthroughMode == PassthroughMode.FORCE_ON) 1 else 0
                    val disableSpaceWarp = if (cfg.spaceWarpMode == SpaceWarpMode.NATIVE_PASSTHROUGH) 0 else 1
                    val ovrJson =
                        """{"version":1,"disable_controller_offset":0,"force_passthrough":$forcePassthrough,"disable_space_warp":$disableSpaceWarp,"verbose_logging":$verboseLogging}"""
                    overportCmds.append(
                        "mkdir -p ${sh(targetDir)} && printf '%s' ${sh(ovrJson)} > ${sh(cfgPath)} " +
                            "&& chmod 0644 ${sh(cfgPath)}\n"
                    )
                } else {
                    overportCmds.append("rm -f ${sh(cfgPath)}\n")
                }
            }

            // Pipe via stdin to avoid Linux MAX_ARG_STRLEN (128 KiB / E2BIG) on su -c argv.
            val cmd = """
                mkdir -p $BASE_DIR $LOGS_DIR $LEGACY_BASE_DIR &&
                (chmod 1777 $BASE_DIR 2>/dev/null || true) &&
                (chmod 0777 $LOGS_DIR 2>/dev/null || true) &&
                printf '%s' $escapedEnabled > $CONFIG_FILE.tmp.$$ &&
                (chown 0:0 $CONFIG_FILE.tmp.$$ 2>/dev/null || true) &&
                chmod 0644 $CONFIG_FILE.tmp.$$ &&
                mv -f $CONFIG_FILE.tmp.$$ $CONFIG_FILE
                rc=$?
                printf '%s' $escapedAllCompact > $ALL_CONFIG_FILE.tmp.$$ 2>/dev/null &&
                (chown 0:0 $ALL_CONFIG_FILE.tmp.$$ 2>/dev/null || true) &&
                chmod 0644 $ALL_CONFIG_FILE.tmp.$$ 2>/dev/null &&
                mv -f $ALL_CONFIG_FILE.tmp.$$ $ALL_CONFIG_FILE 2>/dev/null || true
                printf '%s' $escapedEnabled > $LEGACY_CONFIG_FILE.tmp.$$ 2>/dev/null &&
                chmod 0644 $LEGACY_CONFIG_FILE.tmp.$$ 2>/dev/null &&
                mv -f $LEGACY_CONFIG_FILE.tmp.$$ $LEGACY_CONFIG_FILE 2>/dev/null || true
                printf '%s' $escapedLibDir > $LIB_DIR_FILE.tmp.$$ 2>/dev/null &&
                (chown 0:0 $LIB_DIR_FILE.tmp.$$ 2>/dev/null || true) &&
                chmod 0644 $LIB_DIR_FILE.tmp.$$ 2>/dev/null &&
                mv -f $LIB_DIR_FILE.tmp.$$ $LIB_DIR_FILE 2>/dev/null || true
                chcon -R u:object_r:system_file:s0 $BASE_DIR 2>/dev/null || true
                chmod 0644 /data/data/com.picoquest.bridge/shared_prefs/${XposedConfigReader.PREFS_NAME}.xml 2>/dev/null || true
                settings put global ${ConfigContract.SETTING_CONFIG} ${sh(compact)} >/dev/null 2>&1 || true
                settings put global ${ConfigContract.SETTING_GENERATION} ${sh(gen)} >/dev/null 2>&1 || true
                $overportCmds
                exit ${'$'}rc
            """.trimIndent()
            runSuScriptViaStdin(cmd)
        }
    }

    suspend fun loadInstalledApps(context: Context, configs: Map<String, PackageConfig>): List<AppEntry> =
        withContext(Dispatchers.IO) {
            val pm = context.packageManager
            val packages = pm.getInstalledPackages(PackageManager.GET_META_DATA)
            packages.mapNotNull { pkgInfo ->
                val appInfo = pkgInfo.applicationInfo ?: return@mapNotNull null
                val pkgName = pkgInfo.packageName
                if (pkgName == context.packageName) return@mapNotNull null

                val detected = LinkedHashSet<String>()
                val meta = appInfo.metaData
                if (meta != null) {
                    if (meta.containsKey("com.oculus.supportedDevices") ||
                        meta.containsKey("com.oculus.ossplash") ||
                        meta.containsKey("com.oculus.vr.focusaware")
                    ) {
                        detected.add("com.oculus.metadata")
                    }
                }

                val isPureSystemApp = (appInfo.flags and ApplicationInfo.FLAG_SYSTEM) != 0 &&
                    (appInfo.flags and ApplicationInfo.FLAG_UPDATED_SYSTEM_APP) == 0

                if (!isPureSystemApp || detected.isNotEmpty() || pkgName in configs) {
                    val nativeDir = appInfo.nativeLibraryDir
                    var checkedExtractedDir = false
                    if (!nativeDir.isNullOrBlank()) {
                        val list = runCatching { File(nativeDir).list() }.getOrNull()
                        if (!list.isNullOrEmpty()) {
                            checkedExtractedDir = true
                            for (soName in list) {
                                if (soName == "libovrplatformloader.so" ||
                                    soName == "libovrplatformloader_meta.so" ||
                                    soName == "libovrplatformloader_meta_q1.so"
                                ) {
                                    detected.add("libovrplatformloader.so")
                                } else if (soName == "libvrapi.so") {
                                    detected.add("libvrapi.so")
                                } else if (soName == "libopenxr_loader.so") {
                                    detected.add("libopenxr_loader.so")
                                } else if (soName == "libOVRPlugin.so") {
                                    detected.add("libOVRPlugin.so")
                                }
                            }
                        }
                    }

                    if (!checkedExtractedDir || detected.isEmpty()) {
                        for (apkPath in collectApkPaths(appInfo)) {
                            runCatching {
                                ZipFile(apkPath).use { zip ->
                                    for (abi in QUEST_PROBE_ABIS) {
                                        for (probe in QUEST_PROBE_LIBS) {
                                            if (zip.getEntry("lib/$abi/$probe") != null) {
                                                val canonical = if (probe.startsWith("libovrplatformloader")) {
                                                    "libovrplatformloader.so"
                                                } else {
                                                    probe
                                                }
                                                detected.add(canonical)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                val uniqueLibs = detected.toList()
                val isQuest = uniqueLibs.isNotEmpty()
                val label = if (isPureSystemApp && appInfo.nonLocalizedLabel != null) {
                    appInfo.nonLocalizedLabel.toString()
                } else {
                    appInfo.loadLabel(pm).toString()
                }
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

    private fun groupLogLines(rawBlock: String, out: MutableList<String>) {
        if (rawBlock.isBlank()) return
        var current: StringBuilder? = null
        for (rawLine in rawBlock.lineSequence()) {
            if (rawLine.isBlank() || rawLine.startsWith("---------")) continue
            val trimmed = rawLine.trimEnd()
            if (TIMESTAMP_PREFIX.matches(trimmed) || current == null) {
                current?.let { out.add(it.toString()) }
                current = StringBuilder(trimmed.trimStart())
            } else {
                current.append('\n').append(trimmed)
            }
        }
        current?.let { out.add(it.toString()) }
    }

    suspend fun readLogs(exportSnapshot: Boolean = false): List<LogEntry> = withContext(Dispatchers.IO) {
        val fileOut = readTailDirect(LIVE_LOG_FILE, 200)
            ?: runSu("tail -n 200 $LIVE_LOG_FILE 2>/dev/null").second
        val (_, logcatOut) = runSu(
            "logcat -d -v time -s PicoQuestBridge:V overport:V overportOXR:V overportOPL:V AndroidRuntime:E DEBUG:F linker:E 2>/dev/null | tail -n 200"
        )

        if (exportSnapshot && isFileLogEnabled()) {
            dumpLogcatToFile()
        }

        val grouped = ArrayList<String>(256)
        groupLogLines(fileOut, grouped)
        groupLogLines(logcatOut, grouped)

        val unique = LinkedHashSet<String>(grouped.size)
        grouped.forEach { unique.add(it) }

        unique.map { line ->
            val level = when {
                line.contains("[MISSING_SYMBOL]") -> LogLevel.MISSING_SYMBOL
                line.contains("[HOOK]") || line.contains("overportOXR") || line.contains("overportOPL") -> LogLevel.HOOK
                line.contains("[ERROR]") || line.contains("E/AndroidRuntime") || line.contains("AndroidRuntime:") || line.contains("FATAL") || line.contains("SIGSEGV") -> LogLevel.ERROR
                else -> LogLevel.INFO
            }
            val tag = when {
                line.contains("[Xposed]") -> "Xposed"
                line.contains("overport") -> "OVRPort"
                line.contains("[Zygisk]") || line.contains("[NativeHooks]") || line.contains("[OpenXRHooks]") -> "Zygisk"
                else -> "System"
            }
            val firstSpace = line.indexOf(' ')
            val ts = if (firstSpace > 0) line.substring(0, firstSpace) else ""
            val msg = if (firstSpace > 0 && firstSpace + 1 < line.length) line.substring(firstSpace + 1) else line
            LogEntry(
                timestamp = ts,
                level = level,
                tag = tag,
                message = msg,
                raw = line,
                id = line
            )
        }.reversed()
    }

    suspend fun forceStopPackage(packageName: String): Boolean = forceStopPackages(listOf(packageName))

    suspend fun forceStopPackages(packageNames: Collection<String>): Boolean = withContext(Dispatchers.IO) {
        val valid = packageNames.filter { isValidPackageName(it) }.distinct()
        if (valid.isEmpty()) return@withContext true
        val cmd = valid.joinToString("; ") { "am force-stop ${sh(it)}" }
        runSuSilent(cmd)
    }

    private fun readTextWithSuFallback(path: String): String? {
        safeReadDirect(path)?.let { return it }
        val (rc, out) = runSu("cat ${sh(path)} 2>/dev/null")
        return if (rc == 0) out else null
    }

    suspend fun exportDiagnosticBundle(
        context: Context,
        status: SystemStatus,
        apps: List<AppEntry>
    ): Result<File> = withContext(Dispatchers.IO) {
        runCatching {
            val entries = LinkedHashMap<String, ByteArray>()

            entries["device_info.txt"] =
                DiagnosticBundleExporter.formatDeviceInfo(status, apps).toByteArray(Charsets.UTF_8)

            readTextWithSuFallback(CONFIG_FILE)?.let {
                entries["configs_enabled.json"] = it.toByteArray(Charsets.UTF_8)
            }
            readTextWithSuFallback(ALL_CONFIG_FILE)?.let {
                entries["configs_all.json"] = it.toByteArray(Charsets.UTF_8)
            }

            val nativeLiveLog = readTextWithSuFallback(LIVE_LOG_FILE)
            if (nativeLiveLog != null) {
                entries["native_live.log"] = nativeLiveLog.toByteArray(Charsets.UTF_8)
            }

            val (_, rawLogcat) = runSu("logcat -d -t 5000 -v threadtime 2>/dev/null", timeoutSeconds = 20L)
            val filteredLogcat = DiagnosticBundleExporter.filterLogcat(rawLogcat)
            entries["logcat_filtered.txt"] = filteredLogcat.toByteArray(Charsets.UTF_8)

            val combinedForXposed = buildString {
                if (!nativeLiveLog.isNullOrBlank()) {
                    appendLine(nativeLiveLog)
                }
                if (filteredLogcat.isNotBlank()) {
                    append(filteredLogcat)
                }
            }
            val xposedFiltered = DiagnosticBundleExporter.extractXposedLines(combinedForXposed)
            entries["xposed_filtered.txt"] = xposedFiltered.toByteArray(Charsets.UTF_8)

            val logsDirFile = File(LOGS_DIR)
            val directLogFiles = runCatching {
                if (logsDirFile.isDirectory && logsDirFile.canRead()) {
                    logsDirFile.listFiles { f -> f.isFile && f.name.endsWith(".log") }
                        ?.sortedByDescending { it.lastModified() }
                        ?.take(20)
                } else {
                    null
                }
            }.getOrNull()

            if (directLogFiles != null) {
                for (logFile in directLogFiles) {
                    readTextWithSuFallback(logFile.absolutePath)?.let { content ->
                        entries["per_package/${logFile.name}"] = content.toByteArray(Charsets.UTF_8)
                    }
                }
            } else {
                val (lsRc, lsOut) = runSu("ls -1t $LOGS_DIR/*.log 2>/dev/null | head -n 20")
                if (lsRc == 0 && lsOut.isNotBlank()) {
                    for (line in lsOut.lineSequence()) {
                        val path = line.trim()
                        if (path.isEmpty()) continue
                        val fileName = File(path).name
                        if (!fileName.endsWith(".log") || fileName.contains('/')) continue
                        readTextWithSuFallback(path)?.let { content ->
                            entries["per_package/$fileName"] = content.toByteArray(Charsets.UTF_8)
                        }
                    }
                }
            }

            val timestamp = SimpleDateFormat("yyyyMMdd_HHmmss", Locale.US).format(Date())
            val fileName = "PicoQuestBridge_diag_$timestamp.zip"
            val tempZip = File(context.cacheDir, fileName)

            try {
                DiagnosticBundleExporter.buildZip(tempZip, entries)

                val publicPath = "/sdcard/Download/$fileName"
                val publicTmpPath = "$publicPath.tmp"
                val copyCmd = "mkdir -p /sdcard/Download && " +
                    "cp ${sh(tempZip.absolutePath)} ${sh(publicTmpPath)} && " +
                    "chmod 0644 ${sh(publicTmpPath)} && " +
                    "mv -f ${sh(publicTmpPath)} ${sh(publicPath)}"
                if (runSuSilent(copyCmd)) {
                    File(publicPath)
                } else {
                    val fallbackDir = context.getExternalFilesDir(null) ?: context.filesDir
                    if (!fallbackDir.exists()) {
                        fallbackDir.mkdirs()
                    }
                    val fallbackFile = File(fallbackDir, fileName)
                    tempZip.copyTo(fallbackFile, overwrite = true)
                    fallbackFile
                }
            } finally {
                tempZip.delete()
            }
        }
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
