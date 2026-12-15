#include "runtime.h"

#include <algorithm>
#include <cstring>

#include "fields.h"

namespace esphome {
namespace ecodan_ {
namespace {

using namespace ::ecodan::fields;
constexpr uint8_t CONNECT[] = {0xfc, 0x5a, 0x02, 0x7a, 0x02, 0xca, 0x01, 0x5d};
constexpr uint8_t PAYLOAD = 16;
constexpr size_t HEADER = 5;
constexpr uint8_t FRAME = HEADER + PAYLOAD + 1;
static_assert(FRAME <= PACKET_BUFFER_SIZE, "CN105 frame must fit");
// 22 bytes, 11 bits per byte at 2400 baud. The response timer starts when
// the frame enters the hardware FIFO, so allow for its time on the wire.
constexpr uint32_t TX_MS = (FRAME * 11U * 1000U + 2399U) / 2400U;
constexpr uint32_t GAP_MS = 100;
constexpr uint32_t PARTIAL_MS = 150;
constexpr uint8_t MAX_ATTEMPTS = 3;
constexpr uint32_t FAN_INTERVAL_MS = 120000;
constexpr uint32_t FAN_RETRY_MS = 1000;
constexpr uint8_t FAN_MAX_ATTEMPTS = 10;

uint8_t checksum(const uint8_t *data) {
  uint8_t sum = 0xfc;
  for (size_t i = 0; i < HEADER + data[4]; ++i)
    sum -= data[i];
  return sum;
}

uint8_t critical_bit(uint8_t address) {
  switch (address) {
    case field_defrost::address: return 1;
    case field_dhw_running_mode::address: return 2;
    case field_water_feed_temperature::address: return 4;
    case field_operating_mode::address: return 8;
    default: return 0;
  }
}

// These additional readings can go stale without affecting the critical
// readings diagnostic or moving any address onto the fast schedule.
uint8_t stale_bit(uint8_t address) {
  switch (address) {
    case field_mixing_tank_temperature::address: return 16;
    case field_pump_speed::address: return 32;  // Also the three-way valve.
    case field_fan_speed::address: return 64;
    default: return critical_bit(address);
  }
}

bool slow(uint8_t address) {
  return address == field_runtime::address || address == field_energy_cons_yesterday::address ||
         address == field_energy_prod_yesterday::address || address == field_dip_switch_1::address;
}

}  // namespace

void Command::verify(uint8_t address, uint8_t field, uint8_t value, uint8_t width) {
  this->address = address;
  this->field = field;
  this->value = value;
  this->width = width;
}

bool Command::matches(const uint8_t *response) const {
  return address == response[5] && std::memcmp(response + field, bytes + value, width) == 0;
}

void Runtime::add_address(uint8_t address) {
  for (const auto &poll : polls_)
    if (poll.address == address)
      return;
  if (address == field_fan_speed::address)
    fan_enabled_ = true;
  if (address != 0xff)
    polls_.push_back({address});
}

void Runtime::configure_polling(uint32_t fast_ms, uint32_t slow_ms) {
  fast_ms_ = fast_ms;
  slow_ms_ = slow_ms;
}

void Runtime::request_cycle() {
  if (!connected_)
    return;
  polls_pending_ = true;
  for (auto &poll : polls_)
    if (poll.address != field_fan_speed::address &&
        (!fast_ms_ || (!critical_bit(poll.address) && !slow(poll.address))))
      poll.due = true;
}

void Runtime::update_due(uint32_t now) {
  if (!fast_ms_)
    return;
  const bool fast_due = now - last_fast_ >= fast_ms_;
  const bool slow_due = now - last_slow_ >= slow_ms_;
  if (!fast_due && !slow_due)
    return;
  polls_pending_ = true;
  if (fast_due)
    last_fast_ = now;
  if (slow_due)
    last_slow_ = now;
  for (auto &poll : polls_) {
    if ((fast_due && critical_bit(poll.address)) ||
        (slow_due && slow(poll.address) && (poll.address != field_dip_switch_1::address || !poll.fresh)))
      poll.due = true;
  }
}

bool Runtime::skip_clock(const Poll &poll, uint32_t now) const {
  // Always read on connection and retry unanswered reads on the next scan.
  return poll.address == field_date_time::address && poll.fresh &&
         (clock_interval_ == UINT32_MAX || now - last_clock_ < clock_interval_);
}

uint8_t Runtime::select_poll(uint32_t now) {
  if (!polls_pending_)
    return 0;
  // Give each priority its own cursor so a new fast cycle cannot restart
  // a partially completed normal scan.
  for (int pass = fast_ms_ ? 1 : 0; pass >= 0; --pass) {
    auto &cursor = cursor_[pass];
    for (size_t i = 0; i < polls_.size(); ++i) {
      auto &poll = polls_[cursor];
      cursor = (cursor + 1) % polls_.size();
      if (poll.due && (!pass || critical_bit(poll.address))) {
        poll.due = false;
        if (skip_clock(poll, now))
          continue;
        return poll.address;
      }
    }
  }
  polls_pending_ = false;
  return 0;
}

void Runtime::record_poll(uint8_t address, bool success) {
  for (auto &poll : polls_) {
    if (poll.address != address)
      continue;
    if (success) {
      if (address == field_date_time::address)
        last_clock_ = sent_at_;
      poll.misses = 0;
      poll.fresh = true;
      stale_mask_ &= ~stale_bit(address);
    } else if (poll.fresh && (address == field_fan_speed::address || ++poll.misses >= 2)) {
      poll.fresh = false;
      stale_mask_ |= stale_bit(address);
    }
    return;
  }
}

bool Runtime::critical_data_fresh() const {
  for (const auto &poll : polls_)
    if (critical_bit(poll.address) && !poll.fresh)
      return false;
  return connected_;
}

uint8_t Runtime::take_stale_address() {
  if (!stale_mask_)
    return 0;
  for (const auto &poll : polls_) {
    if (stale_mask_ & stale_bit(poll.address)) {
      stale_mask_ &= ~stale_bit(poll.address);
      return poll.address;
    }
  }
  return 0;
}

bool Runtime::enqueue(const Command *commands, size_t count) {
  // A combined climate call must fit in full. Never modify the command on
  // the wire, or coalesce across another command (e.g. a change of mode).
  if (!connected_ || !commands || !count || count > CAPACITY - count_) {
    stats_.failed_commands += count;
    return false;
  }
  for (size_t i = 0; i < count; ++i) {
    const auto &cmd = commands[i];
    if (cmd.bytes[0] != 0xfc || cmd.bytes[1] != 0x41 || cmd.bytes[2] != 2 || cmd.bytes[3] != 0x7a ||
        cmd.bytes[4] != PAYLOAD ||
        (cmd.address && (!cmd.width || cmd.field + cmd.width > FRAME - 1 || cmd.value + cmd.width > FRAME - 1))) {
      stats_.failed_commands += count;
      return false;
    }
  }
  for (size_t i = 0; i < count; ++i) {
    const auto &cmd = commands[i];
    if (count_ && cmd.address) {
      auto &tail = queue_[(head_ + count_ - 1) % CAPACITY];
      if (tail.address == cmd.address && tail.field == cmd.field) {
        if (std::memcmp(tail.bytes, cmd.bytes, FRAME - 1) == 0)
          continue;
        if (cmd.width == 2 && (count_ > 1 || !attempts_)) {
          const bool dependent = tail.requires_previous;
          tail = cmd;
          tail.requires_previous = dependent;
          continue;
        }
      }
    }
    queue_[(head_ + count_) % CAPACITY] = cmd;
    ++count_;
  }
  return true;
}

bool Runtime::has_pending_mode(uint8_t zone, bool &cooling) const {
  for (size_t i = count_; i > 0; --i) {
    const auto &cmd = queue_[(head_ + i - 1) % CAPACITY];
    if (cmd.address == field_mode_select_zone1::address &&
        cmd.field == (zone == 1 ? field_mode_select_zone1::varIndex : field_mode_select_zone2::varIndex)) {
      cooling = cmd.bytes[cmd.value] >= 3;
      return true;
    }
  }
  return false;
}

bool Runtime::pending_target(uint8_t zone) const {
  for (size_t i = 0; i < count_; ++i) {
    const auto &cmd = queue_[(head_ + i) % CAPACITY];
    if (cmd.address == field_zone1_room_temp_setpoint::address &&
        cmd.field == (zone == 1 ? field_zone1_room_temp_setpoint::varIndex : field_zone2_room_temp_setpoint::varIndex))
      return true;
  }
  return false;
}

void Runtime::complete_command(bool success) {
  if (!success)
    ++stats_.failed_commands;
  else if (queue_[head_].address)
    ++stats_.verified_commands;
  head_ = (head_ + 1) % CAPACITY;
  --count_;
  if (!success && count_ && queue_[head_].requires_previous) {
    // A setpoint encoded for a different mode is unsafe to send on its own.
    ++stats_.failed_commands;
    head_ = (head_ + 1) % CAPACITY;
    --count_;
  }
  attempts_ = readbacks_ = 0;
  acknowledged_ = need_readback_ = false;
  yield_to_poll_ = true;
}

void Runtime::disconnected(uint32_t now) {
  connected_ = false;
  waiting_ = Waiting::NONE;
  finished_at_ = now;
  used_ = 0;
  have_zone1_target_ = false;
  while (count_)
    complete_command(false);
  for (auto &poll : polls_) {
    if (poll.fresh)
      stale_mask_ |= stale_bit(poll.address);
    poll.fresh = false;
    poll.misses = 0;
  }
}

void Runtime::timeout(uint32_t now) {
  ++stats_.timeouts;
  used_ = 0;
  finished_at_ = now;
  const auto expired = waiting_;
  waiting_ = Waiting::NONE;
  if (expired == Waiting::CONNECT) {
    reconnect_delay_ = std::min<uint32_t>(reconnect_delay_ * 2, 30000);
    return;
  }
  if (expired == Waiting::FAN) {
    fan_attempts_ = 0;
    record_poll(address_, false);
  }
  if (expired == Waiting::POLL || expired == Waiting::READBACK)
    record_poll(address_, false);
  // Allow unsupported individual addresses. A whole silent scan (at least
  // three requests) means the session can no longer be trusted.
  size_t scan_size = 0;
  for (const auto &poll : polls_)
    if (poll.address != field_fan_speed::address && !skip_clock(poll, now))
      ++scan_size;
  if (++consecutive_timeouts_ >= std::max<size_t>(3, scan_size)) {
    disconnected(now);
    return;
  }
  if (expired == Waiting::ZONE1_TARGET) {
    complete_command(false);
  } else if (expired == Waiting::WRITE) {
    // An ACK can be lost even if the setting took effect. Check before retry.
    if (queue_[head_].address)
      need_readback_ = true;
    else
      complete_command(false);
  } else if (expired == Waiting::READBACK && readbacks_ >= MAX_ATTEMPTS) {
    complete_command(false);
  }
  yield_to_poll_ = true;
}

const uint8_t *Runtime::read_request(uint8_t address, Waiting kind) {
  std::memset(tx_, 0, sizeof(tx_));
  tx_[0] = 0xfc;
  tx_[1] = 0x42;
  tx_[2] = 0x02;
  tx_[3] = 0x7a;
  tx_[4] = PAYLOAD;
  tx_[5] = address;
  if (kind == Waiting::FAN) {
    tx_[6] = FAN_SERVICE_CODE >> 8;
    tx_[7] = FAN_SERVICE_CODE & 0xff;
  }
  tx_[FRAME - 1] = checksum(tx_);
  address_ = address;
  waiting_ = kind;
  return tx_;
}

const uint8_t *Runtime::next_frame(uint32_t now) {
  expire_partial(now);
  if (waiting_ != Waiting::NONE) {
    const uint32_t deadline = waiting_ == Waiting::CONNECT ? 2000 : TX_MS + (waiting_ == Waiting::WRITE ? 1000 : 300);
    if (now - sent_at_ < deadline)
      return nullptr;
    timeout(now);
  }
  if (!connected_) {
    if (now - finished_at_ < reconnect_delay_)
      return nullptr;
    sent_at_ = now;
    waiting_ = Waiting::CONNECT;
    return CONNECT;
  }
  update_due(now);
  if (now - finished_at_ < GAP_MS || used_)
    return nullptr;

  if (!count_ || yield_to_poll_) {
    yield_to_poll_ = false;
    const auto address = select_poll(now);
    if (address) {
      sent_at_ = now;
      return read_request(address, Waiting::POLL);
    }
  }
  if (!count_) {
    // Use only idle slots, including while waiting for the outdoor unit.
    // A pending service response must never hold up a SET or a normal poll.
    if (!fan_enabled_ || now - last_fan_ms_ < (fan_attempts_ ? FAN_RETRY_MS : FAN_INTERVAL_MS))
      return nullptr;
    last_fan_ms_ = sent_at_ = now;
    ++fan_attempts_;
    return read_request(field_fan_speed::address, Waiting::FAN);
  }

  sent_at_ = now;
  const auto &command = queue_[head_];
  if (need_readback_) {
    ++readbacks_;
    return read_request(command.address, Waiting::READBACK);
  }
  const bool preserve_zone1 = command.address == field_zone2_room_temp_setpoint::address &&
                              command.field == field_zone2_room_temp_setpoint::varIndex;
  // A manual change on the FTC may have happened since the last scan.
  // Reuse a recent readback, otherwise refresh both targets before writing.
  if (preserve_zone1 && (!have_zone1_target_ || now - zone1_target_at_ > 1000))
    return read_request(field_zone1_room_temp_setpoint::address, Waiting::ZONE1_TARGET);
  std::memcpy(tx_, command.bytes, FRAME);
  if (preserve_zone1)
    std::memcpy(tx_ + ::ecodan::commands::command_heating_zone1_room_temp_setpoint::varIndex, zone1_target_, 2);
  tx_[FRAME - 1] = checksum(tx_);
  ++attempts_;
  waiting_ = Waiting::WRITE;
  return tx_;
}

bool Runtime::accept(uint32_t now) {
  const auto kind = waiting_;
  bool publish = false;
  switch (kind) {
    case Waiting::CONNECT:
      if (rx_[1] != 0x7a)
        return false;
      connected_ = true;
      if (ever_connected_)
        ++stats_.reconnects;
      ever_connected_ = true;
      reconnect_delay_ = 2000;
      polls_pending_ = true;
      cursor_[0] = cursor_[1] = 0;
      last_fast_ = last_slow_ = now;
      fan_attempts_ = 0;
      last_fan_ms_ = now - FAN_INTERVAL_MS;
      for (auto &poll : polls_)
        poll.due = poll.address != field_fan_speed::address;
      break;

    case Waiting::FAN: {
      if (rx_[1] != 0x62 || rx_[5] != field_fan_speed::address)
        return false;
      const uint16_t code = (rx_[6] << 8) | rx_[7];
      const uint8_t status = rx_[8];
      // The FTC may return an empty payload while the result is pending.
      if (code != FAN_SERVICE_CODE && !(status == 0 && code == 0))
        return false;
      if (status == 0 && fan_attempts_ < FAN_MAX_ATTEMPTS)
        break;
      fan_attempts_ = 0;
      publish = status == 1 || status == 2;
      record_poll(address_, publish);
      break;
    }

    case Waiting::POLL:
    case Waiting::ZONE1_TARGET:
    case Waiting::READBACK:
      if (rx_[1] != 0x62 || rx_[5] != address_)
        return false;
      publish = true;
      record_poll(address_, true);
      if (address_ == field_zone1_room_temp_setpoint::address) {
        std::memcpy(zone1_target_, rx_ + field_zone1_room_temp_setpoint::varIndex, 2);
        have_zone1_target_ = true;
        zone1_target_at_ = now;
      }
      if (kind == Waiting::READBACK) {
        if (queue_[head_].matches(rx_)) {
          complete_command(true);
        } else if (!acknowledged_ && attempts_ < MAX_ATTEMPTS) {
          // A missing acknowledgement AND mismatched state justify another SET.
          need_readback_ = false;
          readbacks_ = 0;
          yield_to_poll_ = true;
        } else if (readbacks_ >= MAX_ATTEMPTS) {
          complete_command(false);
        } else {
          yield_to_poll_ = true;  // Allow the FTC time to apply a confirmed SET.
        }
      }
      break;

    case Waiting::WRITE:
      if (rx_[1] != 0x61)
        return false;
      if (rx_[5] != 0)
        complete_command(false);
      else if (queue_[head_].address)
        acknowledged_ = need_readback_ = true;
      else
        complete_command(true);
      break;

    case Waiting::NONE:
      return false;
  }
  stats_.last_response_ms = now;
  stats_.response_time_ms = now - sent_at_;
  finished_at_ = now;
  consecutive_timeouts_ = 0;
  waiting_ = Waiting::NONE;
  return publish;
}

void Runtime::expire_partial(uint32_t now) {
  if (used_ && now - last_byte_at_ >= PARTIAL_MS) {
    used_ = 0;
    ++stats_.framing_errors;
  }
}

void Runtime::resync() {
  // Retain a possible next header after a truncated frame.
  uint8_t offset = 1;
  while (offset < used_ && rx_[offset] != 0xfc)
    ++offset;
  used_ -= offset;
  std::memmove(rx_, rx_ + offset, used_);
}

uint8_t *Runtime::receive(uint8_t byte, uint32_t now) {
  expire_partial(now);
  if (!used_ && byte != 0xfc)
    return nullptr;
  last_byte_at_ = now;
  if (used_ >= FRAME)
    resync();
  rx_[used_++] = byte;
  while (used_ >= HEADER) {
    // All status decoders use fixed offsets into a full 16-byte payload.
    // Handshakes and SET responses only require the status byte.
    const bool type_ok = rx_[1] == 0x7a || rx_[1] == 0x61 || (rx_[1] == 0x62 && rx_[4] == PAYLOAD);
    if (!type_ok || rx_[2] != 2 || rx_[3] != 0x7a || !rx_[4] || rx_[4] > PAYLOAD) {
      ++stats_.framing_errors;
      resync();
      continue;
    }
    const size_t length = HEADER + rx_[4] + 1;
    if (used_ < length)
      return nullptr;
    if (checksum(rx_) != rx_[length - 1]) {
      ++stats_.checksum_errors;
      resync();
      continue;
    }
    used_ = 0;
    return accept(now) ? rx_ : nullptr;
  }
  return nullptr;
}

}  // namespace ecodan_
}  // namespace esphome
