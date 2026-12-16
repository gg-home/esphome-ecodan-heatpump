#include "ecodan.h"

#include <algorithm>
#include <cstring>
#if defined(ECODAN_COMPRESSOR_STATISTICS) && defined(USE_ESP32)
#include <memory>
#include <new>
#include <nvs.h>
#include <sys/time.h>
#endif

constexpr uint8_t ecodan::commands::command_power_state::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_force_dhw::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_holiday_mode::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_mode_select_zone1::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_mode_select_zone2::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_hot_water_mode::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_hot_water_setpoint::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_heating_zone1_room_temp_setpoint::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_heating_zone1_flow_temp_setpoint::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_cooling_zone1_room_temp_setpoint::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_cooling_zone1_flow_temp_setpoint::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_heating_zone2_room_temp_setpoint::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_heating_zone2_flow_temp_setpoint::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_cooling_zone2_room_temp_setpoint::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_cooling_zone2_flow_temp_setpoint::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_zone1_room_temp::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_zone2_room_temp::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_server_control_mode::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_prohibit_dhw::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_prohibit_heating_zone1::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_prohibit_cooling_zone1::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_prohibit_heating_zone2::packetMask[PACKET_BUFFER_SIZE];
constexpr uint8_t ecodan::commands::command_prohibit_cooling_zone2::packetMask[PACKET_BUFFER_SIZE];

