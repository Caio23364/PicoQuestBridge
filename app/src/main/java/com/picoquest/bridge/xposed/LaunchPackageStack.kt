package com.picoquest.bridge.xposed

/**
 * Thread-safe per-thread stack of package names currently being launched/inspected
 * across nested PICO system/app-manager hook calls.
 */
class LaunchPackageStack {
    private val stack = ThreadLocal<MutableList<String>>()

    fun push(pkg: String?): String? {
        if (pkg.isNullOrBlank()) return null
        var list = stack.get()
        if (list == null) {
            list = mutableListOf()
            stack.set(list)
        }
        list.add(pkg)
        return pkg
    }

    fun pop(pkg: String?) {
        if (pkg.isNullOrBlank()) return
        val list = stack.get() ?: return
        val idx = list.lastIndexOf(pkg)
        if (idx >= 0) {
            list.removeAt(idx)
        }
        if (list.isEmpty()) {
            stack.remove()
        }
    }

    fun current(): String? {
        val list = stack.get() ?: return null
        return list.lastOrNull()
    }

    fun clear() {
        stack.remove()
    }
}
