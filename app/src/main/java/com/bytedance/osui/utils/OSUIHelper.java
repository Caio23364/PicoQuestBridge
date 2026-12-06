package com.bytedance.osui.utils;

/**
 * JNI bridge for PICO OS system controller vibration (/system/lib64/libvibration.so).
 * Package and class name must remain exact to match the native symbol
 * Java_com_bytedance_osui_utils_OSUIHelper_nativeSetVCMotorEvent.
 */
public final class OSUIHelper {
    public static volatile boolean isLoaded = false;

    static {
        final String[] candidatePaths = {
            "/system/lib64/libvibration.so",
            "/vendor/lib64/libvibration.so"
        };
        for (String path : candidatePaths) {
            try {
                System.load(path);
                isLoaded = true;
                break;
            } catch (Throwable ignored) {
                // Unavailable on this device/OS build; try next candidate.
            }
        }
        if (!isLoaded) {
            try {
                System.loadLibrary("vibration");
                isLoaded = true;
            } catch (Throwable ignored) {
                isLoaded = false;
            }
        }
    }

    private OSUIHelper() {
    }

    public static native int nativeSetVCMotorEvent(int controller, float amplitude, float frequency, float duration);

    public static int trigger(int controller, float amplitude, float frequency, float duration) {
        if (!isLoaded) {
            return -1;
        }
        try {
            return nativeSetVCMotorEvent(controller, amplitude, frequency, duration);
        } catch (Throwable ignored) {
            return -1;
        }
    }
}
