package com.picoquest.bridge.xposed

import com.picoquest.bridge.data.SpoofProfile

/**
 * Pure-Kotlin catalog of Meta Quest 2 Horizon OS (build 52371960020200150 / v210)
 * packages, exported services, ContentProvider authorities, system features,
 * permissions, and build properties.
 */
object MetaOsCatalog {

    const val VIRTUAL_USER_ID_LONG = 100000000000001L
    const val VIRTUAL_USER_ID = "100000000000001"
    const val VIRTUAL_USER_NAME = "PicoQuestUser"
    const val VIRTUAL_USER_EMAIL = "user@picoquest.local"
    // Synthetic offline placeholders for Meta service simulation (not real credentials).
    const val VIRTUAL_ACCESS_TOKEN = "OC|pqb_simulated_access_token_0001"
    const val VIRTUAL_DEVICE_TOKEN = "OC|pqb_simulated_device_token_0001"
    const val VIRTUAL_ATTESTATION_TOKEN = "pqb_simulated_integrity_attestation"
    const val QUEST3_OS_API_VERSION = 160
    const val QUEST3_VROS_BUILD_VERSION = 210
    const val QUEST2_OS_API_VERSION = 160
    const val QUEST2_VROS_BUILD_VERSION = 210
    const val QUEST1_OS_API_VERSION = 66
    const val QUEST1_VROS_BUILD_VERSION = 50
    const val QUEST3_FINGERPRINT =
        "oculus/eureka/eureka:14/UP1A.231005.007.A1/52371960020200150:user/release-keys"
    const val QUEST2_FINGERPRINT =
        "oculus/hollywood/hollywood:14/UP1A.231005.007.A1/52371960020200150:user/release-keys"
    const val QUEST1_FINGERPRINT =
        "oculus/monterey/monterey:10/QQ3A.200805.001/49873380005100150:user/release-keys"

    data class SimulatedPackageSpec(
        val packageName: String,
        val versionName: String,
        val versionCode: Int,
        val targetSdkVersion: Int = 34,
        val exportedServices: List<String> = emptyList(),
        val exportedAuthorities: List<String> = emptyList(),
        val handledActions: List<String> = emptyList()
    )

