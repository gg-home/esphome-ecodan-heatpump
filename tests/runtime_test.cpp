#include "runtime.h"
#include "parser.h"
#include "publication.h"

#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <map>
#include <vector>

using esphome::ecodan_::Command;
using esphome::ecodan_::Runtime;
using namespace ecodan::commands;
using Bytes = std::vector<uint8_t>;

uint8_t checksum(const Bytes &bytes) {
  uint8_t sum = 0xfc;
  for (auto byte : bytes)
    sum -= byte;
  return sum;
}

Bytes response(uint8_t kind, uint8_t address, uint8_t length = 16) {
  Bytes packet = {0xfc, kind, 2, 0x7a, length, address};
  packet.resize(5 + length);
  packet.push_back(checksum(packet));
  return packet;
}

struct Link {
  Runtime rt;
  uint32_t now = 2000;

  bool feed(const Bytes &packet) {
    bool published = false;
    for (auto byte : packet)
      if (rt.receive(byte, now))
        published = true;
    return published;
  }

  Bytes send(uint8_t kind, uint8_t address) {
    const auto *raw = rt.next_frame(now);
    assert(raw != nullptr && raw[1] == kind && raw[5] == address);
    Bytes packet(raw, raw + raw[4] + 6);
    assert(checksum(packet) == 0);
    assert(rt.next_frame(now) == nullptr);
    return packet;
  }

  void connect() {
    send(0x5a, 0xca);
    now += 90;
    assert(!feed(response(0x7a, 0, 1)));
    assert(rt.connected());
    now += 100;
  }

  void reply(uint8_t address, uint8_t offset = 6, uint16_t value = 0) {
    auto packet = response(0x62, address);
    packet[offset] = value >> 8;
    packet[offset + 1] = value & 0xff;
    packet.back() = 0;
    packet.back() = checksum(packet);
    now += 240;
    assert(feed(packet));
    now += 100;
  }

  void ack() {
    now += 240;
    assert(!feed(response(0x61, 0)));
    now += 100;
  }

  void timeout(uint32_t duration = 401) {
    now += duration - 1;
    assert(!rt.next_frame(now));
    assert(!rt.next_frame(++now));
    now += 100;
  }
};

Command room(uint16_t value, bool zone2 = false) {
  Command cmd;
  auto *mask = zone2 ? command_heating_zone2_room_temp_setpoint::packetMask :
                       command_heating_zone1_room_temp_setpoint::packetMask;
  std::memcpy(cmd.bytes, mask, sizeof(cmd.bytes));
  cmd.verify(9, zone2 ? 8 : 6, zone2 ? 17 : 15, 2);
  cmd.bytes[cmd.value] = value >> 8;
  cmd.bytes[cmd.value + 1] = value & 0xff;
  return cmd;
}

void framing() {
  Link link;
  link.rt.add_address(2);
  link.connect();
  link.send(0x42, 2);
  assert(!link.feed({0xfc, 0x62, 2, 0x7a, 0xff}));
  assert(!link.feed(response(0x62, 2, 2)));
  assert(!link.feed({0xfc, 0x62, 3, 0x7a, 16}));
  assert(!link.feed({0xfc, 0x62, 2}));
  link.now += 151;
  auto bad = response(0x62, 2);
  bad.back() ^= 1;
  assert(!link.feed(bad));
  assert(link.rt.diagnostics().checksum_errors == 1);
  assert(link.rt.diagnostics().framing_errors == 4);
  assert(!link.feed(response(0x62, 4)));
  assert(!link.feed(response(0x61, 0)));
  assert(!link.feed({0xfc, 0x62, 2, 0x7a, 16, 2}));
  assert(link.feed(response(0x62, 2)));
  assert(!link.feed(response(0x62, 2)));
  assert(link.rt.critical_data_fresh());
}

void queued_writes() {
  Link l;
  l.rt.add_address(2);
  l.connect();
  l.send(0x42, 2);
  auto a = room(2100), b = room(2350), c = room(2200, true);
  assert(l.rt.enqueue(&a) && l.rt.enqueue(&b));
  assert(l.rt.queue_depth() == 1);
  l.reply(2);
  const auto set = l.send(0x41, 0x32);
  assert(set[15] == 9 && set[16] == 46);
  assert(l.rt.enqueue(&b) && l.rt.enqueue(&c));
  assert(l.rt.queue_depth() == 2);
  l.ack();
  assert(l.rt.diagnostics().verified_commands == 0);
  assert(!l.feed(response(0x61, 0)));  // Late duplicate ACK
  l.send(0x42, 9);
  l.reply(9, 6, 2350);
  auto z2 = l.send(0x41, 0x32);
  assert(z2[15] == 9 && z2[16] == 46 && z2[17] == 8 && z2[18] == 152);
  l.ack();
  l.send(0x42, 9);
  l.reply(9, 8, 2200);
  assert(l.rt.diagnostics().verified_commands == 2 && !l.rt.queue_depth());

  Link standalone;
  standalone.connect();
  assert(standalone.rt.enqueue(&c));
  standalone.send(0x42, 9);  // No invented Zone 1 value on Zone 2 only installs
  standalone.reply(9, 6, 2100);
  z2 = standalone.send(0x41, 0x32);
  assert(z2[15] == 8 && z2[16] == 52);
  // A stale cache needs a new Zone 1 read, even after an earlier success.
  l.now += 30000;
  assert(l.rt.enqueue(&c));
  l.send(0x42, 9);
  l.timeout();
  assert(l.rt.queue_depth() == 0 && l.rt.diagnostics().failed_commands == 1);
}

