// g++ -std=c++17 tests/compressor_statistics_test.cpp -o /tmp/stats && /tmp/stats
#include "../components/ecodan/compressor_statistics.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>

using Stats = ecodan::CompressorStatistics;
constexpr auto H = Stats::HOUR;

void check_windows(uint32_t base) {
  Stats s;
  auto sample = [&](unsigned seconds, int hz, int mode, int defrost = 0) {
    s.sample(base + seconds * 1000, hz, mode, defrost);
  };
  sample(0, 0, 0);
  sample(100, 25, 0);
  sample(105, 35, 2);
  sample(400, 0, 0);
  sample(500, 35, 7);
  sample(1100, 0, 0);
  sample(1200, 40, 2);
  sample(1300, 40, 2, 1);
  sample(1400, 0, 2, 2);
  sample(1500, 30, 2, 3);
  sample(1600, 30, 2);
  sample(1700, 0, 2);
  auto r = s.summarize(base + 1800000, H, 600000);
  assert(r.starts == 4 && r.shorts == 3);
  assert(r.heating_starts == 3 && r.heating_shorts == 1);
  assert(r.value(4) == 7.5f && r.value(6) == 9.17f);
  assert(r.heating_ms == 1095000 && r.observed_ms == 1500000 && r.value(5) == 73);
  assert(s.summarize(base + 1800000, H, 300000).shorts == 2);
  for (auto window : {H, 6 * H, 24 * H}) {
    r = s.summarize(base + window + 100000, window, 600000);
    assert(r.starts == 3 && r.heating_starts == 2 && r.heating_shorts == 0);
    assert(r.heating_ms == 1095000);
  }
  assert(s.summarize(base + 25 * H, H, 600000).starts == 0);
}

int main() {
  check_windows(0);
  check_windows(UINT32_MAX - 200000);
  Stats s;
  s.sample(0, 30, 2, 0);  // boot mid-run
  s.sample(100, 0, 0, 0);
  s.sample(200, 30, 2, 0);
  s.sample(300, 30, 1, 0);  // DHW interrupts space heating
  s.sample(400, 0, 1, 0);
  s.sample(500, 30, 1, 0);
  s.sample(600, -1, -1, -1);
  s.sample(700, 30, 2, 0);
  s.sample(800, 0, 0, 0);
  s.sample(900, 20, 2, 0);
  auto r = s.summarize(1000, H, 600000);
  assert(r.starts == 3 && r.shorts == 1 && r.heating_starts == 2);
  assert(!r.heating_shorts && std::isnan(r.value(4)) && std::isnan(r.value(6)));
  Stats full;
  for (unsigned i = 0; i < Stats::CAPACITY + 2; ++i)
    full.sample(i, i % 2, 2, 0);
  assert(std::isnan(full.summarize(1000, H, 600000).value(0)));
  assert(!full.summarize(H + 2, H, 600000).overflow);
  assert(full.summarize(H + 2, 24 * H, 600000).overflow);
  std::printf("Passed. Tracker size %zu bytes\n", sizeof(Stats));
}
