#include "devcfg.h"

#include <SD.h>
#include <SPI.h>
#include <string.h>

#include "board.h"
#include "config.h"
#include "cfgline.h"

extern SPIClass sdSpi;  // files_link.cpp

namespace devcfg {

namespace {
char ssid[33], pass[65], tSsid[33], tPass[65], tzText[48];
bool card = false;

void setDefault(char* out, size_t n, const char* v) { snprintf(out, n, "%s", v); }
}  // namespace

void load() {
  setDefault(ssid, sizeof ssid, DASH_WIFI_SSID);
  setDefault(pass, sizeof pass, DASH_WIFI_PASS);
  setDefault(tSsid, sizeof tSsid, DASH_ATLAS_WIFI_SSID);
  setDefault(tPass, sizeof tPass, DASH_ATLAS_WIFI_PASS);
  setDefault(tzText, sizeof tzText, DASH_TZ);

  sdSpi.begin(board::kSdSck, board::kSdMiso, board::kSdMosi, board::kSdCs);
  if (!SD.begin(board::kSdCs, sdSpi, 20000000)) {
    SD.end();
    Serial.println("dash.cfg: no SD card, using secrets.h");
    return;
  }
  File f = SD.open("/dash.cfg");
  if (f) {
    card = true;
    char line[128], key[24], val[72];
    while (f.available()) {
      size_t n = f.readBytesUntil('\n', line, sizeof line - 1);
      line[n] = 0;
      if (!dash::parseCfgLine(line, key, sizeof key, val, sizeof val)) continue;
      if (!strcmp(key, "wifi_ssid")) setDefault(ssid, sizeof ssid, val);
      else if (!strcmp(key, "wifi_pass")) setDefault(pass, sizeof pass, val);
      else if (!strcmp(key, "truck_ssid")) setDefault(tSsid, sizeof tSsid, val);
      else if (!strcmp(key, "truck_pass")) setDefault(tPass, sizeof tPass, val);
      else if (!strcmp(key, "tz")) setDefault(tzText, sizeof tzText, val);
      else Serial.printf("dash.cfg: unknown key %s\n", key);
    }
    f.close();
    Serial.printf("dash.cfg: Wi-Fi \"%s\"%s\n", ssid, *tSsid ? ", truck Wi-Fi set" : "");
  } else {
    Serial.println("dash.cfg: not on the card, using secrets.h");
  }
  SD.end();  // the Files link mounts it again
}

const char* wifiSsid() { return ssid; }
const char* wifiPass() { return pass; }
const char* truckSsid() { return tSsid; }
const char* truckPass() { return tPass; }
const char* tz() { return tzText; }
bool fromCard() { return card; }

}  // namespace devcfg
