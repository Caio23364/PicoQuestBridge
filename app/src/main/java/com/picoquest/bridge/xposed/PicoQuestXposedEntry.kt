package com.picoquest.bridge.xposed

import android.app.Activity
import android.app.ActivityManager
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.pm.ActivityInfo
import android.content.pm.ApplicationInfo
import android.content.pm.PackageInfo
import android.content.pm.ResolveInfo
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.Parcel
import android.util.Log
import android.widget.Toast
import java.util.concurrent.atomic.AtomicBoolean
import com.picoquest.bridge.data.ConfigContract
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
import java.lang.reflect.Field
import java.lang.reflect.Method
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.Optional
import java.util.concurrent.ConcurrentHashMap

class PicoQuestXposedEntry : IXposedHookLoadPackage {

    companion object {
        private const val TAG = "PicoQuestBridge"
        private const val SELF_PACKAGE = "com.picoquest.bridge"
        private const val MARKER_INJECTED_VR = "pqb.injected_vr"
        private const val MARKER_INJECTED_GEN = "pqb.injected_gen"
        private const val MARKER_ADDED_SUPPORTED_DEVICES = "pqb.added_supported_devices"
        private const val EXTRA_PUSHED_PKG = "pqb_pushed_pkg"
        private const val HELPER_DEX_PATH = "/system/framework/pico_quest_helpers.dex"
        private const val DRIVER_LOADER_CLASS = "com.pico.xr.openxr_runtime.DriverLoader"

        private val PICO_SHELL_PACKAGES = setOf(
            "android",
            "com.picovr.systemext",
            "com.picoxr.xrshell",
            "com.pvr.vrshell",
            "com.pvr.appmanager"
        )

        private val injectedLogged = ConcurrentHashMap.newKeySet<String>()
        private val lastRoute = ConcurrentHashMap<String, String>()
        private val touchedPackages = ConcurrentHashMap.newKeySet<String>()
        private val dexInjectedPackages = ConcurrentHashMap.newKeySet<String>()
        private val PACKAGE_ACCESSOR_CACHE = ConcurrentHashMap<Class<*>, ClassPackageAccessors>()
        private val METHOD_CACHE = ConcurrentHashMap<Class<*>, ConcurrentHashMap<String, Optional<Method>>>()
        private val FIELD_CACHE = ConcurrentHashMap<Class<*>, ConcurrentHashMap<String, Optional<Field>>>()
        private val TIME_FORMATTER = object : ThreadLocal<SimpleDateFormat>() {
            override fun initialValue(): SimpleDateFormat = SimpleDateFormat("HH:mm:ss.SSS", Locale.US)
        }

        @Volatile private var lastGenerationKey: String = ""

        private class ClassPackageAccessors(
            val getPackageNameMethod: Method?,
            val stringFields: List<Field>,
            val componentNameField: Field?,
            val activityInfoField: Field?,
            val appInfoField: Field?
        )
    }

    private val launchStack = LaunchPackageStack()

    override fun handleLoadPackage(lpparam: XC_LoadPackage.LoadPackageParam) {
        // Never let an unexpected error escape into the host process. system_server is in
        // our Xposed scope, so an uncaught exception here would take the whole UI down
        // with it and produce a boot loop.
        try {
            installHooksQuietly(lpparam)
        } catch (t: Throwable) {
            try {
                Log.e(TAG, "[Xposed] hook setup failed for ${lpparam.packageName}: ${t.javaClass.simpleName}: ${t.message}")
            } catch (_: Throwable) {
            }
        }
    }

