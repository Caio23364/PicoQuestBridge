package com.picoquest.bridge.ui.screens

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.assertIsOff
import androidx.compose.ui.test.assertIsOn
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextInput
import com.picoquest.bridge.data.AppEntry
import com.picoquest.bridge.data.ColorSpaceMode
import com.picoquest.bridge.data.ControllerInputSource
import com.picoquest.bridge.data.InputRemapConfig
import com.picoquest.bridge.data.LogEntry
import com.picoquest.bridge.data.LogLevel
import com.picoquest.bridge.data.PackageConfig
import com.picoquest.bridge.data.PassthroughMode
import com.picoquest.bridge.data.SpaceWarpMode
import com.picoquest.bridge.data.SpoofProfile
import com.picoquest.bridge.data.UpscalerMode
import com.picoquest.bridge.data.SystemStatus
import com.picoquest.bridge.ui.theme.PicoQuestBridgeTheme
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [34])
class ComposeScreensTest {

    @get:Rule
    val composeTestRule = createComposeRule()

    private val sampleApps = listOf(
        AppEntry(
            packageName = "com.roblox.client",
            appName = "Roblox",
            versionName = "2.749",
            isQuestApp = true,
            detectedLibs = listOf("libopenxr_loader.so", "libovrplatformloader.so"),
            config = PackageConfig(enabled = true, targetRefreshRate = 90)
        ),
        AppEntry(
            packageName = "com.example.utility",
            appName = "File Manager",
            versionName = "1.2",
            isQuestApp = false,
            detectedLibs = emptyList(),
            config = PackageConfig(enabled = false)
        )
    )

    @Test
    fun appListScreen_searchAndFilterChips_filterItemsAndClearRestores() {
        composeTestRule.setContent {
            PicoQuestBridgeTheme {
                AppListScreen(
                    apps = sampleApps,
                    status = SystemStatus(hasRoot = true, zygiskModuleActive = true, xposedModuleActive = true),
                    isLoading = false,
                    bridgeEnabled = true,
                    onToggleBridge = {},
                    onToggleApp = { _, _ -> },
                    onOpenConfig = {},
                    onLaunchApp = {}
                )
            }
        }

        composeTestRule.onNodeWithText("Roblox").assertIsDisplayed()
        composeTestRule.onNodeWithText("File Manager").assertIsDisplayed()

        // Filter to Quest apps only
        composeTestRule.onNodeWithText("Quest (1)").performClick()
        composeTestRule.onNodeWithText("Roblox").assertIsDisplayed()
        composeTestRule.onNodeWithText("File Manager").assertDoesNotExist()

        // Search for something that matches nothing -> shows empty state + Clear filters button
        composeTestRule.onNodeWithTag("app_search_input").performTextInput("NonExistentGame")
        composeTestRule.onNodeWithText("No apps match your current filters.").assertIsDisplayed()
        composeTestRule.onNodeWithText("Clear filters").performClick()

        composeTestRule.onNodeWithText("Roblox").assertIsDisplayed()
        composeTestRule.onNodeWithText("File Manager").assertIsDisplayed()
    }

    @Test
    fun appListScreen_callbacksFireWithExpectedAppAndState() {
        var toggledBridge: Boolean? = null
        var toggledPkg: String? = null
        var toggledAppState: Boolean? = null
        var launchedPkg: String? = null
        var configuredPkg: String? = null

        composeTestRule.setContent {
            PicoQuestBridgeTheme {
                AppListScreen(
                    apps = sampleApps,
                    status = SystemStatus(hasRoot = true, zygiskModuleActive = true, xposedModuleActive = false),
                    isLoading = false,
                    bridgeEnabled = true,
                    onToggleBridge = { toggledBridge = it },
                    onToggleApp = { app, enabled ->
                        toggledPkg = app.packageName
                        toggledAppState = enabled
                    },
                    onOpenConfig = { configuredPkg = it.packageName },
                    onLaunchApp = { launchedPkg = it.packageName }
                )
            }
        }

        // Vector inactive banner should be visible when xposedModuleActive = false
        composeTestRule.onNodeWithText(
            "Vector/Xposed inactive: enable PicoQuestBridge in Vector and select target games in its scope to enable Java/Entitlement spoofing."
        ).assertIsDisplayed()

        composeTestRule.onNodeWithTag("bridge_master_switch").assertIsOn().performClick()
        assertEquals(false, toggledBridge)

        composeTestRule.onNodeWithTag("switch_com.example.utility").assertIsOff().performClick()
        assertEquals("com.example.utility", toggledPkg)
        assertEquals(true, toggledAppState)

        composeTestRule.onNodeWithContentDescription("Launch Roblox").performClick()
        assertEquals("com.roblox.client", launchedPkg)

        composeTestRule.onNodeWithContentDescription("Configure Roblox").performClick()
        assertEquals("com.roblox.client", configuredPkg)
    }

