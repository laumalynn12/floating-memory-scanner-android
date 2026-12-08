#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

#include "ScanEngine.hpp"

namespace {

constexpr size_t kPage = 4096;
constexpr size_t kChunk = 1 << 20;

enum class Mode { Search, RangeSearch, Compare, Offset, Write };

struct Region {
    uintptr_t start, end;
    RegionType type;
};

struct Hit {
    uintptr_t addr;
    Type type;
    // Value held when this hit was found / last refined; the baseline for
    // MemoryCompare. Zero-padded beyond the type size.
    uint8_t value[8] = {};
};

struct FreezeEntry {
    uintptr_t addr;
    Type type;
    uint8_t value[8];
};

struct Engine {
    std::mutex mu;
    std::vector<Hit> hits;
    Maps_t* list = nullptr;
    bool listStale = false;
    size_t maxResult = 500000;
    RegionType range = ALL;

    std::atomic<bool> busy{false};
    std::atomic<bool> cancel{false};
    std::atomic<size_t> done{0};
    std::atomic<size_t> total{0};

    Mode mode = Mode::Search;
    Type type = TYPE_DWORD;
    size_t size = 4;
    long offset = 0;
    uint8_t pat[8] = {};
    uint8_t patMax[8] = {};
    RangeOp rangeOp = RANGE_BETWEEN;
    CompareOp compareOp = COMPARE_CHANGED;

    std::mutex callbackMu;
    std::function<void(float, bool)> progressCallback;

    std::vector<FreezeEntry> freezes;
    std::atomic<bool> freezeOn{false};
    std::atomic<bool> freezeThreadStarted{false};

    std::atomic<size_t> statRegionsTotal{0};
    std::atomic<size_t> statRegionsProcessed{0};
    std::atomic<size_t> statBytesRead{0};
    std::atomic<size_t> statBytesScanned{0};
    std::atomic<size_t> statWorkers{0};
    std::atomic<long long> jobStartMs{0};
    std::atomic<long long> lastElapsedMs{0};
};

// Never destroyed, so a detached worker can't outlive it.
Engine& E() {
    static Engine* engine = new Engine;
    return *engine;
}

size_t TypeSize(Type t) {
    switch (t) {
        case TYPE_BYTE:   return 1;
        case TYPE_WORD:   return 2;
        case TYPE_DWORD:
        case TYPE_FLOAT:  return 4;
        case TYPE_QWORD:
        case TYPE_DOUBLE: return 8;
    }
    return 4;
}

bool ParseValue(const char* s, Type t, uint8_t* out) {
    if (!s || !*s) return false;
    char* end = nullptr;
    memset(out, 0, 8);
    switch (t) {
        case TYPE_FLOAT: {
            float v = strtof(s, &end);
            memcpy(out, &v, sizeof(v));
            break;
        }
        case TYPE_DOUBLE: {
            double v = strtod(s, &end);
            memcpy(out, &v, sizeof(v));
            break;
        }
        default: {
            long long v = strtoll(s, &end, 10);
            memcpy(out, &v, TypeSize(t));
            break;
        }
    }
    return end != s;
}

long long NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch())
        .count();
}

void NotifyProgress(Engine& e, float progress, bool busy) {
    std::function<void(float, bool)> callback;
    {
        std::lock_guard<std::mutex> lk(e.callbackMu);
        callback = e.progressCallback;
    }
    if (callback) callback(progress, busy);
}

void NotifyProgress1(Engine& e, bool busy) {
    const size_t total = e.total.load();
    const float progress =
        total == 0 ? (busy ? 0.0f : 1.0f)
                   : std::min(1.0f, static_cast<float>(e.done.load()) /
                                        static_cast<float>(total));
    NotifyProgress(e, progress, busy);
}

