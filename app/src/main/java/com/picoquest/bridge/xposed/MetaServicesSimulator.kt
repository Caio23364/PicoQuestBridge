package com.picoquest.bridge.xposed

import android.content.ComponentName
import android.content.ContentResolver
import android.content.Context
import android.content.Intent
import android.content.ServiceConnection
import android.content.pm.ApplicationInfo
import android.content.pm.PackageInfo
import android.content.pm.PackageManager
import android.content.pm.ProviderInfo
import android.content.pm.ResolveInfo
import android.content.pm.ServiceInfo
import android.content.pm.Signature
import android.content.pm.SigningInfo
import android.database.Cursor
import android.database.MatrixCursor
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.util.Log
import com.picoquest.bridge.data.SpoofProfile
import de.robv.android.xposed.XC_MethodHook
import de.robv.android.xposed.XposedBridge
import de.robv.android.xposed.XposedHelpers
import java.util.Collections
import java.util.Locale
import java.util.WeakHashMap
import java.util.concurrent.ConcurrentHashMap

/**
 * Runtime Meta / Quest 2 Horizon OS service simulator injected into enabled Quest games.
 * Simulates:
 *  - Build & SystemProperties (eureka / hollywood / monterey, ro.ovr.os.api.version, ro.vros.build.version)
 *  - PackageManager (packages, signingInfo, features, services, providers, permissions)
 *  - Context permissions (com.oculus.permission.*, horizonos.permission.*, org.khronos.openxr.permission.*)
 *  - Context bindService / unbindService / startService (local AIDL Binders for OVRService, HzPlatformService, etc.)
 *  - ContentResolver query / call / getType (Horizon profile, platformsdk, gatekeeper, deviceconfig, sso, OCMS library)
 *  - Safe guard against ActivityNotFoundException for absent Meta system UI activities
 */
object MetaServicesSimulator {

    private const val TAG = "PicoQuestBridge"
    private val mainHandler = Handler(Looper.getMainLooper())
    private val simulatedConnections: MutableSet<ServiceConnection> =
        Collections.synchronizedSet(Collections.newSetFromMap(WeakHashMap()))
    private val loggedEvents = ConcurrentHashMap.newKeySet<String>()
    private val deviceSpoofedPackages = ConcurrentHashMap.newKeySet<String>()
    private val syntheticSignature by lazy { Signature("3082010a0282010100a1b2c3d4") }

    private val CORE_LISTED_PACKAGES = listOf(
        "com.oculus.horizon",
        "horizon.platform.service",
        "com.oculus.ocms",
        "com.oculus.vrshell"
    )

    private val syntheticSigningInfo: SigningInfo? by lazy {
        for (detailsClassName in listOf(
            "android.content.pm.SigningDetails",
            "android.content.pm.PackageParser\$SigningDetails"
        )) {
            try {
                val detailsCls = Class.forName(detailsClassName)
                val ctor = detailsCls.declaredConstructors.firstOrNull { c ->
                    val p = c.parameterTypes
                    p.size == 2 && p[0] == Array<Signature>::class.java && p[1] == Int::class.javaPrimitiveType
                }
                if (ctor != null) {
                    ctor.isAccessible = true
                    val details = ctor.newInstance(arrayOf(syntheticSignature), 3)
                    val siCtor = SigningInfo::class.java.getDeclaredConstructor(detailsCls)
                    siCtor.isAccessible = true
                    return@lazy siCtor.newInstance(details)
                }
            } catch (_: Throwable) {
            }
        }
        runCatching { SigningInfo() }.getOrNull()
    }

    fun applyDeviceSpoof(pkg: String, cl: ClassLoader, spoofProfile: SpoofProfile) {
        if (spoofProfile == SpoofProfile.DISABLED) return
        if (!deviceSpoofedPackages.add(pkg)) return
        applyExtendedBuildSpoof(pkg, spoofProfile)
        hookSystemProperties(pkg, cl, spoofProfile)
    }

