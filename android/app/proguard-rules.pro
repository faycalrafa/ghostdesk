# Keep kotlinx.serialization serializers
-keepattributes *Annotation*, InnerClasses
-dontnote kotlinx.serialization.AnnotationsKt
-keepclassmembers class kotlinx.serialization.json.** {
    *** Companion;
}
-keepclasseswithmembers class kotlinx.serialization.json.** {
    kotlinx.serialization.KSerializer serializer(...);
}
-keep,includedescriptorclasses class com.ghostdesk.android.**$$serializer { *; }
-keepclassmembers class com.ghostdesk.android.** {
    *** Companion;
}
-keepclasseswithmembers class com.ghostdesk.android.** {
    kotlinx.serialization.KSerializer serializer(...);
}

# WebView JS bridges: the viewer's and the gamepad's
-keepclassmembers class com.ghostdesk.android.ui.** {
    @android.webkit.JavascriptInterface <methods>;
}

# The WebRTC library is called from its own native code.
-keep class org.webrtc.** { *; }
-keep class org.jni_zero.** { *; }
# Named by jni_zero's own code, not shipped in the library and not used here.
-dontwarn org.jni_zero.JniZeroJni

# liblo.so calls these by name.
-keep interface com.ghostdesk.android.reach.NetCallbacks { *; }
-keepclassmembers class * implements com.ghostdesk.android.reach.NetCallbacks { *; }
-keepclasseswithmembernames class com.ghostdesk.android.reach.ReachNative { native <methods>; }
