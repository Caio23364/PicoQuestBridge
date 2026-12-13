package com.pico.xr.openxr_runtime;

import android.app.Application;
import android.content.pm.ApplicationInfo;
import android.os.SystemClock;
import android.util.Log;
import dalvik.system.PathClassLoader;
import java.lang.reflect.Method;

public final class DriverLoader {
    private static final String TAG = "PicoQuestBridge";
    private static final String RUNTIME_PACKAGE = "com.pico.xr.openxr_runtime";
    private static final String RUNTIME_CLASS = "com.pico.xr.openxr_runtime.DriverLoader";
    private static final String RUNTIME_LIB = "pqb_openxr_pico";
    private static final long RETRY_COOLDOWN_MS = 1000L;

    private static volatile boolean loaded;
    private static volatile Class<?> delegateClass;
    private static volatile Method delegateLoadMethod;
    private static volatile Method delegateGetProcAddrMethod;
    private static volatile boolean delegateResolved;
    private static long lastLookupFailureMs;
    private static boolean lookupWarnLogged;

    private DriverLoader() {
    }

    private static Class<?> resolveRealDriverLoader() {
        if (delegateResolved) {
            return delegateClass;
        }
        synchronized (DriverLoader.class) {
            if (delegateResolved) {
                return delegateClass;
            }
            long now = SystemClock.uptimeMillis();
            if (lastLookupFailureMs != 0L
                    && (now - lastLookupFailureMs) >= 0L
                    && (now - lastLookupFailureMs) < RETRY_COOLDOWN_MS) {
                return null;
            }
            Application app = null;
            try {
                Class<?> atClass = Class.forName("android.app.ActivityThread");
                Method currentApp = atClass.getMethod("currentApplication");
                app = (Application) currentApp.invoke(null);
                if (app != null) {
                    ApplicationInfo ai = app.getPackageManager().getApplicationInfo(RUNTIME_PACKAGE, 0);
                    if (ai != null && ai.sourceDir != null) {
                        ClassLoader bootParent = ClassLoader.getSystemClassLoader().getParent();
                        PathClassLoader pcl = new PathClassLoader(ai.sourceDir, ai.nativeLibraryDir, bootParent);
                        Class<?> realCls = pcl.loadClass(RUNTIME_CLASS);
                        if (realCls != DriverLoader.class) {
                            Method loadM = null;
                            Method getProcM = null;
                            try {
                                loadM = realCls.getMethod("loadXrRuntime", int.class);
                            } catch (Throwable ignored) {
                            }
                            try {
                                getProcM = realCls.getMethod("getProcAddr", String.class);
                            } catch (Throwable ignored) {
                            }
                            if (loadM != null || getProcM != null) {
                                delegateLoadMethod = loadM;
                                delegateGetProcAddrMethod = getProcM;
                                delegateClass = realCls;
                                delegateResolved = true;
                                lastLookupFailureMs = 0L;
                                Log.i(TAG, "[DexHelper] Resolved real DriverLoader from " + ai.sourceDir);
                                return realCls;
                            }
                        }
                    }
                    lastLookupFailureMs = now;
                }
            } catch (Throwable t) {
                lastLookupFailureMs = now;
                if (!lookupWarnLogged) {
                    lookupWarnLogged = true;
                    Log.w(TAG, "[DexHelper] Real DriverLoader lookup deferred: " + t.getMessage());
                }
            }
            return null;
        }
    }

    public static void loadXrRuntime(int mode) {
        Class<?> real = resolveRealDriverLoader();
        Method m = delegateLoadMethod;
        if (real != null && m != null) {
            try {
                m.invoke(null, mode);
                loaded = true;
                return;
            } catch (Throwable t) {
                Log.e(TAG, "[DexHelper] Delegate loadXrRuntime failed: " + t.getMessage());
            }
        }
        load();
    }

    public static long getProcAddr(String name) {
        Class<?> real = resolveRealDriverLoader();
        Method m = delegateGetProcAddrMethod;
        if (real != null && m != null) {
            try {
                Object res = m.invoke(null, name);
                if (res instanceof Long) {
                    return (Long) res;
                }
            } catch (Throwable t) {
                Log.e(TAG, "[DexHelper] Delegate getProcAddr failed: " + t.getMessage());
            }
        }
        load();
        return 0L;
    }

    public static synchronized boolean load() {
        if (loaded) {
            return true;
        }
        try {
            System.loadLibrary(RUNTIME_LIB);
            loaded = true;
            Log.i(TAG, "[DexHelper] DriverLoader loaded lib" + RUNTIME_LIB + ".so");
        } catch (Throwable t) {
            Log.e(TAG, "[DexHelper] DriverLoader failed: " + t.getMessage());
        }
        return loaded;
    }

    public static boolean isLoaded() {
        return loaded;
    }

    public static String getRuntimeLibraryName() {
        return "lib" + RUNTIME_LIB + ".so";
    }
}
