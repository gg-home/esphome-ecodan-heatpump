#pragma once

#include <cmath>
#include <cstdint>

namespace ecodan {

class CompressorStatistics {
 public:
  static constexpr uint32_t HOUR = 3600000;
  static constexpr unsigned CAPACITY = 512;
  enum Phase : uint8_t { UNKNOWN, EXCLUDED_OFF, EXCLUDED_ON, IDLE, SPINNING, HEATING };

  struct Summary {
    unsigned starts{}, shorts{}, heating_starts{}, heating_shorts{};
    uint32_t run_ms{}, interval_ms{}, heating_ms{}, observed_ms{};
    unsigned runs{}, intervals{};
    bool overflow{};

    float value(unsigned metric) const {
      if (overflow) return NAN;
      switch (metric) {
        case 0: return starts;
        case 1: return shorts;
        case 2: return heating_starts;
        case 3: return heating_shorts;
        case 4: return runs ? std::round(run_ms / (600.0f * runs)) / 100 : NAN;
        case 5: return observed_ms ? std::round(1000.0f * heating_ms / observed_ms) / 10 : NAN;
        case 6: return intervals ? std::round(interval_ms / (600.0f * intervals)) / 100 : NAN;
        default: return NAN;
      }
    }
  };

  // FTC status codes from parseOperatingMode and parseDeFrost. Missing
  // mode/defrost still permits physical cycle counting when Hz is known.
  void sample(uint32_t now, int hz, int mode, int defrost) {
    Phase phase = UNKNOWN;
    if (hz >= 0) {
      if (defrost != 0 || (mode != 0 && mode != 2 && mode != 7))
        phase = hz ? EXCLUDED_ON : EXCLUDED_OFF;
      else
        phase = !hz ? IDLE : mode == 0 ? SPINNING : HEATING;
    }
    expire(now);
    if (phase == current_) return;
    if (size_ == CAPACITY) {
      lost_at_ = times_[first_];
      lost_ = true;
      pop();
    }
    const unsigned i = (first_ + size_++) % CAPACITY;
    times_[i] = now;
    phases_[i] = phase;
    current_ = phase;
  }

  Summary summarize(uint32_t now, uint32_t window, uint32_t limit) {
    expire(now);
    Summary out;
    out.overflow = lost_ && now - lost_at_ < window;
    Phase previous = baseline_;
    bool physical = false, candidate = false, confirmed = false, have_last = false;
    uint32_t start = 0, last = 0, cursor = now - window;
    for (unsigned n = 0; n < size_; ++n) {
      const unsigned i = (first_ + n) % CAPACITY;
      const uint32_t t = times_[i];
      const Phase next = phases_[i];
      if (now - t >= window) {
        previous = next;
        continue;
      }
      account(out, previous, t - cursor);
      cursor = t;
      if (next == UNKNOWN) physical = false;
      if (off(previous) && running(next)) {
        ++out.starts;
        physical = true;
        start = t;
        // Frequency may rise before the FTC switches from Stop to Heating.
        candidate = previous == IDLE && next != EXCLUDED_ON;
      }
      if (next < IDLE) candidate = confirmed = have_last = false;
      if (candidate && next == HEATING) {
        candidate = false;
        confirmed = true;
        ++out.heating_starts;
        if (have_last) {
          out.interval_ms += start - last;
          ++out.intervals;
        }
        last = start;
        have_last = true;
      }
      if (off(next) && physical) {
        const uint32_t duration = t - start;
        if (duration < limit) ++out.shorts;
        if (confirmed) {
          ++out.runs;
          out.run_ms += duration;
          if (duration < limit) ++out.heating_shorts;
        }
        physical = candidate = confirmed = false;
      }
      previous = next;
    }
    account(out, previous, now - cursor);
    return out;
  }

 private:
  static bool off(Phase p) { return p == IDLE || p == EXCLUDED_OFF; }
  static bool running(Phase p) { return p == SPINNING || p == HEATING || p == EXCLUDED_ON; }
  static void account(Summary &out, Phase p, uint32_t ms) {
    if (p >= IDLE) out.observed_ms += ms;
    if (p == HEATING) out.heating_ms += ms;
  }
  void pop() {
    baseline_ = phases_[first_];
    first_ = (first_ + 1) % CAPACITY;
    --size_;
  }
  void expire(uint32_t now) {
    // Unsigned elapsed times remain valid across millis() rollover.
    while (size_ && now - times_[first_] >= 24 * HOUR) pop();
    if (lost_ && now - lost_at_ >= 24 * HOUR) lost_ = false;
  }

  uint32_t times_[CAPACITY]{}, lost_at_{};
  Phase phases_[CAPACITY]{}, current_{UNKNOWN}, baseline_{UNKNOWN};
  unsigned first_{}, size_{};
  bool lost_{};
};

}  // namespace ecodan
