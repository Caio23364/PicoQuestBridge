package com.picoquest.bridge.xposed

import com.picoquest.bridge.data.PackageConfig
import com.picoquest.bridge.data.SpoofProfile
import kotlinx.serialization.json.Json
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class MetaOsCatalogTest {

    @Test
    fun findsCoreQuest2PackagesAndRejectsNonMetaPackages() {
        val horizon = MetaOsCatalog.findPackage("com.oculus.horizon")
        assertNotNull(horizon)
        assertEquals("210.0.0.165.542", horizon?.versionName)

        val hzSvc = MetaOsCatalog.findPackage("horizon.platform.service")
        assertNotNull(hzSvc)
        assertTrue(hzSvc!!.exportedServices.contains("horizon.platform.service.HzPlatformService"))

        val ocms = MetaOsCatalog.findPackage("com.oculus.ocms")
        assertNotNull(ocms)
        assertTrue(ocms!!.exportedAuthorities.contains("com.oculus.ocms.publiclibrary"))

        // Unknown com.oculus.* package gets synthetic fallback
        assertNotNull(MetaOsCatalog.findPackage("com.oculus.future_service"))

        // Non-Meta packages must never be spoofed
        assertNull(MetaOsCatalog.findPackage("com.android.settings"))
        assertNull(MetaOsCatalog.findPackage("com.pico.xr.openxr_runtime"))
        assertNull(MetaOsCatalog.findPackage("com.picoquest.bridge"))
    }

    @Test
    fun resolvesServicesByComponentActionAndPackage() {
        assertEquals(
            "com.oculus.horizon" to "com.oculus.horizon.service.OVRService",
            MetaOsCatalog.resolveServiceComponent(
                "com.oculus.horizon",
                "com.oculus.horizon.service.OVRService",
                null
            )
        )
        assertEquals(
            "horizon.platform.service" to "horizon.platform.service.HzPlatformService",
            MetaOsCatalog.resolveServiceComponent(
                null,
                null,
                "horizon.platform.service.HzPlatformService"
            )
        )
        assertEquals(
            "com.oculus.ocms" to "com.oculus.ocms.am.service.AppManagerService",
            MetaOsCatalog.resolveServiceComponent(
                null,
                null,
                "com.oculus.ocms.am.service.AppManagerService.BIND"
            )
        )
        assertNull(
            MetaOsCatalog.resolveServiceComponent(
                "com.google.android.gms",
                "com.google.android.gms.SomeService",
                "com.google.android.gms.ACTION"
            )
        )
    }

    @Test
    fun resolvesQuest2AuthoritiesFeaturesAndPermissionsSafely() {
        assertEquals("com.oculus.horizon", MetaOsCatalog.findAuthority("com.oculus.horizon")?.packageName)
        assertEquals("com.oculus.horizon", MetaOsCatalog.findAuthority("com.oculus.horizon.platformsdk")?.packageName)
        assertEquals("com.oculus.ocms", MetaOsCatalog.findAuthority("com.oculus.ocms.publiclibrary")?.packageName)
        assertNull(MetaOsCatalog.findAuthority("settings"))
        assertNull(MetaOsCatalog.findAuthority("com.pico.provider"))

        assertTrue(MetaOsCatalog.hasSimulatedFeature("oculus.hardware.standalone_vr"))
        assertTrue(MetaOsCatalog.hasSimulatedFeature("oculus.software.handtracking"))
        assertTrue(MetaOsCatalog.hasSimulatedFeature("horizonos.software.horizon_os"))
        assertTrue(MetaOsCatalog.hasSimulatedFeature("oculus.software.vr.app.hybrid", 2))
        assertFalse(MetaOsCatalog.hasSimulatedFeature("oculus.software.vr.app.hybrid", 3))
        assertTrue(MetaOsCatalog.hasSimulatedFeature("oculus.software.eye_tracking"))
        assertTrue(MetaOsCatalog.hasSimulatedFeature("oculus.software.face_tracking"))
        assertTrue(MetaOsCatalog.hasSimulatedFeature("oculus.software.body_tracking"))
        assertTrue(MetaOsCatalog.hasSimulatedFeature("oculus.software.anchors"))
        assertTrue(MetaOsCatalog.hasSimulatedFeature("oculus.software.scene"))
        assertTrue(MetaOsCatalog.hasSimulatedFeature("oculus.software.passthrough"))
        assertFalse(MetaOsCatalog.hasSimulatedFeature("android.hardware.telephony"))

        assertTrue(MetaOsCatalog.isSimulatedPermission("com.oculus.permission.HAND_TRACKING"))
        assertTrue(MetaOsCatalog.isSimulatedPermission("com.oculus.permission.BODY_TRACKING"))
        assertTrue(MetaOsCatalog.isSimulatedPermission("horizonos.permission.USE_SCENE"))
        assertTrue(MetaOsCatalog.isSimulatedPermission("org.khronos.openxr.permission.OPENXR"))
        assertFalse(MetaOsCatalog.isSimulatedPermission("android.permission.CAMERA"))
        assertFalse(MetaOsCatalog.isSimulatedPermission("android.permission.RECORD_AUDIO"))
    }

    @Test
    fun systemPropertiesMatchProfileAndDisabledIsEmpty() {
        val q3 = MetaOsCatalog.systemPropertiesFor(SpoofProfile.QUEST_3)
        assertEquals("oculus", q3["ro.product.brand"])
        assertEquals("Oculus", q3["ro.product.manufacturer"])
        assertEquals("Quest 3", q3["ro.product.model"])
        assertEquals("eureka", q3["ro.product.device"])
        assertEquals("kalama", q3["ro.product.board"])
        assertEquals(MetaOsCatalog.QUEST3_FINGERPRINT, q3["ro.build.fingerprint"])
        assertEquals("160", q3["ro.ovr.os.api.version"])
        assertEquals("210", q3["ro.vros.build.version"])

        val q2 = MetaOsCatalog.systemPropertiesFor(SpoofProfile.QUEST_2)
        assertEquals("Oculus", q2["ro.product.manufacturer"])
        assertEquals("Quest 2", q2["ro.product.model"])
        assertEquals("hollywood", q2["ro.product.device"])
        assertEquals("160", q2["ro.ovr.os.api.version"])
        assertEquals("210", q2["ro.vros.build.version"])

        val q1 = MetaOsCatalog.systemPropertiesFor(SpoofProfile.QUEST_1)
        assertEquals("Quest", q1["ro.product.model"])
        assertEquals("monterey", q1["ro.product.device"])
        assertEquals(MetaOsCatalog.QUEST1_FINGERPRINT, q1["ro.build.fingerprint"])
        assertNotEquals(MetaOsCatalog.QUEST2_FINGERPRINT, MetaOsCatalog.QUEST1_FINGERPRINT)
        assertEquals(MetaOsCatalog.QUEST1_OS_API_VERSION.toString(), q1["ro.ovr.os.api.version"])
        assertEquals(MetaOsCatalog.QUEST1_VROS_BUILD_VERSION.toString(), q1["ro.vros.build.version"])

        assertTrue(MetaOsCatalog.systemPropertiesFor(SpoofProfile.DISABLED).isEmpty())
    }

    @Test
    fun packageConfigDefaultsSimulateMetaServicesTrueForLegacyJson() {
        val json = Json { ignoreUnknownKeys = true }
        val legacy = json.decodeFromString<PackageConfig>("""{"enabled":true,"spoofProfile":"QUEST_2"}""")
        assertTrue(legacy.simulateMetaServices)

        val disabled = json.decodeFromString<PackageConfig>("""{"enabled":true,"simulateMetaServices":false}""")
        assertFalse(disabled.simulateMetaServices)
    }
}
