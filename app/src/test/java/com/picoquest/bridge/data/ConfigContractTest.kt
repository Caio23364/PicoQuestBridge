package com.picoquest.bridge.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ConfigContractTest {

    @Test
    fun `isValidPackageName validates standard and edge cases`() {
        assertTrue(ConfigContract.isValidPackageName("com.bb.Anemirror"))
        assertTrue(ConfigContract.isValidPackageName("org.khronos.openxr_1"))
        assertFalse(ConfigContract.isValidPackageName(""))
        assertFalse(ConfigContract.isValidPackageName("ab"))
        assertFalse(ConfigContract.isValidPackageName("1com.example"))
        assertFalse(ConfigContract.isValidPackageName("com.example;rm -rf /"))
        assertFalse(ConfigContract.isValidPackageName("a".repeat(256)))
    }

    @Test
    fun `sanitizeEnabled drops disabled invalid and self package`() {
        val input = mapOf(
            "com.bb.Anemirror" to PackageConfig(enabled = true),
            "com.disabled.app" to PackageConfig(enabled = false),
            "com.picoquest.bridge" to PackageConfig(enabled = true),
            "bad pkg!" to PackageConfig(enabled = true)
        )
        val sanitized = ConfigContract.sanitizeEnabled(input)
        assertEquals(setOf("com.bb.Anemirror"), sanitized.keys)
    }

    @Test
    fun `sanitizeAll preserves disabled valid configs while dropping invalid and self package`() {
        val customDisabled = PackageConfig(
            enabled = false,
            spoofProfile = SpoofProfile.QUEST_1,
            swapGripTrigger = true,
            controllerPitchOffsetDeg = -12f
        )
        val input = mapOf(
            "com.bb.Anemirror" to PackageConfig(enabled = true),
            "com.disabled.app" to customDisabled,
            "com.picoquest.bridge" to PackageConfig(enabled = true),
            "bad pkg!" to PackageConfig(enabled = false)
        )
        val all = ConfigContract.sanitizeAll(input)
        assertEquals(setOf("com.bb.Anemirror", "com.disabled.app"), all.keys)
        assertEquals(customDisabled, all["com.disabled.app"])
    }

    @Test
    fun `sanitizeEnabled enforces MAX_PACKAGES cap`() {
        val input = (1..(ConfigContract.MAX_PACKAGES + 25)).associate { idx ->
            "com.example.app$idx" to PackageConfig(enabled = true)
        }
        val sanitized = ConfigContract.sanitizeEnabled(input)
        assertEquals(ConfigContract.MAX_PACKAGES, sanitized.size)
    }

    @Test
    fun `encodeCompact and decodeValidated round-trip including empty map`() {
        val emptyDecoded = ConfigContract.decodeValidated("{}")
        assertNotNull(emptyDecoded)
        assertTrue(emptyDecoded!!.isEmpty())

        val original = mapOf(
            "com.bb.Anemirror" to PackageConfig(
                enabled = true,
                spoofProfile = SpoofProfile.QUEST_2,
                swapGripTrigger = true,
                targetRefreshRate = 90
            )
        )
        val compact = ConfigContract.encodeCompact(original)
        assertFalse(compact.contains("\n"))
        val decoded = ConfigContract.decodeValidated(compact)
        assertEquals(original, decoded)
    }

    @Test
    fun `decodeValidated rejects payloads exceeding MAX_CONFIG_BYTES`() {
        val oversized = "\"" + "a".repeat(ConfigContract.MAX_CONFIG_BYTES + 1) + "\""
        assertNull(ConfigContract.decodeValidated(oversized))
    }

    @Test
    fun `decodeValidated rejects maps exceeding MAX_PACKAGES`() {
        val overCap = (1..(ConfigContract.MAX_PACKAGES + 1)).associate { idx ->
            "com.example.pkg$idx" to PackageConfig(enabled = true)
        }
        val encoded = ConfigContract.encodeCompact(overCap)
        assertNull(ConfigContract.decodeValidated(encoded))
    }

    @Test
    fun `encodeCompact and decodeValidated round-trip quest 3 and 6dof audio fields`() {
        val original = mapOf(
            "com.example.q3" to PackageConfig(
                enabled = true,
                spoofProfile = SpoofProfile.QUEST_3,
                controllerPitchOffsetDeg = -15f,
                controllerYawOffsetDeg = 5f,
                controllerRollOffsetDeg = -8f,
                controllerPosXOffsetM = 0.02f,
                controllerPosYOffsetM = -0.01f,
                controllerPosZOffsetM = 0.03f,
                targetRefreshRate = 120,
                spoofOculusAudio = false
            )
        )
        val compact = ConfigContract.encodeCompact(original)
        val decoded = ConfigContract.decodeValidated(compact)
        assertEquals(original, decoded)

        val legacy = ConfigContract.decodeValidated("""{"com.example.legacy":{"enabled":true,"spoofProfile":"QUEST_2"}}""")
        assertNotNull(legacy)
        val cfg = legacy!!["com.example.legacy"]!!
        assertEquals(0f, cfg.controllerRollOffsetDeg)
        assertEquals(0f, cfg.controllerPosXOffsetM)
        assertTrue(cfg.spoofOculusAudio)
    }

    @Test
    fun `encodeCompact and decodeValidated round-trip compat suite fields and legacy defaults`() {
        val original = mapOf(
            "com.example.compat" to PackageConfig(
                enabled = true,
                passthroughMode = PassthroughMode.FORCE_ON,
                enableSpatialScene = false,
                colorSpaceMode = ColorSpaceMode.P3,
                emulateCompositionLayers = false,
                upscalerMode = UpscalerMode.FSR_1_EASU_RCAS,
                resolutionScale = 0.85f,
                upscalerSharpness = 0.75f,
                spaceWarpMode = SpaceWarpMode.COMPAT_EMULATE,
                emulateHandTrackingExt = false,
                controllerHandFallback = true,
                emulateHapticPcm = false,
                emulateSocialTracking = false,
                enableOvrPlatformShim = false
            )
        )
        val compact = ConfigContract.encodeCompact(original)
        val decoded = ConfigContract.decodeValidated(compact)
        assertEquals(original, decoded)

        val legacy = ConfigContract.decodeValidated("""{"com.example.legacy":{"enabled":true,"spoofProfile":"QUEST_2"}}""")
        assertNotNull(legacy)
        val cfg = legacy!!["com.example.legacy"]!!
        assertEquals(PassthroughMode.AUTO, cfg.passthroughMode)
        assertTrue(cfg.enableSpatialScene)
        assertEquals(ColorSpaceMode.AUTO_GAME, cfg.colorSpaceMode)
        assertTrue(cfg.emulateCompositionLayers)
        assertEquals(UpscalerMode.OFF, cfg.upscalerMode)
        assertEquals(1.0f, cfg.resolutionScale)
        assertEquals(0.50f, cfg.upscalerSharpness)
        assertEquals(SpaceWarpMode.DISABLED, cfg.spaceWarpMode)
        assertTrue(cfg.emulateHandTrackingExt)
        assertFalse(cfg.controllerHandFallback)
        assertTrue(cfg.emulateHapticPcm)
        assertTrue(cfg.emulateSocialTracking)
        assertTrue(cfg.enableOvrPlatformShim)
    }

    @Test
    fun `parseVirtualDisplayPackage extracts valid package names only`() {
        assertEquals("com.bb.Anemirror", ConfigContract.parseVirtualDisplayPackage("NS_APP[com.bb.Anemirror]"))
        assertNull(ConfigContract.parseVirtualDisplayPackage("NS_INPUT_METHOD"))
        assertNull(ConfigContract.parseVirtualDisplayPackage("NS_APP[]"))
        assertNull(ConfigContract.parseVirtualDisplayPackage("NS_APP[invalid pkg]"))
        assertNull(ConfigContract.parseVirtualDisplayPackage(null))
    }
}
