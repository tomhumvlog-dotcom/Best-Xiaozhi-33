# Keep Paho MQTT classes intact if minify is later enabled
-keep class org.eclipse.paho.client.mqttv3.** { *; }
-dontwarn org.eclipse.paho.client.mqttv3.**
