#pragma once

//
// Memory Tools Internal by foxcheatsid@gmail.com
// Created on Tue Apr 4 13:03:13 2023
//

#include <cstddef>
#include <cstdint>
#include <functional>
#include <sys/types.h>

enum Type {
    TYPE_DWORD,
    TYPE_FLOAT,
    TYPE_DOUBLE,
    TYPE_WORD,
    TYPE_BYTE,
    TYPE_QWORD,
};

struct Maps_t {
    uintptr_t start, end;
    Type type;
    struct Maps_t* next;
};

#define SIZE sizeof(struct Maps_t)

enum RegionType {
    ALL,
    JAVA_HEAP,
    C_HEAP,
    C_ALLOC,
    C_DATA,
    C_BSS,
    PPSSPP,
    ANONYMOUS,
    JAVA,
    STACK,
    ASHMEM,
    VIDEO,
    OTHER,
    BAD,
    CODE_APP,
    CODE_SYS
};

// Criteria for MemorySearchRange: BETWEEN uses both bounds, the others use
// the first value only.
enum RangeOp {
    RANGE_BETWEEN,
    RANGE_GREATER_THAN,
    RANGE_LESS_THAN,
};

// How a hit's current value compares to the snapshot taken when it was found.
enum CompareOp {
    COMPARE_CHANGED,
    COMPARE_UNCHANGED,
    COMPARE_INCREASED,
    COMPARE_DECREASED,
    COMPARE_INCREASED_BY,
    COMPARE_DECREASED_BY,
};

// Point-in-time copy of one result. `value` holds the bytes currently at the
// address (zeroed when unreadable); region is resolved at copy time.
struct ResultSnapshot {
    uintptr_t address;
    uintptr_t end;
    Type type;
    RegionType region;
    uint8_t value[8];
};

// Counters for the most recent job. regionsProcessed counts regions a scan
// actually started; regionsTotal is the selected region count for scans and
// the hit count for filter/compare/write jobs.
struct ScanStats {
    size_t regionsTotal;
    size_t regionsProcessed;
    size_t regionsSkipped;
    size_t bytesRead;
    size_t bytesScanned;
    size_t matchesFound;
    size_t workerCount;
    uint64_t elapsedMs;
    bool cancelled;
    bool capReached;
};

namespace kFox {

// MemorySearch, MemorySearchRange, MemoryCompare, MemoryOffset and
// MemoryWrite run on a background thread and return immediately. Poll
// IsBusy() / GetProgress() or register a progress callback with
// SetProgressCallback(). A call made while a job is running is ignored.

const char* GetPackageName();

// The list stays valid until the next GetResult() or ClearResult() call.
Maps_t* GetResult();
size_t GetResultCount();

// Region the address currently belongs to (OTHER when unmapped).
RegionType GetRegionType(uintptr_t address);
void ClearResult();
void SetMaxResult(int max_result);

// Returns the number of regions currently matching.
int SetSearchRange(RegionType type);

// First call scans the selected regions, later calls narrow the results.
void MemorySearch(char* value, Type type);

// Range criteria (min/max are decimal text like MemorySearch). Scans when
// there are no results yet, otherwise filters the current results.
void MemorySearchRange(const char* minValue, const char* maxValue, Type type,
                       RangeOp op);

// Keeps results by comparing their current value to the value they held when
// found. `value` is the delta for INCREASED_BY / DECREASED_BY and ignored
// otherwise (pass "0"). Uses the same type as the producing search.
void MemoryCompare(CompareOp op, const char* value, Type type);

// Snapshot API: copies up to `capacity` results (in result order) into
// `buffer` and returns how many were copied. GetResultAt copies one entry.
size_t GetResults(ResultSnapshot* buffer, size_t capacity);
bool GetResultAt(size_t index, ResultSnapshot* out);

// Counters for the most recent job; safe to call any time.
bool GetScanStats(ScanStats* out);

// Invoked from the worker thread with (progress 0..1, busy). Pass an empty
// std::function to clear. The callback must be quick and thread-safe.
void SetProgressCallback(std::function<void(float progress, bool busy)> callback);

// Freeze: a dedicated thread re-writes the value at `address` until removed.
// Freezing the same address again replaces its value.
void FreezeValue(uintptr_t address, const char* value, Type type);
void UnfreezeValue(uintptr_t address);
void ClearFrozenValues();
size_t GetFrozenCount();
void SetFreezeEnabled(bool enabled);

// Keeps results whose (address + offset) holds the value.
void MemoryOffset(char* value, long int offset, Type type);

// Writes the value to (address + offset) of every result.
void MemoryWrite(char* value, long int offset, Type type);

void WriteValues(uintptr_t address, void* value, ssize_t size);
long ReadValues(uintptr_t address, void* buffer, ssize_t size);

bool IsBusy();
float GetProgress();
void Cancel();
void Wait();

}  // namespace kFox
