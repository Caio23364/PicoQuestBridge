package com.picoquest.bridge.xposed

import android.app.ActivityManager
import android.content.Context
import android.content.Intent
import android.content.pm.ActivityInfo
import android.content.pm.ApplicationInfo
import android.content.pm.PackageInfo
import android.content.pm.ResolveInfo
import android.os.Build
import android.os.Bundle
import android.os.Parcel
import android.util.Log
import com.picoquest.bridge.data.PackageConfig
import com.picoquest.bridge.data.SpoofProfile
import dalvik.system.DexClassLoader
import de.robv.android.xposed.IXposedHookLoadPackage
import de.robv.android.xposed.XC_MethodHook
import de.robv.android.xposed.XC_MethodReplacement
import de.robv.android.xposed.XposedBridge
import de.robv.android.xposed.XposedHelpers
import de.robv.android.xposed.callbacks.XC_LoadPackage
import java.io.File
import java.lang.reflect.Array as ReflectArray
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap

class PicoQuestXposedEntry : IXposedHookLoadPackage {

    companion object {
        private const val TAG = "PicoQuestBridge"
        private const val HORIZON_PACKAGE = "com.oculus.horizon"
        private const val HELPER_DEX_PATH = "/system/framework/pico_quest_helpers.dex"
        private const val DRIVER_LOADER_CLASS = "com.pico.xr.openxr_runtime.DriverLoader"

        private val PICO_SHELL_PACKAGES = setOf(
            "android",
            "com.picovr.systemext",
            "com.picoxr.xrshell",
            "com.pvr.vrshell",
            "com.pvr.appmanager"
        )

        private const val ENABLED_CACHE_TTL_MS = 3_000L
        @Volatile private var cachedEnabled: Set<String> = emptySet()
        @Volatile private var cachedEnabledAt: Long = 0L

        private val injectedLogged = ConcurrentHashMap.newKeySet<String>()
        private val dexInjectedPackages = ConcurrentHashMap.newKeySet<String>()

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

    private val forcedVrPackage = ThreadLocal<String?>()

    override fun handleLoadPackage(lpparam: XC_LoadPackage.LoadPackageParam) {
        Log.i(TAG, "[Xposed] entry pkg=${lpparam.packageName} proc=${lpparam.processName}")
        val pkg = lpparam.packageName
        XposedConfigReader.processTag = pkg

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
                hookActivityStartControllerExt(lpparam.classLoader)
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
        injectHelperDex(pkg, lpparam.classLoader)
        hookUnityActivityPreOnCreate(pkg, lpparam.classLoader)

        if (config.spoofProfile != SpoofProfile.DISABLED) {
            applyBuildSpoof(pkg, config.spoofProfile)
        }
        hookOculusUnity(pkg, lpparam.classLoader)
        hookUnrealForceQuit(pkg, lpparam.classLoader)
        hookPackageManager(pkg, lpparam.classLoader)
        hookOculusPlatformSdk(pkg, lpparam.classLoader)
    }

    private fun logForced(tag: String, message: String) {
        val line = "[Xposed][$tag] $message"
        Log.i(TAG, line)
        XposedBridge.log("$TAG: $line")
    }

    private fun extractPackageNameFromActivityRecord(record: Any?): String? {
        if (record == null) return null
        try {
            val pkg = XposedHelpers.getObjectField(record, "packageName") as? String
            if (!pkg.isNullOrEmpty()) return pkg
        } catch (_: Throwable) {
        }
        try {
            val info = XposedHelpers.getObjectField(record, "info") as? ActivityInfo
            if (!info?.packageName.isNullOrEmpty()) return info?.packageName
        } catch (_: Throwable) {
        }
        try {
            val appInfo = XposedHelpers.getObjectField(record, "appInfo") as? ApplicationInfo
            if (!appInfo?.packageName.isNullOrEmpty()) return appInfo?.packageName
        } catch (_: Throwable) {
        }
        return null
    }

    private fun forcePicoVrFlags(actInfo: ActivityInfo?, appInfo: ApplicationInfo?) {
        if (actInfo != null) {
            try {
                val ext = XposedHelpers.callMethod(actInfo, "getExt")
                if (ext != null) {
                    try {
                        XposedHelpers.callMethod(ext, "setVrActivity", 1)
                    } catch (_: Throwable) {
                        try {
                            XposedHelpers.callMethod(ext, "setVrActivity", true)
                        } catch (_: Throwable) {
                        }
                    }
                }
            } catch (_: Throwable) {
            }
        }
        val targetAppInfo = appInfo ?: actInfo?.applicationInfo
        if (targetAppInfo != null) {
            try {
                val smt = XposedHelpers.callMethod(targetAppInfo, "getSmtEx")
                if (smt != null) {
                    try {
                        XposedHelpers.setBooleanField(smt, "isVrApp", true)
                    } catch (_: Throwable) {
                    }
                }
            } catch (_: Throwable) {
            }
            try {
                val ext = XposedHelpers.callMethod(targetAppInfo, "getExt")
                if (ext != null) {
                    try {
                        XposedHelpers.callMethod(ext, "setVrApp", true)
                    } catch (_: Throwable) {
                        try {
                            XposedHelpers.callMethod(ext, "setVrApp", 1)
                        } catch (_: Throwable) {
                        }
                    }
                }
            } catch (_: Throwable) {
            }
        }
    }

    private fun injectVrActivityInfo(actInfo: ActivityInfo?, source: String) {
        if (actInfo == null) return
        val targetPkg = actInfo.packageName ?: actInfo.applicationInfo?.packageName ?: return
        if (targetPkg == "com.picoquest.bridge") return
        if (targetPkg !in enabledPackagesCached()) return
        val bundle = actInfo.metaData ?: Bundle().also { actInfo.metaData = it }
        bundle.putString("pvr.app.type", "vr")
        bundle.putString("com.picovr.type", "vr")
        bundle.putInt("pvr.display.orientation", 180)
        bundle.putInt("enable_cpt", 1)
        injectVrMetadata(actInfo.applicationInfo)
        forcePicoVrFlags(actInfo, actInfo.applicationInfo)
        if (injectedLogged.add("$source/$targetPkg")) {
            log("INFO", source, "Injected pvr.app.type=vr into $targetPkg")
        }
    }

    private fun injectVrResolveInfo(ri: ResolveInfo?, source: String) {
        if (ri == null) return
        injectVrActivityInfo(ri.activityInfo, source)
    }

    private fun injectVrResolveInfoResult(result: Any?, source: String) {
        if (result == null) return
        when (result) {
            is ResolveInfo -> injectVrResolveInfo(result, source)
            is List<*> -> {
                for (item in result) {
                    if (item is ResolveInfo) injectVrResolveInfo(item, source)
                }
            }
            else -> {
                try {
                    val list = XposedHelpers.callMethod(result, "getList") as? List<*>
                    if (list != null) {
                        for (item in list) {
                            if (item is ResolveInfo) injectVrResolveInfo(item, source)
                        }
                    }
                } catch (_: Throwable) {
                }
            }
        }
    }

    private fun hookSystemServerPackageManager(cl: ClassLoader) {
        val ppCls = XposedHelpers.findClassIfExists("android.content.pm.PackageParser", cl)
        if (ppCls != null) {
            for (mName in listOf("parsePackage", "parseMonolithicPackage", "parseBaseApk", "parseBaseApkCommon")) {
                try {
                    XposedBridge.hookAllMethods(ppCls, mName, object : XC_MethodHook() {
                        override fun afterHookedMethod(param: MethodHookParam) {
                            try {
                                val result = param.result ?: return
                                val pkgClass = XposedHelpers.findClassIfExists("android.content.pm.PackageParser\$Package", cl) ?: return
                                if (!pkgClass.isInstance(result)) return
                                val appInfo = XposedHelpers.getObjectField(result, "applicationInfo") as? ApplicationInfo ?: return
                                val targetPkg = appInfo.packageName ?: return
                                if (targetPkg !in enabledPackagesCached()) return
                                injectVrMetadata(appInfo)
                                forcePicoVrFlags(null, appInfo)
                                try {
                                    val mAppMetaData = XposedHelpers.getObjectField(result, "mAppMetaData") as? Bundle
                                        ?: Bundle().also { XposedHelpers.setObjectField(result, "mAppMetaData", it) }
                                    mAppMetaData.putString("pvr.app.type", "vr")
                                    mAppMetaData.putString("com.picovr.type", "vr")
                                    mAppMetaData.putInt("pvr.display.orientation", 180)
                                    mAppMetaData.putInt("enable_cpt", 1)
                                } catch (_: Throwable) {
                                }
                                try {
                                    val activities = XposedHelpers.getObjectField(result, "activities") as? List<*>
                                    if (activities != null) {
                                        for (act in activities) {
                                            if (act == null) continue
                                            val info = XposedHelpers.getObjectField(act, "info") as? ActivityInfo
                                            injectVrActivityInfo(info, "system_server")
                                        }
                                    }
                                } catch (_: Throwable) {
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
                for (mName in listOf("getApplicationInfo", "getApplicationInfoAsUser")) {
                    XposedBridge.hookAllMethods(pmsCls, mName, object : XC_MethodHook() {
                        override fun afterHookedMethod(param: MethodHookParam) {
                            try {
                                injectVrMetadataForAi(param.result as? ApplicationInfo, "system_server")
                            } catch (_: Throwable) {
                            }
                        }
                    })
                }
                for (mName in listOf("getActivityInfo", "getActivityInfoAsUser")) {
                    XposedBridge.hookAllMethods(pmsCls, mName, object : XC_MethodHook() {
                        override fun afterHookedMethod(param: MethodHookParam) {
                            try {
                                injectVrActivityInfo(param.result as? ActivityInfo, "system_server")
                            } catch (_: Throwable) {
                            }
                        }
                    })
                }
                for (mName in listOf("getPackageInfo", "getPackageInfoAsUser")) {
                    XposedBridge.hookAllMethods(pmsCls, mName, object : XC_MethodHook() {
                        override fun afterHookedMethod(param: MethodHookParam) {
                            try {
                                val pi = param.result as? PackageInfo ?: return
                                injectVrMetadataForAi(pi.applicationInfo, "system_server")
                                val acts = pi.activities
                                if (acts != null && pi.packageName in enabledPackagesCached()) {
                                    for (act in acts) {
                                        injectVrActivityInfo(act, "system_server")
                                    }
                                }
                            } catch (_: Throwable) {
                            }
                        }
                    })
                }
                for (mName in listOf("resolveIntent", "queryIntentActivities", "queryIntentActivitiesInternal")) {
                    try {
                        XposedBridge.hookAllMethods(pmsCls, mName, object : XC_MethodHook() {
                            override fun afterHookedMethod(param: MethodHookParam) {
                                try {
                                    injectVrResolveInfoResult(param.result, "system_server")
                                } catch (_: Throwable) {
                                }
                            }
                        })
                    } catch (_: Throwable) {
                    }
                }
                log("INFO", "system_server", "Hooked $clsName for PICO VR compositor metadata")
            } catch (t: Throwable) {
                log("ERROR", "system_server", "$clsName hook error: ${t.message}")
            }
        }
    }

    private fun hookActivityStartControllerExt(cl: ClassLoader) {
        val extCtrlCls = XposedHelpers.findClassIfExists("com.android.server.wm.ExtActivityStartControllerImpl", cl)
        if (extCtrlCls != null) {
            try {
                XposedBridge.hookAllMethods(extCtrlCls, "calculateDisplayId", object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        try {
                            val startActivity = param.args.getOrNull(0) ?: return
                            val targetPkg = extractPackageNameFromActivityRecord(startActivity) ?: return
                            if (targetPkg !in enabledPackagesCached()) return
                            val actInfo = XposedHelpers.getObjectField(startActivity, "info") as? ActivityInfo
                            val appInfo = XposedHelpers.getObjectField(startActivity, "appInfo") as? ApplicationInfo
                            injectVrActivityInfo(actInfo, "system_server")
                            injectVrMetadataForAi(appInfo, "system_server")
                            val launchParams = param.args.getOrNull(3)
                            if (launchParams != null) {
                                try {
                                    XposedHelpers.setIntField(launchParams, "mPreferredDisplayId", 0)
                                } catch (_: Throwable) {
                                }
                            }
                            if (appInfo != null) {
                                try {
                                    val ext = XposedHelpers.callMethod(appInfo, "getExt")
                                    if (ext != null) {
                                        XposedHelpers.callMethod(ext, "setDisplayId", 0)
                                    }
                                } catch (_: Throwable) {
                                }
                            }
                            param.result = null
                            logForced("SystemServer", "Forced VR launch (display 0) for $targetPkg")
                        } catch (_: Throwable) {
                        }
                    }
                })
                logForced("SystemServer", "Hooked ExtActivityStartControllerImpl.calculateDisplayId")
            } catch (t: Throwable) {
                log("ERROR", "system_server", "calculateDisplayId hook error: ${t.message}")
            }

            try {
                XposedBridge.hookAllMethods(extCtrlCls, "onWindowProcessControllerInit", object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        try {
                            val wpc = param.args.getOrNull(0) ?: return
                            val appInfo = XposedHelpers.getObjectField(wpc, "mInfo") as? ApplicationInfo ?: return
                            val targetPkg = appInfo.packageName ?: return
                            if (targetPkg !in enabledPackagesCached()) return
                            injectVrMetadata(appInfo)
                            forcePicoVrFlags(null, appInfo)
                        } catch (_: Throwable) {
                        }
                    }
                })
                logForced("SystemServer", "Hooked ExtActivityStartControllerImpl.onWindowProcessControllerInit")
            } catch (t: Throwable) {
                log("ERROR", "system_server", "onWindowProcessControllerInit hook error: ${t.message}")
            }
        } else {
            log("ERROR", "system_server", "ExtActivityStartControllerImpl not found")
        }

        val sysExtCls = XposedHelpers.findClassIfExists("com.android.server.wm.SystemExt", cl)
        if (sysExtCls != null) {
            try {
                XposedBridge.hookAllMethods(sysExtCls, "requestCreateVirtualDisplay", object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        try {
                            val startActivity = param.args.getOrNull(0) ?: return
                            val targetPkg = extractPackageNameFromActivityRecord(startActivity) ?: return
                            if (targetPkg !in enabledPackagesCached()) return
                            val actInfo = XposedHelpers.getObjectField(startActivity, "info") as? ActivityInfo
                            val appInfo = XposedHelpers.getObjectField(startActivity, "appInfo") as? ApplicationInfo
                            injectVrActivityInfo(actInfo, "system_server")
                            injectVrMetadataForAi(appInfo, "system_server")
                            param.result = 0
                            logForced("SystemServer", "Forced VR launch (display 0) for $targetPkg")
                        } catch (_: Throwable) {
                        }
                    }
                })
                logForced("SystemServer", "Hooked SystemExt.requestCreateVirtualDisplay")
            } catch (t: Throwable) {
                log("ERROR", "system_server", "requestCreateVirtualDisplay hook error: ${t.message}")
            }
        } else {
            log("ERROR", "system_server", "com.android.server.wm.SystemExt not found")
        }
    }

    private fun hookPicoShellPackageManager(pkg: String, cl: ClassLoader) {
        val apmCls = XposedHelpers.findClassIfExists("android.app.ApplicationPackageManager", cl)
            ?: XposedHelpers.findClassIfExists("android.content.pm.ApplicationPackageManager", cl)
            ?: run {
                log("ERROR", pkg, "ApplicationPackageManager not found in $pkg")
                return
            }

        try {
            for (mName in listOf("getApplicationInfo", "getApplicationInfoAsUser")) {
                XposedBridge.hookAllMethods(apmCls, mName, object : XC_MethodHook() {
                    override fun afterHookedMethod(param: MethodHookParam) {
                        try {
                            injectVrMetadataForAi(param.result as? ApplicationInfo, pkg)
                        } catch (_: Throwable) {
                        }
                    }
                })
            }
            for (mName in listOf("getActivityInfo", "getActivityInfoAsUser")) {
                try {
                    XposedBridge.hookAllMethods(apmCls, mName, object : XC_MethodHook() {
                        override fun afterHookedMethod(param: MethodHookParam) {
                            try {
                                injectVrActivityInfo(param.result as? ActivityInfo, pkg)
                            } catch (_: Throwable) {
                            }
                        }
                    })
                } catch (_: Throwable) {
                }
            }
            for (mName in listOf("getPackageInfo", "getPackageInfoAsUser")) {
                try {
                    XposedBridge.hookAllMethods(apmCls, mName, object : XC_MethodHook() {
                        override fun afterHookedMethod(param: MethodHookParam) {
                            try {
                                val pi = param.result as? PackageInfo ?: return
                                injectVrMetadataForAi(pi.applicationInfo, pkg)
                                val acts = pi.activities
                                if (acts != null && pi.packageName in enabledPackagesCached()) {
                                    for (act in acts) {
                                        injectVrActivityInfo(act, pkg)
                                    }
                                }
                            } catch (_: Throwable) {
                            }
                        }
                    })
                } catch (_: Throwable) {
                }
            }
            for (mName in listOf("resolveActivity", "resolveActivityAsUser", "queryIntentActivities", "queryIntentActivitiesAsUser")) {
                try {
                    XposedBridge.hookAllMethods(apmCls, mName, object : XC_MethodHook() {
                        override fun afterHookedMethod(param: MethodHookParam) {
                            try {
                                injectVrResolveInfoResult(param.result, pkg)
                            } catch (_: Throwable) {
                            }
                        }
                    })
                } catch (_: Throwable) {
                }
            }
            log("INFO", pkg, "Hooked ApplicationPackageManager (App/Activity/Package/Resolve/Query)")
        } catch (t: Throwable) {
            log("ERROR", pkg, "PICO shell PackageManager hook error: ${t.message}")
        }
    }

    @Suppress("DEPRECATION")
    private fun topRunningEnabledPackage(context: Context?): String? {
        if (context == null) return null
        val enabled = enabledPackagesCached()
        if (enabled.isEmpty()) return null
        return try {
            val am = context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager ?: return null
            val tasks = am.getRunningTasks(1)
            val top = tasks?.firstOrNull() ?: return null
            val pkg = top.topActivity?.packageName ?: top.baseActivity?.packageName ?: top.baseIntent.component?.packageName
            if (pkg != null && pkg in enabled) pkg else null
        } catch (_: Throwable) {
            null
        }
    }

    private fun hookSystemExtVrDecision(cl: ClassLoader) {
        val src = "com.picovr.systemext"
        val utils = XposedHelpers.findClassIfExists("com.bytedance.nativeshell.appmanager.AppManagerUtils", cl)
        if (utils == null) {
            log("ERROR", src, "AppManagerUtils not found")
        } else {
            for (method in utils.declaredMethods) {
                when (method.name) {
                    "isVrApp" -> try {
                        XposedBridge.hookMethod(method, object : XC_MethodHook() {
                            override fun beforeHookedMethod(param: MethodHookParam) {
                                val appInfo = param.args.firstOrNull() as? ApplicationInfo ?: return
                                val targetPkg = appInfo.packageName ?: return
                                if (targetPkg in enabledPackagesCached()) {
                                    injectVrMetadataForAi(appInfo, src)
                                    param.result = true
                                    if (injectedLogged.add("sysExt/isVrApp/$targetPkg")) {
                                        logForced("SystemExt", "Forced VR mode for $targetPkg (isVrApp)")
                                    }
                                }
                            }
                        })
                    } catch (_: Throwable) {
                    }
                    "isVrActivity" -> try {
                        XposedBridge.hookMethod(method, object : XC_MethodHook() {
                            override fun beforeHookedMethod(param: MethodHookParam) {
                                val actInfo = param.args.firstOrNull() as? ActivityInfo ?: return
                                val targetPkg = actInfo.packageName ?: actInfo.applicationInfo?.packageName ?: return
                                if (targetPkg in enabledPackagesCached()) {
                                    injectVrActivityInfo(actInfo, src)
                                    param.result = true
                                    if (injectedLogged.add("sysExt/isVrActivity/$targetPkg")) {
                                        logForced("SystemExt", "Forced VR mode for $targetPkg (isVrActivity)")
                                    }
                                }
                            }
                        })
                    } catch (_: Throwable) {
                    }
                    "isNearPanel" -> try {
                        XposedBridge.hookMethod(method, object : XC_MethodHook() {
                            override fun beforeHookedMethod(param: MethodHookParam) {
                                val actInfo = param.args.firstOrNull() as? ActivityInfo ?: return
                                val targetPkg = actInfo.packageName ?: actInfo.applicationInfo?.packageName ?: return
                                if (targetPkg in enabledPackagesCached()) {
                                    param.result = false
                                }
                            }
                        })
                    } catch (_: Throwable) {
                    }
                }
            }
        }

        val appUtils = XposedHelpers.findClassIfExists("com.pvr.common.AppUtils", cl)
        if (appUtils != null) {
            try {
                XposedBridge.hookAllMethods(appUtils, "getStartMode", object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        try {
                            val enabled = enabledPackagesCached()
                            if (enabled.isEmpty()) return
                            val targetPkg: String? = when (val a0 = param.args.getOrNull(0)) {
                                is ResolveInfo -> a0.activityInfo?.packageName
                                else -> when (val a1 = param.args.getOrNull(1)) {
                                    is Intent -> a1.component?.packageName ?: a1.`package`
                                    is String -> a1
                                    else -> null
                                }
                            }
                            if (targetPkg != null && targetPkg in enabled) {
                                (param.args.getOrNull(0) as? ResolveInfo)?.let { injectVrResolveInfo(it, src) }
                                param.result = "vr"
                                if (injectedLogged.add("sysExt/getStartMode/$targetPkg")) {
                                    logForced("SystemExt", "Forced VR mode for $targetPkg (AppUtils.getStartMode)")
                                }
                            }
                        } catch (_: Throwable) {
                        }
                    }
                })
            } catch (_: Throwable) {
            }
        } else {
            log("ERROR", src, "com.pvr.common.AppUtils not found")
        }

