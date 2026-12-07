package com.oculus.os;

import android.content.Context;
import android.os.Handler;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

/**
 * Simulated Quest 2 Horizon OS SettingsManager (matching com.oculus.os.platform.jar).
 */
public class SettingsManager {
    public static final String CURRENT_USER_ID = "current_user_id";
    public static final String FIRST_TIME_NUX_COMPLETE = "first_time_nux_complete";
    public static final String FIRST_TIME_NUX_GUARDIAN_SETUP_COMPLETE = "first_time_nux_guardian_setup_complete";
    public static final String FIRST_TIME_NUX_HEALTH_SAFETY_COMPLETE = "first_time_nux_health_safety_complete";
    public static final String GUARDIAN_PAUSED = "guardian_paused";
    public static final String DO_NOT_DISTURB = "do_not_disturb";
    public static final String AUTOWAKE = "autowake";
    public static final String AUTOSLEEP_TIME = "autosleep_time";
    public static final String HAND_TRACKING_ENABLED = "hand_tracking_enabled";
    public static final String FALSE = "false";
    public static final String TRUE = "true";

    private static final Map<String, Object> STORE = new ConcurrentHashMap<>();

    static {
        STORE.put(CURRENT_USER_ID, "100000000000001");
        STORE.put(FIRST_TIME_NUX_COMPLETE, Boolean.TRUE);
        STORE.put(FIRST_TIME_NUX_GUARDIAN_SETUP_COMPLETE, Boolean.TRUE);
        STORE.put(FIRST_TIME_NUX_HEALTH_SAFETY_COMPLETE, Boolean.TRUE);
        STORE.put(GUARDIAN_PAUSED, Boolean.FALSE);
        STORE.put(DO_NOT_DISTURB, Boolean.FALSE);
        STORE.put(HAND_TRACKING_ENABLED, Boolean.TRUE);
    }

    public SettingsManager() {}

    public SettingsManager(Context context) {}

    private static Object lookup(String name) {
        return name != null ? STORE.get(name) : null;
    }

    public boolean getBoolean(String name, boolean defaultValue) {
        return getBoolean(name, defaultValue, 0);
    }

    public boolean getBoolean(String name, boolean defaultValue, int userId) {
        Object v = lookup(name);
        if (v instanceof Boolean) return (Boolean) v;
        if (v instanceof String) return Boolean.parseBoolean((String) v);
        return defaultValue;
    }

    public double getDouble(String name, double defaultValue) {
        return getDouble(name, defaultValue, 0);
    }

    public double getDouble(String name, double defaultValue, int userId) {
        Object v = lookup(name);
        if (v instanceof Number) return ((Number) v).doubleValue();
        return defaultValue;
    }

    public float getFloat(String name, float defaultValue) {
        return getFloat(name, defaultValue, 0);
    }

    public float getFloat(String name, float defaultValue, int userId) {
        Object v = lookup(name);
        if (v instanceof Number) return ((Number) v).floatValue();
        return defaultValue;
    }

    public int getInt(String name, int defaultValue) {
        return getInt(name, defaultValue, 0);
    }

    public int getInt(String name, int defaultValue, int userId) {
        Object v = lookup(name);
        if (v instanceof Number) return ((Number) v).intValue();
        return defaultValue;
    }

    public long getLong(String name, long defaultValue) {
        return getLong(name, defaultValue, 0);
    }

    public long getLong(String name, long defaultValue, int userId) {
        Object v = lookup(name);
        if (v instanceof Number) return ((Number) v).longValue();
        return defaultValue;
    }

    public String getString(String name, String defaultValue) {
        return getString(name, defaultValue, 0);
    }

    public String getString(String name, String defaultValue, int userId) {
        Object v = lookup(name);
        return v != null ? String.valueOf(v) : defaultValue;
    }

    public boolean setBoolean(String name, boolean value) { return setBoolean(name, value, 0); }
    public boolean setBoolean(String name, boolean value, int userId) {
        if (name != null) STORE.put(name, value);
        return true;
    }

    public boolean setDouble(String name, double value) { return setDouble(name, value, 0); }
    public boolean setDouble(String name, double value, int userId) {
        if (name != null) STORE.put(name, value);
        return true;
    }

    public boolean setFloat(String name, float value) { return setFloat(name, value, 0); }
    public boolean setFloat(String name, float value, int userId) {
        if (name != null) STORE.put(name, value);
        return true;
    }

    public boolean setInt(String name, int value) { return setInt(name, value, 0); }
    public boolean setInt(String name, int value, int userId) {
        if (name != null) STORE.put(name, value);
        return true;
    }

    public boolean setLong(String name, long value) { return setLong(name, value, 0); }
    public boolean setLong(String name, long value, int userId) {
        if (name != null) STORE.put(name, value);
        return true;
    }

    public boolean setString(String name, String value) { return setString(name, value, 0); }
    public boolean setString(String name, String value, int userId) {
        if (name != null && value != null) STORE.put(name, value);
        return true;
    }

    public boolean registerSettingsObserver(String name, SettingsObserverCallback callback, Handler handler) {
        return true;
    }

    public void unregisterSettingsObserver(String name, SettingsObserverCallback callback) {}

    public void createUserDatabase(int userId) {}

    public void deleteUserDatabase(int userId) {}
}