    @Test
    fun diagnosticsScreen_filtersLogsByLevelAndInvokesActions() {
        val sampleLogs = listOf(
            LogEntry("12:00:01.000", LogLevel.INFO, "System", "Started", "12:00:01.000 [INFO] Started"),
            LogEntry("12:00:02.000", LogLevel.ERROR, "Zygisk", "Failed hook", "12:00:02.000 [ERROR] Failed hook"),
            LogEntry("12:00:03.000", LogLevel.HOOK, "Xposed", "Spoofed model", "12:00:03.000 [HOOK] Spoofed model")
        )
        var refreshed = false
        var cleared = false
        var copiedCount = -1

        composeTestRule.setContent {
            PicoQuestBridgeTheme {
                DiagnosticsScreen(
                    status = SystemStatus(
                        hasRoot = true,
                        zygiskModuleActive = true,
                        xposedModuleActive = true,
                        picoOsVersion = "5.9.0",
                        settingsSyncGeneration = "123456"
                    ),
                    logs = sampleLogs,
                    fileLogEnabled = true,
                    onToggleFileLog = {},
                    onRefresh = { refreshed = true },
                    onClearLogs = { cleared = true },
                    onLogsCopied = { copiedCount = it }
                )
            }
        }

        composeTestRule.onNodeWithText("ALL (3)").assertIsDisplayed()
        composeTestRule.onNodeWithText("ERROR (1)").performClick()

        composeTestRule.onNodeWithText("12:00:02.000 [ERROR] Failed hook").assertIsDisplayed()
        composeTestRule.onNodeWithText("12:00:01.000 [INFO] Started").assertDoesNotExist()

        composeTestRule.onNodeWithText("Copy").performClick()
        assertEquals(1, copiedCount)

        composeTestRule.onNodeWithText("Refresh").performClick()
        assertTrue(refreshed)

        composeTestRule.onNodeWithText("Clear").performClick()
        assertTrue(cleared)
    }

    @Test
    fun gameConfigSheetContent_editsProfileResetAndSaves() {
        var savedConfig: PackageConfig? = null
        val app = sampleApps.first().copy(
            config = PackageConfig(
                enabled = true,
                spoofProfile = SpoofProfile.QUEST_2,
                controllerPitchOffsetDeg = 15f,
                inputRemap = InputRemapConfig(swapHands = true, triggerSource = ControllerInputSource.GRIP)
            )
        )

        composeTestRule.setContent {
            PicoQuestBridgeTheme {
                GameConfigSheetContent(
                    app = app,
                    onDismiss = {},
                    onSave = { savedConfig = it }
                )
            }
        }

        // Select Quest 1 profile (at top of sheet)
        composeTestRule.onNodeWithText("Quest 1 (monterey)").performScrollTo().performClick()

        // Reset input remapping, then collapse and re-expand per-button remapping section (AnimatedVisibility)
        composeTestRule.onNodeWithTag("reset_input_remap_button").performScrollTo().performClick()
        composeTestRule.onNodeWithTag("per_button_remap_toggle").performScrollTo().performClick()
        composeTestRule.onNodeWithText("Trigger receives:").assertDoesNotExist()
        composeTestRule.onNodeWithTag("per_button_remap_toggle").performScrollTo().performClick()
        composeTestRule.onNodeWithText("Trigger receives:").performScrollTo().assertIsDisplayed()

        // Reset pose offsets
        composeTestRule.onNodeWithTag("reset_pose_offsets_button").performScrollTo().performClick()

        // Scroll vertical container past the OpenXR refresh-rate row, then select 72 Hz
        composeTestRule.onNodeWithText("Emulate Foveated Rendering").performScrollTo()
        composeTestRule.onNodeWithText("72 Hz").performClick()

        composeTestRule.onNodeWithText("Save").performScrollTo().performClick()
        composeTestRule.waitForIdle()

        val result = savedConfig!!
        assertEquals(SpoofProfile.QUEST_1, result.spoofProfile)
        assertEquals(72, result.targetRefreshRate)
        assertFalse(result.inputRemap.swapHands)
        assertEquals(ControllerInputSource.DEFAULT, result.inputRemap.triggerSource)
        assertEquals(0f, result.controllerPitchOffsetDeg)
    }

