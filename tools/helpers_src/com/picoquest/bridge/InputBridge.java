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

/**
 * Lightweight bridge injected via pico_quest_helpers.dex that forwards
 * OpenXR controller actions to Android Touch/KeyEvents on the resumed Activity
 * for hybrid/Cardboard/Gamepad VR apps that do not implement 3D hand raycasters.
 */
public final class InputBridge {
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static volatile long sTouchDownTime = 0L;

    private InputBridge() {}

    private static Activity findResumedActivity() {
        try {
            Class<?> atCls = Class.forName("android.app.ActivityThread");
            Method cur = atCls.getDeclaredMethod("currentActivityThread");
            cur.setAccessible(true);
            Object thread = cur.invoke(null);
            if (thread == null) return null;
            Field actsField = atCls.getDeclaredField("mActivities");
            actsField.setAccessible(true);
            Object raw = actsField.get(thread);
            if (!(raw instanceof Map)) return null;
            Activity fallback = null;
            for (Object rec : ((Map<?, ?>) raw).values()) {
                if (rec == null) continue;
                Field actF = rec.getClass().getDeclaredField("activity");
                actF.setAccessible(true);
                Object actObj = actF.get(rec);
                if (!(actObj instanceof Activity)) continue;
                Activity act = (Activity) actObj;
                if (act.isFinishing() || act.isDestroyed()) continue;
                fallback = act;
                Field pausedF = rec.getClass().getDeclaredField("paused");
                pausedF.setAccessible(true);
                if (!pausedF.getBoolean(rec)) {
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
                dispatchKeyOnUi(act, keyCode, down, now, now);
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