    fun install(
        pkg: String,
        cl: ClassLoader,
        spoofProfile: SpoofProfile,
        onOwnPackageInfo: (ApplicationInfo?) -> Unit
    ) {
        applyDeviceSpoof(pkg, cl, spoofProfile)
        hookPackageManager(pkg, cl, onOwnPackageInfo)
        hookContextPermissionsAndServices(pkg, cl)
        hookContentResolver(pkg, cl)
        logOnce("installed/$pkg", "[Xposed][MetaSvc] ($pkg) Quest 2 OS service simulation ACTIVE")
    }

    private fun logOnce(key: String, msg: String) {
        if (loggedEvents.add(key)) {
            Log.i(TAG, msg)
        }
    }

    private fun applyExtendedBuildSpoof(pkg: String, profile: SpoofProfile) {
        try {
            val model: String
            val device: String
            val board: String
            val fp: String
            when (profile) {
                SpoofProfile.DISABLED -> return
                SpoofProfile.QUEST_3 -> {
                    model = "Quest 3"
                    device = "eureka"
                    board = "kalama"
                    fp = MetaOsCatalog.QUEST3_FINGERPRINT
                }
                SpoofProfile.QUEST_2 -> {
                    model = "Quest 2"
                    device = "hollywood"
                    board = "kona"
                    fp = MetaOsCatalog.QUEST2_FINGERPRINT
                }
                SpoofProfile.QUEST_1 -> {
                    model = "Quest"
                    device = "monterey"
                    board = "napali"
                    fp = MetaOsCatalog.QUEST1_FINGERPRINT
                }
            }

            XposedHelpers.setStaticObjectField(Build::class.java, "BRAND", "oculus")
            XposedHelpers.setStaticObjectField(Build::class.java, "MANUFACTURER", "Oculus")
            XposedHelpers.setStaticObjectField(Build::class.java, "MODEL", model)
            XposedHelpers.setStaticObjectField(Build::class.java, "DEVICE", device)
            XposedHelpers.setStaticObjectField(Build::class.java, "PRODUCT", device)
            XposedHelpers.setStaticObjectField(Build::class.java, "BOARD", board)
            XposedHelpers.setStaticObjectField(Build::class.java, "HARDWARE", device)
            XposedHelpers.setStaticObjectField(Build::class.java, "FINGERPRINT", fp)
            logOnce("build/$pkg", "[Xposed][Spoof] ($pkg) Spoofed Build -> Oculus $model ($device)")
        } catch (t: Throwable) {
            Log.w(TAG, "[Xposed][MetaSvc] ($pkg) Extended Build spoof warning: ${t.message}")
        }
    }

    private fun hookSystemProperties(pkg: String, cl: ClassLoader, profile: SpoofProfile) {
        val props = MetaOsCatalog.systemPropertiesFor(profile)
        if (props.isEmpty()) return
        val spCls = XposedHelpers.findClassIfExists("android.os.SystemProperties", cl) ?: return

        try {
            XposedBridge.hookAllMethods(spCls, "get", object : XC_MethodHook() {
                override fun beforeHookedMethod(param: MethodHookParam) {
                    val key = param.args.firstOrNull() as? String ?: return
                    val spoofed = props[key] ?: return
                    param.result = spoofed
                }
            })
            XposedBridge.hookAllMethods(spCls, "getInt", object : XC_MethodHook() {
                override fun beforeHookedMethod(param: MethodHookParam) {
                    val key = param.args.firstOrNull() as? String ?: return
                    val spoofed = props[key]?.toIntOrNull() ?: return
                    param.result = spoofed
                }
            })
            XposedBridge.hookAllMethods(spCls, "getLong", object : XC_MethodHook() {
                override fun beforeHookedMethod(param: MethodHookParam) {
                    val key = param.args.firstOrNull() as? String ?: return
                    val spoofed = props[key]?.toLongOrNull() ?: return
                    param.result = spoofed
                }
            })
            XposedBridge.hookAllMethods(spCls, "getBoolean", object : XC_MethodHook() {
                override fun beforeHookedMethod(param: MethodHookParam) {
                    val key = param.args.firstOrNull() as? String ?: return
                    val raw = props[key] ?: return
                    param.result = raw == "1" || raw.equals("true", ignoreCase = true)
                }
            })
        } catch (t: Throwable) {
            Log.w(TAG, "[Xposed][MetaSvc] ($pkg) SystemProperties hook warning: ${t.message}")
        }
    }

