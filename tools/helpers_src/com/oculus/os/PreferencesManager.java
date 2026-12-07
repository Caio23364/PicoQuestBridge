package com.oculus.os;

import android.util.Pair;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

/**
 * Simulated Quest 2 Horizon OS PreferencesManager (matching com.oculus.os.platform.jar).
 */
public class PreferencesManager {
    public interface PreferencesListener {
        void onChanged(String[] keys);
        void onConnectionEstablished();
        void onConnectionLost();
    }

    private static final Map<String, Object> STORE = new ConcurrentHashMap<>();
    private volatile PreferencesListener activeListener;

    public PreferencesManager() {}

    public Pair<Boolean, Boolean> getBoolean(String key) { return getBoolean(key, 0); }
    public Pair<Boolean, Boolean> getBooleanCurrent(String key) { return getBoolean(key, 0); }
    public Pair<Boolean, Boolean> getBoolean(String key, int userId) {
        Object v = key != null ? STORE.get(key) : null;
        if (v instanceof Boolean) return Pair.create(Boolean.TRUE, (Boolean) v);
        return Pair.create(Boolean.FALSE, Boolean.FALSE);
    }

    public Pair<Boolean, Double> getDouble(String key) { return getDouble(key, 0); }
    public Pair<Boolean, Double> getDoubleCurrent(String key) { return getDouble(key, 0); }
    public Pair<Boolean, Double> getDouble(String key, int userId) {
        Object v = key != null ? STORE.get(key) : null;
        if (v instanceof Number) return Pair.create(Boolean.TRUE, ((Number) v).doubleValue());
        return Pair.create(Boolean.FALSE, 0.0);
    }

    public Pair<Boolean, Float> getFloat(String key) { return getFloat(key, 0); }
    public Pair<Boolean, Float> getFloatCurrent(String key) { return getFloat(key, 0); }
    public Pair<Boolean, Float> getFloat(String key, int userId) {
        Object v = key != null ? STORE.get(key) : null;
        if (v instanceof Number) return Pair.create(Boolean.TRUE, ((Number) v).floatValue());
        return Pair.create(Boolean.FALSE, 0.0f);
    }

    public Pair<Boolean, Integer> getInteger(String key) { return getInteger(key, 0); }
    public Pair<Boolean, Integer> getIntegerCurrent(String key) { return getInteger(key, 0); }
    public Pair<Boolean, Integer> getInteger(String key, int userId) {
        Object v = key != null ? STORE.get(key) : null;
        if (v instanceof Number) return Pair.create(Boolean.TRUE, ((Number) v).intValue());
        return Pair.create(Boolean.FALSE, 0);
    }

    public Pair<Boolean, Long> getLong(String key) { return getLong(key, 0); }
    public Pair<Boolean, Long> getLongCurrent(String key) { return getLong(key, 0); }
    public Pair<Boolean, Long> getLong(String key, int userId) {
        Object v = key != null ? STORE.get(key) : null;
        if (v instanceof Number) return Pair.create(Boolean.TRUE, ((Number) v).longValue());
        return Pair.create(Boolean.FALSE, 0L);
    }

    public Pair<Boolean, String> getString(String key) { return getString(key, 0); }
    public Pair<Boolean, String> getStringCurrent(String key) { return getString(key, 0); }
    public Pair<Boolean, String> getString(String key, int userId) {
        Object v = key != null ? STORE.get(key) : null;
        if (v != null) return Pair.create(Boolean.TRUE, String.valueOf(v));
        return Pair.create(Boolean.FALSE, "");
    }

    private void notifyChanged(String key) {
        PreferencesListener l = activeListener;
        if (l != null && key != null) {
            try {
                l.onChanged(new String[]{key});
            } catch (Throwable ignored) {
            }
        }
    }

    public boolean set(String key, boolean value) { return set(key, value, 0); }
    public boolean set(String key, boolean value, int userId) {
        if (key != null) { STORE.put(key, value); notifyChanged(key); }
        return true;
    }
    public boolean setBooleanCurrent(String key, boolean value) { return set(key, value, 0); }

    public boolean set(String key, double value) { return set(key, value, 0); }
    public boolean set(String key, double value, int userId) {
        if (key != null) { STORE.put(key, value); notifyChanged(key); }
        return true;
    }
    public boolean setDoubleCurrent(String key, double value) { return set(key, value, 0); }

    public boolean set(String key, float value) { return set(key, value, 0); }
    public boolean set(String key, float value, int userId) {
        if (key != null) { STORE.put(key, value); notifyChanged(key); }
        return true;
    }
    public boolean setFloatCurrent(String key, float value) { return set(key, value, 0); }

    public boolean set(String key, int value) { return set(key, value, 0); }
    public boolean set(String key, int value, int userId) {
        if (key != null) { STORE.put(key, value); notifyChanged(key); }
        return true;
    }
    public boolean setIntegerCurrent(String key, int value) { return set(key, value, 0); }

    public boolean set(String key, long value) { return set(key, value, 0); }
    public boolean set(String key, long value, int userId) {
        if (key != null) { STORE.put(key, value); notifyChanged(key); }
        return true;
    }
    public boolean setLongCurrent(String key, long value) { return set(key, value, 0); }

    public boolean set(String key, String value) { return set(key, value, 0); }
    public boolean set(String key, String value, int userId) {
        if (key != null && value != null) { STORE.put(key, value); notifyChanged(key); }
        return true;
    }
    public boolean setStringCurrent(String key, String value) { return set(key, value, 0); }

    public boolean reset(String key) { if (key != null) STORE.remove(key); return true; }

    public boolean setListener(PreferencesListener listener, String[] keys) {
        return setListener(listener, keys, false);
    }

    public boolean setListener(PreferencesListener listener, String[] keys, boolean initial) {
        activeListener = listener;
        if (listener != null) {
            try {
                listener.onConnectionEstablished();
                if (initial && keys != null && keys.length > 0) {
                    listener.onChanged(keys);
                }
            } catch (Throwable ignored) {
            }
        }
        return true;
    }

    public boolean clearListener() { activeListener = null; return true; }
    public void close() { activeListener = null; }
}
