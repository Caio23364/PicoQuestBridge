package com.picoquest.bridge.xposed

import android.content.pm.ApplicationInfo
import android.content.pm.PackageInfo
import android.os.Build
import android.os.Bundle
import android.util.Log
import com.picoquest.bridge.data.PackageConfig
import com.picoquest.bridge.data.SpoofProfile
import de.robv.android.xposed.IXposedHookLoadPackage
import de.robv.android.xposed.XC_MethodHook
import de.robv.android.xposed.XC_MethodReplacement
import de.robv.android.xposed.XposedBridge
import de.robv.android.xposed.XposedHelpers
import de.robv.android.xposed.callbacks.XC_LoadPackage
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

class PicoQuestXposedEntry : IXposedHookLoadPackage {

    companion object {
        private const val TAG = "PicoQuestBridge"
        private const val HORIZON_PACKAGE = "com.oculus.horizon"

        // Processes that decide how a game is launched. If any of these sees a
        // Quest APK without pvr.app.type=vr, PICO OS falls back to a 2D panel
        // (createPanelSurface / VDM handleNewA2DTask) instead of Display 0 VR.
        private val PICO_SHELL_PACKAGES = setOf(
            "android",                 // system_server / PackageManagerService
            "com.picovr.systemext",    // launches apps, decides 2D vs VR
            "com.picoxr.xrshell",
            "com.pvr.vrshell",
            "com.pvr.appmanager"
        )

        // getApplicationInfo is called constantly inside system_server, so the
        // enabled-package set is cached with a short TTL instead of hitting
        // XSharedPreferences/files on every call.
        private const val ENABLED_CACHE_TTL_MS = 3_000L
        @Volatile private var cachedEnabled: Set<String> = emptySet()
        @Volatile private var cachedEnabledAt: Long = 0L

        // Log each successful injection once per package to avoid flooding
        // logcat from the hot PackageManager path.
        private val injectedLogged = java.util.concurrent.ConcurrentHashMap.newKeySet<String>()

        private fun enabledPackagesCached(): Set<String> {
            val now = System.currentTimeMillis()
            if (now - cachedEnabledAt < ENABLED_CACHE_TTL_MS) return cachedEnabled
            val fresh = if (XposedConfigReader.isModuleDisabled()) emptySet()
                        else XposedConfigReader.enabledPackages()
            cachedEnabled = fresh
            cachedEnabledAt = now
            return fresh
        }
    }

    override fun handleLoadPackage(lpparam: XC_LoadPackage.LoadPackageParam) {
        val pkg = lpparam.packageName
        log("INFO", pkg, "handleLoadPackage entry (pkg=$pkg, process=${lpparam.processName})")

        if (pkg == "com.picoquest.bridge") {
            hookSelfStatus(lpparam.classLoader)
            return
        }

        if (XposedConfigReader.isModuleDisabled()) {
            log("INFO", pkg, "Bridge global DESATIVADA - nenhum hook aplicado")
            return
        }

        if (pkg in PICO_SHELL_PACKAGES) {
            if (pkg == "android") {
                hookSystemServerPackageManager(lpparam.classLoader)
            } else {
                hookPicoShellPackageManager(pkg, lpparam.classLoader)
            }
            if (pkg == "com.picovr.systemext") {
                hookSystemExtVrDecision(lpparam.classLoader)
            }
            return
        }

        val config = XposedConfigReader.loadForPackage(pkg)
        if (config == null || !config.enabled) {
            log("INFO", pkg, "Vector/Xposed inativo para $pkg (config ausente ou desabilitado)")
            return
        }

        log("INFO", pkg, "Vector/Xposed ACTIVE (spoof=${config.spoofProfile.name})")

        if (config.spoofProfile != SpoofProfile.DISABLED) {
            applyBuildSpoof(pkg, config.spoofProfile)
        }
        hookOculusUnity(pkg, lpparam.classLoader)
        hookUnrealForceQuit(pkg, lpparam.classLoader)
        hookPackageManager(pkg, lpparam.classLoader)
        hookOculusPlatformSdk(pkg, lpparam.classLoader)
    }

