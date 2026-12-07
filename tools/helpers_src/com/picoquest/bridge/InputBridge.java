package com.picoquest.bridge;

import android.app.Activity;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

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

    private static volatile Method sCurrentThreadMethod;
    private static volatile Field sActivitiesField;
    private static volatile Class<?> sRecordClass;
    private static volatile Field sRecordActivityField;
    private static volatile Field sRecordPausedField;

    private InputBridge() {}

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
                fallback = act;
                if (!sRecordPausedField.getBoolean(rec)) {
                    return act;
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
                Activity act = findResumedActivity();
                if (act == null) return;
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
                dispatchKeyOnUi(act, KeyEvent.KEYCODE_BUTTON_A, down, downTime, now);
                dispatchKeyOnUi(act, KeyEvent.KEYCODE_DPAD_CENTER, down, downTime, now);
            }
        });
    }

    public static void onKey(final int keyCode, final boolean down) {
        MAIN.post(new Runnable() {
            @Override
            public void run() {
                Activity act = findResumedActivity();
                if (act == null) return;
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