        val display = XposedHelpers.findClassIfExists("com.pvr.vrdisplay.until.PvrDisplayUntil", cl)
        if (display != null) {
            for (method in display.declaredMethods) {
                if (method.name == "is2DVrMode") {
                    try {
                        XposedBridge.hookMethod(method, object : XC_MethodHook() {
                            override fun beforeHookedMethod(param: MethodHookParam) {
                                val ctx = param.args.firstOrNull() as? Context
                                val target = forcedVrPackage.get() ?: topRunningEnabledPackage(ctx) ?: return
                                param.result = false
                                if (injectedLogged.add("sysExt/is2DVrMode/$target")) {
                                    logForced("SystemExt", "Forced VR mode for $target (is2DVrMode=false)")
                                }
                            }
                        })
                    } catch (_: Throwable) {
                    }
                } else if (method.name == "topActivityIsVrApp") {
                    try {
                        XposedBridge.hookMethod(method, object : XC_MethodHook() {
                            override fun beforeHookedMethod(param: MethodHookParam) {
                                val ctx = param.args.firstOrNull() as? Context
                                val target = forcedVrPackage.get() ?: topRunningEnabledPackage(ctx) ?: return
                                param.result = true
                                if (injectedLogged.add("sysExt/topActivityIsVrApp/$target")) {
                                    logForced("SystemExt", "Forced VR mode for $target (topActivityIsVrApp=true)")
                                }
                            }
                        })
                    } catch (_: Throwable) {
                    }
                }
            }
        } else {
            log("ERROR", src, "PvrDisplayUntil not found")
        }