    // system_server: PackageManagerService / ComputerEngine resolve ApplicationInfo
    // and PackageInfo for every launch decision, including the PICO shell.
    private fun hookSystemServerPackageManager(cl: ClassLoader) {
        // Also patch PackageParser output so pvr.app.type=vr is baked into the
        // parsed package metadata persisted by PackageManagerService (survives
        // across launches instead of relying on per-call injection).
        val ppCls = XposedHelpers.findClassIfExists("android.content.pm.PackageParser", cl)
        if (ppCls != null) {
            for (mName in listOf("parsePackage", "parseMonolithicPackage", "parseBaseApk", "parseBaseApkCommon")) {
                try {
                    XposedBridge.hookAllMethods(ppCls, mName, object : XC_MethodHook() {
                        override fun afterHookedMethod(param: MethodHookParam) {
                            try {
                                val result = param.result ?: return
                                val pkgClass = XposedHelpers.findClass("android.content.pm.PackageParser\$Package", cl)
                                if (pkgClass.isInstance(result)) {
                                    val appInfo = XposedHelpers.getObjectField(result, "applicationInfo") as? ApplicationInfo
                                    val targetPkg = appInfo?.packageName ?: return
                                    if (targetPkg in enabledPackagesCached()) {
                                        injectVrMetadata(appInfo)
                                    }
                                }
                            } catch (_: Throwable) {
                            }
                        }
                    })
                } catch (_: Throwable) {
                }
            }
        }

        val candidates = listOf(
            "com.android.server.pm.PackageManagerService",
            "com.android.server.pm.ComputerEngine"
        )
        for (clsName in candidates) {
            val pmsCls = XposedHelpers.findClassIfExists(clsName, cl) ?: continue
            try {
                XposedBridge.hookAllMethods(pmsCls, "getApplicationInfo", object : XC_MethodHook() {
                    override fun afterHookedMethod(param: MethodHookParam) {
                        try {
                            injectVrMetadataForAi(param.result as? ApplicationInfo, "system_server")
                        } catch (_: Throwable) {
                        }
                    }
                })
                XposedBridge.hookAllMethods(pmsCls, "getApplicationInfoAsUser", object : XC_MethodHook() {
                    override fun afterHookedMethod(param: MethodHookParam) {
                        try {
                            injectVrMetadataForAi(param.result as? ApplicationInfo, "system_server")
                        } catch (_: Throwable) {
                        }
                    }
                })
                for (mName in listOf("getActivityInfo", "getActivityInfoAsUser")) {
                    XposedBridge.hookAllMethods(pmsCls, mName, object : XC_MethodHook() {
                        override fun afterHookedMethod(param: MethodHookParam) {
                            try {
                                val actInfo = param.result as? android.content.pm.ActivityInfo ?: return
                                injectVrMetadataForAi(actInfo.applicationInfo, "system_server")
                                injectVrMetadata(actInfo.applicationInfo)
                                val bundle = actInfo.metaData ?: Bundle().also { actInfo.metaData = it }
                                bundle.putString("pvr.app.type", "vr")
                                bundle.putInt("pvr.display.orientation", 180)
                                bundle.putInt("enable_cpt", 1)
                            } catch (_: Throwable) {
                            }
                        }
                    })
                }
                XposedBridge.hookAllMethods(pmsCls, "getPackageInfo", object : XC_MethodHook() {
                    override fun afterHookedMethod(param: MethodHookParam) {
                        try {
                            val pi = param.result as? PackageInfo ?: return
                            injectVrMetadataForAi(pi.applicationInfo, "system_server")
                        } catch (_: Throwable) {
                        }
                    }
                })
                log("INFO", "system_server", "Hooked $clsName for PICO VR compositor metadata")
            } catch (t: Throwable) {
                log("ERROR", "system_server", "$clsName hook error: ${t.message}")
            }
        }
    }

