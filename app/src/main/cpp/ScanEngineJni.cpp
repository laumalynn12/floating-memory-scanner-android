#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <jni.h>

#include "ScanEngine.hpp"

namespace {

// A small, deterministic heap allocation owned by this (test) process.
// The floating panel searches for these values, then edits them in place.
struct TestData {
    int32_t coins;
    float health;
    int64_t score;
    double ratio;
    int16_t level;
    uint8_t lives;
    uint8_t reserved[6];
};

TestData* g_test = nullptr;

TestData* EnsureTest() {
    if (g_test != nullptr) return g_test;
    auto* raw = static_cast<TestData*>(malloc(sizeof(TestData)));
    if (raw == nullptr) return nullptr;
    memset(raw, 0, sizeof(TestData));
    raw->coins = 100;
    raw->health = 100.0f;
    raw->score = 100;
    raw->ratio = 100.0;
    raw->level = 100;
    raw->lives = 100;
    g_test = raw;
    return g_test;
}

std::string ToString(JNIEnv* env, jstring value) {
    if (value == nullptr) return {};
    const char* chars = env->GetStringUTFChars(value, nullptr);
    if (chars == nullptr) return {};
    std::string out(chars);
    env->ReleaseStringUTFChars(value, chars);
    return out;
}

size_t SizeOf(Type type) {
    switch (type) {
        case TYPE_BYTE: return 1;
        case TYPE_WORD: return 2;
        case TYPE_DWORD:
        case TYPE_FLOAT: return 4;
        case TYPE_QWORD:
        case TYPE_DOUBLE: return 8;
    }
    return 4;
}

bool ParseValue(const std::string& text, Type type, uint8_t* out) {
    if (text.empty()) return false;
    char* end = nullptr;
    memset(out, 0, 8);
    switch (type) {
        case TYPE_FLOAT: {
            float v = strtof(text.c_str(), &end);
            memcpy(out, &v, sizeof(v));
            break;
        }
        case TYPE_DOUBLE: {
            double v = strtod(text.c_str(), &end);
            memcpy(out, &v, sizeof(v));
            break;
        }
        default: {
            long long v = strtoll(text.c_str(), &end, 10);
            memcpy(out, &v, SizeOf(type));
            break;
        }
    }
    return end != text.c_str();
}

std::string FormatAt(uintptr_t address, Type type) {
    uint8_t bytes[8] = {};
    const size_t size = SizeOf(type);
    if (kFox::ReadValues(address, bytes, static_cast<ssize_t>(size)) !=
        static_cast<long>(size)) {
        return "<unreadable>";
    }
    char buf[64];
    switch (type) {
        case TYPE_BYTE: {
            uint8_t v;
            memcpy(&v, bytes, sizeof(v));
            snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(v));
            break;
        }
        case TYPE_WORD: {
            int16_t v;
            memcpy(&v, bytes, sizeof(v));
            snprintf(buf, sizeof(buf), "%d", static_cast<int>(v));
            break;
        }
        case TYPE_QWORD: {
            int64_t v;
            memcpy(&v, bytes, sizeof(v));
            snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v));
            break;
        }
        case TYPE_FLOAT: {
            float v;
            memcpy(&v, bytes, sizeof(v));
            snprintf(buf, sizeof(buf), "%g", static_cast<double>(v));
            break;
        }
        case TYPE_DOUBLE: {
            double v;
            memcpy(&v, bytes, sizeof(v));
            snprintf(buf, sizeof(buf), "%g", v);
            break;
        }
        case TYPE_DWORD:
        default: {
            int32_t v;
            memcpy(&v, bytes, sizeof(v));
            snprintf(buf, sizeof(buf), "%d", static_cast<int>(v));
            break;
        }
    }
    return buf;
}

Type ToType(jint ordinal) {
    const int value = static_cast<int>(ordinal);
    if (value < 0 || value > 5) return TYPE_DWORD;
    return static_cast<Type>(value);
}

}  // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeInitTest(JNIEnv*, jclass) {
    EnsureTest();
}

JNIEXPORT jint JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeGetCoins(JNIEnv*, jclass) {
    TestData* t = EnsureTest();
    return t ? static_cast<jint>(t->coins) : 0;
}

JNIEXPORT void JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeSetCoins(JNIEnv*, jclass, jint value) {
    if (TestData* t = EnsureTest()) t->coins = value;
}

JNIEXPORT jint JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeAddCoins(JNIEnv*, jclass, jint delta) {
    TestData* t = EnsureTest();
    if (!t) return 0;
    t->coins += delta;
    return static_cast<jint>(t->coins);
}

JNIEXPORT jfloat JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeGetHealth(JNIEnv*, jclass) {
    TestData* t = EnsureTest();
    return t ? static_cast<jfloat>(t->health) : 0.0f;
}

JNIEXPORT void JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeSetHealth(JNIEnv*, jclass, jfloat value) {
    if (TestData* t = EnsureTest()) t->health = value;
}

