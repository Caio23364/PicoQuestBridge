package com.oculus.os;

/**
 * Simulated Quest 2 Horizon OS SDK version class (matching com.oculus.os.platform.jar).
 */
public class Version {
    public static final int VERSION_0 = 0;
    public static final int VERSION_1 = 1;
    public static final int CURRENT_SDK_VERSION = 160;

    public static int getIntProperty(String prop) {
        if ("ro.ovr.os.api.version".equals(prop)) {
            return CURRENT_SDK_VERSION;
        }
        if ("ro.vros.build.version".equals(prop)) {
            return 210;
        }
        return 0;
    }
}