// Numeric view of a stored value for range/compare filtering. Integer types
// use their signed display interpretation (BYTE is unsigned).
bool BytesToLongDouble(const uint8_t* bytes, Type t, long double* out) {
    switch (t) {
        case TYPE_BYTE: {
            uint8_t v;
            memcpy(&v, bytes, sizeof(v));
            *out = v;
            return true;
        }
        case TYPE_WORD: {
            int16_t v;
            memcpy(&v, bytes, sizeof(v));
            *out = v;
            return true;
        }
        case TYPE_FLOAT: {
            float v;
            memcpy(&v, bytes, sizeof(v));
            *out = v;
            return true;
        }
        case TYPE_DOUBLE: {
            double v;
            memcpy(&v, bytes, sizeof(v));
            *out = v;
            return true;
        }
        case TYPE_QWORD: {
            int64_t v;
            memcpy(&v, bytes, sizeof(v));
            *out = v;
            return true;
        }
        case TYPE_DWORD:
        default: {
            int32_t v;
            memcpy(&v, bytes, sizeof(v));
            *out = v;
            return true;
        }
    }
}

bool InRange(long double v, long double lo, long double hi, RangeOp op) {
    switch (op) {
        case RANGE_GREATER_THAN: return v > lo;
        case RANGE_LESS_THAN: return v < lo;
        case RANGE_BETWEEN:
        default: return v >= lo && v <= hi;
    }
}

int MemFd() {
    static const int fd = open("/proc/self/mem", O_RDWR | O_CLOEXEC);
    return fd;
}

ssize_t ReadMem(uintptr_t addr, void* dst, size_t n) {
    return pread64(MemFd(), dst, n, static_cast<off64_t>(addr));
}

ssize_t WriteMem(uintptr_t addr, const void* src, size_t n) {
    return pwrite64(MemFd(), src, n, static_cast<off64_t>(addr));
}

bool StartsWith(const std::string& s, const char* prefix) {
    return s.compare(0, strlen(prefix), prefix) == 0;
}