    // PICO shell services use the app-side ApplicationPackageManager API.
    private fun hookPicoShellPackageManager(pkg: String, cl: ClassLoader) {
        val apmCls = XposedHelpers.findClassIfExists("android.app.ApplicationPackageManager", cl)
            ?: XposedHelpers.findClassIfExists("android.content.pm.ApplicationPackageManager", cl)
            ?: run {
                log("ERROR", pkg, "ApplicationPackageManager not found in $pkg")
                return
            }

        try {
            XposedBridge.hookAllMethods(apmCls, "getApplicationInfo", object : XC_MethodHook() {
                override fun afterHookedMethod(param: MethodHookParam) {
                    try {
                        injectVrMetadataForAi(param.result as? ApplicationInfo, pkg)
                    } catch (_: Throwable) {
                    }
                }
            })
            XposedBridge.hookAllMethods(apmCls, "getApplicationInfoAsUser", object : XC_MethodHook() {
                override fun afterHookedMethod(param: MethodHookParam) {
                    try {
                        injectVrMetadataForAi(param.result as? ApplicationInfo, pkg)
                    } catch (_: Throwable) {
                    }
                }
            })
            XposedBridge.hookAllMethods(apmCls, "getActivityInfo", object : XC_MethodHook() {
                override fun afterHookedMethod(param: MethodHookParam) {
                    try {
                        val ai = (param.result as? android.content.pm.ActivityInfo)?.applicationInfo
                        injectVrMetadataForAi(ai, pkg)
                    } catch (_: Throwable) {
                    }
                }
            })
            XposedBridge.hookAllMethods(apmCls, "getPackageInfo", object : XC_MethodHook() {
                override fun afterHookedMethod(param: MethodHookParam) {
                    try {
                        val pi = param.result as? PackageInfo ?: return
                        injectVrMetadataForAi(pi.applicationInfo, pkg)
                    } catch (_: Throwable) {
                    }
                }
            })
            log("INFO", pkg, "Hooked ApplicationPackageManager (getApplicationInfo/getActivityInfo/getPackageInfo)")
        } catch (t: Throwable) {
            log("ERROR", pkg, "PICO shell PackageManager hook error: ${t.message}")
        }
    }

    private fun hookSystemExtVrDecision(cl: ClassLoader) {
        val cls = XposedHelpers.findClassIfExists("com.bytedance.nativeshell.appmanager.AppManagerUtils", cl)
        if (cls == null) {
            log("ERROR", "com.picovr.systemext", "AppManagerUtils not found")
            return
        }
        for (method in cls.declaredMethods) {
            if (method.name == "isVrApp") {
                try {
                    XposedBridge.hookMethod(method, object : XC_MethodHook() {
                        override fun beforeHookedMethod(param: MethodHookParam) {
                            val appInfo = param.args.firstOrNull() as? ApplicationInfo
                            val targetPkg = appInfo?.packageName
                            if (targetPkg != null && targetPkg in enabledPackagesCached()) {
                                param.result = true
                                log("HOOK", "com.picovr.systemext", "AppManagerUtils.isVrApp($targetPkg) -> true")
                            }
                        }
                    })
                } catch (_: Throwable) {
                }
            }
        }
    }

    private fun hookSelfStatus(cl: ClassLoader) {
        try {
            XposedHelpers.findAndHookMethod(
                "com.picoquest.bridge.xposed.XposedStatus",
                cl,
                "isModuleActive",
                XC_MethodReplacement.returnConstant(true)
            )
            log("INFO", "com.picoquest.bridge", "Self status hook installed")
        } catch (t: Throwable) {
            XposedBridge.log("$TAG: self-hook failed: ${t.message}")
        }
    }

