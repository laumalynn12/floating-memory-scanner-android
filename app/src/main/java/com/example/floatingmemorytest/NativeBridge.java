package com.example.floatingmemorytest;

/** JNI bridge to the bundled ScanEngine (libscanengine.so) plus a self-test block. */
public final class NativeBridge {
    static {
        System.loadLibrary("scanengine");
    }

    private NativeBridge() {
    }

    /** Invoked on the engine worker thread; post to a Handler before touching views. */
    public interface ProgressListener {
        void onProgress(float progress, boolean busy);
    }

    // --- deterministic test block living in this app's own heap ---
    public static native void nativeInitTest();
    public static native int nativeGetCoins();
    public static native void nativeSetCoins(int value);
    public static native int nativeAddCoins(int delta);
    public static native float nativeGetHealth();
    public static native void nativeSetHealth(float value);
    public static native long nativeGetScore();
    public static native void nativeSetScore(long value);
    public static native double nativeGetRatio();
    public static native void nativeSetRatio(double value);
    public static native long nativeGetTestAddress();

    // --- floating-memory-scanner engine ---
    public static native void nativeSearch(String value, int typeOrdinal);
    public static native void nativeOffset(String value, long offset, int typeOrdinal);
    public static native void nativeWrite(String value, long offset, int typeOrdinal);
    public static native void nativeSearchRange(String minValue, String maxValue, int typeOrdinal, int rangeOp);
    public static native void nativeCompare(int compareOp, String value, int typeOrdinal);
    public static native void nativeFreeze(long address, String value, int typeOrdinal);
    public static native void nativeUnfreeze(long address);
    public static native void nativeClearFreeze();
    public static native int nativeFrozenCount();
    public static native String nativeStatsLine();
    /** First 200 results as "address|end|type|region|value" lines. */
    public static native String[] nativeResultSnapshotLines();
    public static native void nativeSetProgressCallback(ProgressListener listener);
    public static native String nativeWriteAt(long address, String value, int typeOrdinal);
    public static native String nativeReadAt(long address, int typeOrdinal);
    public static native boolean nativeIsBusy();
    public static native float nativeProgress();
    public static native void nativeCancel();
    public static native int nativeResultCount();
    public static native long[] nativeResultAddresses();
    public static native int[] nativeResultTypes();
    public static native void nativeClear();
    public static native int nativeRegionOf(long address);
    public static native int nativeSetRange(int regionOrdinal);
    public static native void nativeSetMaxResult(int max);
}
