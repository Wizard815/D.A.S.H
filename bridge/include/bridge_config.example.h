// Copy to include/bridge_config.h and fill in. bridge_config.h is git-ignored.
#pragma once

// DASH's MAC (Links > Device info on DASH). Empty: send to everyone in
// range (broadcast, not encrypted).
#define BRIDGE_DASH_MAC ""
// 16 characters, the same as DASH_ESPNOW_KEY on DASH. Empty: not encrypted.
#define BRIDGE_ESPNOW_KEY ""
// The truck network's channel (hostapd on the Pi is pinned to 6).
#define BRIDGE_CHANNEL 6

// Home Wi-Fi names to look for while the Pi is off. Up to 4. When one shows
// up with data waiting, the bridge turns the Pi on.
#define BRIDGE_HOME_SSIDS {"your-home-wifi"}

// How often to look while parked with data waiting, in seconds.
#define BRIDGE_SCAN_EVERY_S 600
// With the LTE modem on the Pi: while parked with data waiting, wake the Pi
// this often to sync the small things over LTE (the big ones still wait for
// home Wi-Fi). 0: off, sync only at home.
#define BRIDGE_LTE_SYNC_EVERY_H 6
// Wakes without a good sync before slowing to hourly looks.
#define BRIDGE_MAX_WAKES 10
// Ask truckd to shut down when its pwr frames say the reserve pack is under
// this %, and make no sync wakes until it charges. 0: off.
#define BRIDGE_LOWBATT_SOC 15
// A wake the bridge made (home sync, LTE sync, a start) asks truckd to shut
// down after its sync ends, or after this many minutes at most.
#define BRIDGE_AWAKE_MAX_MIN 30
// The box button, if it's wired to the bridge too (to GND, pulled up): held
// 10 s it turns on emergency mode with the Pi off. -1: not wired.
// C3: GPIO 0-5 only; classic ESP32: an RTC pin (for example 33).
#ifndef BRIDGE_BUTTON_PIN
#define BRIDGE_BUTTON_PIN -1
#endif

// Pins, picked by the board you build for.
#if CONFIG_IDF_TARGET_ESP32C3
// ESP32-C3 SuperMini.
#define BRIDGE_UART_RX 20    // to Pi TXD (GPIO14)
#define BRIDGE_UART_TX 21    // to Pi RXD (GPIO15)
#define BRIDGE_AWAKE_PIN 3   // from Pi GPIO23, high while the Pi runs (0-5 only: it wakes the C3)
#define BRIDGE_POWER_PIN 4   // the 5 V buck's EN: held high while the Pi should be on (ORed with ignition)
#define BRIDGE_PIN_LOCK 5    // fob buttons, each through a PC817 optocoupler
#define BRIDGE_PIN_UNLOCK 6
#define BRIDGE_PIN_START 7
#define BRIDGE_PIN_ACC 10    // ignition sense: a PC817 from ACC pulls it low
#define BRIDGE_PIN_SDA 0     // DS3231 clock
#define BRIDGE_PIN_SCL 1
#else
// Classic ESP32 dev board (ESP-WROOM-32, 30 pins). Labels on the board.
#define BRIDGE_UART_RX 16    // "RX2", to Pi TXD (GPIO14)
#define BRIDGE_UART_TX 17    // "TX2", to Pi RXD (GPIO15)
#define BRIDGE_AWAKE_PIN 27  // "D27", from the Pi's awake GPIO (must be an RTC pin: it wakes the ESP32)
#define BRIDGE_POWER_PIN 25  // "D25", the 5 V buck's EN: held high while the Pi should be on
#define BRIDGE_PIN_LOCK 18   // "D18", fob buttons, each through a PC817 optocoupler
#define BRIDGE_PIN_UNLOCK 19 // "D19"
#define BRIDGE_PIN_START 23  // "D23"
#define BRIDGE_PIN_ACC 26    // "D26", ignition sense: a PC817 from ACC pulls it low
#define BRIDGE_PIN_SDA 21    // "D21", DS3231 clock
#define BRIDGE_PIN_SCL 22    // "D22"
#endif

// The fob (A.T.L.A.S docs/remote-start.md). Set each to 1 once it's wired;
// 0 leaves that pin alone.
#define BRIDGE_HAS_FOB 0     // lock, unlock and start buttons
#define BRIDGE_HAS_ACC 0     // ignition sense (without it, the truck's own remote start refuses with the key on;
                             // the Pi's power then goes by the "ign" in truckd's hi frames)
#define BRIDGE_HAS_RTC 0     // DS3231 clock: needed for a schedule you can trust
#if BRIDGE_HAS_FOB
#define BRIDGE_FOB_LOCK_PIN BRIDGE_PIN_LOCK
#define BRIDGE_FOB_UNLOCK_PIN BRIDGE_PIN_UNLOCK
#define BRIDGE_FOB_START_PIN BRIDGE_PIN_START
#endif
#if BRIDGE_HAS_ACC
#define BRIDGE_ACC_PIN BRIDGE_PIN_ACC
#endif
#if BRIDGE_HAS_RTC
#define BRIDGE_RTC_SDA BRIDGE_PIN_SDA
#define BRIDGE_RTC_SCL BRIDGE_PIN_SCL
#endif
// Your time zone (POSIX form), for the schedule's times.
#define BRIDGE_TZ "EST5EDT,M3.2.0,M11.1.0"
// 1 if the truck parks outside at home. 0: scheduled starts never run while
// a home Wi-Fi name is in range, in case it's in the garage (carbon monoxide).
#define BRIDGE_HOME_IS_OUTSIDE 0

// Remote start over Bluetooth while the Pi is off (A.T.L.A.S docs/remote-start.md).
// The 32-byte start key as 64 hex characters, the same one truckd and the
// DASH phone app use to sign starts. Empty: Bluetooth stays off.
#define BRIDGE_START_KEY ""
// The name phones see.
#define BRIDGE_BLE_NAME "Atlas"
// While the Pi is off the bridge wakes this often and listens this long, so a
// phone finds it within a few seconds (about 3-5 mA on average; measure yours).
#define BRIDGE_BLE_EVERY_S 6
#define BRIDGE_BLE_LISTEN_MS 1500
