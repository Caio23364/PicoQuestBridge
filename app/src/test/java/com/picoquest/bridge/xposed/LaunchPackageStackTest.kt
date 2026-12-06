package com.picoquest.bridge.xposed

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class LaunchPackageStackTest {

    @Test
    fun emptyStackReturnsNull() {
        val stack = LaunchPackageStack()
        assertNull(stack.current())
    }

    @Test
    fun singlePushAndPop() {
        val stack = LaunchPackageStack()
        assertEquals("com.example.game", stack.push("com.example.game"))
        assertEquals("com.example.game", stack.current())
        stack.pop("com.example.game")
        assertNull(stack.current())
    }

    @Test
    fun nestedPushAndPop() {
        val stack = LaunchPackageStack()
        stack.push("com.example.a")
        stack.push("com.example.b")
        assertEquals("com.example.b", stack.current())

        stack.pop("com.example.b")
        assertEquals("com.example.a", stack.current())

        stack.pop("com.example.a")
        assertNull(stack.current())
    }

    @Test
    fun outOfOrderPopRemovesLastOccurrence() {
        val stack = LaunchPackageStack()
        stack.push("com.example.a")
        stack.push("com.example.b")
        stack.push("com.example.a")

        stack.pop("com.example.a")
        assertEquals("com.example.b", stack.current())

        stack.pop("com.example.b")
        assertEquals("com.example.a", stack.current())

        stack.pop("com.example.a")
        assertNull(stack.current())
    }

    @Test
    fun outOfOrderPopMiddleItem() {
        val stack = LaunchPackageStack()
        stack.push("com.example.a")
        stack.push("com.example.b")

        stack.pop("com.example.a")
        assertEquals("com.example.b", stack.current())

        stack.pop("com.example.b")
        assertNull(stack.current())
    }

    @Test
    fun nullAndBlankPushIgnored() {
        val stack = LaunchPackageStack()
        assertNull(stack.push(null))
        assertNull(stack.push(""))
        assertNull(stack.push("   "))
        assertNull(stack.current())

        stack.push("com.example.a")
        assertNull(stack.push(null))
        assertNull(stack.push("  "))
        assertEquals("com.example.a", stack.current())

        stack.pop(null)
        stack.pop("")
        assertEquals("com.example.a", stack.current())
        stack.clear()
    }

    @Test
    fun clearRemovesAllEntries() {
        val stack = LaunchPackageStack()
        stack.push("com.example.a")
        stack.push("com.example.b")
        stack.clear()
        assertNull(stack.current())
    }
}