    val SIMULATED_PACKAGES: List<SimulatedPackageSpec> = listOf(
        SimulatedPackageSpec(
            packageName = "com.oculus.horizon",
            versionName = "210.0.0.165.542",
            versionCode = 1127803477,
            exportedServices = listOf(
                "com.oculus.horizon.service.OVRService",
                "com.oculus.horizon.service.SDKLoggingService",
                "com.oculus.horizon.service.ODHInterfaceService",
                "com.oculus.auth.service.AuthService",
                "com.oculus.auth.service.AuthService2",
                "com.oculus.auth.service.AuthServicePermissionProtected",
                "com.oculus.auth.keeperservice.AuthKeeperRegistryService",
                "com.facebook.mobileconfigservice.service.MobileConfigService",
                "com.oculus.horizon.platform.TryBeforeYouBuyAchievementService"
            ),
            exportedAuthorities = listOf(
                "com.oculus.horizon",
                "com.oculus.horizon.platformsdk",
                "com.oculus.horizon.gatekeeper",
                "com.oculus.horizon.deviceconfig",
                "com.oculus.horizon.sso",
                "com.oculus.horizon.linkedaccounts",
                "com.oculus.horizon.fbconnect",
                "com.oculus.horizon.parties",
                "com.oculus.horizon.social",
                "com.oculus.auth.control",
                "com.oculus.auth.authenticator.control",
                "com.facebook.mobileconfigservice.contentprovider"
            ),
            handledActions = listOf(
                "com.oculus.horizon.service.OVRService",
                "com.oculus.auth.ACTION_LOGIN",
                "com.oculus.auth.ACTION_FETCH_DEVICE_SCOPED_CREDENTIALS",
                "com.oculus.auth.ACTION_FETCH_HORIZON_DEVICE_SCOPED_CREDENTIALS"
            )
        ),
        SimulatedPackageSpec(
            packageName = "horizon.platform.service",
            versionName = "210.0.0.162.1635",
            versionCode = 1127835755,
            exportedServices = listOf(
                "horizon.platform.service.HzPlatformService"
            ),
            handledActions = listOf(
                "horizon.platform.service.HzPlatformService",
                "horizon.platform.service.provider.action.HZ_PLATFORM_SERVICE_PROVIDER"
            )
        ),
        SimulatedPackageSpec(
            packageName = "horizon.platform.providers",
            versionName = "210.0.0.165.1639",
            versionCode = 1127803145,
            exportedServices = listOf(
                "horizon.platform.service.entitlements.EntitlementsServiceProvider",
                "horizon.platform.service.application.ApplicationServiceProvider",
                "horizon.platform.service.applicationlifecycle.ApplicationLifecycleServiceProvider",
                "horizon.platform.service.achievements.AchievementsServiceProvider",
                "horizon.platform.service.assetfile.AssetFileServiceProvider",
                "horizon.platform.service.avatar.AvatarServiceProvider",
                "horizon.platform.service.deviceapplicationintegrity.DeviceApplicationIntegrityServiceProvider",
                "horizon.platform.service.grouppresence.GroupPresenceServiceProvider",
                "horizon.platform.service.iap.IapServiceProvider",
                "horizon.platform.service.inappanalytics.InAppAnalyticsServiceProvider",
                "horizon.platform.service.languagepack.LanguagePackServiceProvider",
                "horizon.platform.service.notifications.NotificationsServiceProvider",
                "horizon.platform.service.pushnotification.PushNotificationServiceProvider",
                "horizon.platform.service.rateandreview.RateAndReviewServiceProvider",
                "horizon.platform.service.abusereport.AbuseReportServiceProvider"
            )
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.ocms",
            versionName = "1049.0.0.167.1665",
            versionCode = 585115108,
            exportedServices = listOf(
                "com.oculus.ocms.am.service.AppManagerService",
                "com.oculus.ocms.maui.MauiAppManagerService",
                "com.oculus.ocms.locationservices.LocationService",
                "com.oculus.ocms.installer2.service.OcmsObbMoveService"
            ),
            exportedAuthorities = listOf(
                "com.oculus.ocms.library",
                "com.oculus.ocms.publiclibrary",
                "com.oculus.ocms.image2"
            ),
            handledActions = listOf(
                "com.oculus.ocms.am.service.AppManagerService.BIND"
            )
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.vrshell",
            versionName = "210.0.0.503.539",
            versionCode = 1128106058,
            exportedServices = listOf(
                "com.oculus.vrshell.ShellService",
                "com.oculus.vrshell.ShellSpatialWindowManagerService",
                "com.oculus.vrshell.privateipc.SystemActionIPCService",
                "com.oculus.vrshell.privateipc.LifecycleActionIPCService"
            ),
            exportedAuthorities = listOf(
                "com.oculus.vrshell.parties",
                "com.oculus.vrshell.social"
            ),
            handledActions = listOf(
                "com.oculus.vrshell.SHELL_MAIN"
            )
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.guardian",
            versionName = "210.0.0.244.542",
            versionCode = 1128058339,
            exportedServices = listOf(
                "com.oculus.vrguardianservice.VrGuardianService"
            ),
            handledActions = listOf(
                "horizonos.app.guardian.GuardianPluginService"
            )
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.bodyapiservice",
            versionName = "210.0.0.165.1640",
            versionCode = 1127817869,
            exportedServices = listOf(
                "com.oculus.bodyapiservice.BodyApiService",
                "com.oculus.eyetrackingservice.EyeTrackingService"
            )
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.userserver2",
            versionName = "210.0.0.166.1652",
            versionCode = 772707469,
            exportedServices = listOf(
                "com.oculus.userserver.managerservice.OculusUserManagerServiceStable",
                "com.oculus.userserver.managerservice.receivers.OculusUserManagerIntentService"
            ),
            exportedAuthorities = listOf(
                "com.oculus.userserver.sharingmanager"
            )
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.identitymanagement.service",
            versionName = "210.0.0.124.1639",
            versionCode = 1127380855,
            exportedServices = listOf(
                "com.oculus.identitymanagement.service.IdentityManagementService"
            ),
            exportedAuthorities = listOf(
                "com.oculus.identitymanagement.capabilities.contentprovider"
            ),
            handledActions = listOf(
                "com.oculus.identitymanagement.action.IDENTITY_MANAGEMENT"
            )
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.deviceauthserver",
            versionName = "14",
            versionCode = 34,
            exportedServices = listOf(
                "com.oculus.deviceauthserver.DeviceAuthService",
                "com.oculus.devicecertservice.DeviceRegistrationService"
            )
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.companion.server",
            versionName = "14",
            versionCode = 34,
            exportedServices = listOf(
                "com.oculus.companion.server.CompanionService"
            )
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.socialplatform",
            versionName = "294.0.0.3.216",
            versionCode = 505000927,
            exportedServices = listOf(
                "com.oculus.messenger.service.MessengerService",
                "com.oculus.panelapp.people.badging.PeopleBadgingService"
            ),
            exportedAuthorities = listOf(
                "com.oculus.socialplatform.friendlist",
                "com.oculus.socialplatform.parties",
                "com.oculus.socialplatform.social",
                "com.oculus.socialplatform.partiesapi",
                "com.oculus.socialplatform.messenger.service.provider",
                "com.oculus.socialplatform.messengervraccounts"
            )
        ),
        SimulatedPackageSpec(
            packageName = "com.facebook.spatial_persistence_service",
            versionName = "210.0.0.167.1645",
            versionCode = 1127802323,
            exportedServices = listOf(
                "com.facebook.spatial_persistence_service.AnchorPersistenceDurableService"
            )
        ),
        SimulatedPackageSpec(
            packageName = "com.meta.horizonadidservice",
            versionName = "14",
            versionCode = 34,
            exportedServices = listOf(
                "com.meta.horizonadidservice.HorizonAdIdProviderService",
                "com.meta.horizonadidservice.HorizonAdIdManagerService"
            ),
            handledActions = listOf(
                "com.meta.horizonadidservice.HorizonAdIdManagerService"
            )
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.systemutilities",
            versionName = "210.0.0.165.542",
            versionCode = 1127803477
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.systemux",
            versionName = "210.0.0.165.542",
            versionCode = 1127803477
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.systemdriver",
            versionName = "210.0.0.165.542",
            versionCode = 1127803477
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.systemactivities",
            versionName = "210.0.0.165.542",
            versionCode = 1127803477
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.integrity",
            versionName = "210.0.0.165.542",
            versionCode = 1127803477
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.appsafety",
            versionName = "210.0.0.165.542",
            versionCode = 1127803477
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.store",
            versionName = "210.0.0.165.542",
            versionCode = 1127803477
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.metacam",
            versionName = "206.0.0.27.652",
            versionCode = 520301358
        ),
        SimulatedPackageSpec(
            packageName = "oculus.platform",
            versionName = "14",
            versionCode = 34,
            exportedAuthorities = listOf("com.oculus.rc")
        ),
        SimulatedPackageSpec(
            packageName = "com.oculus.os.platform",
            versionName = "14",
            versionCode = 34
        ),
        SimulatedPackageSpec(
            packageName = "horizonos.platform",
            versionName = "14",
            versionCode = 34
        ),
        SimulatedPackageSpec(
            packageName = "horizonos.openxr.runtimebroker",
            versionName = "14",
            versionCode = 34
        )
    )

