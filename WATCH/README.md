# DASH Watch

Firmware for the Waveshare ESP32-S3-Touch-AMOLED-2.06 watch (32 MB flash, 8 MB PSRAM).

**Works now:** a watch face, and the launcher with RTC, calculator, draw panel, spectrum analyzer, music,
gallery, video, recorder and settings. **Not built yet:** the phone link, FAITH, Omi, Home, homelab,
D.A.S.H and A.T.L.A.S.

## Using it

- **Swipe up** on the face for the apps. The face comes back after 30 seconds without a touch.
- **Hold** the face to change its style: dark, white or dial. The watch remembers it.
- The time shows after the watch has joined Wi-Fi once since power-on (Settings, then WLAN).

## Build and flash

ESP-IDF 5.5.5.

```bash
cd WATCH/firmware/app
pip install esp-bmgr-assist
idf.py bmgr -b esp32_s3_touch_amoled_2_06
idf.py set-target esp32s3
idf.py build
idf.py -p <port> flash
```

If the screen stays frozen after flashing, unplug the watch and plug it back in.

## Test

The face settings parser runs on a computer. After one build (it fetches cJSON):

```bash
cd WATCH/firmware/app
J=managed_components/espressif__cjson/cJSON
gcc -Icomponents/watch_face/include -I$J components/watch_face/test/test_face_config.c components/watch_face/face_config.c $J/cJSON.c -o /tmp/facetest && /tmp/facetest
```
