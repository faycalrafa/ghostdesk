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

# WebView JS bridge
-keepclassmembers class com.ghostdesk.android.ui.viewer.ViewerClipboardBridge {
    @android.webkit.JavascriptInterface <methods>;
}