    val PACKAGE_MAP: Map<String, SimulatedPackageSpec> =
        SIMULATED_PACKAGES.associateBy { it.packageName }

    val AUTHORITY_TO_PACKAGE: Map<String, SimulatedPackageSpec> = buildMap {
        for (spec in SIMULATED_PACKAGES) {
            for (auth in spec.exportedAuthorities) {
                put(auth, spec)
            }
        }
    }

    val ACTION_TO_SERVICE: Map<String, Pair<String, String>> = buildMap {
        for (spec in SIMULATED_PACKAGES) {
            val defaultSvc = spec.exportedServices.firstOrNull() ?: continue
            for (action in spec.handledActions) {
                put(action, spec.packageName to defaultSvc)
            }
        }
    }

    /**
     * System features present in Quest 2 Horizon OS (/system/etc/permissions,
     * /system_ext/etc/permissions, /product/etc/permissions).
     */
    val SIMULATED_FEATURES: Map<String, Int> = mapOf(
        "oculus.hardware.standalone_vr" to 1,
        "oculus.software.handtracking" to 1,
        "oculus.software.guardian" to 1,
        "oculus.software.overlay_keyboard" to 1,
        "oculus.software.vr.app.hybrid" to 2,
        "oculus.software.mic_sharing" to 1,
        "oculus.software.xrsp" to 1,
        "oculus.software.anti_piracy" to 1,
        "oculus.software.store_app.signature.esig" to 1,
        "oculus.software.settings.refresh_rate" to 1,
        "oculus.hardware.user_detection" to 1,
        "oculus.hardware.graphics.gralloc_mipmap_support" to 1,
        "oculus.software.idle_shutdown" to 1,
        "oculus.software.travel_mode" to 1,
        "oculus.software.wifi.sleep" to 1,
        "oculus.software.camera.line_frequency_detection" to 1,
        "horizonos.software.horizon_os" to 1,
        "android.hardware.vr.headtracking" to 1,
        "android.hardware.vr.high_performance" to 1,
        "oculus.software.eye_tracking" to 1,
        "oculus.software.face_tracking" to 1,
        "oculus.software.body_tracking" to 1,
        "oculus.software.anchors" to 1,
        "oculus.software.scene" to 1,
        "oculus.software.passthrough" to 1
    )

