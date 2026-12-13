package com.picoquest.bridge;

import android.app.Activity;
import android.app.Application;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

import java.lang.ref.WeakReference;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

/**
 * Lightweight bridge injected via pico_quest_helpers.dex that forwards
 * OpenXR controller actions to Android Touch/KeyEvents on the resumed Activity
 * for hybrid/Cardboard/Gamepad VR apps that do not implement 3D hand raycasters.
 */
public final class InputBridge {
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static volatile long sTouchDownTime = 0L;
    private static final ConcurrentHashMap<Integer, Long> sKeyDownTimes = new ConcurrentHashMap<>();
    private static volatile WeakReference<Activity> sLastActivity = null;
    private static volatile boolean sLifecycleRegistered = false;

    private static volatile Method sCurrentThreadMethod;
    private static volatile Field sActivitiesField;
    private static volatile Class<?> sRecordClass;
    private static volatile Field sRecordActivityField;
    private static volatile Field sRecordPausedField;

    private InputBridge() {}

    private static void resetInputState() {
        sTouchDownTime = 0L;
        sKeyDownTimes.clear();
    }

    private static void ensureLifecycleRegistered(Activity act) {
        if (sLifecycleRegistered || act == null) {
            return;
        }
        Application app = act.getApplication();
        if (app == null) {
            return;
        }
        synchronized (InputBridge.class) {
            if (sLifecycleRegistered) {
                return;
            }
            app.registerActivityLifecycleCallbacks(new Application.ActivityLifecycleCallbacks() {
                @Override
                public void onActivityCreated(Activity activity, Bundle savedInstanceState) {}

                @Override
                public void onActivityStarted(Activity activity) {}

                @Override
                public void onActivityResumed(Activity activity) {}

                @Override
                public void onActivityPaused(Activity activity) {
                    WeakReference<Activity> ref = sLastActivity;
                    Activity prev = ref != null ? ref.get() : null;
                    if (prev == null || prev == activity) {
                        resetInputState();
                        sLastActivity = null;
                    }
                }

                @Override
                public void onActivityStopped(Activity activity) {}

                @Override
                public void onActivitySaveInstanceState(Activity activity, Bundle outState) {}

                @Override
                public void onActivityDestroyed(Activity activity) {
                    WeakReference<Activity> ref = sLastActivity;
                    Activity prev = ref != null ? ref.get() : null;
                    if (prev == null || prev == activity) {
                        resetInputState();
                        sLastActivity = null;
                    }
                }
            });
            sLifecycleRegistered = true;
        }
    }

    private static Activity syncActiveActivity() {
        Activity act = findResumedActivity();
        WeakReference<Activity> ref = sLastActivity;
        Activity prev = ref != null ? ref.get() : null;
        if (act == null) {
            if (prev != null || !sKeyDownTimes.isEmpty() || sTouchDownTime != 0L) {
                resetInputState();
                sLastActivity = null;
            }
            return null;
        }
        if (prev != act) {
            resetInputState();
            sLastActivity = new WeakReference<>(act);
        }
        ensureLifecycleRegistered(act);
        return act;
    }

    private static void ensureActivityThreadReflection() throws Exception {
        if (sCurrentThreadMethod != null && sActivitiesField != null) {
            return;
        }
        synchronized (InputBridge.class) {
            if (sCurrentThreadMethod == null || sActivitiesField == null) {
                Class<?> atCls = Class.forName("android.app.ActivityThread");
                Method cur = atCls.getDeclaredMethod("currentActivityThread");
                cur.setAccessible(true);
                Field acts = atCls.getDeclaredField("mActivities");
                acts.setAccessible(true);
                sCurrentThreadMethod = cur;
                sActivitiesField = acts;
            }
        }
    }