        val starter = XposedHelpers.findClassIfExists("com.bytedance.nativeshell.appmanager.ActivityStarterControl", cl)
        if (starter != null) {
            for (method in starter.declaredMethods) {
                if (method.name != "handleStartActivityInner") continue
                try {
                    XposedBridge.hookMethod(method, object : XC_MethodHook() {
                        override fun beforeHookedMethod(param: MethodHookParam) {
                            try {
                                val targetAct = param.args.getOrNull(1) as? ActivityInfo
                                val intent = param.args.getOrNull(0) as? Intent
                                val targetPkg = targetAct?.packageName
                                    ?: targetAct?.applicationInfo?.packageName
                                    ?: intent?.component?.packageName
                                    ?: intent?.`package`
                                    ?: return
                                if (targetPkg !in enabledPackagesCached()) return
                                forcedVrPackage.set(targetPkg)
                                injectVrActivityInfo(targetAct, src)
                                param.result = 0
                                logForced("SystemExt", "Forced VR mode for $targetPkg (handleStartActivityInner -> quick allow)")
                            } catch (_: Throwable) {
                            }
                        }

                        override fun afterHookedMethod(param: MethodHookParam) {
                            forcedVrPackage.remove()
                        }
                    })
                } catch (_: Throwable) {
                }
            }
        } else {
            log("ERROR", src, "ActivityStarterControl not found")
        }