    private val SIMULATED_PACKAGE_PREFIXES = listOf(
        "com.oculus.",
        "horizon.platform.",
        "horizonos.",
        "com.meta."
    )

    private val SIMULATED_PERMISSION_PREFIXES = listOf(
        "com.oculus.permission.",
        "horizonos.permission.",
        "oculus.permission.",
        "com.oculus.horizon.permission.",
        "com.oculus.horizon.fbpermission.",
        "org.khronos.openxr.permission."
    )

    fun findPackage(packageName: String?): SimulatedPackageSpec? {
        if (packageName.isNullOrBlank()) return null
        PACKAGE_MAP[packageName]?.let { return it }
        if (SIMULATED_PACKAGE_PREFIXES.any { packageName.startsWith(it) }) {
            return SimulatedPackageSpec(
                packageName = packageName,
                versionName = "210.0.0.165.542",
                versionCode = 1127803477
            )
        }
        return null
    }

    fun isSimulatedPackage(packageName: String?): Boolean = findPackage(packageName) != null

    fun findAuthority(authority: String?): SimulatedPackageSpec? {
        if (authority.isNullOrBlank()) return null
        AUTHORITY_TO_PACKAGE[authority]?.let { return it }
        if (authority.startsWith("com.oculus.") ||
            authority.startsWith("horizon.platform.") ||
            authority.startsWith("horizonos.")
        ) {
            return PACKAGE_MAP["com.oculus.horizon"]
        }
        return null
    }

    fun hasSimulatedFeature(featureName: String?, version: Int = 0): Boolean {
        if (featureName.isNullOrBlank()) return false
        val v = SIMULATED_FEATURES[featureName] ?: return false
        return v >= version
    }

    fun isSimulatedPermission(permission: String?): Boolean {
        if (permission.isNullOrBlank()) return false
        return SIMULATED_PERMISSION_PREFIXES.any { permission.startsWith(it) }
    }

    fun isSimulatedServiceTarget(packageName: String?, className: String?, action: String?): Boolean {
        if (isSimulatedPackage(packageName)) return true
        if (!className.isNullOrBlank() &&
            (className.startsWith("com.oculus.") ||
                className.startsWith("horizon.platform.") ||
                className.startsWith("com.meta.") ||
                className.startsWith("com.facebook.spatial_persistence_service."))
        ) {
            return true
        }
        if (!action.isNullOrBlank() &&
            (ACTION_TO_SERVICE.containsKey(action) ||
                action.startsWith("com.oculus.") ||
                action.startsWith("horizon.platform.") ||
                action.startsWith("horizonos.") ||
                action.startsWith("com.meta.horizonadidservice."))
        ) {
            return true
        }
        return false
    }