    private static Activity findResumedActivity() {
        try {
            ensureActivityThreadReflection();
            Object thread = sCurrentThreadMethod.invoke(null);
            if (thread == null) return null;
            Object raw = sActivitiesField.get(thread);
            if (!(raw instanceof Map)) return null;
            Activity fallback = null;
            for (Object rec : ((Map<?, ?>) raw).values()) {
                if (rec == null) continue;
                Class<?> recCls = rec.getClass();
                if (recCls != sRecordClass || sRecordActivityField == null || sRecordPausedField == null) {
                    Field actF = recCls.getDeclaredField("activity");
                    actF.setAccessible(true);
                    Field pausedF = recCls.getDeclaredField("paused");
                    pausedF.setAccessible(true);
                    sRecordActivityField = actF;
                    sRecordPausedField = pausedF;
                    sRecordClass = recCls;
                }
                Object actObj = sRecordActivityField.get(rec);
                if (!(actObj instanceof Activity)) continue;
                Activity act = (Activity) actObj;
                if (act.isFinishing() || act.isDestroyed()) continue;
                boolean paused = false;
                boolean pausedKnown = false;
                try {
                    paused = sRecordPausedField.getBoolean(rec);
                    pausedKnown = true;
                } catch (Throwable ignored) {
                }
                if (pausedKnown) {
                    if (!paused) {
                        return act;
                    }
                } else {
                    fallback = act;
                }
            }
            return fallback;
        } catch (Throwable ignored) {
            return null;
        }
    }

    public static void onTrigger(final boolean down) {
        MAIN.post(new Runnable() {
            @Override
            public void run() {
                Activity act = syncActiveActivity();
                if (act == null) {
                    if (!down) {
                        sTouchDownTime = 0L;
                    }
                    return;
                }
                long now = SystemClock.uptimeMillis();
                if (down) {
                    sTouchDownTime = now;
                }
                long downTime = sTouchDownTime > 0L ? sTouchDownTime : now;
                if (!down) {
                    sTouchDownTime = 0L;
                }
                try {
                    View decor = act.getWindow() != null ? act.getWindow().getDecorView() : null;
                    float cx = decor != null && decor.getWidth() > 0 ? decor.getWidth() * 0.5f : 540f;
                    float cy = decor != null && decor.getHeight() > 0 ? decor.getHeight() * 0.5f : 540f;
                    MotionEvent me = MotionEvent.obtain(
                            downTime, now,
                            down ? MotionEvent.ACTION_DOWN : MotionEvent.ACTION_UP,
                            cx, cy, 0);
                    me.setSource(InputDevice.SOURCE_TOUCHSCREEN);
                    act.dispatchTouchEvent(me);
                    me.recycle();
                } catch (Throwable ignored) {
                }
            }
        });
    }

    public static void onKey(final int keyCode, final boolean down) {
        MAIN.post(new Runnable() {
            @Override
            public void run() {
                Activity act = syncActiveActivity();
                if (act == null) {
                    if (!down) {
                        sKeyDownTimes.remove(keyCode);
                    }
                    return;
                }
                long now = SystemClock.uptimeMillis();
                final long downTime;
                if (down) {
                    Long existing = sKeyDownTimes.putIfAbsent(keyCode, now);
                    downTime = existing != null ? existing : now;
                } else {
                    Long started = sKeyDownTimes.remove(keyCode);
                    downTime = started != null ? started : now;
                }
                dispatchKeyOnUi(act, keyCode, down, downTime, now);
            }
        });
    }

    private static void dispatchKeyOnUi(Activity act, int keyCode, boolean down, long downTime, long now) {
        try {
            KeyEvent ke = new KeyEvent(
                    downTime, now,
                    down ? KeyEvent.ACTION_DOWN : KeyEvent.ACTION_UP,
                    keyCode, 0, 0, -1, 0, 0,
                    InputDevice.SOURCE_GAMEPAD | InputDevice.SOURCE_KEYBOARD);
            act.dispatchKeyEvent(ke);
        } catch (Throwable ignored) {
        }
    }
}