namespace esphome {
namespace ecodan_ {

static const char *TAG = "ecodan";

void EcodanSwitch::dump_config() {
  LOG_SWITCH("", "Ecodan Switch", this);
  ESP_LOGCONFIG(TAG, "  Switch has key %s", this->key_.c_str());
}

namespace {

inline void publish_measurement(sensor::Sensor *entity, float value, bool every, uint32_t now,
                                MeasurementPublication &publication) {
  if (publication.due(now, every || entity->get_force_update(), entity->has_state(), entity->state, value))
    entity->publish_state(value);
}

inline void publish_value(text_sensor::TextSensor *entity, const std::string &value, bool every) {
  if (every || !entity->has_state() || entity->state != value)
    entity->publish_state(value);
}

inline void publish_value(EcodanNumber *entity, float value, bool every) {
  if (every || !entity->has_state() || !same_value(entity->state, value))
    entity->publish_state(value);
}

inline void publish_value(EcodanSelect *entity, const std::string &value, bool every) {
  if (!every && entity->has_state() && entity->current_option() == value)
    return;
  // Unconfigured zones can report a mode outside the advertised options.
  if (auto index = entity->index_of(value))
    entity->publish_state(*index);
}

inline void publish_value(EcodanSwitch *entity, bool raw, bool) {
  if (!entity->has_state() || entity->state != (raw != entity->is_inverted()))
    entity->publish_state(raw);
}

// Keep the existing wire masks and associate each write with its status field.
template<class Mask, class Field>
Command make_setting(uint8_t value) {
  Command cmd;
  std::memcpy(cmd.bytes, Mask::packetMask, PACKET_BUFFER_SIZE);
  cmd.bytes[Mask::varIndex] = value;
  cmd.verify(Field::address, Field::varIndex, Mask::varIndex);
  return cmd;
}

template<class Mask, class Field>
Command make_temperature(float value) {
  const auto raw = static_cast<uint16_t>(std::lround(value * 100));
  auto cmd = make_setting<Mask, Field>(raw >> 8);
  cmd.bytes[Mask::varIndex + 1] = raw & 0xff;
  cmd.width = 2;
  return cmd;
}

Command room_target(uint8_t zone, bool cooling, float value) {
  if (zone == 1) {
    return cooling ? make_temperature<command_cooling_zone1_room_temp_setpoint, field_zone1_room_temp_setpoint>(value)
                   : make_temperature<command_heating_zone1_room_temp_setpoint, field_zone1_room_temp_setpoint>(value);
  }
  return cooling ? make_temperature<command_cooling_zone2_room_temp_setpoint, field_zone2_room_temp_setpoint>(value)
                 : make_temperature<command_heating_zone2_room_temp_setpoint, field_zone2_room_temp_setpoint>(value);
}

}  // namespace

void EcodanSwitch::write_state(bool state) {
#define ECODAN_WRITE_SWITCH(sw) \
  if (key_ == #sw) { \
    auto cmd = make_setting<command_##sw, field_##sw>(state); \
    if (key_ == "force_dhw") \
      cmd.address = 0; \
    heatpump_->submit(&cmd); \
    return; \
  }
  // The legacy force_dhw sensor reports a running phase, not a boost acknowledgement.
  ECODAN_SWITCH_LIST(ECODAN_WRITE_SWITCH, )
}

void EcodanSelect::dump_config() {
  LOG_SELECT("", "Ecodan Select", this);
  ESP_LOGCONFIG(TAG, "  Select has key %s", this->key_.c_str());
}

void EcodanSelect::control(const std::string &value) {
#define ECODAN_WRITE_SELECT(sl, every) \
  if (key_ == #sl) { \
    auto cmd = make_setting<command_##sl, field_##sl>(parseModeStringToInt(command_##sl::varType, value)); \
    heatpump_->submit(&cmd); \
    return; \
  }
  ECODAN_SELECT_LIST(ECODAN_WRITE_SELECT, )
}

void EcodanNumber::dump_config() {
  LOG_NUMBER("", "Ecodan Number", this);
  ESP_LOGCONFIG(TAG, "  Number has key %s", this->key_.c_str());
}

void EcodanNumber::control(float value) {
  if (!std::isfinite(value))
    return;
#define ECODAN_WRITE_NUMBER(nb) \
  if (key_ == #nb) { \
    auto cmd = make_temperature<command_##nb, field_##nb>(value); \
    heatpump_->submit(&cmd); \
    return; \
  }
  ECODAN_NUMBER_GENERIC_LIST(ECODAN_WRITE_NUMBER, )

#define ECODAN_WRITE_HEATCOOL_NUMBER(nb) \
  if (key_ == #nb) { \
    const bool cooling = heatpump_->requested_cooling(key_.find("zone1") == 0 ? 1 : 2); \
    auto cmd = cooling ? make_temperature<command_cooling_##nb, field_##nb>(value) \
                       : make_temperature<command_heating_##nb, field_##nb>(value); \
    heatpump_->submit(&cmd); \
    return; \
  }
  ECODAN_NUMBER_HEATCOOL_LIST(ECODAN_WRITE_HEATCOOL_NUMBER, )
}

void EcodanClimate::dump_config() {
  LOG_CLIMATE("", "Ecodan Climate", this);
  ESP_LOGCONFIG(TAG, "  Climate controls Zone %d", this->zone_);
}

void EcodanClimate::setup() {
  this->target_temperature = NAN;
  this->action = climate::CLIMATE_ACTION_IDLE;
}

climate::ClimateTraits EcodanClimate::traits() {
  auto traits = climate::ClimateTraits();
  traits.add_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE);
  traits.clear_feature_flags(climate::CLIMATE_REQUIRES_TWO_POINT_TARGET_TEMPERATURE);
  traits.set_visual_min_temperature(10.0f);
  traits.set_visual_max_temperature(30.0f);
  traits.set_visual_target_temperature_step(0.5f);
  traits.set_visual_current_temperature_step(0.1f);
  
  traits.set_supported_modes({
    climate::CLIMATE_MODE_COOL,
    climate::CLIMATE_MODE_HEAT
  });
  
  traits.add_feature_flags(climate::CLIMATE_SUPPORTS_ACTION);
  
