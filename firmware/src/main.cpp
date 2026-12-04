// D.A.S.H firmware: screen, touch, Wi-Fi, battery, buttons, the links
// registry, Files on the microSD card with a Wi-Fi share, and mods (FAITH
// with the family's projects; Atlas, the truck homelab).
#include <Arduino.h>

#include "ble_reports.h"
#include "config.h"
#include "connector.h"
#include "files_link.h"
#include "hw.h"
#include "mod.h"
#include "mods/mods.h"
#include "devcfg.h"
#include "net.h"
#include "settings.h"
#include "ui.h"

namespace {
dash::Registry links;
dash::ModList modList;
FilesLink files;

constexpr uint32_t kDimAfterMs = 60000;
constexpr uint8_t kBright = 255, kDim = 24;
uint32_t lastBattery = 0;
bool dimmed = false;

void wake(uint32_t now) {
  ui::noteActivity(now);
  if (dimmed) {
    dimmed = false;
    hw::setBacklight(kBright);
  }
}
}  // namespace

void setup() {
  Serial.begin(115200);
  Serial.println("\nD.A.S.H starting");
  hw::begin();
  settings::begin();
  hw::sampleBattery();
  devcfg::load();  // Wi-Fi from /dash.cfg on the SD card, if there is one

  files.enabled = settings::linkEnabled(files.name(), true);
  links.add(&files);
  mods::addAll(modList, links);

  ui::begin(&links, &files, &modList);  // may run touch calibration first
  net::begin();
  links.begin();
  ble_reports::begin();  // after Wi-Fi: both share the radio (coexistence)
  ui::noteActivity(millis());
}

void loop() {
  uint32_t now = millis();

  hw::Inputs in = hw::readButtons(now);
  if (in.a != dash::ButtonEvent::None || in.b != dash::ButtonEvent::None) wake(now);
  if (in.a == dash::ButtonEvent::LongStart) ui::talkStart();
  if (in.a == dash::ButtonEvent::LongEnd || in.a == dash::ButtonEvent::Click) ui::talkEnd();
  if (in.b == dash::ButtonEvent::Click) ui::nextTab();
  if (in.b == dash::ButtonEvent::LongStart) ui::show(ui::Screen::Home);

  if (now - lastBattery >= 1000) {
    lastBattery = now;
    hw::sampleBattery();
  }

  net::loop(now);
  hw::loop(now);
  mods::pump(modList, now);
  links.loop(now, net::up());
  ble_reports::loop(now);

  uint32_t before = ui::lastActivity();
  ui::loop(now);
  if (ui::lastActivity() != before) wake(now);

  if (!dimmed && now - ui::lastActivity() > kDimAfterMs) {
    dimmed = true;
    hw::setBacklight(kDim);
  }

  int problems = links.problems();
  hw::setLed(!net::up() ? hw::Led::Problem : problems ? hw::Led::Busy : hw::Led::Ok);

  delay(5);
}
