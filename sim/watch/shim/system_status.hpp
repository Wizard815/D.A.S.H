#pragma once
extern int simBattery;
namespace brookesia::system_status {
struct Snapshot {
  bool battery_valid = false, battery_present = false;
  int battery_percent = 0;
};
inline bool get_snapshot(Snapshot& s) {
  s = {true, true, simBattery};
  return true;
}
}  // namespace brookesia::system_status