    fun resolveServiceComponent(
        packageName: String?,
        className: String?,
        action: String?
    ): Pair<String, String>? {
        if (!packageName.isNullOrBlank() && !className.isNullOrBlank() &&
            isSimulatedServiceTarget(packageName, className, action)
        ) {
            val normalizedClass = if (className.startsWith(".")) packageName + className else className
            return packageName to normalizedClass
        }
        if (!action.isNullOrBlank()) {
            ACTION_TO_SERVICE[action]?.let { return it }
        }
        if (!packageName.isNullOrBlank()) {
            val spec = findPackage(packageName)
            if (spec != null) {
                val svc = spec.exportedServices.firstOrNull() ?: "$packageName.SimulatedService"
                return spec.packageName to svc
            }
        }
        if (!className.isNullOrBlank() && isSimulatedServiceTarget(null, className, action)) {
            val pkg = when {
                className.startsWith("horizon.platform.service.HzPlatformService") -> "horizon.platform.service"
                className.startsWith("horizon.platform.") -> "horizon.platform.providers"
                className.startsWith("com.oculus.ocms.") -> "com.oculus.ocms"
                className.startsWith("com.oculus.vrshell.") -> "com.oculus.vrshell"
                else -> "com.oculus.horizon"
            }
            return pkg to className
        }
        return null
    }

    fun systemPropertiesFor(profile: SpoofProfile): Map<String, String> {
        val model: String
        val device: String
        val board: String
        val fp: String
        val osApiVersion: Int
        val vrosBuildVersion: Int
        when (profile) {
            SpoofProfile.DISABLED -> return emptyMap()
            SpoofProfile.QUEST_3 -> {
                model = "Quest 3"
                device = "eureka"
                board = "kalama"
                fp = QUEST3_FINGERPRINT
                osApiVersion = QUEST3_OS_API_VERSION
                vrosBuildVersion = QUEST3_VROS_BUILD_VERSION
            }
            SpoofProfile.QUEST_2 -> {
                model = "Quest 2"
                device = "hollywood"
                board = "kona"
                fp = QUEST2_FINGERPRINT
                osApiVersion = QUEST2_OS_API_VERSION
                vrosBuildVersion = QUEST2_VROS_BUILD_VERSION
            }
            SpoofProfile.QUEST_1 -> {
                model = "Quest"
                device = "monterey"
                board = "napali"
                fp = QUEST1_FINGERPRINT
                osApiVersion = QUEST1_OS_API_VERSION
                vrosBuildVersion = QUEST1_VROS_BUILD_VERSION
            }
        }
        return mapOf(
            "ro.product.brand" to "oculus",
            "ro.product.manufacturer" to "Oculus",
            "ro.product.model" to model,
            "ro.product.device" to device,
            "ro.product.name" to device,
            "ro.product.board" to board,
            "ro.product.system.brand" to "oculus",
            "ro.product.system.manufacturer" to "Oculus",
            "ro.product.system.model" to model,
            "ro.product.system.device" to device,
            "ro.product.system.name" to device,
            "ro.product.system_ext.brand" to "oculus",
            "ro.product.system_ext.manufacturer" to "Oculus",
            "ro.product.system_ext.model" to model,
            "ro.product.system_ext.device" to device,
            "ro.product.system_ext.name" to device,
            "ro.product.product.brand" to "oculus",
            "ro.product.product.manufacturer" to "Oculus",
            "ro.product.product.model" to model,
            "ro.product.product.device" to device,
            "ro.product.product.name" to device,
            "ro.build.product" to device,
            "ro.build.fingerprint" to fp,
            "ro.system.build.fingerprint" to fp,
            "ro.system_ext.build.fingerprint" to fp,
            "ro.ovr.os.api.version" to osApiVersion.toString(),
            "ro.vros.build.version" to vrosBuildVersion.toString(),
            "ro.ovr.displaydensity" to "25.5",
            "ro.vros.composer.orientation" to "ROTATION_270",
            "persist.ovr.nux_flow_version" to "2"
        )
    }
}
