package com.picoquest.bridge.data

import java.io.File
import java.io.FileOutputStream
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

object DiagnosticBundleExporter {
    const val DEFAULT_MAX_ENTRY_BYTES = 512 * 1024

    private val LOGCAT_KEEP_REGEX = Regex(
        "PicoQuestBridge|OpenXRHooks|VrApiShim|NativeHooks|Zygisk|overport|overportOXR|overportOPL|Xposed|LSPosed|AndroidRuntime|DEBUG|linker|OculusAudio|ovraudio",
        RegexOption.IGNORE_CASE
    )

    private val LOGCAT_SPAM_REGEX = Regex(
        "\\b(Default|Stationservice|TeaLog)\\b|Using default boot image|Leaving lock profiling enabled|NOTE: attach of thread"
    )

    private val XPOSED_LINE_REGEX = Regex(
        "\\[Xposed\\]|LSPosed|XposedBridge|Vector/Xposed",
        RegexOption.IGNORE_CASE
    )

    fun filterLogcat(raw: String): String {
        if (raw.isBlank()) return ""
        return raw.lineSequence()
            .filter { line ->
                LOGCAT_KEEP_REGEX.containsMatchIn(line) &&
                    !LOGCAT_SPAM_REGEX.containsMatchIn(line)
            }
            .joinToString("\n")
    }

    fun extractXposedLines(raw: String): String {
        if (raw.isBlank()) return ""
        return raw.lineSequence()
            .filter { line -> XPOSED_LINE_REGEX.containsMatchIn(line) }
            .joinToString("\n")
    }

    fun formatDeviceInfo(status: SystemStatus, apps: List<AppEntry>): String {
        val timestamp = SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss'Z'", Locale.US).apply {
            timeZone = TimeZone.getTimeZone("UTC")
        }.format(Date())

        val enabledApps = apps.filter { it.config.enabled }

        return buildString {
            appendLine("PicoQuestBridge Diagnostic Summary")
            appendLine("Timestamp: $timestamp")
            appendLine("Device Model: ${status.deviceModel}")
            appendLine("PICO OS Version: ${status.picoOsVersion}")
            appendLine("Has Root: ${status.hasRoot}")
            appendLine("Zygisk Module Active: ${status.zygiskModuleActive}")
            appendLine("Xposed Module Active: ${status.xposedModuleActive}")
            appendLine("Settings Sync Generation: ${status.settingsSyncGeneration.ifBlank { "(none)" }}")
            appendLine("Enabled Quest Apps (${enabledApps.size}):")
            if (enabledApps.isEmpty()) {
                appendLine("  (none)")
            } else {
                for (app in enabledApps) {
                    val libs = app.detectedLibs.joinToString(", ")
                    appendLine(
                        "  - ${app.packageName} | spoofProfile=${app.config.spoofProfile.name} | " +
                            "targetRefreshRate=${app.config.targetRefreshRate} | " +
                            "upscaler=${app.config.upscalerMode.name}(${(app.config.resolutionScale * 100).toInt()}%) | " +
                            "passthrough=${app.config.passthroughMode.name} | " +
                            "spaceWarp=${app.config.spaceWarpMode.name} | " +
                            "detectedLibs=[$libs]"
                    )
                }
            }
        }
    }

    fun buildZip(
        outputFile: File,
        entries: Map<String, ByteArray>,
        maxEntryBytes: Int = DEFAULT_MAX_ENTRY_BYTES
    ): Int {
        outputFile.parentFile?.let { parent ->
            if (!parent.exists()) {
                parent.mkdirs()
            }
        }

        val tmpFile = File(outputFile.parentFile, "${outputFile.name}.tmp")
        var writtenCount = 0

        try {
            ZipOutputStream(FileOutputStream(tmpFile)).use { zos ->
                for ((rawName, rawBytes) in entries) {
                    val entryName = rawName.trim()
                    if (entryName.isEmpty()) continue

                    val payload = if (maxEntryBytes > 0 && rawBytes.size > maxEntryBytes) {
                        var tailStart = rawBytes.size - maxEntryBytes
                        // Advance past any UTF-8 continuation bytes (10xxxxxx) to avoid splitting a codepoint.
                        while (tailStart < rawBytes.size && (rawBytes[tailStart].toInt() and 0xC0) == 0x80) {
                            tailStart++
                        }
                        val tailLen = rawBytes.size - tailStart
                        val header = "[truncated to last $tailLen bytes]\n".toByteArray(Charsets.UTF_8)
                        val combined = ByteArray(header.size + tailLen)
                        System.arraycopy(header, 0, combined, 0, header.size)
                        System.arraycopy(rawBytes, tailStart, combined, header.size, tailLen)
                        combined
                    } else {
                        rawBytes
                    }

                    zos.putNextEntry(ZipEntry(entryName))
                    zos.write(payload)
                    zos.closeEntry()
                    writtenCount++
                }
            }

            if (outputFile.exists()) {
                outputFile.delete()
            }
            if (!tmpFile.renameTo(outputFile)) {
                tmpFile.copyTo(outputFile, overwrite = true)
                tmpFile.delete()
            }
        } catch (t: Throwable) {
            tmpFile.delete()
            throw t
        }

        return writtenCount
    }
}