bool EndsWith(const std::string& s, const char* suffix) {
    const size_t n = strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

RegionType Classify(const std::string& p, const char* perms, bool afterData) {
    const bool readable = perms[0] == 'r';
    const bool writable = perms[1] == 'w';
    const bool executable = perms[2] == 'x';
    auto has = [&p](const char* s) { return p.find(s) != std::string::npos; };

    if (!readable || has("[vvar") || has("[vsyscall") || has("[vectors") || has("[uprobes"))
        return BAD;
    if (has("[stack")) return STACK;
    if (has("[heap]")) return C_HEAP;
    if (has("PPSSPP") || has("ppsspp")) return PPSSPP;

    if (has("/dev/kgsl") || has("/dev/mali") || has("/dev/dri") ||
        has("/dev/nvhost") || has("/dev/pvr"))
        return VIDEO;

    if (has("dalvik-") && !has("dalvik-cache")) return JAVA_HEAP;
    if (has("jit-cache") || has("jit-zygote")) return OTHER;
    if (has("/dev/ashmem") || has("/memfd:")) return ASHMEM;
    if (StartsWith(p, "/dev/")) return BAD;

    if (has("libc_malloc") || has("scudo") || has("GWP-ASan")) return C_ALLOC;
    if (has(".bss") || has("[anon:bss")) return C_BSS;

    if (StartsWith(p, "/")) {
        if (EndsWith(p, ".oat") || EndsWith(p, ".odex") || EndsWith(p, ".vdex") ||
            EndsWith(p, ".art") || EndsWith(p, ".jar") || EndsWith(p, ".dex") ||
            EndsWith(p, ".apk"))
            return JAVA;
        if (executable) return StartsWith(p, "/data/") ? CODE_APP : CODE_SYS;
        return writable ? C_DATA : OTHER;
    }

    if (p.empty() && writable && afterData) return C_BSS;
    return ANONYMOUS;
}

bool Matches(RegionType want, RegionType t) {
    if (t == BAD) return want == BAD;
    if (want == ALL) return t != VIDEO;
    return want == t;
}

std::vector<Region> LoadAllRegions() {
    std::vector<Region> out;
    FILE* f = fopen("/proc/self/maps", "re");
    if (!f) return out;

    char line[1024];
    uintptr_t prevEnd = 0;
    bool prevData = false;

    while (fgets(line, sizeof(line), f)) {
        unsigned long long s = 0, e = 0;
        char perms[8] = {};
        int n = -1;
        if (sscanf(line, "%llx-%llx %7s %*s %*s %*s %n", &s, &e, perms, &n) < 3) continue;

        std::string path = n > 0 ? line + n : "";
        while (!path.empty() && (path.back() == '\n' || path.back() == ' ')) path.pop_back();

        const uintptr_t start = static_cast<uintptr_t>(s);
        const uintptr_t end = static_cast<uintptr_t>(e);
        const RegionType t = Classify(path, perms, prevData && start == prevEnd);
        prevData = t == C_DATA;
        prevEnd = end;

        out.push_back({start, end, t});
    }
    fclose(f);
    return out;
}

std::vector<Region> LoadRegions(RegionType want) {
    std::vector<Region> out;
    for (const Region& r : LoadAllRegions()) {
        if (Matches(want, r.type)) out.push_back(r);
    }
    return out;
}

std::vector<Hit> Snapshot(Engine& e) {
    std::lock_guard<std::mutex> lk(e.mu);
    return e.hits;
}

// A cancelled job leaves the previous results untouched.
void Commit(Engine& e, std::vector<Hit>&& found) {
    if (e.cancel) return;
    std::lock_guard<std::mutex> lk(e.mu);
    if (found.size() > e.maxResult) found.resize(e.maxResult);
    e.hits.swap(found);
    e.listStale = true;
}

// Compares raw bytes, so NaN and -0.0 behave like any other pattern.
template <typename T>
void ScanAs(const Engine& e, const uint8_t* buf, size_t n, uintptr_t base,
            size_t cap, std::vector<Hit>& out) {
    T want;
    memcpy(&want, e.pat, sizeof(T));

    const uintptr_t selfBegin = reinterpret_cast<uintptr_t>(&e);
    const uintptr_t selfEnd = selfBegin + sizeof(Engine);

    for (size_t i = 0; i + sizeof(T) <= n; i += sizeof(T)) {
        T v;
        memcpy(&v, buf + i, sizeof(T));
        if (v != want) continue;

        const uintptr_t addr = base + i;
        if (addr >= selfBegin && addr < selfEnd) continue;

        Hit hit;
        hit.addr = addr;
        hit.type = e.type;
        memcpy(hit.value, &v, sizeof(T));
        out.push_back(hit);
        if (out.size() >= cap) return;
    }
}

template <typename T>
void ScanRangeAs(const Engine& e, const uint8_t* buf, size_t n, uintptr_t base,
                 size_t cap, std::vector<Hit>& out) {
    T lo, hi;
    memcpy(&lo, e.pat, sizeof(T));
    memcpy(&hi, e.patMax, sizeof(T));

    const uintptr_t selfBegin = reinterpret_cast<uintptr_t>(&e);
    const uintptr_t selfEnd = selfBegin + sizeof(Engine);

    for (size_t i = 0; i + sizeof(T) <= n; i += sizeof(T)) {
        T v;
        memcpy(&v, buf + i, sizeof(T));
        bool match = false;
        switch (e.rangeOp) {
            case RANGE_GREATER_THAN: match = v > lo; break;
            case RANGE_LESS_THAN: match = v < lo; break;
            case RANGE_BETWEEN:
            default: match = v >= lo && v <= hi; break;
        }
        if (!match) continue;

        const uintptr_t addr = base + i;
        if (addr >= selfBegin && addr < selfEnd) continue;

        Hit hit;
        hit.addr = addr;
        hit.type = e.type;
        memcpy(hit.value, &v, sizeof(T));
        out.push_back(hit);
        if (out.size() >= cap) return;
    }
}

void ScanBuffer(const Engine& e, const uint8_t* buf, size_t n, uintptr_t base,
                size_t cap, std::vector<Hit>& out) {
    switch (e.size) {
        case 1:  ScanAs<uint8_t>(e, buf, n, base, cap, out); break;
        case 2:  ScanAs<uint16_t>(e, buf, n, base, cap, out); break;
        case 4:  ScanAs<uint32_t>(e, buf, n, base, cap, out); break;
        default: ScanAs<uint64_t>(e, buf, n, base, cap, out); break;
    }
}

void ScanRangeBuffer(const Engine& e, const uint8_t* buf, size_t n, uintptr_t base,
                     size_t cap, std::vector<Hit>& out) {
    switch (e.size) {
        case 1:  ScanRangeAs<uint8_t>(e, buf, n, base, cap, out); break;
        case 2:  ScanRangeAs<int16_t>(e, buf, n, base, cap, out); break;
        case 4:
            if (e.type == TYPE_FLOAT) {
                ScanRangeAs<float>(e, buf, n, base, cap, out);
            } else {
                ScanRangeAs<int32_t>(e, buf, n, base, cap, out);
            }
            break;
        case 8:
            if (e.type == TYPE_DOUBLE) {
                ScanRangeAs<double>(e, buf, n, base, cap, out);
            } else {
                ScanRangeAs<int64_t>(e, buf, n, base, cap, out);
            }
            break;
        default: ScanRangeAs<int32_t>(e, buf, n, base, cap, out); break;
    }
}

// Returns false when the scan was cancelled or the result cap was reached.
bool ScanRegion(Engine& e, const Region& r, size_t cap, bool rangeScan,
                uint8_t* buf, std::vector<Hit>& found) {
    for (uintptr_t a = r.start; a < r.end;) {
        if (e.cancel) return false;

        const size_t want = static_cast<size_t>(std::min<uintptr_t>(kChunk, r.end - a));
        const ssize_t got = ReadMem(a, buf, want);
        size_t step = want;

        if (got <= 0) {
            step = kPage;
        } else {
            const size_t n = static_cast<size_t>(got);
            e.statBytesRead += n;
            if (rangeScan) {
                ScanRangeBuffer(e, buf, n, a, cap, found);
            } else {
                ScanBuffer(e, buf, n, a, cap, found);
            }
            if (found.size() >= cap) return false;
            if (n < want) step = (n & ~(kPage - 1)) + kPage;
        }

        a += step;
        e.done += step;
        e.statBytesScanned += step;
        NotifyProgress1(e, true);
    }
    return true;
}

void RunScanImpl(Engine& e, bool rangeScan) {
    RegionType range;
    size_t cap;
    {
        std::lock_guard<std::mutex> lk(e.mu);
        range = e.range;
        cap = e.maxResult;
    }

    const std::vector<Region> regions = LoadRegions(range);
    size_t total = 0;
    for (const Region& r : regions) total += r.end - r.start;
    e.total = total;
    e.statRegionsTotal = regions.size();

    const unsigned hardware = std::thread::hardware_concurrency();
    const size_t workerCount = std::min<size_t>(
        regions.size(), std::max<size_t>(1, std::min<unsigned>(hardware, 8u)));
    e.statWorkers = workerCount;

    std::vector<Hit> found;
    if (workerCount <= 1) {
        std::vector<uint8_t> buf(kChunk);
        for (const Region& r : regions) {
            e.statRegionsProcessed += 1;
            if (!ScanRegion(e, r, cap, rangeScan, buf.data(), found)) break;
        }
    } else {
        std::mutex foundMu;
        std::atomic<size_t> nextRegion{0};
        std::atomic<bool> full{false};
        std::vector<std::thread> pool;
        pool.reserve(workerCount);
        for (size_t t = 0; t < workerCount; ++t) {
            pool.emplace_back([&]() {
                std::vector<uint8_t> buf(kChunk);
                std::vector<Hit> local;
                local.reserve(4096);
                while (!e.cancel && !full.load()) {
                    const size_t index = nextRegion.fetch_add(1);
                    if (index >= regions.size()) break;
                    e.statRegionsProcessed += 1;
                    local.clear();
                    ScanRegion(e, regions[index], cap, rangeScan, buf.data(), local);
                    std::lock_guard<std::mutex> lk(foundMu);
                    for (const Hit& hit : local) {
                        if (found.size() >= cap) break;
                        found.push_back(hit);
                    }
                    if (found.size() >= cap) full = true;
                }
            });
        }
        for (std::thread& thread : pool) thread.join();
        std::sort(found.begin(), found.end(),
                  [](const Hit& a, const Hit& b) { return a.addr < b.addr; });
    }
    Commit(e, std::move(found));
}

bool ReadCurrent(const Engine& e, uintptr_t addr, Type type, uint8_t* out) {
    const size_t size = TypeSize(type);
    return ReadMem(addr, out, size) == static_cast<ssize_t>(size);
}

void RunFilter(Engine& e, uintptr_t offset, bool retype) {
    const std::vector<Hit> src = Snapshot(e);
    e.total = src.size();
    e.statRegionsTotal = src.size();
    e.statWorkers = 1;

    std::vector<Hit> keep;
    keep.reserve(src.size());

    for (size_t i = 0; i < src.size(); ++i) {
        if ((i & 0xFFF) == 0) {
            if (e.cancel) return;
            e.done = i;
            NotifyProgress1(e, true);
        }
        Hit h = src[i];
        uint8_t cur[8] = {};
        if (!ReadCurrent(e, h.addr + offset, e.type, cur)) continue;
        e.statBytesRead += e.size;
        if (memcmp(cur, e.pat, e.size) != 0) continue;
        if (retype) {
            h.type = e.type;
            memcpy(h.value, cur, e.size);
        }
        keep.push_back(h);
    }
    e.statRegionsProcessed = src.size();
    Commit(e, std::move(keep));
}

void RunRangeFilter(Engine& e) {
    const std::vector<Hit> src = Snapshot(e);
    e.total = src.size();
    e.statRegionsTotal = src.size();
    e.statWorkers = 1;

    long double lo = 0, hi = 0;
    BytesToLongDouble(e.pat, e.type, &lo);
    BytesToLongDouble(e.patMax, e.type, &hi);

    std::vector<Hit> keep;
    keep.reserve(src.size());

    for (size_t i = 0; i < src.size(); ++i) {
        if ((i & 0xFFF) == 0) {
            if (e.cancel) return;
            e.done = i;
            NotifyProgress1(e, true);
        }
        Hit h = src[i];
        uint8_t cur[8] = {};
        if (!ReadCurrent(e, h.addr, e.type, cur)) continue;
        e.statBytesRead += e.size;
        long double v = 0;
        BytesToLongDouble(cur, e.type, &v);
        if (!InRange(v, lo, hi, e.rangeOp)) continue;
        memcpy(h.value, cur, e.size);
        keep.push_back(h);
    }
    e.statRegionsProcessed = src.size();
    Commit(e, std::move(keep));
}

void RunCompare(Engine& e) {
    const std::vector<Hit> src = Snapshot(e);
    e.total = src.size();
    e.statRegionsTotal = src.size();
    e.statWorkers = 1;
    if (src.empty()) return;

    long double delta = 0;
    BytesToLongDouble(e.pat, e.type, &delta);

    std::vector<Hit> keep;
    keep.reserve(src.size());

    for (size_t i = 0; i < src.size(); ++i) {
        if ((i & 0xFFF) == 0) {
            if (e.cancel) return;
            e.done = i;
            NotifyProgress1(e, true);
        }
        Hit h = src[i];
        const size_t n = std::min(TypeSize(h.type), e.size);
        uint8_t cur[8] = {};
        if (!ReadCurrent(e, h.addr, e.type, cur)) continue;
        e.statBytesRead += e.size;

        bool match = false;
        switch (e.compareOp) {
            case COMPARE_CHANGED:
                match = memcmp(cur, h.value, n) != 0;
                break;
            case COMPARE_UNCHANGED:
                match = memcmp(cur, h.value, n) == 0;
                break;
            default: {
                long double curV = 0, snapV = 0;
                BytesToLongDouble(cur, e.type, &curV);
                BytesToLongDouble(h.value, h.type, &snapV);
                switch (e.compareOp) {
                    case COMPARE_INCREASED: match = curV > snapV; break;
                    case COMPARE_DECREASED: match = curV < snapV; break;
                    case COMPARE_INCREASED_BY: match = (curV - snapV) == delta; break;
                    case COMPARE_DECREASED_BY: match = (snapV - curV) == delta; break;
                    default: break;
                }
                break;
            }
        }
        if (!match) continue;
        memcpy(h.value, cur, n);
        keep.push_back(h);
    }
    e.statRegionsProcessed = src.size();
    Commit(e, std::move(keep));
}

void RunWrite(Engine& e, uintptr_t offset) {
    const std::vector<Hit> src = Snapshot(e);
    e.total = src.size();
    e.statRegionsTotal = src.size();
    e.statWorkers = 1;

    for (size_t i = 0; i < src.size(); ++i) {
        if ((i & 0xFFF) == 0) {
            if (e.cancel) return;
            e.done = i;
            NotifyProgress1(e, true);
        }
        WriteMem(src[i].addr + offset, e.pat, e.size);
    }
    if (!e.cancel && offset == 0) {
        std::lock_guard<std::mutex> lk(e.mu);
        for (Hit& hit : e.hits) {
            memset(hit.value, 0, sizeof(hit.value));
            memcpy(hit.value, e.pat, std::min(e.size, TypeSize(hit.type)));
        }
        e.listStale = true;
    }
}

void Worker() {
    Engine& e = E();
    const uintptr_t offset = static_cast<uintptr_t>(e.offset);

    NotifyProgress(e, 0.0f, true);
    switch (e.mode) {
        case Mode::Search:
            if (Snapshot(e).empty()) RunScanImpl(e, false);
            else RunFilter(e, 0, true);
            break;
        case Mode::RangeSearch:
            if (Snapshot(e).empty()) RunScanImpl(e, true);
            else RunRangeFilter(e);
            break;
        case Mode::Compare:
            RunCompare(e);
            break;
        case Mode::Offset:
            RunFilter(e, offset, false);
            break;
        case Mode::Write:
            RunWrite(e, offset);
            break;
    }
    const long long started = e.jobStartMs.load();
    if (started > 0) e.lastElapsedMs = NowMs() - started;
    NotifyProgress(e, 1.0f, false);
    e.busy = false;
}

void Begin(Mode mode, const char* value, Type type, long offset,
           const char* secondValue = nullptr, RangeOp rangeOp = RANGE_BETWEEN,
           CompareOp compareOp = COMPARE_CHANGED) {
    Engine& e = E();
    bool idle = false;
    if (!e.busy.compare_exchange_strong(idle, true)) return;

    if (!ParseValue(value, type, e.pat)) {
        e.busy = false;
        return;
    }
    if (secondValue != nullptr && !ParseValue(secondValue, type, e.patMax)) {
        e.busy = false;
        return;
    }
    if (secondValue == nullptr) memset(e.patMax, 0, sizeof(e.patMax));

    e.mode = mode;
    e.type = type;
    e.size = TypeSize(type);
    e.offset = offset;
    e.rangeOp = rangeOp;
    e.compareOp = compareOp;
    e.cancel = false;
    e.done = 0;
    e.total = 0;
    e.statRegionsTotal = 0;
    e.statRegionsProcessed = 0;
    e.statBytesRead = 0;
    e.statBytesScanned = 0;
    e.statWorkers = 1;
    e.jobStartMs = NowMs();
    e.lastElapsedMs = 0;
    std::thread(Worker).detach();
}

void FreezeLoop() {
    Engine& e = E();
    while (true) {
        if (!e.freezeOn.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        std::vector<FreezeEntry> entries;
        {
            std::lock_guard<std::mutex> lk(e.mu);
            entries = e.freezes;
        }
        if (entries.empty()) {
            e.freezeOn = false;
            continue;
        }
        for (const FreezeEntry& entry : entries) {
            WriteMem(entry.addr, entry.value, TypeSize(entry.type));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

void EnsureFreezeThread(Engine& e) {
    if (!e.freezeThreadStarted.exchange(true)) {
        std::thread(FreezeLoop).detach();
    }
}

void FreeList(Engine& e) {
    while (e.list) {
        Maps_t* next = e.list->next;
        delete e.list;
        e.list = next;
    }
}

void BuildList(Engine& e) {
    Maps_t* tail = nullptr;
    for (const Hit& h : e.hits) {
        Maps_t* node = new Maps_t{h.addr, h.addr + TypeSize(h.type), h.type, nullptr};
        if (tail) tail->next = node;
        else e.list = node;
        tail = node;
    }
}

}  // namespace

namespace kFox {

const char* GetPackageName() {
    static char name[256];
    name[0] = '\0';

    int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return name;
    ssize_t n = read(fd, name, sizeof(name) - 1);
    close(fd);

    name[n > 0 ? n : 0] = '\0';
    if (char* colon = strchr(name, ':')) *colon = '\0';
    return name;
}

Maps_t* GetResult() {
    Engine& e = E();
    std::lock_guard<std::mutex> lk(e.mu);
    if (e.listStale) {
        FreeList(e);
        BuildList(e);
        e.listStale = false;
    }
    return e.list;
}

RegionType GetRegionType(uintptr_t address) {
    for (const Region& r : LoadAllRegions()) {
        if (address >= r.start && address < r.end) return r.type;
    }
    return OTHER;
}

size_t GetResultCount() {
    Engine& e = E();
    std::lock_guard<std::mutex> lk(e.mu);
    return e.hits.size();
}

namespace {

void FillSnapshot(const Engine& e, const Hit& hit, const std::vector<Region>& regions,
                  ResultSnapshot* out) {
    out->address = hit.addr;
    out->end = hit.addr + TypeSize(hit.type);
    out->type = hit.type;
    out->region = OTHER;
    for (const Region& r : regions) {
        if (hit.addr >= r.start && hit.addr < r.end) {
            out->region = r.type;
            break;
        }
    }
    memset(out->value, 0, sizeof(out->value));
    ReadCurrent(e, hit.addr, hit.type, out->value);
}

}  // namespace

size_t GetResults(ResultSnapshot* buffer, size_t capacity) {
    if (buffer == nullptr || capacity == 0) return 0;
    Engine& e = E();
    std::vector<Hit> copy;
    {
        std::lock_guard<std::mutex> lk(e.mu);
        const size_t n = std::min(capacity, e.hits.size());
        copy.assign(e.hits.begin(), e.hits.begin() + static_cast<ptrdiff_t>(n));
    }
    const std::vector<Region> regions = LoadAllRegions();
    for (size_t i = 0; i < copy.size(); ++i) {
        FillSnapshot(e, copy[i], regions, &buffer[i]);
    }
    return copy.size();
}

bool GetResultAt(size_t index, ResultSnapshot* out) {
    if (out == nullptr) return false;
    Engine& e = E();
    Hit hit;
    {
        std::lock_guard<std::mutex> lk(e.mu);
        if (index >= e.hits.size()) return false;
        hit = e.hits[index];
    }
    const std::vector<Region> regions = LoadAllRegions();
    FillSnapshot(e, hit, regions, out);
    return true;
}

bool GetScanStats(ScanStats* out) {
    if (out == nullptr) return false;
    Engine& e = E();
    size_t matches = 0;
    size_t maxResult = 0;
    {
        std::lock_guard<std::mutex> lk(e.mu);
        matches = e.hits.size();
        maxResult = e.maxResult;
    }
    const size_t totalRegions = e.statRegionsTotal.load();
    const size_t processed = e.statRegionsProcessed.load();
    const long long started = e.jobStartMs.load();
    *out = ScanStats{
        totalRegions,
        processed,
        totalRegions > processed ? totalRegions - processed : 0,
        e.statBytesRead.load(),
        e.statBytesScanned.load(),
        matches,
        e.statWorkers.load(),
        e.busy.load() && started > 0
            ? static_cast<uint64_t>(std::max<long long>(0, NowMs() - started))
            : static_cast<uint64_t>(std::max<long long>(0, e.lastElapsedMs.load())),
        e.cancel.load(),
        matches >= maxResult,
    };
    return true;
}

void SetProgressCallback(std::function<void(float, bool)> callback) {
    Engine& e = E();
    std::lock_guard<std::mutex> lk(e.callbackMu);
    e.progressCallback = std::move(callback);
}

void FreezeValue(uintptr_t address, const char* value, Type type) {
    uint8_t bytes[8] = {};
    if (!ParseValue(value, type, bytes)) return;
    Engine& e = E();
    {
        std::lock_guard<std::mutex> lk(e.mu);
        bool found = false;
        for (FreezeEntry& entry : e.freezes) {
            if (entry.addr == address) {
                entry.type = type;
                memcpy(entry.value, bytes, sizeof(bytes));
                found = true;
                break;
            }
        }
        if (!found) e.freezes.push_back(FreezeEntry{address, type, {}});
        if (!found) memcpy(e.freezes.back().value, bytes, sizeof(bytes));
    }
    e.freezeOn = true;
    EnsureFreezeThread(e);
}

void UnfreezeValue(uintptr_t address) {
    Engine& e = E();
    std::lock_guard<std::mutex> lk(e.mu);
    e.freezes.erase(
        std::remove_if(e.freezes.begin(), e.freezes.end(),
                       [address](const FreezeEntry& entry) {
                           return entry.addr == address;
                       }),
        e.freezes.end());
    if (e.freezes.empty()) e.freezeOn = false;
}

void ClearFrozenValues() {
    Engine& e = E();
    std::lock_guard<std::mutex> lk(e.mu);
    e.freezes.clear();
    e.freezeOn = false;
}

size_t GetFrozenCount() {
    Engine& e = E();
    std::lock_guard<std::mutex> lk(e.mu);
    return e.freezes.size();
}

void SetFreezeEnabled(bool enabled) {
    Engine& e = E();
    if (!enabled) {
        e.freezeOn = false;
        return;
    }
    {
        std::lock_guard<std::mutex> lk(e.mu);
        if (e.freezes.empty()) return;
    }
    e.freezeOn = true;
    EnsureFreezeThread(e);
}

void ClearResult() {
    Cancel();
    Wait();

    Engine& e = E();
    std::lock_guard<std::mutex> lk(e.mu);
    FreeList(e);
    e.hits.clear();
    e.hits.shrink_to_fit();
    e.listStale = false;
}

void SetMaxResult(int max_result) {
    Engine& e = E();
    std::lock_guard<std::mutex> lk(e.mu);
    e.maxResult = max_result > 0 ? static_cast<size_t>(max_result) : 1;
    if (e.hits.size() > e.maxResult) {
        e.hits.resize(e.maxResult);
        e.listStale = true;
    }
}

int SetSearchRange(RegionType type) {
    Engine& e = E();
    {
        std::lock_guard<std::mutex> lk(e.mu);
        e.range = type;
    }
    return static_cast<int>(LoadRegions(type).size());
}

void MemorySearch(char* value, Type type) {
    Begin(Mode::Search, value, type, 0);
}

void MemorySearchRange(const char* minValue, const char* maxValue, Type type,
                       RangeOp op) {
    Begin(Mode::RangeSearch, minValue, type, 0, maxValue, op);
}

void MemoryCompare(CompareOp op, const char* value, Type type) {
    Begin(Mode::Compare, value != nullptr && *value != '\0' ? value : "0", type, 0,
          nullptr, RANGE_BETWEEN, op);
}

void MemoryOffset(char* value, long int offset, Type type) {
    Begin(Mode::Offset, value, type, offset);
}

void MemoryWrite(char* value, long int offset, Type type) {
    Begin(Mode::Write, value, type, offset);
}

void WriteValues(uintptr_t address, void* value, ssize_t size) {
    if (!value || size <= 0) return;
    WriteMem(address, value, static_cast<size_t>(size));
    Engine& e = E();
    std::lock_guard<std::mutex> lk(e.mu);
    for (Hit& hit : e.hits) {
        if (hit.addr == address) {
            memcpy(hit.value, value,
                   std::min(static_cast<size_t>(size), sizeof(hit.value)));
        }
    }
}

long ReadValues(uintptr_t address, void* buffer, ssize_t size) {
    if (!buffer || size <= 0) return -1;
    return static_cast<long>(ReadMem(address, buffer, static_cast<size_t>(size)));
}

bool IsBusy() {
    return E().busy;
}

float GetProgress() {
    Engine& e = E();
    if (!e.busy) return 1.0f;
    const size_t total = e.total;
    if (total == 0) return 0.0f;
    return std::min(1.0f, static_cast<float>(e.done.load()) / static_cast<float>(total));
}

void Cancel() {
    E().cancel = true;
}

void Wait() {
    while (E().busy) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

}  // namespace kFox
