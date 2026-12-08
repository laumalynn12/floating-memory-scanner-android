package com.example.floatingmemorytest

/** Labels that mirror the enum order in ScanEngine.hpp (keep them in sync). */
object ScanFormats {
    val TYPE_LABELS = listOf("DWORD", "FLOAT", "DOUBLE", "WORD", "BYTE", "QWORD")

    val REGION_LABELS = listOf(
        "ALL memory",
        "JAVA_HEAP",
        "C_HEAP",
        "C_ALLOC",
        "C_DATA",
        "C_BSS",
        "PPSSPP",
        "ANONYMOUS",
        "JAVA",
        "STACK",
        "ASHMEM",
        "VIDEO",
        "OTHER",
        "BAD",
        "CODE_APP",
        "CODE_SYS",
    )

    // Indices 0..2 are RangeOp (BETWEEN, GREATER_THAN, LESS_THAN);
    // 3..8 are CompareOp (CHANGED, UNCHANGED, INCREASED, DECREASED,
    // INCREASED_BY, DECREASED_BY) offset by 3.
    val COMPARE_LABELS = listOf(
        "Between Value-Max",
        "Greater than Value",
        "Less than Value",
        "Changed",
        "Unchanged",
        "Increased",
        "Decreased",
        "Increased by Value",
        "Decreased by Value",
    )

    fun formatAddress(address: Long): String = "0x%08X".format(address)

    fun typeLabel(ordinal: Int): String = TYPE_LABELS.getOrElse(ordinal) { "DWORD" }

    fun regionLabel(ordinal: Int): String = REGION_LABELS.getOrElse(ordinal) { "ALL memory" }
}