    @Test
    fun gameConfigSheetContent_editsCompatibilitySectionsAndSaves() {
        var savedConfig: PackageConfig? = null
        composeTestRule.setContent {
            PicoQuestBridgeTheme {
                GameConfigSheetContent(
                    app = sampleApps.first(),
                    onDismiss = {},
                    onSave = { savedConfig = it }
                )
            }
        }

        composeTestRule.onNodeWithTag("config_section_graphics").performScrollTo().performClick()
        composeTestRule.onNodeWithTag("config_composition_layers").performScrollTo().assertIsOn()
            .performClick()
        composeTestRule.onNodeWithTag("config_color_space_quest_2").performScrollTo().assertIsDisplayed().performClick()
        composeTestRule.onNodeWithTag("config_upscaler_fsr_1_easu_rcas").performScrollTo().performClick()
        composeTestRule.onNodeWithTag("config_resolution_scale").performScrollTo().performClick()
        composeTestRule.onNodeWithTag("config_upscaler_sharpness").performScrollTo().performClick()
        composeTestRule.onNodeWithTag("config_space_warp_compat_emulate").performScrollTo().performClick()

        composeTestRule.onNodeWithTag("config_section_mixed_reality").performScrollTo().performClick()
        composeTestRule.onNodeWithTag("config_passthrough_mode_force_on").performScrollTo().performClick()
        composeTestRule.onNodeWithTag("config_enable_spatial_scene").performScrollTo().assertIsOn()
            .performClick()

        composeTestRule.onNodeWithTag("config_section_tracking").performScrollTo().performClick()
        composeTestRule.onNodeWithTag("config_hand_tracking").performScrollTo().assertIsOn()
            .performClick()
        composeTestRule.onNodeWithTag("config_controller_hand_fallback").performScrollTo()
            .performClick()
        composeTestRule.onNodeWithTag("config_haptic_pcm").performScrollTo().assertIsOn()
            .performClick()
        composeTestRule.onNodeWithTag("config_social_tracking").performScrollTo().assertIsOn()
            .performClick()

        composeTestRule.onNodeWithTag("config_section_platform").performScrollTo().performClick()
        composeTestRule.onNodeWithTag("config_ovr_platform_shim").performScrollTo().assertIsOn()
            .performClick()
        composeTestRule.onNodeWithText("Save").performScrollTo().performClick()
        composeTestRule.waitForIdle()

        val result = savedConfig!!
        assertEquals(ColorSpaceMode.QUEST_2, result.colorSpaceMode)
        assertEquals(UpscalerMode.FSR_1_EASU_RCAS, result.upscalerMode)
        assertEquals(SpaceWarpMode.COMPAT_EMULATE, result.spaceWarpMode)
        assertEquals(PassthroughMode.FORCE_ON, result.passthroughMode)
        assertFalse(result.emulateCompositionLayers)
        assertFalse(result.enableSpatialScene)
        assertFalse(result.emulateHandTrackingExt)
        assertTrue(result.controllerHandFallback)
        assertFalse(result.emulateHapticPcm)
        assertFalse(result.emulateSocialTracking)
        assertFalse(result.enableOvrPlatformShim)
        assertTrue(result.resolutionScale > 0.5f)
        assertTrue(result.upscalerSharpness > 0f)
    }

    @Test
    fun appListScreen_launchAndToggleCallbacksReceiveUpdatedAppEntry() {
        var appsState by mutableStateOf(sampleApps)
        var launchedApp: AppEntry? = null
        var toggledApp: AppEntry? = null

        composeTestRule.setContent {
            PicoQuestBridgeTheme {
                AppListScreen(
                    apps = appsState,
                    status = SystemStatus(hasRoot = true, zygiskModuleActive = true, xposedModuleActive = true),
                    isLoading = false,
                    bridgeEnabled = true,
                    onToggleBridge = {},
                    onToggleApp = { app, _ -> toggledApp = app },
                    onOpenConfig = {},
                    onLaunchApp = { app -> launchedApp = app }
                )
            }
        }

        // Update File Manager entry after initial composition (simulates toggling + editing config)
        val updatedEntry = sampleApps[1].copy(
            config = PackageConfig(enabled = true, spoofProfile = SpoofProfile.QUEST_3, targetRefreshRate = 120)
        )
        appsState = listOf(sampleApps[0], updatedEntry)
        composeTestRule.waitForIdle()

        composeTestRule.onNodeWithContentDescription("Launch File Manager").performClick()
        assertEquals(updatedEntry, launchedApp)

        composeTestRule.onNodeWithTag("switch_com.example.utility").assertIsOn().performClick()
        assertEquals(updatedEntry, toggledApp)
    }

    @Test
    fun gameConfigSheetContent_disablesUpscalerSlidersWhenOffAndEnablesWhenActive() {
        composeTestRule.setContent {
            PicoQuestBridgeTheme {
                GameConfigSheetContent(
                    app = sampleApps.first().copy(
                        config = PackageConfig(enabled = true, upscalerMode = UpscalerMode.OFF)
                    ),
                    onDismiss = {},
                    onSave = {}
                )
            }
        }

        composeTestRule.onNodeWithTag("config_section_graphics").performScrollTo().performClick()
        composeTestRule.onNodeWithTag("config_resolution_scale").performScrollTo().assertIsNotEnabled()
        composeTestRule.onNodeWithTag("config_upscaler_sharpness").performScrollTo().assertIsNotEnabled()

        composeTestRule.onNodeWithTag("config_upscaler_sgsr_v1").performScrollTo().performClick()
        composeTestRule.onNodeWithTag("config_resolution_scale").performScrollTo().assertIsEnabled()
        composeTestRule.onNodeWithTag("config_upscaler_sharpness").performScrollTo().assertIsEnabled()
    }
}
