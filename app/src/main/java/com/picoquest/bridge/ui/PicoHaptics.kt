package com.picoquest.bridge.ui

import com.bytedance.osui.utils.OSUIHelper
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Safe wrapper for optional PICO OS controller haptics.
 */
object PicoHaptics {
    @Volatile private var preloaded = false
    private val preloadStarted = AtomicBoolean(false)

    fun preloadAsync() {
        if (preloaded || !preloadStarted.compareAndSet(false, true)) return
        Thread({
            runCatching {
                // Triggers OSUIHelper's static System.load() off the main UI thread.
                OSUIHelper.isLoaded
            }
            preloaded = true
        }, "pqb-haptics-init").apply {
            isDaemon = true
            start()
        }
    }

    fun click(controller: Int = 2) {
        if (!preloaded) {
            preloadAsync()
            return
        }
        if (!OSUIHelper.isLoaded) return
        runCatching { OSUIHelper.trigger(controller, 220f, 110f, 25f) }
    }

    fun toggle(enabled: Boolean, controller: Int = 2) {
        if (!preloaded) {
            preloadAsync()
            return
        }
        if (!OSUIHelper.isLoaded) return
        runCatching {
            OSUIHelper.trigger(
                controller,
                if (enabled) 240f else 150f,
                if (enabled) 120f else 90f,
                20f
            )
        }
    }
}
