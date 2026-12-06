package com.oculus.os;

import android.os.PersistableBundle;

public class AnalyticsEvent {
    private final String mName;
    private final PersistableBundle mExtras;

    public AnalyticsEvent(String name) {
        this(name, new PersistableBundle());
    }

    public AnalyticsEvent(String name, PersistableBundle extras) {
        mName = name != null ? name : "";
        mExtras = extras != null ? extras : new PersistableBundle();
    }

    public String getName() { return mName; }
    public PersistableBundle getExtras() { return mExtras; }
    public AnalyticsEvent setExtra(String key, Object value) { return this; }
    public AnalyticsEvent setInternalUseParam(String key, Object value) { return this; }
}
