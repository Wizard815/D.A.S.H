# Where this code comes from

`firmware/` started as `examples/factory` and `examples/common` from
[waveshareteam/ESP32-S3-Touch-AMOLED-2.06](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.06)
at commit b69801e, which includes Espressif's ESP-Brookesia. Those parts stay under their own licenses:
Apache-2.0 ([LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt)), CC0-1.0 or MIT, as each file says.
The D.A.S.H license at the top of this repository does not replace them.

`firmware/app/components/watch_face` is new, D.A.S.H code.

Changes to the upstream code:
- Removed: the XiaoZhi AI chat app, the button, vibration, gravity sphere and SquareLine demos,
  ESP-Brookesia's docs, tests and speaker system.
- Replaced the Maison Neue font, a commercial typeface, with Montserrat.
- `main.cpp`, the build lists, `sdkconfig.defaults` and `partitions.csv` changed to match.
- Time zone and time server changed to US Eastern and `pool.ntp.org`.
- English FAT code page.
- The app screen is a 3x3 grid (`main/dark/app_launcher_data.hpp`); it was two apps at a time.
