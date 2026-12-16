#pragma once

#include <cmath>
#include <cstdint>

namespace ecodan {

class CompressorStatistics {
 public:
  static constexpr uint32_t HOUR = 3600000;
  static constexpr unsigned CAPACITY = 512;
  enum Phase : uint8_t { UNKNOWN, EXCLUDED_OFF, EXCLUDED_ON, IDLE, SPINNING, HEATING };

  // Carry at most one run across the oldest retained transition. This
  // avoids a second history buffer even for runs longer than 24 hours.
  struct Run {
    uint32_t start{};
    bool pending{}, active{};

    uint32_t advance(Phase before, Phase after, uint32_t t) {
      if (after < IDLE) {
        pending = active = false;
      } else if (after == IDLE) {
        const auto duration = active ? t - start : 0;
        pending = active = false;
        return duration;
      } else {
        if (before == IDLE) {
          start = t;
          pending = true;
        }
        if (pending && after == HEATING) {
          pending = false;
          active = true;
        }
      }
      return 0;
    }
  };

  float current_minutes(uint32_t now) const {
    if (live_.active) return std::round((now - live_.start) / 600.0f) / 100;
    return current_ == UNKNOWN || current_ == HEATING || current_ == SPINNING ? NAN : 0;
  }
  float last_minutes() const {
    return last_ms_ ? std::round(last_ms_ / 600.0f) / 100 : NAN;
  }

  // NVS format v2. Store ages instead of boot-relative millis(). No pointers
  // or compiler-dependent enum sizes. Allocate this temporary buffer off-stack.
  struct Snapshot {
    uint64_t saved_ms;
    uint32_t count, baseline, lost_age;
    uint32_t prior_age, prior_state, last_ms;
    uint32_t ages[CAPACITY];
    uint8_t phases[CAPACITY];
  };

  void capture(Snapshot &out, uint32_t now, uint64_t epoch_ms) {
    expire(now);
    out.saved_ms = epoch_ms;
    out.count = size_;
    out.last_ms = last_ms_;
    out.prior_state = prior_.active ? 2 : prior_.pending ? 1 : 0;
    out.prior_age = now - prior_.start;
    out.baseline = baseline_;
    out.lost_age = lost_ ? now - lost_at_ : 24 * HOUR;
    for (unsigned n = 0; n < size_; ++n) {
      const auto i = (first_ + n) % CAPACITY;
      out.ages[n] = now - times_[i];
      out.phases[n] = phases_[i];
    }
  }

  // Prepend older events, retaining observations made while waiting for
  // clock sync. End the old segment with UNKNOWN to break runs and intervals.
  bool restore(const Snapshot &in, uint32_t now, uint64_t epoch_ms) {
    if (in.prior_state > 2 || in.saved_ms > epoch_ms || epoch_ms - in.saved_ms >= 24 * HOUR ||
        in.count > CAPACITY || in.baseline > HEATING || in.lost_age > 24 * HOUR)
      return false;
    for (unsigned i = 0; i < in.count; ++i) {
      if (in.phases[i] > HEATING || in.ages[i] >= 24 * HOUR ||
          (i && in.ages[i] > in.ages[i - 1])) return false;
    }
    const uint32_t gap = epoch_ms - in.saved_ms;
    if (lost_ || (size_ && now - times_[first_] > gap)) return false;
    if (!last_ms_) last_ms_ = in.last_ms;
    baseline_ = static_cast<Phase>(in.baseline);
    prior_ = {now - gap - in.prior_age, in.prior_state == 1, in.prior_state == 2};
    if (in.lost_age + gap < 24 * HOUR) {
      lost_ = true;
      lost_at_ = now - gap - in.lost_age;
    }
    for (unsigned n = in.count + 1; n > 0; --n) {
      const unsigned i = n - 1;
      const uint32_t age = gap + (i == in.count ? 0 : in.ages[i]);
      const Phase phase = i == in.count ? UNKNOWN : static_cast<Phase>(in.phases[i]);
      if (age >= 24 * HOUR || size_ == CAPACITY) {
        // Replay the expired prefix to recover a run spanning the cutoff.
        for (unsigned j = 0; j <= i; ++j) {
          const auto next = j == in.count ? UNKNOWN : static_cast<Phase>(in.phases[j]);
          prior_.advance(baseline_, next, now - gap - (j == in.count ? 0 : in.ages[j]));
          baseline_ = next;
        }
        if (age < 24 * HOUR) {
          lost_ = true;
          lost_at_ = now - age;
        }
        break;
      }
      first_ = (first_ + CAPACITY - 1) % CAPACITY;
      times_[first_] = now - age;
      phases_[first_] = phase;
      ++size_;
    }
    return true;
  }

  struct Summary {
    unsigned starts{}, shorts{}, heating_starts{}, heating_shorts{};
    uint64_t run_ms{};
    uint32_t interval_ms{}, heating_ms{}, observed_ms{};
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
    const auto completed = live_.advance(current_, phase, now);
    if (completed) last_ms_ = completed;
    current_ = phase;
  }

  Summary summarize(uint32_t now, uint32_t window, uint32_t limit) {
    expire(now);
    Summary out;
    out.overflow = lost_ && now - lost_at_ < window;
    Phase previous = baseline_;
    Run run = prior_;
    bool physical = false, candidate = false, confirmed = false, have_last = false;
    uint32_t start = 0, last = 0, cursor = now - window;
    for (unsigned n = 0; n < size_; ++n) {
      const unsigned i = (first_ + n) % CAPACITY;
      const uint32_t t = times_[i];
      const Phase next = phases_[i];
      const auto completed = run.advance(previous, next, t);
      if (now - t >= window) {
        previous = next;
        continue;
      }
      if (completed) {
        ++out.runs;
        out.run_ms += completed;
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
        if (confirmed && duration < limit) ++out.heating_shorts;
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
    prior_.advance(baseline_, phases_[first_], times_[first_]);
    baseline_ = phases_[first_];
    first_ = (first_ + 1) % CAPACITY;
    --size_;
  }
  void expire(uint32_t now) {
    // Unsigned elapsed times remain valid across millis() rollover.
    while (size_ && now - times_[first_] >= 24 * HOUR) pop();
    if (lost_ && now - lost_at_ >= 24 * HOUR) lost_ = false;
  }

  Run prior_{}, live_{};
  uint32_t last_ms_{};
  uint32_t times_[CAPACITY]{}, lost_at_{};
  Phase phases_[CAPACITY]{}, current_{UNKNOWN}, baseline_{UNKNOWN};
  unsigned first_{}, size_{};
  bool lost_{};
};

}  // namespace ecodan