void bounded_queue() {
  Link l;
  l.connect();
  Command raw;
  std::memcpy(raw.bytes, command_zone1_room_temp::packetMask, sizeof(raw.bytes));
  for (size_t i = 0; i < Runtime::CAPACITY - 1; ++i) {
    raw.bytes[7] = i;
    assert(l.rt.enqueue(&raw));
  }
  Command pair[] = {room(2200), room(2250, true)};
  pair[1].requires_previous = true;
  assert(!l.rt.enqueue(pair, 2));  // Only one slot remains.
  assert(l.rt.queue_depth() == Runtime::CAPACITY - 1);
  raw.bytes[7] = Runtime::CAPACITY - 1;
  assert(l.rt.enqueue(&raw) && !l.rt.enqueue(&raw));
  for (size_t i = 0; i < 2 * Runtime::CAPACITY; ++i) {
    assert(l.send(0x41, 7)[7] == i);
    l.ack();
    if (i < Runtime::CAPACITY) {
      raw.bytes[7] = i + Runtime::CAPACITY;
      assert(l.rt.enqueue(&raw));
    }
  }
  assert(!l.rt.queue_depth() && l.rt.diagnostics().failed_commands == 3);
  assert(!l.rt.diagnostics().verified_commands);  // ACK-only commands
  assert(l.rt.enqueue(&raw));
  l.send(0x41, 7);
  l.timeout(1101);
  assert(!l.rt.queue_depth() && l.rt.diagnostics().failed_commands == 4);

  auto first = room(2050), second = room(2150), last = room(2200);
  assert(l.rt.enqueue(&first));
  l.send(0x41, 0x32);
  assert(l.rt.enqueue(&second) && l.rt.enqueue(&last));
  assert(l.rt.queue_depth() == 2);  // Only the unsent target is replaced.
  l.ack();
  l.send(0x42, 9);
  l.reply(9, 6, 2050);
  const auto set = l.send(0x41, 0x32);
  assert(set[15] == 8 && set[16] == 152);
  assert(!l.feed(response(0x61, 1)));
  assert(!l.rt.queue_depth() && l.rt.diagnostics().failed_commands == 5);
}

void retries() {
  Link l;
  l.connect();
  auto cmd = room(2100);
  assert(l.rt.enqueue(&cmd));
  l.send(0x41, 0x32);
  l.timeout(1101);  // Lost ACK, setting actually applied
  l.send(0x42, 9);
  l.reply(9, 6, 2100);
  assert(!l.rt.queue_depth() && l.rt.diagnostics().verified_commands == 1);

  assert(l.rt.enqueue(&cmd));
  for (int i = 0; i < 3; ++i) {
    l.send(0x41, 0x32);
    l.timeout(1101);
    l.send(0x42, 9);
    l.reply(9, 6, 2000);
  }
  for (int i = 0; i < 2; ++i) {
    l.send(0x42, 9);
    l.reply(9, 6, 2000);
  }
  assert(l.rt.diagnostics().failed_commands == 1 && !l.rt.queue_depth());

  Command batch[] = {room(2200), room(2400, true)};
  batch[1].requires_previous = true;
  assert(l.rt.enqueue(batch, 2));
  l.send(0x41, 0x32);
  l.ack();
  for (int i = 0; i < 3; ++i) {
    l.send(0x42, 9);
    l.reply(9, 6, 2000);
  }
  assert(l.rt.diagnostics().failed_commands == 3 && !l.rt.queue_depth());
}

