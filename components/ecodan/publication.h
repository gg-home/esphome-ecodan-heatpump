#pragma once

#include <cmath>
#include <cstdint>

namespace esphome {
namespace ecodan_ {

inline bool same_value(float previous, float next) {
  return previous == next || (std::isnan(previous) && std::isnan(next));
}

// ESPHome already stores the previous value. Only the time of the last
// publication is needed to refresh a stable measurement on a real sample.
struct MeasurementPublication {
  uint32_t last_ms{0};

  bool due(uint32_t now, bool every, bool has_state, float previous, float next) {
    constexpr uint32_t HEARTBEAT_MS = 5 * 60 * 1000;
    if (!every && has_state && same_value(previous, next) && now - last_ms < HEARTBEAT_MS)
      return false;
    last_ms = now;
    return true;
  }
};

}  // namespace ecodan_
}  // namespace esphome