    private fun applyBuildSpoof(pkg: String, profile: SpoofProfile) {
        try {
            val q2 = profile == SpoofProfile.QUEST_2
            val model = if (q2) "Quest 2" else "Quest"
            val device = if (q2) "hollywood" else "monterey"

            XposedHelpers.setStaticObjectField(Build::class.java, "MANUFACTURER", "Oculus")
            XposedHelpers.setStaticObjectField(Build::class.java, "MODEL", model)
            XposedHelpers.setStaticObjectField(Build::class.java, "DEVICE", device)
            XposedHelpers.setStaticObjectField(Build::class.java, "PRODUCT", device)

            log("HOOK", pkg, "Spoofed Build -> Oculus $model ($device)")
        } catch (t: Throwable) {
            log("ERROR", pkg, "Build spoof failed: ${t.message}")
        }
    }

    private fun hookOculusUnity(pkg: String, cl: ClassLoader) {
        val cls = XposedHelpers.findClassIfExists("com.unity.oculus.OculusUnity", cl) ?: return
        try {
            XposedHelpers.findAndHookMethod(
                cls,
                "getIsOnOculusHardware",
                object : XC_MethodReplacement() {
                    override fun replaceHookedMethod(param: MethodHookParam): Any {
                        log("HOOK", pkg, "OculusUnity.getIsOnOculusHardware() -> true")
                        return true
                    }
                }
            )
        } catch (t: Throwable) {
            log("ERROR", pkg, "OculusUnity hook failed: ${t.message}")
        }
    }

    private fun hookUnrealForceQuit(pkg: String, cl: ClassLoader) {
        for (name in listOf("com.epicgames.ue4.GameActivity", "com.epicgames.unreal.GameActivity")) {
            val cls = XposedHelpers.findClassIfExists(name, cl) ?: continue
            try {
                XposedHelpers.findAndHookMethod(
                    cls,
                    "AndroidThunkJava_ForceQuit",
                    object : XC_MethodReplacement() {
                        override fun replaceHookedMethod(param: MethodHookParam): Any? {
                            log("HOOK", pkg, "Blocked $name.AndroidThunkJava_ForceQuit()")
                            return null
                        }
                    }
                )
            } catch (_: Throwable) {
            }
        }
    }

    // Only inject metadata for packages the user enabled in the bridge config,
    // so unrelated apps the shell queries keep their original behavior.
    private fun injectVrMetadataForAi(appInfo: ApplicationInfo?, source: String) {
        if (appInfo == null) return
        val targetPkg = appInfo.packageName ?: return
        if (targetPkg == "com.picoquest.bridge") return
        if (targetPkg !in enabledPackagesCached()) return
        injectVrMetadata(appInfo)
        if (injectedLogged.add("$source/$targetPkg")) {
            log("INFO", source, "Injected pvr.app.type=vr into $targetPkg")
        }
    }

    private fun injectVrMetadata(appInfo: ApplicationInfo?) {
        if (appInfo == null) return
        val bundle = appInfo.metaData ?: Bundle().also { appInfo.metaData = it }
        bundle.putString("pvr.app.type", "vr")
        bundle.putInt("pvr.display.orientation", 180)
        bundle.putInt("enable_cpt", 1)
        bundle.putString("com.oculus.supportedDevices", "all")
        bundle.putBoolean("com.oculus.vr.focusaware", true)
        bundle.putString("com.yvr.intent.category.VR", "vr_only")
        bundle.putFloat("android.max_aspect", 2.1f)
    }

    private fun spoofHorizonApplicationInfo(): ApplicationInfo = ApplicationInfo().apply {
        packageName = HORIZON_PACKAGE
        name = HORIZON_PACKAGE
        className = HORIZON_PACKAGE
        sourceDir = "/data/app/$HORIZON_PACKAGE/base.apk"
        publicSourceDir = sourceDir
        nativeLibraryDir = "/data/app/$HORIZON_PACKAGE/lib/arm64"
        dataDir = "/data/user/0/$HORIZON_PACKAGE"
        uid = 1000
        enabled = true
        flags = ApplicationInfo.FLAG_INSTALLED or ApplicationInfo.FLAG_SYSTEM
        targetSdkVersion = 32
    }