    private fun installHooksQuietly(lpparam: XC_LoadPackage.LoadPackageParam) {
        Log.i(TAG, "[Xposed] entry pkg=${lpparam.packageName} proc=${lpparam.processName}")
        val pkg = lpparam.packageName
        if (XposedConfigReader.processTag == "unknown" || pkg in PICO_SHELL_PACKAGES) {
            XposedConfigReader.processTag = lpparam.processName?.takeIf { it.isNotBlank() } ?: pkg
        }

        if (pkg == SELF_PACKAGE) {
            hookSelfStatus(lpparam.classLoader)
            return
        }

        if (pkg in PICO_SHELL_PACKAGES) {
            XposedConfigReader.prefetchAsync()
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

        if (XposedConfigReader.isModuleDisabled()) {
            log("INFO", pkg, "Global bridge DISABLED - no hooks applied")
            scheduleInactiveToast(pkg, lpparam.classLoader, "PicoQuestBridge is globally disabled")
            return
        }

        val config = XposedConfigReader.loadForPackage(pkg)
        if (config == null || !config.enabled) {
            log("INFO", pkg, "Vector/Xposed inactive for $pkg (missing or disabled config)")
            scheduleInactiveToast(pkg, lpparam.classLoader, "PicoQuestBridge is inactive for this app")
            return
        }

        log("INFO", pkg, "Vector/Xposed ACTIVE (spoof=${config.spoofProfile.name}, metaSvc=${config.simulateMetaServices})")
        injectHelperDex(pkg, lpparam.classLoader)
        hookUnityActivityPreOnCreate(pkg, lpparam.classLoader)

        if (config.spoofProfile != SpoofProfile.DISABLED) {
            MetaServicesSimulator.applyDeviceSpoof(pkg, lpparam.classLoader, config.spoofProfile)
        }
        hookOculusUnity(pkg, lpparam.classLoader)
        hookUnrealForceQuit(pkg, lpparam.classLoader)
        if (config.simulateMetaServices) {
            MetaServicesSimulator.install(pkg, lpparam.classLoader, config.spoofProfile) { ai ->
                if (injectVrMetadata(ai, XposedConfigReader.currentGenerationKey())) {
                    forcePicoVrFlags(null, ai)
                }
            }
        } else {
            hookPackageManager(pkg, lpparam.classLoader)
        }
        hookOculusPlatformSdk(pkg, lpparam.classLoader)
    }

    private fun scheduleInactiveToast(pkg: String, cl: ClassLoader, message: String) {
        val shown = AtomicBoolean(false)
        try {
            XposedHelpers.findAndHookMethod(
                Activity::class.java,
                "onResume",
                object : XC_MethodHook() {
                    override fun afterHookedMethod(param: MethodHookParam) {
                        if (!shown.compareAndSet(false, true)) return
                        val act = param.thisObject as? Activity ?: return
                        val appCtx = act.applicationContext ?: act
                        Handler(Looper.getMainLooper()).post {
                            try {
                                Toast.makeText(appCtx, message, Toast.LENGTH_SHORT).show()
                            } catch (_: Throwable) {
                            }
                        }
                    }
                }
            )
        } catch (t: Throwable) {
            log("WARN", pkg, "Failed to schedule inactive toast: ${t.message}")
        }
    }

    private fun syncSnapshot(): ConfigSnapshot {
        val snap = XposedConfigReader.snapshot()
        val gen = snap.generationKey
        if (gen != lastGenerationKey) {
            lastGenerationKey = gen
            injectedLogged.clear()
            lastRoute.clear()
        }
        return snap
    }

    private fun isPackageActive(pkg: String?): Boolean {
        if (pkg.isNullOrBlank() || pkg == SELF_PACKAGE) return false
        return pkg in syncSnapshot().activePackages
    }

    private fun findClassQuietly(name: String, cl: ClassLoader): Class<*>? =
        XposedHelpers.findClassIfExists(name, cl)

    private inline fun installHook(scope: String, name: String, block: () -> Unit) {
        try {
            block()
            logForced(scope, "installed $name")
        } catch (t: Throwable) {
            logForced(scope, "failed to install $name: ${t.message}")
        }
    }

    private fun logForced(tag: String, message: String) {
        val line = "[Xposed][$tag] $message"
        Log.i(TAG, line)
        XposedBridge.log("$TAG: $line")
    }

    private fun extractPackageName(arg: Any?): String? {
        if (arg == null) return null
        return when (arg) {
            is String -> arg.takeIf { ConfigContract.isValidPackageName(it) }
            is ActivityInfo -> arg.packageName ?: arg.applicationInfo?.packageName
            is ApplicationInfo -> arg.packageName
            is ResolveInfo -> arg.activityInfo?.packageName
                ?: arg.activityInfo?.applicationInfo?.packageName
                ?: arg.resolvePackageName
            is ComponentName -> arg.packageName
            is Intent -> arg.component?.packageName ?: arg.`package`
            else -> extractPackageFromObject(arg)
        }?.takeIf { it.isNotBlank() }
    }

    private fun findMethodCached(cls: Class<*>, name: String, vararg paramTypes: Class<*>): Method? {
        val classMap = METHOD_CACHE.computeIfAbsent(cls) { ConcurrentHashMap() }
        val key = if (paramTypes.isEmpty()) {
            name
        } else {
            buildString {
                append(name)
                for (pt in paramTypes) append('#').append(pt.name)
            }
        }
        return classMap.computeIfAbsent(key) {
            var c: Class<*>? = cls
            var found: Method? = null
            while (c != null && found == null) {
                found = c.declaredMethods.firstOrNull { m ->
                    m.name == name && m.parameterTypes.contentEquals(paramTypes)
                }
                c = c.superclass
            }
            found?.apply { isAccessible = true }
            Optional.ofNullable(found)
        }.orElse(null)
    }

    private fun findFieldCached(cls: Class<*>, name: String): Field? {
        val classMap = FIELD_CACHE.computeIfAbsent(cls) { ConcurrentHashMap() }
        return classMap.computeIfAbsent(name) {
            var c: Class<*>? = cls
            var found: Field? = null
            while (c != null && found == null) {
                found = c.declaredFields.firstOrNull { it.name == name }
                c = c.superclass
            }
            found?.apply { isAccessible = true }
            Optional.ofNullable(found)
        }.orElse(null)
    }

    private fun callMethodCached0(obj: Any, name: String): Any? {
        val m = findMethodCached(obj.javaClass, name) ?: return null
        return m.invoke(obj)
    }

    private fun callMethodCachedInt1(obj: Any, name: String, arg: Int): Boolean {
        val m = findMethodCached(obj.javaClass, name, Int::class.javaPrimitiveType!!) ?: return false
        m.invoke(obj, arg)
        return true
    }

    private fun extractPackageFromObject(obj: Any): String? {
        val cls = obj.javaClass
        val accessors = PACKAGE_ACCESSOR_CACHE.computeIfAbsent(cls) { c ->
            val getter = findMethodCached(c, "getPackageName")?.takeIf { it.returnType == String::class.java }
            val strFields = buildList {
                findFieldCached(c, "mPackageName")?.takeIf { it.type == String::class.java }?.let(::add)
                findFieldCached(c, "packageName")?.takeIf { it.type == String::class.java }?.let(::add)
            }
            ClassPackageAccessors(
                getPackageNameMethod = getter,
                stringFields = strFields,
                componentNameField = findFieldCached(c, "mComponentName"),
                activityInfoField = findFieldCached(c, "info"),
                appInfoField = findFieldCached(c, "appInfo")
            )
        }

        accessors.getPackageNameMethod?.let { m ->
            try {
                val res = m.invoke(obj) as? String
                if (!res.isNullOrBlank()) return res
            } catch (_: Throwable) {
            }
        }
        for (field in accessors.stringFields) {
            try {
                val value = field.get(obj) as? String
                if (!value.isNullOrBlank()) return value
            } catch (_: Throwable) {
            }
        }
        accessors.componentNameField?.let { f ->
            try {
                val cn = f.get(obj) as? ComponentName
                if (!cn?.packageName.isNullOrBlank()) return cn?.packageName
            } catch (_: Throwable) {
            }
        }
        accessors.activityInfoField?.let { f ->
            try {
                val info = f.get(obj) as? ActivityInfo
                val pkg = info?.packageName ?: info?.applicationInfo?.packageName
                if (!pkg.isNullOrBlank()) return pkg
            } catch (_: Throwable) {
            }
        }
        accessors.appInfoField?.let { f ->
            try {
                val appInfo = f.get(obj) as? ApplicationInfo
                if (!appInfo?.packageName.isNullOrBlank()) return appInfo?.packageName
            } catch (_: Throwable) {
            }
        }
        return null
    }

    private fun extractPackageOrLaunch(arg: Any?): String? =
        extractPackageName(arg) ?: launchStack.current()

    private fun forcePicoVrFlags(actInfo: ActivityInfo?, appInfo: ApplicationInfo?, enable: Boolean = true) {
        if (actInfo != null) {
            try {
                val ext = callMethodCached0(actInfo, "getExt")
                if (ext != null) {
                    if (enable) {
                        if (!callMethodCachedInt1(ext, "setVrActivity", 1)) {
                            findFieldCached(ext.javaClass, "vrActivityFlag")?.let { f ->
                                val cur = f.getInt(ext)
                                f.setInt(ext, cur or 1)
                            }
                        }
                    } else {
                        // ExtActivityInfoImpl.setVrActivity(int) uses bitwise OR (vrActivityFlag |= flag),
                        // so setVrActivity(0) is a no-op. Clear FLAG_VR_ACTIVITY (bit 0) directly.
                        findFieldCached(ext.javaClass, "vrActivityFlag")?.let { f ->
                            val cur = f.getInt(ext)
                            f.setInt(ext, cur and 1.inv())
                        }
                    }
                }
            } catch (_: Throwable) {
            }
        }
        val targetAppInfo = appInfo ?: actInfo?.applicationInfo
        if (targetAppInfo != null) {
            try {
                val smt = callMethodCached0(targetAppInfo, "getSmtEx")
                if (smt != null) {
                    findFieldCached(smt.javaClass, "isVrApp")?.setBoolean(smt, enable)
                }
            } catch (_: Throwable) {
            }
            try {
                val ext = callMethodCached0(targetAppInfo, "getExt")
                if (ext != null) {
                    if (enable) {
                        if (!callMethodCachedInt1(ext, "setVrAppFlag", 1)) {
                            findFieldCached(ext.javaClass, "mVrAppFlag")?.let { f ->
                                val cur = f.getInt(ext)
                                f.setInt(ext, cur or 1)
                            }
                        }
                    } else {
                        // ExtApplicationInfoImpl.setVrAppFlag(int) uses bitwise OR (mVrAppFlag |= flag).
                        // Clear FLAG_VR_APP (1) and FLAG_APPLICATION_HAVE_VR_FLAG (4) directly,
                        // and reset mDisplayId back to -1 so PICO OS routes it to a 2D virtual display.
                        findFieldCached(ext.javaClass, "mVrAppFlag")?.let { f ->
                            val cur = f.getInt(ext)
                            f.setInt(ext, cur and 5.inv())
                        }
                        if (!callMethodCachedInt1(ext, "setDisplayId", -1)) {
                            findFieldCached(ext.javaClass, "mDisplayId")?.setInt(ext, -1)
                        }
                    }
                }
            } catch (_: Throwable) {
            }
        }
    }

    private fun putVrMetadataKeys(bundle: Bundle) {
        bundle.putBoolean(MARKER_INJECTED_VR, true)
        bundle.putString("pvr.app.type", "vr")
        bundle.putString("com.picovr.type", "vr")
        bundle.putInt("pvr.display.orientation", 180)
        bundle.putInt("enable_cpt", 1)
        bundle.putString("com.pvr.hmd.trackingmode", "6dof")
        bundle.putString("com.pvr.controller.trackingmode", "6dof")
        if (!bundle.containsKey("com.oculus.supportedDevices")) {
            bundle.putString("com.oculus.supportedDevices", "all")
            bundle.putBoolean(MARKER_ADDED_SUPPORTED_DEVICES, true)
        }
        bundle.remove("pico.vr.position")
        bundle.remove("pico.vr.position.overlay")
        bundle.remove("pvr.2dtovr.mode")
    }

    private fun removeVrMetadataKeys(bundle: Bundle) {
        if (bundle.getBoolean(MARKER_ADDED_SUPPORTED_DEVICES, false)) {
            bundle.remove("com.oculus.supportedDevices")
        }
        bundle.remove(MARKER_ADDED_SUPPORTED_DEVICES)
        bundle.remove(MARKER_INJECTED_VR)
        bundle.remove(MARKER_INJECTED_GEN)
        bundle.remove("pvr.app.type")
        bundle.remove("com.picovr.type")
        bundle.remove("pvr.display.orientation")
        bundle.remove("enable_cpt")
        bundle.remove("com.pvr.hmd.trackingmode")
        bundle.remove("com.pvr.controller.trackingmode")
        bundle.remove("com.oculus.vr.focusaware")
        bundle.remove("com.yvr.intent.category.VR")
        bundle.remove("android.max_aspect")
    }

    private fun revertVrMetadataIfTouched(actInfo: ActivityInfo?, appInfo: ApplicationInfo?, source: String) {
        val targetPkg = actInfo?.packageName
            ?: actInfo?.applicationInfo?.packageName
            ?: appInfo?.packageName
            ?: return
        if (targetPkg == SELF_PACKAGE) return
        val targetApp = appInfo ?: actInfo?.applicationInfo
        val actMarked = actInfo?.metaData?.getBoolean(MARKER_INJECTED_VR, false) == true
        val appMarked = targetApp?.metaData?.getBoolean(MARKER_INJECTED_VR, false) == true
        if (targetPkg !in touchedPackages && !actMarked && !appMarked) return

        actInfo?.metaData?.let { orig ->
            val cleaned = Bundle(orig)
            removeVrMetadataKeys(cleaned)
            actInfo.metaData = cleaned
        }
        targetApp?.metaData?.let { orig ->
            val cleaned = Bundle(orig)
            removeVrMetadataKeys(cleaned)
            targetApp.metaData = cleaned
        }
        forcePicoVrFlags(actInfo, targetApp, enable = false)
        touchedPackages.remove(targetPkg)
        if (injectedLogged.add("revert/$source/$targetPkg")) {
            log("INFO", source, "Reverted VR metadata/flags for disabled pkg=$targetPkg")
        }
    }

    private fun applyOrRevertVrForActivityInfo(actInfo: ActivityInfo?, source: String) {
        if (actInfo == null) return
        val targetPkg = actInfo.packageName ?: actInfo.applicationInfo?.packageName ?: return
        if (targetPkg == SELF_PACKAGE) return
        val snap = syncSnapshot()
        if (targetPkg !in snap.activePackages) {
            revertVrMetadataIfTouched(actInfo, actInfo.applicationInfo, source)
            return
        }
        val orig = actInfo.metaData
        val actNeedsUpdate = orig == null ||
            !orig.getBoolean(MARKER_INJECTED_VR, false) ||
            orig.getString(MARKER_INJECTED_GEN) != snap.generationKey
        if (actNeedsUpdate) {
            val bundle = if (orig != null) Bundle(orig) else Bundle()
            putVrMetadataKeys(bundle)
            bundle.putString(MARKER_INJECTED_GEN, snap.generationKey)
            actInfo.metaData = bundle
        }
        touchedPackages.add(targetPkg)
        val appUpdated = injectVrMetadata(actInfo.applicationInfo, snap.generationKey)
        if (actNeedsUpdate || appUpdated) {
            forcePicoVrFlags(
                if (actNeedsUpdate) actInfo else null,
                if (actNeedsUpdate || appUpdated) actInfo.applicationInfo else null,
                enable = true
            )
        }
        if (injectedLogged.add("$source/$targetPkg")) {
            log("INFO", source, "Injected pvr.app.type=vr into $targetPkg")
        }
    }

    private fun applyOrRevertVrForAppInfo(appInfo: ApplicationInfo?, source: String) {
        if (appInfo == null) return
        val targetPkg = appInfo.packageName ?: return
        if (targetPkg == SELF_PACKAGE) return
        val snap = syncSnapshot()
        if (targetPkg !in snap.activePackages) {
            revertVrMetadataIfTouched(null, appInfo, source)
            return
        }
        if (injectVrMetadata(appInfo, snap.generationKey)) {
            forcePicoVrFlags(null, appInfo, enable = true)
        }
        if (injectedLogged.add("$source/$targetPkg")) {
            log("INFO", source, "Injected pvr.app.type=vr into $targetPkg")
        }
    }

    private fun applyOrRevertVrForResolveInfo(ri: ResolveInfo?, source: String) {
        if (ri == null) return
        applyOrRevertVrForActivityInfo(ri.activityInfo, source)
    }

    private fun applyOrRevertVrForResolveInfoResult(result: Any?, source: String) {
        if (result == null) return
        when (result) {
            is ResolveInfo -> applyOrRevertVrForResolveInfo(result, source)
            is List<*> -> {
                for (item in result) {
                    if (item is ResolveInfo) applyOrRevertVrForResolveInfo(item, source)
                }
            }
            else -> {
                try {
                    val list = callMethodCached0(result, "getList") as? List<*>
                    if (list != null) {
                        for (item in list) {
                            if (item is ResolveInfo) applyOrRevertVrForResolveInfo(item, source)
                        }
                    }
                } catch (_: Throwable) {
                }
            }
        }
    }

    private fun hookSystemServerPackageManager(cl: ClassLoader) {
        // On Android 12+, PackageManagerService delegates to ComputerEngine. Hooking ComputerEngine
        // when present avoids running every PMS hook twice per query.
        val engineCls = findClassQuietly("com.android.server.pm.ComputerEngine", cl)
        val pmsCls = engineCls ?: findClassQuietly("com.android.server.pm.PackageManagerService", cl) ?: return
        val clsName = pmsCls.name
        installHook("system_server", clsName) {
                for (mName in listOf("getApplicationInfo", "getApplicationInfoAsUser")) {
                    XposedBridge.hookAllMethods(pmsCls, mName, object : XC_MethodHook() {
                        override fun afterHookedMethod(param: MethodHookParam) {
                            try {
                                applyOrRevertVrForAppInfo(param.result as? ApplicationInfo, "system_server")
                            } catch (_: Throwable) {
                            }
                        }
                    })
                }
                for (mName in listOf("getActivityInfo", "getActivityInfoAsUser")) {
                    XposedBridge.hookAllMethods(pmsCls, mName, object : XC_MethodHook() {
                        override fun afterHookedMethod(param: MethodHookParam) {
                            try {
                                applyOrRevertVrForActivityInfo(param.result as? ActivityInfo, "system_server")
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
                                applyOrRevertVrForAppInfo(pi.applicationInfo, "system_server")
                                val acts = pi.activities
                                if (acts != null) {
                                    for (act in acts) {
                                        applyOrRevertVrForActivityInfo(act, "system_server")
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
                                    applyOrRevertVrForResolveInfoResult(param.result, "system_server")
                                } catch (_: Throwable) {
                                }
                            }
                        })
                    } catch (_: Throwable) {
                    }
                }
        }
    }

    private fun hookActivityStartControllerExt(cl: ClassLoader) {
        val extCtrlCls = findClassQuietly("com.android.server.wm.ExtActivityStartControllerImpl", cl)
        if (extCtrlCls != null) {
            installHook("SystemServer", "ExtActivityStartControllerImpl.calculateDisplayId") {
                XposedBridge.hookAllMethods(extCtrlCls, "calculateDisplayId", object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        try {
                            val startActivity = param.args.getOrNull(0) ?: return
                            val targetPkg = extractPackageName(startActivity) ?: return
                            val actInfo = findFieldCached(startActivity.javaClass, "info")
                                ?.get(startActivity) as? ActivityInfo
                            val appInfo = findFieldCached(startActivity.javaClass, "appInfo")
                                ?.get(startActivity) as? ApplicationInfo
                            if (!isPackageActive(targetPkg)) {
                                val wasTouched = targetPkg in touchedPackages ||
                                    actInfo?.metaData?.getBoolean(MARKER_INJECTED_VR, false) == true ||
                                    appInfo?.metaData?.getBoolean(MARKER_INJECTED_VR, false) == true
                                revertVrMetadataIfTouched(actInfo, appInfo, "system_server")
                                if (wasTouched) {
                                    val candidateTask = param.args.getOrNull(1)
                                    if (candidateTask != null) {
                                        val stackDisplay = runCatching {
                                            val stack = callMethodCached0(candidateTask, "getStack")
                                            if (stack != null) {
                                                findFieldCached(stack.javaClass, "mDisplayId")?.getInt(stack) ?: -1
                                            } else {
                                                -1
                                            }
                                        }.getOrDefault(-1)
                                        if (stackDisplay == 0) {
                                            param.args[1] = null
                                        }
                                    }
                                    val options = param.args.getOrNull(2)
                                    if (options != null) {
                                        runCatching {
                                            val launchDisp = callMethodCached0(options, "getLaunchDisplayId") as? Int
                                            if (launchDisp == 0) {
                                                callMethodCachedInt1(options, "setLaunchDisplayId", -1)
                                            }
                                        }
                                    }
                                    val lp = param.args.getOrNull(3)
                                    if (lp != null) {
                                        runCatching {
                                            findFieldCached(lp.javaClass, "mPreferredDisplayId")?.let { f ->
                                                if (f.getInt(lp) == 0) {
                                                    f.setInt(lp, -1)
                                                }
                                            }
                                        }
                                    }
                                }
                                return
                            }
                            applyOrRevertVrForActivityInfo(actInfo, "system_server")
                            applyOrRevertVrForAppInfo(appInfo, "system_server")
                            val launchParams = param.args.getOrNull(3)
                            if (launchParams != null) {
                                try {
                                    findFieldCached(launchParams.javaClass, "mPreferredDisplayId")
                                        ?.setInt(launchParams, 0)
                                } catch (_: Throwable) {
                                }
                            }
                            if (appInfo != null) {
                                try {
                                    val ext = callMethodCached0(appInfo, "getExt")
                                    if (ext != null) {
                                        callMethodCachedInt1(ext, "setDisplayId", 0)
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
            }

            installHook("SystemServer", "ExtActivityStartControllerImpl.onWindowProcessControllerInit") {
                XposedBridge.hookAllMethods(extCtrlCls, "onWindowProcessControllerInit", object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        try {
                            val wpc = param.args.getOrNull(0) ?: return
                            val appInfo = findFieldCached(wpc.javaClass, "mInfo")
                                ?.get(wpc) as? ApplicationInfo ?: return
                            applyOrRevertVrForAppInfo(appInfo, "system_server")
                        } catch (_: Throwable) {
                        }
                    }
                })
            }
        } else {
            log("ERROR", "system_server", "ExtActivityStartControllerImpl not found")
        }

        val sysExtCls = findClassQuietly("com.android.server.wm.SystemExt", cl)
        if (sysExtCls != null) {
            installHook("SystemServer", "SystemExt.requestCreateVirtualDisplay") {
                XposedBridge.hookAllMethods(sysExtCls, "requestCreateVirtualDisplay", object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        try {
                            val startActivity = param.args.getOrNull(0) ?: return
                            val targetPkg = extractPackageName(startActivity) ?: return
                            val actInfo = findFieldCached(startActivity.javaClass, "info")
                                ?.get(startActivity) as? ActivityInfo
                            val appInfo = findFieldCached(startActivity.javaClass, "appInfo")
                                ?.get(startActivity) as? ApplicationInfo
                            if (!isPackageActive(targetPkg)) {
                                revertVrMetadataIfTouched(actInfo, appInfo, "system_server")
                                return
                            }
                            applyOrRevertVrForActivityInfo(actInfo, "system_server")
                            applyOrRevertVrForAppInfo(appInfo, "system_server")
                            param.result = 0
                            logForced("SystemServer", "Forced VR launch (display 0) for $targetPkg")
                        } catch (_: Throwable) {
                        }
                    }
                })
            }
        } else {
            log("ERROR", "system_server", "com.android.server.wm.SystemExt not found")
        }
    }

    private fun hookPicoShellPackageManager(pkg: String, cl: ClassLoader) {
        val apmCls = findClassQuietly("android.app.ApplicationPackageManager", cl)
            ?: findClassQuietly("android.content.pm.ApplicationPackageManager", cl)
            ?: run {
                log("ERROR", pkg, "ApplicationPackageManager not found in $pkg")
                return
            }

        installHook(pkg, "ApplicationPackageManager") {
            for (mName in listOf("getApplicationInfo", "getApplicationInfoAsUser")) {
                XposedBridge.hookAllMethods(apmCls, mName, object : XC_MethodHook() {
                    override fun afterHookedMethod(param: MethodHookParam) {
                        try {
                            applyOrRevertVrForAppInfo(param.result as? ApplicationInfo, pkg)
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
                                applyOrRevertVrForActivityInfo(param.result as? ActivityInfo, pkg)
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
                                applyOrRevertVrForAppInfo(pi.applicationInfo, pkg)
                                val acts = pi.activities
                                if (acts != null) {
                                    for (act in acts) {
                                        applyOrRevertVrForActivityInfo(act, pkg)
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
                                applyOrRevertVrForResolveInfoResult(param.result, pkg)
                            } catch (_: Throwable) {
                            }
                        }
                    })
                } catch (_: Throwable) {
                }
            }
        }
    }

    @Suppress("DEPRECATION")
    private fun topRunningEnabledPackage(context: Context?): String? {
        if (context == null) return null
        val enabled = syncSnapshot().activePackages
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
        val utils = findClassQuietly("com.bytedance.nativeshell.appmanager.AppManagerUtils", cl)
        if (utils == null) {
            log("ERROR", src, "AppManagerUtils not found")
        } else {
            installHook("SystemExt", "AppManagerUtils") {
                for (method in utils.declaredMethods) {
                    when (method.name) {
                        "isVrApp" -> XposedBridge.hookMethod(method, object : XC_MethodHook() {
                            override fun beforeHookedMethod(param: MethodHookParam) {
                                val firstArg = param.args.firstOrNull()
                                val targetPkg = extractPackageOrLaunch(firstArg) ?: return
                                if (isPackageActive(targetPkg)) {
                                    (firstArg as? ApplicationInfo)?.let { applyOrRevertVrForAppInfo(it, src) }
                                    param.result = true
                                    if (injectedLogged.add("sysExt/isVrApp/$targetPkg")) {
                                        logForced("SystemExt", "Forced VR mode for $targetPkg (isVrApp)")
                                    }
                                } else {
                                    (firstArg as? ApplicationInfo)?.let { revertVrMetadataIfTouched(null, it, src) }
                                }
                            }
                        })
                        "isVrActivity" -> XposedBridge.hookMethod(method, object : XC_MethodHook() {
                            override fun beforeHookedMethod(param: MethodHookParam) {
                                val firstArg = param.args.firstOrNull()
                                val targetPkg = extractPackageOrLaunch(firstArg) ?: return
                                if (isPackageActive(targetPkg)) {
                                    (firstArg as? ActivityInfo)?.let { applyOrRevertVrForActivityInfo(it, src) }
                                    param.result = true
                                    if (injectedLogged.add("sysExt/isVrActivity/$targetPkg")) {
                                        logForced("SystemExt", "Forced VR mode for $targetPkg (isVrActivity)")
                                    }
                                } else {
                                    (firstArg as? ActivityInfo)?.let { revertVrMetadataIfTouched(it, it.applicationInfo, src) }
                                }
                            }
                        })
                        "isNearPanel" -> XposedBridge.hookMethod(method, object : XC_MethodHook() {
                            override fun beforeHookedMethod(param: MethodHookParam) {
                                val targetPkg = extractPackageOrLaunch(param.args.firstOrNull()) ?: return
                                if (isPackageActive(targetPkg)) {
                                    param.result = false
                                }
                            }
                        })
                        "getVrSpacePosition" -> XposedBridge.hookMethod(method, object : XC_MethodHook() {
                            override fun beforeHookedMethod(param: MethodHookParam) {
                                val targetPkg = extractPackageOrLaunch(param.args.firstOrNull()) ?: return
                                if (isPackageActive(targetPkg)) {
                                    param.result = null
                                    if (injectedLogged.add("sysExt/getVrSpacePosition/$targetPkg")) {
                                        logForced("SystemExt", "Cleared VrSpacePosition for $targetPkg")
                                    }
                                }
                            }
                        })
                    }
                }
            }
        }

        val appUtils = findClassQuietly("com.pvr.common.AppUtils", cl)
        if (appUtils != null) {
            installHook("SystemExt", "AppUtils.getStartMode") {
                XposedBridge.hookAllMethods(appUtils, "getStartMode", object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        try {
                            val a0 = param.args.getOrNull(0)
                            val a1 = param.args.getOrNull(1)
                            val targetPkg = extractPackageName(a0)
                                ?: extractPackageName(a1)
                                ?: launchStack.current()
                                ?: return
                            if (isPackageActive(targetPkg)) {
                                (a0 as? ResolveInfo)?.let { applyOrRevertVrForResolveInfo(it, src) }
                                param.result = "vr"
                                if (injectedLogged.add("sysExt/getStartMode/$targetPkg")) {
                                    logForced("SystemExt", "Forced VR mode for $targetPkg (AppUtils.getStartMode)")
                                }
                            } else {
                                (a0 as? ResolveInfo)?.let {
                                    revertVrMetadataIfTouched(it.activityInfo, it.activityInfo?.applicationInfo, src)
                                }
                            }
                        } catch (_: Throwable) {
                        }
                    }
                })
            }
        } else {
            log("ERROR", src, "com.pvr.common.AppUtils not found")
        }

        val display = findClassQuietly("com.pvr.vrdisplay.until.PvrDisplayUntil", cl)
        if (display != null) {
            installHook("SystemExt", "PvrDisplayUntil") {
                for (method in display.declaredMethods) {
                    if (method.name == "is2DVrMode") {
                        XposedBridge.hookMethod(method, object : XC_MethodHook() {
                            override fun beforeHookedMethod(param: MethodHookParam) {
                                val ctx = param.args.firstOrNull() as? Context
                                val target = launchStack.current() ?: topRunningEnabledPackage(ctx) ?: return
                                if (!isPackageActive(target)) return
                                param.result = false
                                if (injectedLogged.add("sysExt/is2DVrMode/$target")) {
                                    logForced("SystemExt", "Forced VR mode for $target (is2DVrMode=false)")
                                }
                            }
                        })
                    } else if (method.name == "topActivityIsVrApp") {
                        XposedBridge.hookMethod(method, object : XC_MethodHook() {
                            override fun beforeHookedMethod(param: MethodHookParam) {
                                val ctx = param.args.firstOrNull() as? Context
                                val target = launchStack.current() ?: topRunningEnabledPackage(ctx) ?: return
                                if (!isPackageActive(target)) return
                                param.result = true
                                if (injectedLogged.add("sysExt/topActivityIsVrApp/$target")) {
                                    logForced("SystemExt", "Forced VR mode for $target (topActivityIsVrApp=true)")
                                }
                            }
                        })
                    }
                }
            }
        } else {
            log("ERROR", src, "PvrDisplayUntil not found")
        }

        val starter = findClassQuietly("com.bytedance.nativeshell.appmanager.ActivityStarterControl", cl)
        if (starter != null) {
            installHook("SystemExt", "ActivityStarterControl.handleStartActivityInner") {
                XposedBridge.hookAllMethods(starter, "handleStartActivityInner", object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        try {
                            val targetAct = param.args.getOrNull(1) as? ActivityInfo
                            val targetPkg = extractPackageName(targetAct)
                                ?: extractPackageName(param.args.getOrNull(0))
                                ?: return
                            launchStack.push(targetPkg)
                            param.setObjectExtra(EXTRA_PUSHED_PKG, targetPkg)
                            if (isPackageActive(targetPkg)) {
                                applyOrRevertVrForActivityInfo(targetAct, src)
                                param.result = 0
                                logForced("SystemExt", "Forced VR mode for $targetPkg (handleStartActivityInner -> quick allow)")
                            } else {
                                revertVrMetadataIfTouched(targetAct, targetAct?.applicationInfo, src)
                            }
                        } catch (_: Throwable) {
                        }
                    }

                    override fun afterHookedMethod(param: MethodHookParam) {
                        val pushed = param.getObjectExtra(EXTRA_PUSHED_PKG) as? String
                        launchStack.pop(pushed)
                    }
                })
            }

            installHook("SystemExt", "ActivityStarterControl.checkAppSwitchAllowed") {
                XposedBridge.hookAllMethods(starter, "checkAppSwitchAllowed", object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        try {
                            val actInfo = param.args.getOrNull(1) as? ActivityInfo
                            val targetPkg = extractPackageName(actInfo)
                                ?: extractPackageName(param.args.getOrNull(0))
                                ?: return
                            launchStack.push(targetPkg)
                            param.setObjectExtra(EXTRA_PUSHED_PKG, targetPkg)
                            if (isPackageActive(targetPkg)) {
                                applyOrRevertVrForActivityInfo(actInfo, src)
                            } else {
                                revertVrMetadataIfTouched(actInfo, actInfo?.applicationInfo, src)
                            }
                        } catch (_: Throwable) {
                        }
                    }

                    override fun afterHookedMethod(param: MethodHookParam) {
                        val pushed = param.getObjectExtra(EXTRA_PUSHED_PKG) as? String
                        launchStack.pop(pushed)
                    }
                })
            }
        } else {
            log("ERROR", src, "ActivityStarterControl not found")
        }

        val internal = findClassQuietly("com.bytedance.nativeshell.appmanager.AppManagerInternal", cl)
        if (internal != null) {
            installHook("SystemExt", "AppManagerInternal.handleNewA2DTask") {
                XposedBridge.hookAllMethods(internal, "handleNewA2DTask", object : XC_MethodHook() {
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
                            val targetPkg = extractPackageName(actInfo) ?: return
                            if (!isPackageActive(targetPkg)) return
                            reply?.writeInt(0)
                            param.result = null
                            logForced("SystemExt", "Forced VR mode for $targetPkg (blocked handleNewA2DTask)")
                        } catch (_: Throwable) {
                        }
                    }
                })
            }
        } else {
            log("ERROR", src, "AppManagerInternal not found")
        }

        val appRecord = findClassQuietly("com.bytedance.nativeshell.appmanager.AppRecord", cl)
        if (appRecord != null) {
            installHook("SystemExt", "AppRecord.obtain") {
                XposedBridge.hookAllMethods(appRecord, "obtain", object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        try {
                            val actInfo = param.args.getOrNull(1) as? ActivityInfo ?: return
                            val targetPkg = extractPackageName(actInfo) ?: return
                            launchStack.push(targetPkg)
                            param.setObjectExtra(EXTRA_PUSHED_PKG, targetPkg)
                            if (isPackageActive(targetPkg)) {
                                applyOrRevertVrForActivityInfo(actInfo, src)
                                param.result = null
                                logForced("SystemExt", "Forced VR mode for $targetPkg (blocked AppRecord.obtain)")
                            } else {
                                revertVrMetadataIfTouched(actInfo, actInfo.applicationInfo, src)
                            }
                        } catch (_: Throwable) {
                        }
                    }

                    override fun afterHookedMethod(param: MethodHookParam) {
                        val pushed = param.getObjectExtra(EXTRA_PUSHED_PKG) as? String
                        launchStack.pop(pushed)
                    }
                })
            }
        }

        val appContainer = findClassQuietly("com.bytedance.nativeshell.appmanager.AppContainer", cl)
        if (appContainer != null) {
            installHook("SystemExt", "AppContainer.createVirtualDisplay") {
                XposedBridge.hookAllMethods(appContainer, "createVirtualDisplay", object : XC_MethodHook() {
                    override fun beforeHookedMethod(param: MethodHookParam) {
                        try {
                            val displayName = param.args.getOrNull(0) as? String
                            val pkg = ConfigContract.parseVirtualDisplayPackage(displayName) ?: return
                            if (!isPackageActive(pkg)) return
                            val w = param.args.getOrNull(1)
                            val h = param.args.getOrNull(2)
                            val routeKey = "createVirtualDisplay/$pkg/${w}x${h}"
                            if (lastRoute.put(pkg, routeKey) != routeKey) {
                                val warn = "[Xposed][SystemExt][WARN] VR-enabled pkg=$pkg leaked into 2D createVirtualDisplay(${w}x${h})"
                                Log.w(TAG, warn)
                                XposedBridge.log("$TAG: $warn")
                            }
                        } catch (_: Throwable) {
                        }
                    }
                })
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

    private fun hookOculusUnity(pkg: String, cl: ClassLoader) {
        val cls = XposedHelpers.findClassIfExists("com.unity.oculus.OculusUnity", cl) ?: return
        try {
            XposedHelpers.findAndHookMethod(
                cls,
                "getIsOnOculusHardware",
                object : XC_MethodReplacement() {
                    override fun replaceHookedMethod(param: MethodHookParam): Any {
                        if (injectedLogged.add("oculusUnity/$pkg")) {
                            log("HOOK", pkg, "OculusUnity.getIsOnOculusHardware() -> true")
                        }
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

    private fun injectVrMetadata(appInfo: ApplicationInfo?, generationKey: String = ""): Boolean {
        if (appInfo == null) return false
        val orig = appInfo.metaData
        if (orig != null && orig.getBoolean(MARKER_INJECTED_VR, false) &&
            generationKey.isNotEmpty() && orig.getString(MARKER_INJECTED_GEN) == generationKey
        ) {
            return false
        }
        val bundle = if (orig != null) Bundle(orig) else Bundle()
        putVrMetadataKeys(bundle)
        if (generationKey.isNotEmpty()) {
            bundle.putString(MARKER_INJECTED_GEN, generationKey)
        }
        bundle.putBoolean("com.oculus.vr.focusaware", true)
        bundle.putString("com.yvr.intent.category.VR", "vr_only")
        bundle.putFloat("android.max_aspect", 2.1f)
        appInfo.metaData = bundle
        val targetPkg = appInfo.packageName
        if (!targetPkg.isNullOrBlank() && targetPkg != SELF_PACKAGE) {
            touchedPackages.add(targetPkg)
        }
        return true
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
                            if (injectVrMetadata(ai, XposedConfigReader.currentGenerationKey())) {
                                forcePicoVrFlags(null, ai)
                            }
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
                            val ai = pi?.applicationInfo
                            if (injectVrMetadata(ai, XposedConfigReader.currentGenerationKey())) {
                                forcePicoVrFlags(null, ai)
                            }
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
                                    if (injectedLogged.add("opl/$pkg/$className/${method.name}")) {
                                        log("HOOK", pkg, "$className.${method.name}() -> true")
                                    }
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
        val ts = TIME_FORMATTER.get()?.format(Date()) ?: ""
        val line = "$ts [$level] [Xposed] ($pkg) $message"
        Log.i(TAG, line)
        XposedBridge.log("$TAG: $line")
    }
}