JNIEXPORT jlong JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeGetScore(JNIEnv*, jclass) {
    TestData* t = EnsureTest();
    return t ? static_cast<jlong>(t->score) : 0;
}

JNIEXPORT void JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeSetScore(JNIEnv*, jclass, jlong value) {
    if (TestData* t = EnsureTest()) t->score = value;
}

JNIEXPORT jdouble JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeGetRatio(JNIEnv*, jclass) {
    TestData* t = EnsureTest();
    return t ? static_cast<jdouble>(t->ratio) : 0.0;
}

JNIEXPORT void JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeSetRatio(JNIEnv*, jclass, jdouble value) {
    if (TestData* t = EnsureTest()) t->ratio = value;
}

JNIEXPORT jlong JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeGetTestAddress(JNIEnv*, jclass) {
    TestData* t = EnsureTest();
    return t ? static_cast<jlong>(reinterpret_cast<uintptr_t>(t)) : 0;
}

JNIEXPORT void JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeSearch(
    JNIEnv* env, jclass, jstring value, jint type) {
    EnsureTest();
    std::string text = ToString(env, value);
    if (!text.empty()) kFox::MemorySearch(text.data(), ToType(type));
}

JNIEXPORT void JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeOffset(
    JNIEnv* env, jclass, jstring value, jlong offset, jint type) {
    std::string text = ToString(env, value);
    if (!text.empty()) {
        kFox::MemoryOffset(text.data(), static_cast<long>(offset), ToType(type));
    }
}

JNIEXPORT void JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeWrite(
    JNIEnv* env, jclass, jstring value, jlong offset, jint type) {
    std::string text = ToString(env, value);
    if (!text.empty()) {
        kFox::MemoryWrite(text.data(), static_cast<long>(offset), ToType(type));
    }
}

JNIEXPORT jstring JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeWriteAt(
    JNIEnv* env, jclass, jlong address, jstring value, jint type) {
    const Type t = ToType(type);
    uint8_t bytes[8] = {};
    std::string text = ToString(env, value);
    if (!ParseValue(text, t, bytes)) return env->NewStringUTF("");
    kFox::WriteValues(static_cast<uintptr_t>(address), bytes,
                      static_cast<ssize_t>(SizeOf(t)));
    return env->NewStringUTF(FormatAt(static_cast<uintptr_t>(address), t).c_str());
}

JNIEXPORT jstring JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeReadAt(
    JNIEnv* env, jclass, jlong address, jint type) {
    return env->NewStringUTF(
        FormatAt(static_cast<uintptr_t>(address), ToType(type)).c_str());
}

JNIEXPORT jboolean JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeIsBusy(JNIEnv*, jclass) {
    return kFox::IsBusy() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jfloat JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeProgress(JNIEnv*, jclass) {
    return static_cast<jfloat>(kFox::GetProgress());
}

JNIEXPORT void JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeCancel(JNIEnv*, jclass) {
    kFox::Cancel();
}

JNIEXPORT jint JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeResultCount(JNIEnv*, jclass) {
    return static_cast<jint>(kFox::GetResultCount());
}

JNIEXPORT jlongArray JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeResultAddresses(JNIEnv* env, jclass) {
    std::vector<jlong> addresses;
    for (Maps_t* node = kFox::GetResult(); node; node = node->next) {
        addresses.push_back(static_cast<jlong>(node->start));
    }
    jlongArray out = env->NewLongArray(static_cast<jsize>(addresses.size()));
    if (out && !addresses.empty()) {
        env->SetLongArrayRegion(out, 0, static_cast<jsize>(addresses.size()),
                                addresses.data());
    }
    return out;
}

JNIEXPORT jintArray JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeResultTypes(JNIEnv* env, jclass) {
    std::vector<jint> types;
    for (Maps_t* node = kFox::GetResult(); node; node = node->next) {
        types.push_back(static_cast<jint>(node->type));
    }
    jintArray out = env->NewIntArray(static_cast<jsize>(types.size()));
    if (out && !types.empty()) {
        env->SetIntArrayRegion(out, 0, static_cast<jsize>(types.size()), types.data());
    }
    return out;
}

JNIEXPORT void JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeClear(JNIEnv*, jclass) {
    kFox::ClearResult();
}

JNIEXPORT jint JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeSetRange(JNIEnv*, jclass, jint range) {
    const int value = static_cast<int>(range);
    const RegionType type =
        (value >= 0 && value <= 15) ? static_cast<RegionType>(value) : ALL;
    return static_cast<jint>(kFox::SetSearchRange(type));
}

JNIEXPORT jint JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeRegionOf(
    JNIEnv*, jclass, jlong address) {
    return static_cast<jint>(
        kFox::GetRegionType(static_cast<uintptr_t>(address)));
}

JNIEXPORT void JNICALL
Java_com_example_floatingmemorytest_NativeBridge_nativeSetMaxResult(JNIEnv*, jclass, jint max) {
    kFox::SetMaxResult(static_cast<int>(max));
}

}  // extern "C"
