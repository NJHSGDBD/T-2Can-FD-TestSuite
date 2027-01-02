package com.example.dashboardprobe.ui

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * 转向灯迟滞：CAN 上是 333 ms 通断，UI 不能跟着闪；
 * 但要保证信号真停了 1.5 s 之后箭头确实关掉。
 */
class TurnSignalLatchTest {

    @Test
    fun `第一次亮立刻生效`() {
        val latch = TurnSignalLatch()
        assertTrue(latch.update(raw = true, nowMillis = 0))
    }

    @Test
    fun `闪烁间隙不会把它关掉`() {
        val latch = TurnSignalLatch()
        assertTrue(latch.update(true, 0))
        assertTrue("333 ms 后原始信号灭了，但还在转向", latch.update(false, 333))
        assertTrue(latch.update(true, 666))
        assertTrue("灭 1 s 还不够久", latch.update(false, 1_666))
    }

    @Test
    fun `持续熄灭超过 1_5 秒才关掉`() {
        val latch = TurnSignalLatch()
        latch.update(true, 0)
        assertTrue("刚好 1.5 s 时还亮着", latch.update(false, 1_500))
        assertFalse("超过 1.5 s 关掉", latch.update(false, 1_501))
    }

    @Test
    fun `关掉之后可以重新点亮`() {
        val latch = TurnSignalLatch()
        latch.update(true, 0)
        assertFalse(latch.update(false, 2_000))
        assertTrue(latch.update(true, 3_000))
    }
}
