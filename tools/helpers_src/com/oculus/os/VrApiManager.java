package com.oculus.os;

public class VrApiManager {
    private static final VrApiManager INSTANCE = new VrApiManager();

    public static VrApiManager getInstance() { return INSTANCE; }

    public boolean lockVrPerformance(int cpuLevel, int gpuLevel) { return true; }
    public void releaseVrPerformance() {}
    public int getDisplayBrightness() { return 128; }
    public boolean setDisplayBrightness(int brightness) { return true; }
}
