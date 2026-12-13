package com.picoquest.bridge.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.util.zip.ZipFile

class DiagnosticBundleTest {

    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun filterLogcat_keepsRelevantLinesAndStripsSystemSpam() {
        val raw = listOf(
            "12-09 10:00:00.001  1000  1001 I PicoQuestBridge: Bridge initialized",
            "12-09 10:00:00.002  1000  1001 I OpenXRHooks: xrCreateSession hooked",
            "12-09 10:00:00.003  1000  1001 I VrApiShim: vrapi_Initialize stubbed",
            "12-09 10:00:00.004  1000  1001 I ovraudio: spatializer loaded",
            "12-09 10:00:00.005  1000  1001 I Default : PicoQuestBridge spam line",
            "12-09 10:00:00.006  1000  1001 I Stationservice: OpenXRHooks heartbeat",
            "12-09 10:00:00.007  1000  1001 I TeaLog  : Zygisk telemetry noise",
            "12-09 10:00:00.008  1000  1001 W linker  : Using default boot image for process",
            "12-09 10:00:00.009  1000  1001 I Zygisk  : Leaving lock profiling enabled",
            "12-09 10:00:00.010  1000  1001 I Xposed  : NOTE: attach of thread 'Binder'",
            "12-09 10:00:00.011  1000  1001 I UnrelatedTag: nothing to see here"
        ).joinToString("\n")

        val filtered = DiagnosticBundleExporter.filterLogcat(raw)
        val lines = filtered.lines()

        assertEquals(4, lines.size)
        assertTrue(lines.any { it.contains("PicoQuestBridge: Bridge initialized") })
        assertTrue(lines.any { it.contains("OpenXRHooks: xrCreateSession hooked") })
        assertTrue(lines.any { it.contains("VrApiShim: vrapi_Initialize stubbed") })
        assertTrue(lines.any { it.contains("ovraudio: spatializer loaded") })
        assertFalse(filtered.contains("Default"))
        assertFalse(filtered.contains("Stationservice"))
        assertFalse(filtered.contains("TeaLog"))
        assertFalse(filtered.contains("Using default boot image"))
        assertFalse(filtered.contains("Leaving lock profiling enabled"))
        assertFalse(filtered.contains("NOTE: attach of thread"))
        assertFalse(filtered.contains("UnrelatedTag"))
    }

    @Test
    fun extractXposedLines_keepsOnlyXposedEntriesCaseInsensitive() {
        val raw = listOf(
            "12-09 10:00:01.000 [Xposed] Hooked com.example.vr",
            "12-09 10:00:01.001 lsposed: loaded module",
            "12-09 10:00:01.002 XposedBridge: init complete",
            "12-09 10:00:01.003 vector/xposed: scope active",
            "12-09 10:00:01.004 [OpenXRHooks] Native hook only"
        ).joinToString("\n")

        val extracted = DiagnosticBundleExporter.extractXposedLines(raw)
        val lines = extracted.lines()

        assertEquals(4, lines.size)
        assertTrue(lines.any { it.contains("[Xposed]") })
        assertTrue(lines.any { it.contains("lsposed:") })
        assertTrue(lines.any { it.contains("XposedBridge:") })
        assertTrue(lines.any { it.contains("vector/xposed:") })
        assertFalse(extracted.contains("OpenXRHooks"))
    }

