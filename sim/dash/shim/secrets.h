// The simulator's settings: made-up addresses, answered from sim/dash/fixtures.
// This file is found before firmware/include/secrets.h, so real ones are
// never built into the simulator.
#pragma once
#define DASH_WIFI_SSID "sim-home"
#define DASH_WIFI_PASS "not-a-real-password"
#define DASH_ATLAS_WIFI_SSID "sim-truck"
#define DASH_ATLAS_WIFI_PASS "not-a-real-password"
#define DASH_NTP_SERVER "ntp.sim"
#define DASH_TZ "EST5EDT,M3.2.0,M11.1.0"
#define DASH_FAITH_URL "http://faith.sim"
#define DASH_FAITH_TOKEN "sim"
#define DASH_TITAN_URL "http://titan.sim"
#define DASH_TITAN_TOKEN "sim"
#define DASH_HA_URL "http://ha.sim"
#define DASH_HA_TOKEN "sim"
#define DASH_HA_ENTITIES "sensor.outside_temperature,light.porch"
#define DASH_HA_ALERTS "binary_sensor.front_door,binary_sensor.water_leak"
#define DASH_HA_ALLOW_TOGGLE 1
#define DASH_WATCH_PEER_MAC "02:00:00:00:00:02"