    private fun buildApplicationInfo(spec: MetaOsCatalog.SimulatedPackageSpec): ApplicationInfo =
        ApplicationInfo().apply {
            packageName = spec.packageName
            name = spec.packageName
            className = spec.packageName
            sourceDir = "/system_ext/app/${spec.packageName}/base.apk"
            publicSourceDir = sourceDir
            nativeLibraryDir = "/system_ext/lib64"
            dataDir = "/data/user/0/${spec.packageName}"
            uid = 1000
            enabled = true
            flags = ApplicationInfo.FLAG_INSTALLED or ApplicationInfo.FLAG_SYSTEM
            targetSdkVersion = spec.targetSdkVersion
            metaData = Bundle().apply {
                putInt("com.oculus.os.api.version", MetaOsCatalog.QUEST2_OS_API_VERSION)
            }
        }

    @Suppress("DEPRECATION")
    private fun buildPackageInfo(spec: MetaOsCatalog.SimulatedPackageSpec, flags: Long): PackageInfo {
        val appInfo = buildApplicationInfo(spec)
        return PackageInfo().apply {
            packageName = spec.packageName
            versionName = spec.versionName
            versionCode = spec.versionCode
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                longVersionCode = spec.versionCode.toLong()
            }
            applicationInfo = appInfo
            if ((flags and PackageManager.GET_SERVICES.toLong()) != 0L && spec.exportedServices.isNotEmpty()) {
                services = spec.exportedServices.map { svcName ->
                    ServiceInfo().apply {
                        packageName = spec.packageName
                        name = svcName
                        exported = true
                        enabled = true
                        applicationInfo = appInfo
                    }
                }.toTypedArray()
            }
            if ((flags and PackageManager.GET_PROVIDERS.toLong()) != 0L && spec.exportedAuthorities.isNotEmpty()) {
                providers = spec.exportedAuthorities.map { auth ->
                    ProviderInfo().apply {
                        packageName = spec.packageName
                        name = "${spec.packageName}.SimulatedProvider"
                        authority = auth
                        exported = true
                        enabled = true
                        applicationInfo = appInfo
                    }
                }.toTypedArray()
            }
            val wantsSigs = (flags and PackageManager.GET_SIGNATURES.toLong()) != 0L
            val wantsCerts = (flags and PackageManager.GET_SIGNING_CERTIFICATES.toLong()) != 0L
            if (wantsSigs || wantsCerts) {
                signatures = arrayOf(syntheticSignature)
            }
            if (wantsCerts && Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                signingInfo = syntheticSigningInfo
            }
        }
    }

    private fun buildServiceResolveInfo(targetPkg: String, serviceClass: String): ResolveInfo {
        val spec = MetaOsCatalog.findPackage(targetPkg)
            ?: MetaOsCatalog.SimulatedPackageSpec(targetPkg, "210.0.0.165.542", 1127803477)
        val appInfo = buildApplicationInfo(spec)
        return ResolveInfo().apply {
            serviceInfo = ServiceInfo().apply {
                packageName = spec.packageName
                name = serviceClass
                exported = true
                enabled = true
                applicationInfo = appInfo
            }
            resolvePackageName = spec.packageName
        }
    }

    private fun extractFlagsArg(args: Array<Any?>, index: Int = 1): Long {
        val raw = args.getOrNull(index) ?: return 0L
        return when (raw) {
            is Number -> raw.toLong()
            else -> try {
                (XposedHelpers.callMethod(raw, "getValue") as? Number)?.toLong() ?: 0L
            } catch (_: Throwable) {
                0L
            }
        }
    }

    private fun hookPackageManager(
        pkg: String,
        cl: ClassLoader,
        onOwnPackageInfo: (ApplicationInfo?) -> Unit
    ) {
        val apmCls = XposedHelpers.findClassIfExists("android.app.ApplicationPackageManager", cl) ?: return

        try {
            for (mName in listOf("getApplicationInfo", "getApplicationInfoAsUser")) {
                XposedBridge.hookAllMethods(apmCls, mName, object : XC_MethodHook() {
                    override fun afterHookedMethod(param: MethodHookParam) {
                        val requestedPkg = param.args.firstOrNull() as? String ?: return
                        if (requestedPkg == pkg) {
                            onOwnPackageInfo(param.result as? ApplicationInfo)
                            return
                        }
                        if (param.throwable != null || param.result == null) {
                            val spec = MetaOsCatalog.findPackage(requestedPkg) ?: return
                            param.throwable = null
                            param.result = buildApplicationInfo(spec)
                            logOnce("pm/app/$pkg/$requestedPkg", "[Xposed][MetaSvc] ($pkg) Spoofed ApplicationInfo for $requestedPkg")
                        }
                    }
                })
            }

            for (mName in listOf("getPackageInfo", "getPackageInfoAsUser")) {
                XposedBridge.hookAllMethods(apmCls, mName, object : XC_MethodHook() {
                    override fun afterHookedMethod(param: MethodHookParam) {
                        val requestedPkg = param.args.firstOrNull() as? String ?: return
                        if (requestedPkg == pkg) {
                            val pi = param.result as? PackageInfo
                            onOwnPackageInfo(pi?.applicationInfo)
                            return
                        }
                        if (param.throwable != null || param.result == null) {
                            val spec = MetaOsCatalog.findPackage(requestedPkg) ?: return
                            param.throwable = null
                            param.result = buildPackageInfo(spec, extractFlagsArg(param.args, 1))
                            logOnce("pm/pkg/$pkg/$requestedPkg", "[Xposed][MetaSvc] ($pkg) Spoofed PackageInfo for $requestedPkg")
                        }
                    }
                })
            }

            for (mName in listOf("getInstalledPackages", "getInstalledPackagesAsUser")) {
                XposedBridge.hookAllMethods(apmCls, mName, object : XC_MethodHook() {
                    override fun afterHookedMethod(param: MethodHookParam) {
                        val orig = param.result as? List<*> ?: return
                        val flags = extractFlagsArg(param.args, 0)
                        val existingNames = HashSet<String>(orig.size)
                        val out = ArrayList<PackageInfo>(orig.size + CORE_LISTED_PACKAGES.size)
                        for (item in orig) {
                            if (item is PackageInfo) {
                                existingNames.add(item.packageName)
                                if (item.packageName == pkg) {
                                    onOwnPackageInfo(item.applicationInfo)
                                }
                                out.add(item)
                            }
                        }
                        for (simName in CORE_LISTED_PACKAGES) {
                            if (simName !in existingNames) {
                                MetaOsCatalog.findPackage(simName)?.let { out.add(buildPackageInfo(it, flags)) }
                            }
                        }
                        param.result = out
                    }
                })
            }

            for (mName in listOf("getInstalledApplications", "getInstalledApplicationsAsUser")) {
                XposedBridge.hookAllMethods(apmCls, mName, object : XC_MethodHook() {
                    override fun afterHookedMethod(param: MethodHookParam) {
                        val orig = param.result as? List<*> ?: return
                        val existingNames = HashSet<String>(orig.size)
                        val out = ArrayList<ApplicationInfo>(orig.size + CORE_LISTED_PACKAGES.size)
                        for (item in orig) {
                            if (item is ApplicationInfo) {
                                existingNames.add(item.packageName)
                                if (item.packageName == pkg) {
                                    onOwnPackageInfo(item)
                                }
                                out.add(item)
                            }
                        }
                        for (simName in CORE_LISTED_PACKAGES) {
                            if (simName !in existingNames) {
                                MetaOsCatalog.findPackage(simName)?.let { out.add(buildApplicationInfo(it)) }
                            }
                        }
                        param.result = out
                    }
                })
            }

            XposedBridge.hookAllMethods(apmCls, "hasSystemFeature", object : XC_MethodHook() {
                override fun beforeHookedMethod(param: MethodHookParam) {
                    val feature = param.args.getOrNull(0) as? String ?: return
                    val version = (param.args.getOrNull(1) as? Number)?.toInt() ?: 0
                    if (MetaOsCatalog.hasSimulatedFeature(feature, version)) {
                        param.result = true
                        logOnce("pm/feat/$pkg/$feature", "[Xposed][MetaSvc] ($pkg) hasSystemFeature($feature) -> true")
                    }
                }
            })

            XposedBridge.hookAllMethods(apmCls, "checkPermission", object : XC_MethodHook() {
                override fun beforeHookedMethod(param: MethodHookParam) {
                    val perm = param.args.getOrNull(0) as? String ?: return
                    if (MetaOsCatalog.isSimulatedPermission(perm)) {
                        param.result = PackageManager.PERMISSION_GRANTED
                        logOnce("pm/perm/$pkg/$perm", "[Xposed][MetaSvc] ($pkg) PM.checkPermission($perm) -> GRANTED")
                    }
                }
            })

            for (mName in listOf("resolveService", "resolveServiceAsUser")) {
                XposedBridge.hookAllMethods(apmCls, mName, object : XC_MethodHook() {
                    override fun afterHookedMethod(param: MethodHookParam) {
                        if (param.result != null) return
                        val intent = param.args.firstOrNull() as? Intent ?: return
                        val resolved = MetaOsCatalog.resolveServiceComponent(
                            intent.component?.packageName ?: intent.`package`,
                            intent.component?.className,
                            intent.action
                        ) ?: return
                        param.result = buildServiceResolveInfo(resolved.first, resolved.second)
                        logOnce("pm/rsvc/$pkg/${resolved.first}/${resolved.second}", "[Xposed][MetaSvc] ($pkg) resolveService -> ${resolved.first}/${resolved.second}")
                    }
                })
            }

            for (mName in listOf("queryIntentServices", "queryIntentServicesAsUser")) {
                XposedBridge.hookAllMethods(apmCls, mName, object : XC_MethodHook() {
                    override fun afterHookedMethod(param: MethodHookParam) {
                        val existing = param.result as? List<*>
                        if (existing != null && existing.isNotEmpty()) return
                        val intent = param.args.firstOrNull() as? Intent ?: return
                        val resolved = MetaOsCatalog.resolveServiceComponent(
                            intent.component?.packageName ?: intent.`package`,
                            intent.component?.className,
                            intent.action
                        ) ?: return
                        param.result = mutableListOf(buildServiceResolveInfo(resolved.first, resolved.second))
                        logOnce("pm/qsvc/$pkg/${resolved.first}/${resolved.second}", "[Xposed][MetaSvc] ($pkg) queryIntentServices -> ${resolved.first}/${resolved.second}")
                    }
                })
            }

            for (mName in listOf("resolveContentProvider", "resolveContentProviderAsUser")) {
                XposedBridge.hookAllMethods(apmCls, mName, object : XC_MethodHook() {
                    override fun afterHookedMethod(param: MethodHookParam) {
                        if (param.result != null) return
                        val auth = param.args.firstOrNull() as? String ?: return
                        val spec = MetaOsCatalog.findAuthority(auth) ?: return
                        val appInfo = buildApplicationInfo(spec)
                        param.result = ProviderInfo().apply {
                            packageName = spec.packageName
                            name = "${spec.packageName}.SimulatedProvider"
                            authority = auth
                            exported = true
                            enabled = true
                            applicationInfo = appInfo
                        }
                        logOnce("pm/prov/$pkg/$auth", "[Xposed][MetaSvc] ($pkg) resolveContentProvider($auth) -> ${spec.packageName}")
                    }
                })
            }
        } catch (t: Throwable) {
            Log.e(TAG, "[Xposed][MetaSvc] ($pkg) PackageManager hook error: ${t.message}")
        }
    }

    private fun hookContextPermissionsAndServices(pkg: String, cl: ClassLoader) {
        val ctxImplCls = XposedHelpers.findClassIfExists("android.app.ContextImpl", cl) ?: return

        try {
            // 1. Permission checks for Oculus/Horizon/OpenXR permissions
            for (mName in listOf("checkPermission", "checkSelfPermission", "checkCallingOrSelfPermission")) {
                XposedBridge.hookAllMethods(ctxImplCls, mName, object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        val perm = param.args.firstOrNull() as? String ?: return
                        if (MetaOsCatalog.isSimulatedPermission(perm)) {
                            param.result = PackageManager.PERMISSION_GRANTED
                            logOnce("ctx/perm/$pkg/$perm", "[Xposed][MetaSvc] ($pkg) $mName($perm) -> GRANTED")
                        }
                    }
                })
            }
            for (mName in listOf("enforcePermission", "enforceCallingOrSelfPermission")) {
                XposedBridge.hookAllMethods(ctxImplCls, mName, object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        val perm = param.args.firstOrNull() as? String ?: return
                        if (MetaOsCatalog.isSimulatedPermission(perm)) {
                            param.result = null
                        }
                    }
                })
            }

            // 2. Service binding simulation (OVRService, HzPlatformService, OCMS, Auth, Guardian, etc.)
            for (mName in listOf("bindService", "bindServiceAsUser", "bindIsolatedService")) {
                XposedBridge.hookAllMethods(ctxImplCls, mName, object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        val intent = param.args.firstOrNull { it is Intent } as? Intent ?: return
                        val conn = param.args.firstOrNull { it is ServiceConnection } as? ServiceConnection ?: return
                        val targetPkg = intent.component?.packageName ?: intent.`package`
                        val targetCls = intent.component?.className
                        val action = intent.action
                        if (!MetaOsCatalog.isSimulatedServiceTarget(targetPkg, targetCls, action)) return

                        val resolved = MetaOsCatalog.resolveServiceComponent(targetPkg, targetCls, action) ?: return
                        val ctx = param.thisObject as? Context
                        val cloudDir = runCatching {
                            ctx?.getExternalFilesDir("cloud_storage")?.absolutePath
                        }.getOrNull() ?: "/sdcard/Android/data/$pkg/files/cloud_storage"

                        val component = ComponentName(resolved.first, resolved.second)
                        val binder = MetaServiceBinders.createBinderFor(pkg, resolved.first, resolved.second, cloudDir)
                        simulatedConnections.add(conn)
                        mainHandler.post {
                            try {
                                conn.onServiceConnected(component, binder)
                            } catch (t: Throwable) {
                                Log.w(TAG, "[Xposed][MetaSvc] ($pkg) onServiceConnected(${component.flattenToShortString()}) err: ${t.message}")
                            }
                        }
                        Log.i(TAG, "[Xposed][MetaSvc] ($pkg) Simulated $mName -> ${component.flattenToShortString()}")
                        param.result = true
                    }
                })
            }

            XposedBridge.hookAllMethods(ctxImplCls, "unbindService", object : XC_MethodHook() {
                override fun beforeHookedMethod(param: MethodHookParam) {
                    val conn = param.args.firstOrNull() as? ServiceConnection ?: return
                    if (simulatedConnections.remove(conn)) {
                        param.result = null
                    }
                }
            })

            for (mName in listOf("startService", "startForegroundService", "startServiceAsUser")) {
                XposedBridge.hookAllMethods(ctxImplCls, mName, object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        val intent = param.args.firstOrNull { it is Intent } as? Intent ?: return
                        val resolved = MetaOsCatalog.resolveServiceComponent(
                            intent.component?.packageName ?: intent.`package`,
                            intent.component?.className,
                            intent.action
                        ) ?: return
                        val component = ComponentName(resolved.first, resolved.second)
                        logOnce("ctx/startsvc/$pkg/${component.flattenToShortString()}", "[Xposed][MetaSvc] ($pkg) Simulated $mName -> ${component.flattenToShortString()}")
                        param.result = component
                    }
                })
            }

            XposedBridge.hookAllMethods(ctxImplCls, "stopService", object : XC_MethodHook() {
                override fun beforeHookedMethod(param: MethodHookParam) {
                    val intent = param.args.firstOrNull { it is Intent } as? Intent ?: return
                    if (MetaOsCatalog.isSimulatedServiceTarget(
                            intent.component?.packageName ?: intent.`package`,
                            intent.component?.className,
                            intent.action
                        )
                    ) {
                        param.result = true
                    }
                }
            })

            // 3. Guard against unhandled ActivityNotFoundException when games launch absent Meta system UI
            XposedBridge.hookAllMethods(ctxImplCls, "startActivity", object : XC_MethodHook() {
                override fun afterHookedMethod(param: MethodHookParam) {
                    val err = param.throwable ?: return
                    if (err !is android.content.ActivityNotFoundException) return
                    val intent = param.args.firstOrNull { it is Intent } as? Intent ?: return
                    val targetPkg = intent.component?.packageName ?: intent.`package`
                    if (MetaOsCatalog.isSimulatedPackage(targetPkg) ||
                        intent.action?.startsWith("com.oculus.") == true
                    ) {
                        Log.i(TAG, "[Xposed][MetaSvc] ($pkg) Absorbed ActivityNotFoundException for Meta intent pkg=$targetPkg action=${intent.action}")
                        param.throwable = null
                        param.result = null
                    }
                }
            })
        } catch (t: Throwable) {
            Log.e(TAG, "[Xposed][MetaSvc] ($pkg) ContextImpl hook error: ${t.message}")
        }
    }

    private fun buildSimulatedCursor(pkg: String, uri: Uri): Cursor {
        val auth = uri.authority.orEmpty()
        return when (auth) {
            "com.oculus.horizon" -> MatrixCursor(
                arrayOf(
                    "id", "username", "email", "facebook_email", "facebook_user_id",
                    "is_logged_in", "image_url", "default_browser", "locale", "has_finished_full_vr_nux"
                )
            ).apply {
                addRow(
                    arrayOf<Any>(
                        MetaOsCatalog.VIRTUAL_USER_ID,
                        MetaOsCatalog.VIRTUAL_USER_NAME,
                        MetaOsCatalog.VIRTUAL_USER_EMAIL,
                        "",
                        "",
                        1,
                        "",
                        "",
                        Locale.getDefault().toString(),
                        1
                    )
                )
            }
            "com.oculus.horizon.platformsdk" -> MatrixCursor(
                arrayOf("user_id", "username", "is_entitled", "access_token", "app_id")
            ).apply {
                addRow(
                    arrayOf<Any>(
                        MetaOsCatalog.VIRTUAL_USER_ID,
                        MetaOsCatalog.VIRTUAL_USER_NAME,
                        1,
                        MetaOsCatalog.VIRTUAL_ACCESS_TOKEN,
                        pkg
                    )
                )
            }
            "com.oculus.horizon.gatekeeper" -> MatrixCursor(
                arrayOf("gk_enabled")
            ).apply {
                addRow(arrayOf<Any>(1))
            }
            "com.oculus.horizon.sso" -> MatrixCursor(
                arrayOf("user_id", "access_token", "is_logged_in")
            ).apply {
                addRow(arrayOf<Any>(MetaOsCatalog.VIRTUAL_USER_ID, MetaOsCatalog.VIRTUAL_ACCESS_TOKEN, 1))
            }
            "com.oculus.ocms.library", "com.oculus.ocms.publiclibrary" -> MatrixCursor(
                arrayOf(
                    "package_name", "id", "display_name", "status", "entitlement_hash",
                    "version_code", "version_name", "grant_reason", "grant_time",
                    "grant_expiration", "platform", "app_scoped_user_id",
                    "trusted_binary_status", "head_tracking", "microphone_usage"
                )
            ).apply {
                val now = System.currentTimeMillis()
                addRow(
                    arrayOf<Any>(
                        pkg,
                        MetaOsCatalog.VIRTUAL_USER_ID,
                        pkg,
                        "INSTALLED",
                        "pqb_entitled_$pkg",
                        1,
                        "1.0.0",
                        "OCULUS_STORE",
                        now,
                        now + 31_536_000_000L,
                        "ANDROID_6DOF",
                        MetaOsCatalog.VIRTUAL_USER_ID,
                        "TRUSTED",
                        "REQUIRE_6DOF",
                        "NONE"
                    )
                )
            }
            else -> MatrixCursor(arrayOf("id", "value"))
        }
    }

    private fun hookContentResolver(pkg: String, cl: ClassLoader) {
        val crCls = ContentResolver::class.java
        try {
            XposedBridge.hookAllMethods(crCls, "query", object : XC_MethodHook() {
                override fun beforeHookedMethod(param: MethodHookParam) {
                    val uri = param.args.firstOrNull() as? Uri ?: return
                    val auth = uri.authority ?: return
                    if (MetaOsCatalog.findAuthority(auth) == null) return
                    logOnce("cr/query/$pkg/$auth", "[Xposed][MetaSvc] ($pkg) Simulated ContentResolver.query($uri)")
                    param.result = buildSimulatedCursor(pkg, uri)
                }
            })

            XposedBridge.hookAllMethods(crCls, "call", object : XC_MethodHook() {
                override fun beforeHookedMethod(param: MethodHookParam) {
                    val first = param.args.firstOrNull() ?: return
                    val auth = when (first) {
                        is Uri -> first.authority
                        is String -> first
                        else -> null
                    } ?: return
                    if (MetaOsCatalog.findAuthority(auth) == null) return
                    val method = param.args.getOrNull(1) as? String ?: ""
                    logOnce("cr/call/$pkg/$auth/$method", "[Xposed][MetaSvc] ($pkg) Simulated ContentResolver.call($auth, $method)")
                    param.result = Bundle().apply {
                        putBoolean("is_ok", true)
                        putBoolean("result", true)
                        putBoolean("is_entitled", true)
                        putString("user_id", MetaOsCatalog.VIRTUAL_USER_ID)
                        putString("username", MetaOsCatalog.VIRTUAL_USER_NAME)
                        putString("access_token", MetaOsCatalog.VIRTUAL_ACCESS_TOKEN)
                    }
                }
            })

            XposedBridge.hookAllMethods(crCls, "getType", object : XC_MethodHook() {
                override fun beforeHookedMethod(param: MethodHookParam) {
                    val uri = param.args.firstOrNull() as? Uri ?: return
                    val auth = uri.authority ?: return
                    if (MetaOsCatalog.findAuthority(auth) == null) return
                    param.result = "vnd.android.cursor.item/$auth"
                }
            })
        } catch (t: Throwable) {
            Log.e(TAG, "[Xposed][MetaSvc] ($pkg) ContentResolver hook error: ${t.message}")
        }
    }
}
