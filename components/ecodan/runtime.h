#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "commands.h"

namespace esphome {
namespace ecodan_ {

// Command offsets and field offsets both count from the first byte (0xFC).
// A zero read address means that the command has no reliable readback.
struct Command {
  uint8_t bytes[PACKET_BUFFER_SIZE]{};
  uint8_t address{0};
  uint8_t field{0};
  uint8_t value{0};
  uint8_t width{0};
  bool requires_previous{false};  // Temperature paired with a mode change.

  void verify(uint8_t address, uint8_t field, uint8_t value, uint8_t width = 1);
  bool matches(const uint8_t *response) const;
};

struct Diagnostics {
  uint32_t checksum_errors{0};
  uint32_t framing_errors{0};
  uint32_t timeouts{0};
  uint32_t reconnects{0};
  uint32_t failed_commands{0};
  uint32_t verified_commands{0};
  uint32_t last_response_ms{0};
  uint32_t response_time_ms{0};
};

// The FTC link has one owner. Only a matching response or a deadline advances
// the transaction. ESPHome supplies the clock and handles all UART and entity I/O.
class Runtime {
 public:
  static constexpr size_t CAPACITY = 8;
  void add_address(uint8_t address);
  void configure_polling(uint32_t fast_ms, uint32_t slow_ms);
  void set_clock_interval(uint32_t ms) { clock_interval_ = ms; }
  void request_cycle();
  bool enqueue(const Command *commands, size_t count = 1);
  const uint8_t *next_frame(uint32_t now);
  // Returns a complete, validated GET response for immediate publication only.
  uint8_t *receive(uint8_t byte, uint32_t now);

  bool connected() const { return connected_; }
  size_t queue_depth() const { return count_; }
  const Diagnostics &diagnostics() const { return stats_; }
  bool critical_data_fresh() const;
  uint8_t take_stale_address();
  bool has_pending_mode(uint8_t zone, bool &cooling) const;
  bool pending_target(uint8_t zone) const;

 private:
  enum class Waiting { NONE, CONNECT, POLL, FAN, ZONE1_TARGET, WRITE, READBACK };
  struct Poll {
    uint8_t address;
    bool due{false};
    bool fresh{false};
    uint8_t misses{0};
  };

  void disconnected(uint32_t now);
  void timeout(uint32_t now);
  bool accept(uint32_t now);
  void complete_command(bool success);
  void update_due(uint32_t now);
  bool skip_clock(const Poll &poll, uint32_t now) const;
  uint8_t select_poll(uint32_t now);
  void record_poll(uint8_t address, bool success);
  const uint8_t *read_request(uint8_t address, Waiting kind);
  void expire_partial(uint32_t now);
  void resync();

  Diagnostics stats_{};
  bool connected_{false};
  bool ever_connected_{false};
  uint32_t reconnect_delay_{2000};
  uint8_t consecutive_timeouts_{0};
  Waiting waiting_{Waiting::NONE};
  uint32_t sent_at_{0};
  uint32_t finished_at_{0};
  uint8_t address_{0};
  uint8_t tx_[PACKET_BUFFER_SIZE]{};
  uint8_t rx_[PACKET_BUFFER_SIZE]{};
  uint8_t used_{0};
  uint32_t last_byte_at_{0};

  std::array<Command, CAPACITY> queue_{};
  size_t head_{0};
  size_t count_{0};
  uint8_t attempts_{0};
  uint8_t readbacks_{0};
  bool need_readback_{false};
  bool acknowledged_{false};
  bool yield_to_poll_{false};
  // Zone 2 room SET also carries the most recently confirmed Zone 1 target.
  uint8_t zone1_target_[2]{};
  bool have_zone1_target_{false};
  uint32_t zone1_target_at_{0};

  std::vector<Poll> polls_;  // Allocated once as configured addresses are registered.
  size_t cursor_[2]{};
  uint32_t clock_interval_{0};
  uint32_t last_clock_{0};
  uint32_t fast_ms_{0};
  uint32_t slow_ms_{0};
  uint32_t last_fast_{0};
  uint32_t last_slow_{0};
  uint8_t stale_mask_{0};
  bool polls_pending_{false};

  // Service code 19 is a low-priority outdoor unit fetch, separate from scans.
  uint32_t last_fan_ms_{0};
  uint8_t fan_attempts_{0};
  bool fan_enabled_{false};
};

}  // namespace ecodan_
}  // namespace esphome
