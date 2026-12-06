package com.oculus.os;

import android.content.Context;
import android.os.PersistableBundle;
import java.util.List;

/**
 * Simulated no-op Quest 2 OS UnifiedTelemetryLogger.
 */
public class UnifiedTelemetryLogger {
    private static final UnifiedTelemetryLogger INSTANCE = new UnifiedTelemetryLogger();

    public static UnifiedTelemetryLogger getInstance() { return INSTANCE; }
    public static UnifiedTelemetryLogger getInstance(Context context) { return INSTANCE; }

    public void init(Context context) {}
    public void reportEvent(AnalyticsEvent event, boolean lowLatency) {}
    public void reportEvents(List<AnalyticsEvent> events, boolean lowLatency) {}
    public void reportExposure(AnalyticsEvent event, boolean lowLatency) {}
    public void startSession(String sessionName, String userId) {}
    public void startSession(String sessionName) {}
    public void stopSession(String sessionName, String userId) {}
    public void stopSession(String sessionName) {}
    public void registerFunnel(String funnelName, int timeoutSeconds) {}
    public void startFunnel(String funnelName) {}
    public void startFunnel(String funnelName, long instanceId) {}
    public void reportFunnelAction(String funnelName, String actionName, String tag, PersistableBundle payload) {}
    public void endFunnel(String funnelName) {}
    public void endFunnel(String funnelName, long instanceId) {}
}
