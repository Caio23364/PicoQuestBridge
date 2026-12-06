package com.oculus.os;

public class DeviceAuthToken {
    private final String mValue;
    private final long mExpirationTime;

    public DeviceAuthToken(String value, long expirationTime) {
        mValue = value != null ? value : "";
        mExpirationTime = expirationTime;
    }

    public String value() { return mValue; }
    public long expirationTime() { return mExpirationTime; }
}
