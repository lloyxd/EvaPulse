# Keep the NativeActivity subclass and JNI bridge methods used from Rust.
-keep class com.evapulse.companion.EvaPulseActivity { *; }
-keep class com.evapulse.companion.BleGattBridge { *; }
-keep class com.evapulse.companion.MediaBridge { *; }
-keep class com.evapulse.companion.FilePickerBridge { *; }
-keep class com.evapulse.companion.MdnsBridge { *; }
-keepclasseswithmembernames class * {
    native <methods>;
}
