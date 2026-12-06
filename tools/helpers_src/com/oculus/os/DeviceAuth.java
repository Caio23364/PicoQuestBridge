package com.oculus.os;

import android.content.Context;

public class DeviceAuth {
    public DeviceAuth(Context context) {}

    public DeviceAuthToken fetchToken(String applicationClientToken) {
        return new DeviceAuthToken(
            "OC|pqb_simulated_device_token_0001",
            System.currentTimeMillis() + 86_400_000L
        );
    }

    public String fetchChallenge(String applicationClientToken, String challenge) {
        return "pqb_simulated_challenge_response";
    }

    public void invalidateToken(String token) {}
}
