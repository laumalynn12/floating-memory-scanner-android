package com.example.floatingmemorytest

import org.junit.Assert.assertEquals
import org.junit.Test

class ScanFormatsTest {
    @Test
    fun formatAddress_padsAndUppercasesHex() {
        assertEquals("0x000000FF", ScanFormats.formatAddress(0xFF))
        assertEquals("0x00003ADE68B1", ScanFormats.formatAddress(987654321L))
    }

    @Test
    fun labels_matchNativeEnumOrder() {
        assertEquals("DWORD", ScanFormats.typeLabel(0))
        assertEquals("QWORD", ScanFormats.typeLabel(5))
        assertEquals("DWORD", ScanFormats.typeLabel(99))
        assertEquals("ALL memory", ScanFormats.regionLabel(0))
        assertEquals("CODE_SYS", ScanFormats.regionLabel(15))
    }
}
