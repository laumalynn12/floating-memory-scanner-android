# NativeBridge is reached from Kotlin by class name; keep its JNI entry points.
-keep class com.example.floatingmemorytest.NativeBridge {
    public static native *;
}
