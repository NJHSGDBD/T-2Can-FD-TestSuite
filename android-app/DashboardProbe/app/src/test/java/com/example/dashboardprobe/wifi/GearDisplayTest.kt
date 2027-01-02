package com.example.dashboardprobe.wifi

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class GearDisplayTest {
    @Test fun driveGears_1_to_5() {
        for (g in 1..5) {
            assertEquals("D$g", GearDisplay.fromGetriebe1(g, 5))
            assertEquals("S$g", GearDisplay.fromGetriebe1(g, 12))
        }
    }

    @Test fun driveGears_6_to_8() {
        assertEquals("D6", GearDisplay.fromGetriebe1(8, 5))
        assertEquals("D7", GearDisplay.fromGetriebe1(9, 5))
        assertEquals("D8", GearDisplay.fromGetriebe1(10, 5))
        assertEquals("S6", GearDisplay.fromGetriebe1(8, 12))
    }

    @Test fun selectorLetters() {
        assertEquals("P", GearDisplay.fromGetriebe1(0, 8))
        assertEquals("R", GearDisplay.fromGetriebe1(7, 7))
        assertEquals("N", GearDisplay.fromGetriebe1(0, 6))
    }

    @Test fun driveWithoutGearNumber() {
        assertEquals("D", GearDisplay.fromGetriebe1(0, 5))
        assertEquals("S", GearDisplay.fromGetriebe1(14, 12))
    }

    @Test fun tiptronicShowsGearOnly() {
        assertEquals("M3", GearDisplay.fromGetriebe1(3, 14))
        assertEquals("M2", GearDisplay.fromGetriebe1(2, 10))
    }

    @Test fun invalidValues() {
        assertNull(GearDisplay.fromGetriebe1(15, 5))
        assertNull(GearDisplay.fromGetriebe1(15, 0))
        assertNull(GearDisplay.fromGetriebe1(14, 0))
        // 6 = "1m Gear" is not in the clear value table, so do not guess a number.
        assertEquals("D", GearDisplay.fromGetriebe1(6, 5))
        assertEquals("2", GearDisplay.fromGetriebe1(2, 0))
    }
}