void outage() {
  Link l;
  l.rt.add_address(2);
  l.rt.add_address(4);
  l.connect();
  l.send(0x42, 2);
  l.reply(2);
  l.send(0x42, 4);
  l.reply(4);
  assert(l.rt.critical_data_fresh());
  for (int i = 0; i < 2; ++i) {
    l.rt.request_cycle();
    l.send(0x42, 2);
    l.timeout();
    l.send(0x42, 4);
    l.reply(4);
  }
  assert(l.rt.connected() && !l.rt.critical_data_fresh());
  assert(l.rt.take_stale_address() == 2 && !l.rt.take_stale_address());
  l.rt.request_cycle();
  l.send(0x42, 2);
  l.reply(2);
  assert(l.rt.critical_data_fresh());
  l.send(0x42, 4);
  l.timeout();
  l.rt.request_cycle();
  l.send(0x42, 2);
  l.timeout();
  l.send(0x42, 4);
  auto cmd = room(2400);
  assert(l.rt.enqueue(&cmd));
  l.timeout();
  assert(!l.rt.connected() && !l.rt.queue_depth() && !l.rt.enqueue(&cmd));
  assert(l.rt.take_stale_address() == 2);
  l.now += 1900;
  l.send(0x5a, 0xca);
  l.timeout(2000);
  l.now += 3899;
  assert(!l.rt.next_frame(l.now));
  ++l.now;
  l.connect();
  assert(l.rt.diagnostics().reconnects == 1);
  l.send(0x42, 2);
  l.reply(2);
  assert(l.rt.critical_data_fresh());
}

void polling(bool priority) {
  Link l;
  if (priority)
    l.rt.configure_polling(5000, 300000);
  for (uint8_t address : {3, 4, 7, 11, 12, 9, 19, 20, 161, 162, 1, 2, 38, 40, 5, 17, 12, 2})
    l.rt.add_address(address);
  l.now = UINT32_MAX - 1000;
  l.connect();
  std::map<int, int> reads;
  const auto start = l.now - 100;  // Time of the CONNECT reply.
  uint8_t pending = 0;
  unsigned reply_at = 0;
  for (unsigned ms = 100; ms < 600000; ms += 10) {
    l.now = start + ms;
    if (pending && ms == reply_at) {
      assert(l.feed(response(0x62, pending)));
      pending = 0;
    }
    if (ms % 30000 == 0)
      l.rt.request_cycle();
    if (auto *frame = l.rt.next_frame(l.now)) {
      assert(frame[1] == 0x42);
      ++reads[frame[5]];
      assert(!pending);
      pending = frame[5];
      reply_at = ms + 240;
    }
  }
  assert(reads.size() == 16);
  for (const auto &entry : reads) {
    int expected = 20;
    if (priority) {
      switch (entry.first) {
        case 2: case 5: case 12: case 38: expected = 120; break;
        case 19: case 161: case 162: expected = 2; break;
        case 17: expected = 1; break;
      }
    }
    assert(entry.second == expected);
  }
  assert(l.rt.diagnostics().timeouts == 0);
}

void telemetry_values() {
  using namespace ecodan::fields;
  using ecodan::parser::parsePacketNumberItem;
  auto packet = response(0x62, 0x15);
  for (auto [pwm, level] : std::map<int, int>{{100, 0}, {52, 1}, {41, 2}, {31, 3}, {20, 4}, {0, 5}}) {
    packet[7] = pwm;
    assert(parsePacketNumberItem(packet.data(), field_pump_speed::varType, field_pump_speed::varIndex) == level);
  }
  packet[7] = 87;
  assert(std::isnan(parsePacketNumberItem(packet.data(), field_pump_speed::varType, field_pump_speed::varIndex)));

  packet = response(0x62, 0x0f);
  packet[6] = 0x0c;
  packet[7] = 0x4e;
  for (int ad : {0, 2, 3, 237, 238, 255}) {
    packet[8] = ad;
    float tank = parsePacketNumberItem(packet.data(), field_mixing_tank_temperature::varType,
                                       field_mixing_tank_temperature::varIndex);
    assert(ad <= 2 || ad >= 238 ? std::isnan(tank) : tank == 31.5f);
  }

  packet = response(0x62, 0xa3);
  auto fan = [&]() { return parsePacketNumberItem(packet.data(), field_fan_speed::varType, field_fan_speed::varIndex); };
  assert(fan() == 0);
  packet[9] = 0x52;
  packet[10] = 3;
  assert(fan() == 850);
  packet[9] = packet[10] = 0xff;
  assert(std::isnan(fan()));
}

Bytes fan_response(uint8_t status, uint16_t code = 19) {
  auto packet = response(0x62, 0xa3);
  packet[6] = code >> 8;
  packet[7] = code & 0xff;
  packet[8] = status;
  packet.back() = 0;
  packet.back() = checksum(packet);
  return packet;
}

void telemetry_freshness() {
  Link l;
  l.rt.add_address(2);
  l.rt.add_address(0x0f);
  l.rt.add_address(0x15);
  l.connect();
  for (int scan = 0; scan < 3; ++scan) {
    l.rt.request_cycle();
    l.send(0x42, 2);
    l.reply(2);
    for (auto address : {0x0f, 0x15}) {
      l.send(0x42, address);
      if (scan)
        l.timeout();
      else
        l.reply(address);
    }
    assert(l.rt.critical_data_fresh());
    if (scan < 2)
      assert(!l.rt.take_stale_address());
  }
  assert(l.rt.take_stale_address() == 0x0f);
  assert(l.rt.take_stale_address() == 0x15);
  assert(!l.rt.take_stale_address());
  assert(!l.rt.next_frame(l.now));  // No fan service GET unless configured.
}

