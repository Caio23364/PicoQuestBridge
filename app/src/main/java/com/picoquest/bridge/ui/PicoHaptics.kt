package com.picoquest.bridge.ui

import com.bytedance.osui.utils.OSUIHelper

/**
 * Safe wrapper for optional PICO OS controller haptics.
 */
object PicoHaptics {
    fun click(controller: Int = 2) {
        if (!OSUIHelper.isLoaded) return
        runCatching { OSUIHelper.trigger(controller, 220f, 110f, 25f) }
    }

    fun toggle(enabled: Boolean, controller: Int = 2) {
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
