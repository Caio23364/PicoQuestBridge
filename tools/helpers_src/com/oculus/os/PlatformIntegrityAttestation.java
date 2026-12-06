package com.oculus.os;

import android.content.Context;

public class PlatformIntegrityAttestation {
    public PlatformIntegrityAttestation(Context context) {}

    public String getAttestationToken(byte[] challenge, String appId) {
        return "pqb_simulated_integrity_attestation";
    }
}