void service_polling() {
  Link l;
  l.rt.add_address(0xa3);
  l.rt.add_address(0x15);
  l.rt.add_address(0x15);  // Pump and valve share a single request.
  l.now = UINT32_MAX - 2000;
  l.connect();
  l.send(0x42, 0x15);
  l.reply(0x15);
  const auto start = l.now;
  auto request = l.send(0x42, 0xa3);
  assert(request[6] == 0 && request[7] == 19);
  assert(!l.feed(fan_response(1, 0x113)));  // Wrong service despite matching low byte.
  assert(!l.feed(fan_response(0, 0)));      // Pending without code echo.
  l.now += 999;
  assert(!l.rt.next_frame(l.now));
  ++l.now;
  l.send(0x42, 0xa3);
  assert(l.feed(fan_response(1)));
  l.rt.request_cycle();
  l.now += 100;
  l.send(0x42, 0x15);
  l.reply(0x15);
  l.now = start + 120999;
  assert(!l.rt.next_frame(l.now));
  ++l.now;
  l.send(0x42, 0xa3);
  assert(!l.feed(fan_response(0)));

  // An outdoor fetch must let a target change and its readback through.
  auto cmd = room(2200);
  assert(l.rt.enqueue(&cmd));
  l.now += 100;
  l.send(0x41, 0x32);
  l.ack();
  l.send(0x42, 9);
  l.reply(9, 6, 2200);
  l.now = start + 122000;
  l.send(0x42, 0xa3);
  assert(l.feed(fan_response(2)));
  l.now += 120000;
  for (int attempt = 0; attempt < 10; ++attempt) {
    l.send(0x42, 0xa3);
    assert(!l.feed(fan_response(0)));
    l.now += 1000;
  }
  assert(!l.rt.next_frame(l.now));
  assert(l.rt.take_stale_address() == 0xa3 && l.rt.critical_data_fresh());
  l.now += 120000;
  l.send(0x42, 0xa3);
  assert(!l.feed(fan_response(7)));
  l.now += 1000;
  assert(!l.rt.next_frame(l.now));
  l.now += 120000;
  l.send(0x42, 0xa3);
  l.timeout();
  assert(l.rt.connected() && !l.rt.next_frame(l.now));
}

void measurement_publication() {
  esphome::ecodan_::MeasurementPublication publication;
  const uint32_t start = UINT32_MAX - 10000;
  assert(publication.due(start, false, false, NAN, NAN));
  assert(!publication.due(start + 1, false, true, NAN, NAN));
  assert(publication.due(start + 2, false, true, NAN, 0));
  assert(!publication.due(start + 300001, false, true, 0, 0));
  assert(publication.due(start + 300002, false, true, 0, 0));
  assert(publication.due(start + 300003, true, true, 0, 0));
  assert(publication.due(start + 300004, false, true, 0, 0.01f));
  assert(publication.due(start + 300005, false, true, 0.01f, NAN));
}

void clock_snapshots() {
  Link l;
  l.rt.add_address(1);
  l.rt.add_address(4);
  l.rt.set_clock_interval(3600000);
  l.now = UINT32_MAX - 100000;
  l.connect();
  const auto start = l.now;
  for (uint32_t scan = 0; scan <= 360; ++scan) {
    l.now = start + scan * 10000;
    l.rt.request_cycle();
    if (scan == 0 || scan == 360) {
      l.send(0x42, 1);
      l.reply(1);
    }
    l.send(0x42, 4);
    l.reply(4);
    assert(!l.rt.next_frame(l.now));
  }
  l.rt.set_clock_interval(UINT32_MAX);
  l.now += 7200000;
  l.rt.request_cycle();
  l.send(0x42, 4);
  l.reply(4);
  assert(!l.rt.next_frame(l.now));
  for (int i = 0; i < 3; ++i) {
    l.rt.request_cycle();
    l.send(0x42, 4);
    l.timeout();
  }
  assert(!l.rt.connected());
  l.now += 2000;
  l.connect();
  l.send(0x42, 1);
  l.timeout();
  l.send(0x42, 4);
  l.reply(4);
  l.rt.request_cycle();
  l.send(0x42, 1);
  l.reply(1);
}

int main() {
  measurement_publication();
  clock_snapshots();
  telemetry_values();
  telemetry_freshness();
  service_polling();
  framing();
  queued_writes();
  bounded_queue();
  retries();
  outage();
  polling(false);
  polling(true);
  std::cout << "CN105 runtime tests passed\n";
}
