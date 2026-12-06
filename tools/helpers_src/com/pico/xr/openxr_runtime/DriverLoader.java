package com.pico.xr.openxr_runtime;

import android.app.Application;
import android.content.pm.ApplicationInfo;
import android.util.Log;
import dalvik.system.PathClassLoader;
import java.lang.reflect.Method;

public final class DriverLoader {
    private static final String TAG = "PicoQuestBridge";
    private static final String RUNTIME_PACKAGE = "com.pico.xr.openxr_runtime";
    private static final String RUNTIME_CLASS = "com.pico.xr.openxr_runtime.DriverLoader";
    private static final String RUNTIME_LIB = "pqb_openxr_pico";

    private static volatile boolean loaded;
    private static volatile Class<?> delegateClass;
    private static volatile boolean delegateResolved;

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
            try {
                Class<?> atClass = Class.forName("android.app.ActivityThread");
                Method currentApp = atClass.getMethod("currentApplication");
                Application app = (Application) currentApp.invoke(null);
                if (app != null) {
                    ApplicationInfo ai = app.getPackageManager().getApplicationInfo(RUNTIME_PACKAGE, 0);
                    if (ai != null && ai.sourceDir != null) {
                        ClassLoader bootParent = ClassLoader.getSystemClassLoader().getParent();
                        PathClassLoader pcl = new PathClassLoader(ai.sourceDir, ai.nativeLibraryDir, bootParent);
                        Class<?> realCls = pcl.loadClass(RUNTIME_CLASS);
                        if (realCls != DriverLoader.class) {
                            delegateClass = realCls;
                            Log.i(TAG, "[DexHelper] Resolved real DriverLoader from " + ai.sourceDir);
                        }
                    }
                }
            } catch (Throwable t) {
                Log.w(TAG, "[DexHelper] Real DriverLoader lookup skipped: " + t.getMessage());
            }
            delegateResolved = true;
            return delegateClass;
        }
    }

    public static void loadXrRuntime(int mode) {
        Class<?> real = resolveRealDriverLoader();
        if (real != null) {
            try {
                Method m = real.getMethod("loadXrRuntime", int.class);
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
        if (real != null) {
            try {
                Method m = real.getMethod("getProcAddr", String.class);
                Object res = m.invoke(null, name);
                if (res instanceof Long) {
                    return (Long) res;
                }
            } catch (Throwable t) {
                Log.e(TAG, "[DexHelper] Delegate getProcAddr failed: " + t.getMessage());
            }
        }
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