  return traits;
}

void EcodanClimate::control(const climate::ClimateCall &call) {
  if (!heatpump_ || (zone_ != 1 && zone_ != 2))
    return;

  Command batch[2];
  size_t count = 0;
  bool cooling = mode == climate::CLIMATE_MODE_COOL;
  const bool mode_pending = heatpump_->runtime().has_pending_mode(zone_, cooling);
  if (call.get_mode().has_value()) {
    const auto requested = *call.get_mode();
    if (requested != climate::CLIMATE_MODE_COOL && requested != climate::CLIMATE_MODE_HEAT)
      return;
    const bool want_cooling = requested == climate::CLIMATE_MODE_COOL;
    if (mode_pending ? want_cooling != cooling : mode != requested) {
      cooling = want_cooling;
      const uint8_t mode_code = cooling ? 4 : 0;  // Cooling flow / heating room
      batch[count++] = zone_ == 1 ? make_setting<command_mode_select_zone1, field_mode_select_zone1>(mode_code)
                                 : make_setting<command_mode_select_zone2, field_mode_select_zone2>(mode_code);
    }
  }
  if (call.get_target_temperature().has_value()) {
    const float step = get_traits().get_visual_target_temperature_step();
    const float target = std::round(*call.get_target_temperature() / step) * step;
    if (std::isfinite(target) && (!std::isfinite(target_temperature) ||
        std::abs(target_temperature - target) > 0.01f || heatpump_->runtime().pending_target(zone_)))
      batch[count++] = room_target(zone_, cooling, target);
  }
  if (count == 2)
    batch[1].requires_previous = true;
  if (count)
    heatpump_->submit(batch, count);
}

EcodanHeatpump::EcodanHeatpump(uart::UARTComponent *parent) : uart::UARTDevice(parent) {}

bool EcodanHeatpump::requested_cooling(uint8_t zone) const {
  bool cooling = zone == 1 ? isCoolingZone1_ : isCoolingZone2_;
  runtime_.has_pending_mode(zone, cooling);
  return cooling;
}

void EcodanHeatpump::setup() {
#define ECODAN_REGISTER(type, key) \
  if (type##_##key##_) runtime_.add_address(field_##key::address);
#define ECODAN_ADD_SENSOR(key, every) ECODAN_REGISTER(s, key)
#define ECODAN_ADD_TEXT_SENSOR(key, every) ECODAN_REGISTER(ts, key)
#define ECODAN_ADD_SWITCH(key) ECODAN_REGISTER(sw, key)
#define ECODAN_ADD_SELECT(key, every) ECODAN_REGISTER(sl, key)
#define ECODAN_ADD_NUMBER(key, every) ECODAN_REGISTER(nb, key)
  ECODAN_SENSOR_LIST(ECODAN_ADD_SENSOR, )
#ifdef ECODAN_THREE_WAY_VALVE
  if (three_way_valve_binary_sensor_)
    runtime_.add_address(field_three_way_valve::address);
#endif
  ECODAN_TEXT_SENSOR_LIST(ECODAN_ADD_TEXT_SENSOR, )
  ECODAN_SWITCH_LIST(ECODAN_ADD_SWITCH, )
  ECODAN_SELECT_LIST(ECODAN_ADD_SELECT, )
  ECODAN_NUMBER_LIST(ECODAN_ADD_NUMBER, )

  for (auto *zone : {climate_zone1_, climate_zone2_}) {
    if (!zone)
      continue;
    // Both zones share these status frames.
    runtime_.add_address(field_zone1_room_temp_setpoint::address);
    runtime_.add_address(field_zone1_room_temperature::address);
    runtime_.add_address(field_mode_select_zone1::address);
    if (zone->zone_activity_action_)
      runtime_.add_address(field_zone_activity_status::address);
  }
}

void EcodanHeatpump::update() {
  runtime_.request_cycle();
}

void EcodanHeatpump::submit(const Command *commands, size_t count) {
  if (!runtime_.enqueue(commands, count)) {
    ESP_LOGW(TAG, "Rejected command batch (connected=%d, queue=%u)", runtime_.connected(),
             static_cast<unsigned>(runtime_.queue_depth()));
  }
}

void EcodanHeatpump::sendSerialPacket(uint8_t *sendBuffer) {
  Command cmd;
  if (sendBuffer && sendBuffer[4] == 16)
    std::memcpy(cmd.bytes, sendBuffer, 5 + 16);  // Runtime supplies the checksum.
  submit(&cmd);
}

void EcodanHeatpump::loop() {
  const auto now = millis();
  const bool was_connected = runtime_.connected();
  const auto failures = runtime_.diagnostics().failed_commands;
  // Bound work even if the line is noisy. Two full frames exceed the input
  // expected during a normal loop iteration at 2400 baud.
  size_t remaining = std::min<size_t>(available(), 2 * PACKET_BUFFER_SIZE);
  uint8_t byte;
  while (remaining && read_byte(&byte)) {
    --remaining;
    if (auto *packet = runtime_.receive(byte, now)) {
#ifdef ESPHOME_LOG_HAS_VERY_VERBOSE
      char hex[3 * PACKET_BUFFER_SIZE];
      ESP_LOGVV(TAG, "RX %s", format_hex_pretty_to(hex, packet, packet[4] + 6));
#endif
      parsePacket(packet);
    }
  }
  if (const auto *packet = runtime_.next_frame(now))
    write_array(packet, packet[4] + 6);

  if (was_connected != runtime_.connected()) {
    if (was_connected) {
#ifdef ECODAN_COMPRESSOR_STATISTICS
      hz_ = operating_mode_ = defrost_ = -1;
      compressor_.sample(now, -1, -1, -1);
#endif
      ESP_LOGW(TAG, "FTC stopped responding, reconnecting");
    } else {
      ESP_LOGI(TAG, "FTC connected");
    }
  }
  if (failures != runtime_.diagnostics().failed_commands) {
    ESP_LOGW(TAG, "FTC command failed or could not be confirmed");
  }
  while (const auto address = runtime_.take_stale_address())
    invalidate(address);
#ifdef ECODAN_COMPRESSOR_STATISTICS
  if (now - last_statistics_ >= 30000) publish_statistics(now);
#endif
}

#ifdef ECODAN_COMPRESSOR_STATISTICS
void EcodanHeatpump::observe_compressor(uint32_t now, uint8_t address, const uint8_t *packet) {
  if (address == field_frequency::address)
    hz_ = packet ? packet[field_frequency::varIndex] : -1;
  else if (address == field_operating_mode::address)
    operating_mode_ = packet ? packet[field_operating_mode::varIndex] : -1;
  else if (address == field_defrost::address)
    defrost_ = packet ? packet[field_defrost::varIndex] : -1;
  else
    return;
  compressor_.sample(now, hz_, operating_mode_, defrost_);
}

#ifdef USE_ESP32
namespace {
using HistorySnapshot = ::ecodan::CompressorStatistics::Snapshot;
constexpr char HISTORY_KEY[] = "cycles_v2";
uint64_t clock_ms() {
  timeval tv{};
  if (gettimeofday(&tv, nullptr) != 0 || tv.tv_sec < 1577836800) return 0;
  return static_cast<uint64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
}
}  // namespace

void EcodanHeatpump::restore_statistics(uint32_t now) {
  const auto epoch = clock_ms();
  if (!restore_pending_ || !epoch) return;
  restore_pending_ = false;
  nvs_handle_t handle;
  auto err = nvs_open("ecodan", NVS_READONLY, &handle);
  if (err == ESP_ERR_NVS_NOT_FOUND) return;
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Cannot open compressor history (%d)", err);
    return;
  }
  std::unique_ptr<HistorySnapshot> data(new (std::nothrow) HistorySnapshot{});
  size_t length = sizeof(HistorySnapshot);
  err = data ? nvs_get_blob(handle, HISTORY_KEY, data.get(), &length) : ESP_ERR_NO_MEM;
  nvs_close(handle);
  if (err == ESP_ERR_NVS_NOT_FOUND) return;
  if (err != ESP_OK || length != sizeof(HistorySnapshot)) {
    ESP_LOGW(TAG, "Cannot read compressor history (%d)", err);
    return;
  }
  if (compressor_.restore(*data, now, epoch)) {
    ESP_LOGI(TAG, "Restored compressor history");
  } else {
    ESP_LOGW(TAG, "Skipped expired or incompatible compressor history");
  }
}

void EcodanHeatpump::on_safe_shutdown() {
  const uint32_t now = millis();
  restore_statistics(now);
  const auto epoch = clock_ms();
  if (!epoch) {
    ESP_LOGW(TAG, "Skipping compressor history save without synchronized time");
    return;
  }
  std::unique_ptr<HistorySnapshot> data(new (std::nothrow) HistorySnapshot{});
  if (!data) {
    ESP_LOGW(TAG, "No memory to save compressor history");
    return;
  }
  compressor_.capture(*data, now, epoch);
  nvs_handle_t handle;
  auto err = nvs_open("ecodan", NVS_READWRITE, &handle);
  if (err == ESP_OK) {
    err = nvs_set_blob(handle, HISTORY_KEY, data.get(), sizeof(HistorySnapshot));
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
  }
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Cannot save compressor history (%d)", err);
  }
}
#endif