        val internal = XposedHelpers.findClassIfExists("com.bytedance.nativeshell.appmanager.AppManagerInternal", cl)
        if (internal != null) {
            for (method in internal.declaredMethods) {
                if (method.name != "handleNewA2DTask") continue
                try {
                    XposedBridge.hookMethod(method, object : XC_MethodHook() {
                        override fun beforeHookedMethod(param: MethodHookParam) {
                            try {
                                val data = param.args.getOrNull(0) as? Parcel ?: return
                                val reply = param.args.getOrNull(1) as? Parcel
                                val pos = data.dataPosition()
                                val actInfo = try {
                                    ActivityInfo.CREATOR.createFromParcel(data)
                                } finally {
                                    data.setDataPosition(pos)
                                }
                                val targetPkg = actInfo?.packageName ?: actInfo?.applicationInfo?.packageName ?: return
                                if (targetPkg !in enabledPackagesCached()) return
                                reply?.writeInt(0)
                                param.result = null
                                logForced("SystemExt", "Forced VR mode for $targetPkg (blocked handleNewA2DTask)")
                            } catch (_: Throwable) {
                            }
                        }
                    })
                } catch (_: Throwable) {
                }
            }
        } else {
            log("ERROR", src, "AppManagerInternal not found")
        }

        val appRecord = XposedHelpers.findClassIfExists("com.bytedance.nativeshell.appmanager.AppRecord", cl)
        if (appRecord != null) {
            try {
                XposedBridge.hookAllMethods(appRecord, "obtain", object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        try {
                            val actInfo = param.args.getOrNull(1) as? ActivityInfo ?: return
                            val targetPkg = actInfo.packageName ?: actInfo.applicationInfo?.packageName ?: return
                            if (targetPkg !in enabledPackagesCached()) return
                            param.result = null
                            logForced("SystemExt", "Forced VR mode for $targetPkg (blocked AppRecord.obtain)")
                        } catch (_: Throwable) {
                        }
                    }
                })
            } catch (_: Throwable) {
            }
        }
    }

    private fun hookUnityActivityPreOnCreate(pkg: String, cl: ClassLoader) {
        val unityCls = XposedHelpers.findClassIfExists("com.unity3d.player.UnityPlayerActivity", cl) ?: return
        try {
            XposedBridge.hookAllMethods(unityCls, "onCreate", object : XC_MethodHook() {
                override fun beforeHookedMethod(param: MethodHookParam) {
                    injectHelperDex(pkg, cl)
                }
            })
        } catch (_: Throwable) {
        }
    }

    private fun injectHelperDex(pkg: String, cl: ClassLoader) {
        if (!dexInjectedPackages.add(pkg)) return
        try {
            val dexFile = File(HELPER_DEX_PATH)
            if (!dexFile.canRead()) {
                dexInjectedPackages.remove(pkg)
                logForced("DexInject", "$HELPER_DEX_PATH not readable for $pkg")
                return
            }
            var injected = false
            try {
                val pathList = XposedHelpers.getObjectField(cl, "pathList")
                XposedHelpers.callMethod(pathList, "addDexPath", HELPER_DEX_PATH, null as File?)
                injected = true
            } catch (t: Throwable) {
                logForced("DexInject", "addDexPath fallback (${t.message})")
            }
            if (!injected) {
                val extra = DexClassLoader(HELPER_DEX_PATH, null, null, cl.parent)
                val extraList = XposedHelpers.getObjectField(extra, "pathList")
                val extraElements = XposedHelpers.getObjectField(extraList, "dexElements") as Array<*>
                val pathList = XposedHelpers.getObjectField(cl, "pathList")
                val current = XposedHelpers.getObjectField(pathList, "dexElements") as Array<*>
                val componentType = current.javaClass.componentType ?: Object::class.java
                val merged = ReflectArray.newInstance(componentType, current.size + extraElements.size)
                System.arraycopy(current, 0, merged, 0, current.size)
                System.arraycopy(extraElements, 0, merged, current.size, extraElements.size)
                XposedHelpers.setObjectField(pathList, "dexElements", merged)
            }
            val cls = Class.forName(DRIVER_LOADER_CLASS, false, cl)
            logForced("DexInject", "Injected $HELPER_DEX_PATH into $pkg; validated ${cls.name}")
        } catch (t: Throwable) {
            dexInjectedPackages.remove(pkg)
            logForced("DexInject", "Injection failed for $pkg: ${t.javaClass.simpleName}: ${t.message}")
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

    private fun injectVrMetadataForAi(appInfo: ApplicationInfo?, source: String) {
        if (appInfo == null) return
        val targetPkg = appInfo.packageName ?: return
        if (targetPkg == "com.picoquest.bridge") return
        if (targetPkg !in enabledPackagesCached()) return
        injectVrMetadata(appInfo)
        forcePicoVrFlags(null, appInfo)
        if (injectedLogged.add("$source/$targetPkg")) {
            log("INFO", source, "Injected pvr.app.type=vr into $targetPkg")
        }
    }

    private fun injectVrMetadata(appInfo: ApplicationInfo?) {
        if (appInfo == null) return
        val bundle = appInfo.metaData ?: Bundle().also { appInfo.metaData = it }
        bundle.putString("pvr.app.type", "vr")
        bundle.putString("com.picovr.type", "vr")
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

    @Suppress("DEPRECATION")
    private fun hookPackageManager(pkg: String, cl: ClassLoader) {
        val apmCls = XposedHelpers.findClassIfExists("android.app.ApplicationPackageManager", cl) ?: return

        try {
            XposedBridge.hookAllMethods(apmCls, "getApplicationInfo", object : XC_MethodHook() {
                override fun afterHookedMethod(param: MethodHookParam) {
                    try {
                        val requestedPkg = param.args.firstOrNull() as? String ?: return
                        if (requestedPkg == pkg) {
                            val ai = param.result as? ApplicationInfo
                            injectVrMetadata(ai)
                            forcePicoVrFlags(null, ai)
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
                            forcePicoVrFlags(null, pi?.applicationInfo)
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