    @Test
    fun formatDeviceInfo_includesStatusAndEnabledQuestApps() {
        val status = SystemStatus(
            hasRoot = true,
            zygiskModuleActive = true,
            xposedModuleActive = false,
            picoOsVersion = "5.11.2.S",
            deviceModel = "PICO 4 Ultra",
            settingsSyncGeneration = "1733769551000"
        )
        val enabledApp = AppEntry(
            packageName = "com.beatgames.beatsaber",
            appName = "Beat Saber",
            versionName = "1.37.0",
            isQuestApp = true,
            detectedLibs = listOf("libopenxr_loader.so", "libovraudio64.so"),
            config = PackageConfig(
                enabled = true,
                spoofProfile = SpoofProfile.QUEST_3,
                targetRefreshRate = 90,
                upscalerMode = UpscalerMode.SGSR_V1,
                resolutionScale = 0.85f,
                passthroughMode = PassthroughMode.FORCE_ON,
                spaceWarpMode = SpaceWarpMode.NATIVE_PASSTHROUGH
            )
        )
        val disabledApp = AppEntry(
            packageName = "com.example.disabled",
            appName = "Disabled App",
            versionName = "1.0",
            isQuestApp = true,
            detectedLibs = listOf("libvrapi.so"),
            config = PackageConfig(enabled = false)
        )

        val info = DiagnosticBundleExporter.formatDeviceInfo(status, listOf(enabledApp, disabledApp))

        assertTrue(info.contains("PICO 4 Ultra"))
        assertTrue(info.contains("5.11.2.S"))
        assertTrue(info.contains("Has Root: true"))
        assertTrue(info.contains("Zygisk Module Active: true"))
        assertTrue(info.contains("Xposed Module Active: false"))
        assertTrue(info.contains("1733769551000"))
        assertTrue(info.contains("com.beatgames.beatsaber"))
        assertTrue(info.contains("QUEST_3"))
        assertTrue(info.contains("90"))
        assertTrue(info.contains("upscaler=SGSR_V1(85%)"))
        assertTrue(info.contains("passthrough=FORCE_ON"))
        assertTrue(info.contains("spaceWarp=NATIVE_PASSTHROUGH"))
        assertTrue(info.contains("libopenxr_loader.so"))
        assertTrue(info.contains("libovraudio64.so"))
        assertFalse(info.contains("com.example.disabled"))
    }

    @Test
    fun buildZip_writesValidZipSkipsEmptyKeysAndTailTruncatesLargeEntries() {
        val outputFile = File(tempFolder.root, "bundle.zip")
        val largeContent = "HEADER-" + "A".repeat(120) + "-TAIL_END"
        val entries = linkedMapOf(
            "device_info.txt" to "device summary".toByteArray(Charsets.UTF_8),
            "   " to "ignored".toByteArray(Charsets.UTF_8),
            "" to "also ignored".toByteArray(Charsets.UTF_8),
            "per_package/large.log" to largeContent.toByteArray(Charsets.UTF_8)
        )

        val maxBytes = 32
        val count = DiagnosticBundleExporter.buildZip(outputFile, entries, maxEntryBytes = maxBytes)

        assertEquals(2, count)
        assertTrue(outputFile.isFile)
        assertFalse(File(tempFolder.root, "bundle.zip.tmp").exists())

        ZipFile(outputFile).use { zip ->
            assertEquals(2, zip.size())

            val infoEntry = zip.getEntry("device_info.txt")
            assertNotNull(infoEntry)
            val infoText = zip.getInputStream(infoEntry).bufferedReader().use { it.readText() }
            assertEquals("device summary", infoText)

            val largeEntry = zip.getEntry("per_package/large.log")
            assertNotNull(largeEntry)
            val largeText = zip.getInputStream(largeEntry).bufferedReader().use { it.readText() }
            assertTrue(largeText.startsWith("[truncated to last $maxBytes bytes]\n"))
            assertTrue(largeText.endsWith(largeContent.takeLast(maxBytes)))
            assertFalse(largeText.contains("HEADER-"))
        }
    }

    @Test
    fun buildZip_tailTruncationPreservesValidUtf8Boundaries() {
        val outputFile = File(tempFolder.root, "utf8_bundle.zip")
        // 4-byte emoji ("🚀") repeated so cutting at an unaligned maxEntryBytes hits a continuation byte.
        val content = "PREFIX-" + "🚀".repeat(12)
        val rawBytes = content.toByteArray(Charsets.UTF_8)
        val unalignedLimit = 19 // lands inside a 4-byte UTF-8 sequence from the tail

        val count = DiagnosticBundleExporter.buildZip(
            outputFile,
            mapOf("utf8.log" to rawBytes),
            maxEntryBytes = unalignedLimit
        )
        assertEquals(1, count)

        ZipFile(outputFile).use { zip ->
            val entry = zip.getEntry("utf8.log")
            assertNotNull(entry)
            val text = zip.getInputStream(entry).bufferedReader(Charsets.UTF_8).use { it.readText() }
            assertFalse("Must not contain UTF-8 replacement char", text.contains('\uFFFD'))
            assertTrue(text.startsWith("[truncated to last "))
            val body = text.substringAfter('\n')
            assertTrue(body.isNotEmpty())
            assertTrue(content.endsWith(body))
        }
    }
}
