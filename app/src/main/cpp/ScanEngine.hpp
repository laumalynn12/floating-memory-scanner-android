#pragma once

//
// Memory Tools Internal by foxcheatsid@gmail.com
// Created on Tue Apr 4 13:03:13 2023
//

#include <cstddef>
#include <cstdint>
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

namespace kFox {

// MemorySearch, MemoryOffset and MemoryWrite run on a background thread and
// return immediately. Poll IsBusy() / GetProgress(). A call made while a job
// is running is ignored.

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