    private fun hookPackageManager(pkg: String, cl: ClassLoader) {
        val apmCls = XposedHelpers.findClassIfExists("android.app.ApplicationPackageManager", cl) ?: return

        try {
            XposedBridge.hookAllMethods(apmCls, "getApplicationInfo", object : XC_MethodHook() {
                override fun afterHookedMethod(param: MethodHookParam) {
                    try {
                        val requestedPkg = param.args.firstOrNull() as? String ?: return
                        if (requestedPkg == pkg) {
                            injectVrMetadata(param.result as? ApplicationInfo)
                        } else if (requestedPkg == HORIZON_PACKAGE && param.throwable != null) {
                            param.throwable = null
                            param.result = spoofHorizonApplicationInfo()
                            log("HOOK", pkg, "Spoofed ApplicationInfo for $HORIZON_PACKAGE")
                        }
                    } catch (_: Throwable) {
                    }
                }
            })

            XposedBridge.hookAllMethods(apmCls, "getPackageInfo", object : XC_MethodHook() {
                override fun afterHookedMethod(param: MethodHookParam) {
                    try {
                        val requestedPkg = param.args.firstOrNull() as? String ?: return
                        if (requestedPkg == pkg) {
                            val pi = param.result as? PackageInfo
                            injectVrMetadata(pi?.applicationInfo)
                        } else if (requestedPkg == HORIZON_PACKAGE && param.throwable != null) {
                            param.throwable = null
                            param.result = PackageInfo().apply {
                                packageName = HORIZON_PACKAGE
                                versionName = "64.0.0.0"
                                versionCode = 64
                                applicationInfo = spoofHorizonApplicationInfo()
                            }
                            log("HOOK", pkg, "Spoofed PackageInfo for $HORIZON_PACKAGE")
                        }
                    } catch (_: Throwable) {
                    }
                }
            })
        } catch (t: Throwable) {
            log("ERROR", pkg, "PackageManager hook error: ${t.message}")
        }
    }

    private fun hookOculusPlatformSdk(pkg: String, cl: ClassLoader) {
        val targetClasses = listOf(
            "com.oculus.platform.OculusPlatform",
            "com.oculus.platform.Entitlements",
            "com.oculus.platform.PlatformInitialize",
            "com.oculus.platform.User"
        )

        val trueMethods = setOf(
            "isViewerEntitled",
            "getIsViewerEntitled",
            "checkEntitlement",
            "isEntitled"
        )

        for (className in targetClasses) {
            val cls = XposedHelpers.findClassIfExists(className, cl) ?: continue
            log("HOOK", pkg, "Found Oculus Java SDK class: $className")
            for (method in cls.declaredMethods) {
                try {
                    when {
                        method.name in trueMethods &&
                            (method.returnType == Boolean::class.javaPrimitiveType || method.returnType == Boolean::class.java) -> {
                            XposedBridge.hookMethod(method, object : XC_MethodHook() {
                                override fun beforeHookedMethod(param: MethodHookParam) {
                                    param.result = true
                                    log("HOOK", pkg, "$className.${method.name}() -> true")
                                }
                            })
                        }
                        method.name.contains("UserId", ignoreCase = true) && method.returnType == Long::class.javaPrimitiveType -> {
                            XposedBridge.hookMethod(method, object : XC_MethodHook() {
                                override fun beforeHookedMethod(param: MethodHookParam) {
                                    param.result = 100000000000001L
                                }
                            })
                        }
                        (method.name.contains("OculusId", ignoreCase = true) || method.name.contains("DisplayName", ignoreCase = true)) &&
                            method.returnType == String::class.java -> {
                            XposedBridge.hookMethod(method, object : XC_MethodHook() {
                                override fun beforeHookedMethod(param: MethodHookParam) {
                                    param.result = "PicoQuestUser"
                                }
                            })
                        }
                    }
                } catch (_: Throwable) {
                }
            }
        }
    }

    private fun log(level: String, pkg: String, message: String) {
        val ts = SimpleDateFormat("HH:mm:ss.SSS", Locale.US).format(Date())
        val line = "$ts [$level] [Xposed] ($pkg) $message"
        Log.i(TAG, line)
        XposedBridge.log("$TAG: $line")
    }
}
