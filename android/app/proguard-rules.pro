# WebRTC poziva Java kod iz C++ koda, pa R8 ne vidi šta se koristi.
-keep class org.webrtc.** { *; }
-dontwarn org.webrtc.**
-keep class org.jni_zero.** { *; }
-dontwarn org.jni_zero.**