void EcodanHeatpump::publish_statistics(uint32_t now) {
#ifdef USE_ESP32
  if (restore_pending_) restore_statistics(now);
#endif
  last_statistics_ = now;
  constexpr unsigned hours[] = {1, 6, 24};
  unsigned index = 0;
  auto publish = [&](float value) {
    auto *entity = statistics_[index++];
    if (entity && (!entity->has_state() ||
                   (entity->state != value && !(std::isnan(entity->state) && std::isnan(value)))))
      entity->publish_state(value);
  };
  for (auto h : hours) {
    const auto summary = compressor_.summarize(now, h * ::ecodan::CompressorStatistics::HOUR, short_limit_);
    for (unsigned metric = 0; metric < 7; ++metric) publish(summary.value(metric));
  }
  publish(compressor_.current_minutes(now));
  publish(compressor_.last_minutes());
}
#endif

void EcodanHeatpump::invalidate(uint8_t address) {
#ifdef ECODAN_COMPRESSOR_STATISTICS
  observe_compressor(millis(), address, nullptr);
#endif
  ESP_LOGW(TAG, "Stale FTC status 0x%02x", address);
#define ECODAN_INVALIDATE_SENSOR(key, every) \
  if (s_##key##_ && field_##key::address == address) s_##key##_->publish_state(NAN);
#define ECODAN_INVALIDATE_TEXT(key, every) \
  if (ts_##key##_ && field_##key::address == address) ts_##key##_->publish_state("unknown");
  ECODAN_SENSOR_LIST(ECODAN_INVALIDATE_SENSOR, )
  ECODAN_TEXT_SENSOR_LIST(ECODAN_INVALIDATE_TEXT, )
#ifdef ECODAN_THREE_WAY_VALVE
  if (three_way_valve_binary_sensor_ && address == field_three_way_valve::address)
    three_way_valve_binary_sensor_->invalidate_state();
#endif
}

void EcodanHeatpump::parsePacket(uint8_t *packet) {
  [[maybe_unused]] const uint32_t now = millis();
#ifdef ECODAN_COMPRESSOR_STATISTICS
  observe_compressor(now, packet[5], packet);
#endif
#define ECODAN_PUBLISH_SENSOR(key, every) \
  if (s_##key##_ && field_##key::address == packet[5]) { \
    const float value = parsePacketNumberItem(packet, field_##key::varType, field_##key::varIndex); \
    publish_measurement(s_##key##_, value, every, now, publication_##key##_); \
  }
  ECODAN_SENSOR_LIST(ECODAN_PUBLISH_SENSOR, )
#ifdef ECODAN_THREE_WAY_VALVE
  // ESPHome applies binary filters before suppressing duplicate states.
  if (three_way_valve_binary_sensor_ && packet[5] == field_three_way_valve::address)
    three_way_valve_binary_sensor_->publish_state(packet[field_three_way_valve::varIndex] != 0);
#endif
#define ECODAN_PUBLISH_ENTITY(key, type, parser, every) \
  if (type##_##key##_ && field_##key::address == packet[5]) \
    publish_value(type##_##key##_, parser(packet, field_##key::varType, field_##key::varIndex), every);
#define ECODAN_PUBLISH_TEXT_SENSOR(key, every) ECODAN_PUBLISH_ENTITY(key, ts, parsePacketTextItem, every)
  ECODAN_TEXT_SENSOR_LIST(ECODAN_PUBLISH_TEXT_SENSOR, )
#define ECODAN_PUBLISH_SWITCH(key) ECODAN_PUBLISH_ENTITY(key, sw, parsePacketBoolItem, false)
  ECODAN_SWITCH_LIST(ECODAN_PUBLISH_SWITCH, )
#define ECODAN_PUBLISH_SELECT(key, every) ECODAN_PUBLISH_ENTITY(key, sl, parsePacketTextItem, every)
  ECODAN_SELECT_LIST(ECODAN_PUBLISH_SELECT, )
#define ECODAN_PUBLISH_NUMBER(key, every) ECODAN_PUBLISH_ENTITY(key, nb, parsePacketNumberItem, every)
  ECODAN_NUMBER_LIST(ECODAN_PUBLISH_NUMBER, )

  // Several fields can share a frame. Publish each thermostat at most once
  // per frame, and keep processing Zone 2 even when Zone 1 has no known mode.
  auto update_zone = [packet](EcodanClimate *zone, bool first, bool &cooling) {
    const auto address = packet[5];
    if (address == field_mode_select_zone1::address) {
      const auto mode = packet[first ? field_mode_select_zone1::varIndex : field_mode_select_zone2::varIndex];
      if (mode <= 4)
        cooling = mode == 3 || mode == 4;
    }
    if (!zone)
      return;

    bool changed = false;
    auto assign = [&changed](auto &current, auto value) {
      if (current != value) {
        current = value;
        changed = true;
      }
    };
    if (address == field_zone_activity_status::address && zone->zone_activity_action_) {
      const uint8_t activity = packet[field_zone_activity_status::varIndex];
      const bool active = activity == 1 || activity == (first ? 2 : 3);
      assign(zone->action, !active ? climate::CLIMATE_ACTION_IDLE
                                  : (cooling ? climate::CLIMATE_ACTION_COOLING : climate::CLIMATE_ACTION_HEATING));
    }
    if (address == field_mode_select_zone1::address) {
      const auto mode = packet[first ? field_mode_select_zone1::varIndex : field_mode_select_zone2::varIndex];
      if (mode <= 4)
        assign(zone->mode, cooling ? climate::CLIMATE_MODE_COOL : climate::CLIMATE_MODE_HEAT);
      if (zone->zone_activity_action_ && zone->action != climate::CLIMATE_ACTION_IDLE) {
        assign(zone->action, cooling ? climate::CLIMATE_ACTION_COOLING : climate::CLIMATE_ACTION_HEATING);
      } else if (!zone->zone_activity_action_) {
        const auto operation = packet[field_operating_mode::varIndex];
        assign(zone->action, operation == 2 ? climate::CLIMATE_ACTION_HEATING :
                             operation == 3 ? climate::CLIMATE_ACTION_COOLING : climate::CLIMATE_ACTION_IDLE);
      }
    }
    if (address == field_zone1_room_temperature::address) {
      const auto index = first ? field_zone1_room_temperature::varIndex : field_zone2_room_temperature::varIndex;
      assign(zone->current_temperature, parsePacketNumberItem(packet, field_zone1_room_temperature::varType, index));
    }
    if (address == field_zone1_room_temp_setpoint::address) {
      const auto index = first ? field_zone1_room_temp_setpoint::varIndex : field_zone2_room_temp_setpoint::varIndex;
      assign(zone->target_temperature, parsePacketNumberItem(packet, field_zone1_room_temp_setpoint::varType, index));
    }
    if (changed)
      zone->publish_state();
  };
  update_zone(climate_zone1_, true, isCoolingZone1_);
  update_zone(climate_zone2_, false, isCoolingZone2_);
}

void EcodanHeatpump::setRemoteTemperature(float value, uint8_t zone) {
  if (zone != 1 && zone != 2) {
    ESP_LOGW(TAG, "Invalid zone %d, must be 1 or 2", zone);
    return;
  }
  
  uint8_t sendBuffer[PACKET_BUFFER_SIZE];
  
  // Select the appropriate command based on zone
  if (zone == 1) {
    memcpy(sendBuffer, command_zone1_room_temp::packetMask, PACKET_BUFFER_SIZE);
  } else {
    memcpy(sendBuffer, command_zone2_room_temp::packetMask, PACKET_BUFFER_SIZE);
  }
  
  if (value > 0) {
    ESP_LOGV(TAG, "Setting Zone %d remote temperature to %.1f°C", zone, value);
    
    if (zone == 1) {
      encodeRemoteTemperature(sendBuffer, value);
    } else {
      encodeRemoteTemperatureZone2(sendBuffer, value);
    }
  } else {
    ESP_LOGV(TAG, "Switching Zone %d back to builtin temperature sensor", zone);
    
    // Special encoding to disable remote temperature control
    if (zone == 1) {
      sendBuffer[command_zone1_room_temp::varIndex - 1] = 0x00;
      sendBuffer[command_zone1_room_temp::varIndex + 1] = 0x80;
    } else {
      // Zone 2 disable encoding (may need to be adjusted based on protocol testing)
      sendBuffer[command_zone2_room_temp::varIndex - 1] = 0x00;
      sendBuffer[command_zone2_room_temp::varIndex + 1] = 0x80;
    }
  }
  
  this->sendSerialPacket(sendBuffer);
}

void EcodanHeatpump::set_climate_zone(EcodanClimate*& zone_member, EcodanClimate* ecodanClimate) {
  zone_member = ecodanClimate;
  if (ecodanClimate != nullptr) {
    ecodanClimate->set_heatpump(this);
  }
}

void EcodanHeatpump::set_climate_zone1(EcodanClimate* ecodanClimate) {
  set_climate_zone(climate_zone1_, ecodanClimate);
}

void EcodanHeatpump::set_climate_zone2(EcodanClimate* ecodanClimate) {
  set_climate_zone(climate_zone2_, ecodanClimate);
}

float EcodanHeatpump::get_zone_room_temp_setpoint(EcodanClimate* climate_zone) {
  // Use climate entity target temperature if available and valid
  if (climate_zone != nullptr && !std::isnan(climate_zone->target_temperature)) {
    return climate_zone->target_temperature;
  }
  // Default fallback temperature if no climate or number entity
  return 20.0f; // Reasonable default room temperature
}

float EcodanHeatpump::get_zone1_room_temp_setpoint() {
  return get_zone_room_temp_setpoint(climate_zone1_);
}

float EcodanHeatpump::get_zone2_room_temp_setpoint() {
  return get_zone_room_temp_setpoint(climate_zone2_);
}

void EcodanHeatpump::dump_config() {
  ESP_LOGCONFIG(TAG, "ecodan:");

#define ECODAN_LOG_SENSOR(s, every) LOG_SENSOR("  ", #s, this->s_##s##_);
  ECODAN_SENSOR_LIST(ECODAN_LOG_SENSOR, )
#ifdef ECODAN_THREE_WAY_VALVE
  LOG_BINARY_SENSOR("  ", "three_way_valve", three_way_valve_binary_sensor_);
#endif

#define ECODAN_LOG_TEXT_SENSOR(ts, every) LOG_TEXT_SENSOR("  ", #ts, this->ts_##ts##_);
  ECODAN_TEXT_SENSOR_LIST(ECODAN_LOG_TEXT_SENSOR, )

#define ECODAN_LOG_SWITCH(sw) this->sw_##sw##_->dump_config();
  ECODAN_SWITCH_LIST(ECODAN_LOG_SWITCH, )

#define ECODAN_LOG_SELECT(sl, every) this->sl_##sl##_->dump_config();
  ECODAN_SELECT_LIST(ECODAN_LOG_SELECT, )

#define ECODAN_LOG_NUMBER(nb, every) this->nb_##nb##_->dump_config();
  ECODAN_NUMBER_LIST(ECODAN_LOG_NUMBER, )
}

void EcodanHeatpump::encodeRemoteTemperature(uint8_t *buffer, float temperature) {
  // Round temperature to nearest 0.5°C increment
  temperature = round(temperature * 2.0f) / 2.0f;
  
  // Ecodan remote temperature encoding (discovered through protocol analysis)
  // This encoding allows setting room temperature from external sensor
  uint8_t temp1 = static_cast<uint8_t>(3 + ((temperature - 10.0f) * 2.0f));
  uint8_t temp2 = static_cast<uint8_t>((temperature * 2.0f) + 128.0f);
  
  buffer[command_zone1_room_temp::varIndex] = temp1;
  buffer[command_zone1_room_temp::varIndex + 1] = temp2;
}

void EcodanHeatpump::encodeRemoteTemperatureZone2(uint8_t *buffer, float temperature) {
  // Round temperature to nearest 0.5°C increment
  temperature = round(temperature * 2.0f) / 2.0f;
  
  // Zone 2 remote temperature encoding (based on Zone 1 analysis)
  // This encoding allows setting Zone 2 room temperature from external sensor
  uint8_t temp1 = static_cast<uint8_t>(3 + ((temperature - 10.0f) * 2.0f));
  uint8_t temp2 = static_cast<uint8_t>((temperature * 2.0f) + 128.0f);
  
  buffer[command_zone2_room_temp::varIndex] = temp1;
  buffer[command_zone2_room_temp::varIndex + 1] = temp2;
}

} // namespace ecodan_
} // namespace esphome
