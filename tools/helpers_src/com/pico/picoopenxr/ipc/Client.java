package com.pico.picoopenxr.ipc;

import android.content.Context;
import android.util.Log;

public final class Client {
    private static final String TAG = "PicoQuestBridge";
    private static final Client INSTANCE = new Client();
    private volatile Context context;
    private volatile boolean connected;

    private Client() {
    }

    public static Client getInstance() {
        return INSTANCE;
    }

    public synchronized boolean connect(Context ctx) {
        if (ctx == null) {
            return false;
        }
        context = ctx.getApplicationContext() != null ? ctx.getApplicationContext() : ctx;
        connected = true;
        Log.i(TAG, "[DexHelper] ipc.Client connected for " + context.getPackageName());
        return true;
    }

    public synchronized void disconnect() {
        connected = false;
        context = null;
    }

    public boolean isConnected() {
        return connected;
    }

    public Context getContext() {
        return context;
    }
}
