package com.picoquest.bridge.xposed

import com.picoquest.bridge.data.ConfigContract
import com.picoquest.bridge.data.PackageConfig
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class ConfigSnapshotResolverTest {

    private class FakeSources : ConfigSources {
        var settingsGeneration: String? = null
        var settingsConfig: String? = null
        var settingsDisabled: Boolean? = null
        var settingsFileLog: Boolean? = null
        var prefsConfig: String? = null
        var prefsEnabledSet: Set<String>? = null
        var prefsDisabled: Boolean? = null
        var prefsFileLog: Boolean? = null
        val fileConfigs = mutableMapOf<String, String?>()
        val existingFiles = mutableSetOf<String>()
        val fileTexts = mutableMapOf<String, String?>()

        var configReads = 0
        override fun readSettingsGeneration(): String? = settingsGeneration
        override fun readSettingsConfig(): String? {
            configReads++
            return settingsConfig
        }
        override fun readSettingsDisabled(): Boolean? = settingsDisabled
        override fun readSettingsFileLog(): Boolean? = settingsFileLog
        override fun readXposedPrefsConfig(): String? = prefsConfig
        override fun readXposedPrefsEnabledSet(): Set<String>? = prefsEnabledSet
        override fun readXposedPrefsDisabled(): Boolean? = prefsDisabled
        override fun readXposedPrefsFileLog(): Boolean? = prefsFileLog
        override fun readFileConfig(path: String): String? = fileConfigs[path]
        override fun fileExists(path: String): Boolean = path in existingFiles
        override fun readFileText(path: String): String? = fileTexts[path]
    }

    @Test
    fun `settings global takes priority over XSharedPreferences and files`() {
        val sources = FakeSources().apply {
            settingsConfig = ConfigContract.encodeCompact(
                mapOf("com.settings.app" to PackageConfig(enabled = true))
            )
            prefsConfig = ConfigContract.encodeCompact(
                mapOf("com.prefs.app" to PackageConfig(enabled = true))
            )
            fileConfigs[ConfigSnapshotResolver.PRIMARY_CONFIG_PATH] = ConfigContract.encodeCompact(
                mapOf("com.file.app" to PackageConfig(enabled = true))
            )
        }
        val resolver = ConfigSnapshotResolver(sources, elapsedRealtimeMs = { 1000L })
        val snap = resolver.snapshot()
        assertEquals(ConfigSnapshotResolver.SOURCE_SETTINGS_GLOBAL, snap.source)
        assertEquals(setOf("com.settings.app"), snap.configs.keys)
    }

    @Test
    fun `empty json object in settings global does not fall through to stale XSharedPreferences`() {
        val sources = FakeSources().apply {
            settingsConfig = "{}"
            prefsConfig = ConfigContract.encodeCompact(
                mapOf("com.stale.app" to PackageConfig(enabled = true))
            )
        }
        val resolver = ConfigSnapshotResolver(sources, elapsedRealtimeMs = { 1000L })
        val snap = resolver.snapshot()
        assertEquals(ConfigSnapshotResolver.SOURCE_SETTINGS_GLOBAL, snap.source)
        assertTrue(snap.configs.isEmpty())
    }

    @Test
    fun `bridgeDisabled in settings global overrides enabled apps`() {
        val sources = FakeSources().apply {
            settingsConfig = ConfigContract.encodeCompact(
                mapOf("com.bb.Anemirror" to PackageConfig(enabled = true))
            )
            settingsDisabled = true
            prefsDisabled = false
        }
        val resolver = ConfigSnapshotResolver(sources, elapsedRealtimeMs = { 1000L })
        val snap = resolver.snapshot()
        assertTrue(snap.bridgeDisabled)
        assertTrue(snap.configs.containsKey("com.bb.Anemirror"))
    }

    @Test
    fun `monotonic 400ms throttle caches snapshot within window and refreshes after`() {
        var nowMs = 1000L
        val sources = FakeSources().apply {
            settingsGeneration = "1"
            settingsConfig = ConfigContract.encodeCompact(
                mapOf("com.first.app" to PackageConfig(enabled = true))
            )
        }
        val resolver = ConfigSnapshotResolver(sources, elapsedRealtimeMs = { nowMs }, probeIntervalMs = 400L)

        val first = resolver.snapshot()
        assertEquals(setOf("com.first.app"), first.configs.keys)

        sources.settingsGeneration = "2"
        sources.settingsConfig = ConfigContract.encodeCompact(
            mapOf("com.second.app" to PackageConfig(enabled = true))
        )
        nowMs = 1399L
        val cached = resolver.snapshot()
        assertEquals(setOf("com.first.app"), cached.configs.keys)

        nowMs = 1400L
        val refreshed = resolver.snapshot()
        assertEquals(setOf("com.second.app"), refreshed.configs.keys)
        assertNotEquals(first.generationKey, refreshed.generationKey)
    }

    @Test
    fun `retains stale snapshot when all sources fail transiently and calls onStaleRetained once`() {
        var nowMs = 1000L
        var staleCount = 0
        val sources = FakeSources().apply {
            settingsConfig = ConfigContract.encodeCompact(
                mapOf("com.bb.Anemirror" to PackageConfig(enabled = true))
            )
        }
        val resolver = ConfigSnapshotResolver(
            sources = sources,
            elapsedRealtimeMs = { nowMs },
            probeIntervalMs = 400L,
            onStaleRetained = { staleCount++ }
        )

        val initial = resolver.snapshot()
        assertEquals(setOf("com.bb.Anemirror"), initial.configs.keys)

        sources.settingsConfig = null
        nowMs = 1500L
        val retained1 = resolver.snapshot()
        assertEquals(setOf("com.bb.Anemirror"), retained1.configs.keys)
        assertEquals(1, staleCount)

        nowMs = 2000L
        val retained2 = resolver.snapshot()
        assertEquals(setOf("com.bb.Anemirror"), retained2.configs.keys)
        assertEquals(1, staleCount)
    }

    @Test
    fun `generationKey changes on toggle and generation bump`() {
        var nowMs = 1000L
        val sources = FakeSources().apply {
            settingsGeneration = "100"
            settingsDisabled = false
            settingsConfig = "{}"
        }
        val resolver = ConfigSnapshotResolver(sources, elapsedRealtimeMs = { nowMs }, probeIntervalMs = 400L)
        val snap1 = resolver.snapshot()

        sources.settingsDisabled = true
        nowMs = 1500L
        val snap2 = resolver.snapshot()
        assertFalse(snap1.bridgeDisabled)
        assertTrue(snap2.bridgeDisabled)
        assertNotEquals(snap1.generationKey, snap2.generationKey)

        sources.settingsGeneration = "101"
        nowMs = 2000L
        val snap3 = resolver.snapshot()
        assertNotEquals(snap2.generationKey, snap3.generationKey)
    }

    @Test
    fun `unchanged settings generation skips redundant JSON reads after probe interval`() {
        var nowMs = 1000L
        val sources = FakeSources().apply {
            settingsGeneration = "500"
            settingsDisabled = false
            settingsConfig = ConfigContract.encodeCompact(
                mapOf("com.bb.Anemirror" to PackageConfig(enabled = true))
            )
        }
        val resolver = ConfigSnapshotResolver(sources, elapsedRealtimeMs = { nowMs }, probeIntervalMs = 400L)

        val first = resolver.snapshot()
        assertEquals(setOf("com.bb.Anemirror"), first.activePackages)
        assertEquals(1, sources.configReads)

        // Advance beyond 400ms without changing settingsGeneration: must reuse decoded configs without reading JSON again.
        nowMs = 1600L
        val second = resolver.snapshot()
        assertEquals(setOf("com.bb.Anemirror"), second.activePackages)
        assertEquals(1, sources.configReads)

        // Bump generation: must read new JSON.
        sources.settingsGeneration = "501"
        sources.settingsConfig = ConfigContract.encodeCompact(
            mapOf("com.new.game" to PackageConfig(enabled = true))
        )
        nowMs = 2200L
        val third = resolver.snapshot()
        assertEquals(setOf("com.new.game"), third.activePackages)
        assertEquals(2, sources.configReads)
    }
}
