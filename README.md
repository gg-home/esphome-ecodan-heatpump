# ESPHome components for Ecodan heatpumps
This is a set of components to read out and control Mitsubishi Ecodan heatpumps. I have an ERST20D-VM2D and it is also confirmed to work with EHSD20D-YM9D. It probably works for many air-water heatpumps with CN105 connector. 

It is highly inspired by https://github.com/BartGijsbers/CN105Gateway.

## Table of Contents
- [Hardware](#hardware)
- [Installing](#installing)
  - [If you are experienced with ESPHome](#if-you-are-experienced-with-esphome)
  - [If you are new to ESPHome](#if-you-are-new-to-esphome)
- [Fan, mixing tank, pump and valve readings](#fan-mixing-tank-pump-and-valve-readings)
- [Polling and diagnostics](#polling-and-diagnostics)
- [Cookbook](#cookbook)
- [Contributing](#contributing)
- [Help](#help)

___

## Hardware
Info about the hardware can be found at https://github.com/SwiCago/HeatPump. I used the following:
- https://www.aliexpress.com/item/1005003547145418.html (take the PH2.0 to Dupont, 5P variant of the connector, it fits by cutting away some plastic)
- https://www.aliexpress.com/item/32582736130.html (take the ESP-01S, it has some more memory)
- https://www.aliexpress.com/item/4001165244572.html
- if you don't already have an adapter to connect it to your PC for initial programming: https://www.aliexpress.com/item/32688280601.html

## Installing
### If you are experienced with ESPHome
1. Create a new ESP8266 device in the ESPHome web UI
2. Update your **Secrets file** with *wifi_ssid*, *wifi_password*, *heatpump_ota_password* and *heatpump_encryption_key*
3. Edit your device yaml-code and replace the template code with the contents in [heatpump.yaml](./examples/heatpump.yaml)
4. Attach your ESP8266 to the USB-adapter and connect to your PC. Open [ESPHome Web](https://web.esphome.io/?dashboard_install) and install the ESP-device
5. Connect the ESP to your Ecodan CN105-port and it will be auto-detected by Home Assistant. Add the device and all the sensors will appear with updated values.

### If you are new to ESPHome
1. Install ESPHome in HomeAssistant by following [this instruction](https://esphome.io/guides/getting_started_hassio)
2. Open **ESPHome** from **Settings / Add-ons**. Click **OPEN WEB UI**
* Click **NEW DEVICE** in the bottom right corner
* Give your device a new name, for example **Ecodan Heatpump**, and select **SKIP THIS STEP**
* Select **ESP8266** and your device will be created
* Copy the Encryption key to a scratch-pad so you can access it later. It looks something like this *pgdlhjfgkasdhfgeury3874iuygjg748gjhgfds32=*
* Click **SKIP**
2. Now your screen should have a device with the name you selected and state **OFFLINE**
* Click **Edit* to open the device specific yaml-file
* Copy the OTA: password to the scratch-pad you used for the encryption key. It looks something like this: *"a248d5bc6dae01010101670250c1aadadac1"*
3. Replace all of the template *yaml* code with the contents in [heatpump.yaml](./examples/heatpump.yaml) located in the examples folder of this repository
* Click **SAVE** in the upper right corner and close the file with the **X** on the left side, next to the filename.
4. Open the secrets file by clicking **SECRETS** in the upper right corner of the ESPHome Web UI. Add your Wi-Fi credentials along with the OTA password and the encryption key. It should look something like this;

```yaml
# Your Wi-Fi SSID and password
wifi_ssid: "MySSID"
wifi_password: "MyWiFiPassword"
heatpump_ota_password: "a248d5bc6dae01010101670250c1aadadac1"
heatpump_encryption_key: "pgdlhjfgkasdhfgeury3874iuygjg748gjhgfds32="
```
* Save and close the file.
5. Back in the ESPHome Web UI, click the **three dots** in the bottom right corner of your device and select **Install**

<img src="https://github.com/hallonstedt/esphome-ecodan-heatpump/assets/55149768/a7a16433-3b1f-4bab-9eac-08de005f97e6" width="600">

If you have an USB-to-ESP device, it should be possible to install directly from ESPHome. 
###### Note: make sure that you connect your web-browser to the local IP of the HomeAssistant server. If you connect via internet, for example connect via nginx or Apache, it will not be possible to connect to the COM-port of your computer.

* Select **Plug into this computer** and in the next step, Open [**ESPHome Web**](https://web.esphome.io/?dashboard_install)
  
   Make sure your ESP is connected via USB to the computer where you opened the browser (it does not have to be on the HomeAssistant server) and click **CONNECT**
  
   You should see a list of COM ports (If you do not, you probably need to install an updated [FTDI driver](https://ftdichip.com/drivers/))
* Select the port with the ESP connected and click **Connect**
  
   In the next step you should see an option like below, Select **Prepare for first time use**

<img src="https://github.com/hallonstedt/esphome-ecodan-heatpump/assets/55149768/ed8d7561-4154-4607-a284-4b8fd4cbefe4" width="400">


6. Once installed, click **Close**
7. Power-cycle your ESP and return to the **ESPHome Web UI**, your Heatpump device should now say **ONLINE** in the upper right corner.
  
   It is auto-detected by HomeAssistant so just open **Settings / Devices & Services** and it will appear

<img src="https://github.com/hallonstedt/esphome-ecodan-heatpump/assets/55149768/123979cb-41b5-4da6-94c9-999cc6dd9497" width="300">

7. Configure and add the ESPHome node to Home Assistant and it will appear as a Device.

8. Now we need to connect it to the Ecodan Heatpump for the values will populate
   
   Cutting the cable to fit takes a few attempts. Luckily, the link above gets you 10 cables so don't worry if you happen to break one!

   I recommend to cut the black cable off completely so you do not accidentally connect 12V to the ESP

   The cable should look something like this when trimmed dow to fit the socket for the CN105 port (if you have a Wi-Fi dongle connected you may need to remove that from the port and connect the ESP-device in its place)

<img src="https://github.com/hallonstedt/esphome-ecodan-heatpump/assets/55149768/3c37f017-533e-4338-9c83-4fb7df96d063" width="400">

9. Connect it to the ESP and CN105 port of your Ecodan-system as illustrated in the pictures below.

<table><tr><td>
<img src="https://github.com/hallonstedt/esphome-ecodan-heatpump/assets/55149768/7fe0ee6e-9020-47ed-b0d4-abb33d688eab" width="400"></td>
<td><img src="https://github.com/hallonstedt/esphome-ecodan-heatpump/assets/55149768/784ab6b1-c9bc-4738-ba68-6a278cef2244" width="400">
</td></tr></table>


10. Within a minute or two, numbers will populate on all the sensors generated by your Ecodan Heater device in Home Assistant

<img src="https://github.com/hallonstedt/esphome-ecodan-heatpump/assets/55149768/f15695cd-aaca-4c34-b852-bd0ec2742110" width="800">

## Fan, mixing tank, pump and valve readings

The standard [heatpump.yaml](heatpump.yaml) package includes these four read-only entities. Rebuild and install the firmware to add them to Home Assistant. Custom configurations can use the keys below in their existing Ecodan platform blocks.

| Entity | ESPHome platform and key | What the FTC reports |
| --- | --- | --- |
| Fan speed | `sensor` · `fan_speed` | Outdoor fan RPM via service code 19 on models that support it. A stopped fan can report 0 RPM. |
| Mixing tank temperature | `sensor` · `mixing_tank_temperature` | Temperature in °C from THW10. A buffer tank alone is insufficient. The FTC needs a connected probe and support for this reading. |
| Pump speed | `sensor` · `pump_speed` | Primary pump control level 0–5, decoded from the PWM signal. The FTC provides no measured motor RPM in this field. |
| 3-way valve | `binary_sensor` · `three_way_valve` | ON when the FTC activates the first three-way valve output. The signal cannot confirm mechanical position or which pipe receives flow. |

Pump speed and valve state share one status request (`0x15`). PWM values 100, 52, 41, 31, 20 and 0 correspond to levels 0 through 5 respectively. Unrecognized values and missing or faulty THW10 readings (`0x0F`) appear as unknown.

The fan uses a separate read-only service request (`0xA3`). It runs when the bus is idle after connection and about every two minutes thereafter. While the FTC reports a pending result, the component asks again at least one second apart, up to ten requests in total. Normal polls and control commands take precedence. An unsupported or failed request leaves the fan reading unknown. Omit `fan_speed` in custom configurations to skip service requests.

The decoding follows the [gekkekoe implementation](https://github.com/gekkekoe/esphome-ecodan-hp/blob/f93f38bb794c547a4ab9fd37287734de5b489c5f/components/ecodan/response.cpp) and the [CN105 protocol notes](https://github.com/F1p/Mitsubishi-CN105-Protocol-Decode/blob/master/documentation/Protocol.md).

## Polling and diagnostics

The ESPHome device handles the CN105 serial link. Home Assistant receives entity updates through the native API. Existing installations can keep their YAML. Regular status reads run on connection and every 30 seconds by default. Fan speed uses its own service schedule. Several entities can share one address.

### State updates and clock activity

The component publishes the first reading and each change immediately. Unchanged numeric sensors refresh on the first new sample after five minutes. Repeated unknown values count as unchanged. Text sensors, numbers, selectors and switches skip duplicate states. ESPHome still receives every sample for numeric sensors with `force_update: true`, and for entities with YAML filters or value triggers. Binary sensors use ESPHome’s own filtering and duplicate detection. Command verification continues on every readback.

**Current date⁄time** is a snapshot of the FTC clock. Reading it every few seconds creates a new Home Assistant Activity entry each time. The default is one successful read after connecting, then a refresh on the first regular scan after an hour. This setting leaves the other readings and Home Assistant time synchronization alone.

To stop recurring clock entries, add this setting to the existing ESPHome `ecodan` block.

```yaml
ecodan:
  clock_update_interval: never
```

With `never`, the snapshot stays at the connection time until the next successful reconnect. Set `clock_update_interval: 1h` for the default or `1s` to sample on each normal scan of at least one second. A YAML filter or value trigger attached to `date_time` takes precedence and keeps the normal scan cadence. To keep frequent readings but hide the clock in Activity, [exclude its entity in Home Assistant’s logbook configuration](https://www.home-assistant.io/integrations/logbook/#configure-filter).

### Optional faster readings

The following example adds two independent options to the standard package. Omit the `diagnostics` line to skip the extra entities or omit the `priority_polling` block to keep all readings on the usual schedule.

```yaml
packages:
  ecodan-heatpump: github://gg-home/esphome-ecodan-heatpump/heatpump.yaml@future-climate-2zone
  diagnostics: github://gg-home/esphome-ecodan-heatpump/runtime-diagnostics.yaml@future-climate-2zone

ecodan:
  update_interval: 30s
  priority_polling:
    fast_interval: 5s
    slow_interval: 5min
```

With priority polling enabled, the device schedules only the addresses used by configured entities.

| Readings | Default schedule with priority polling |
| --- | --- |
| Defrost, DHW phase, water temperatures and operating mode | Every 5 seconds, minimum interval 3 seconds |
| Runtime and yesterday’s energy totals | Every 5 minutes, minimum interval 30 seconds |
| DIP switches | After connection, with retries on the slow schedule until successful |
| Fan speed | About every 2 minutes, when the bus is idle |
| FTC clock | On connection and about once an hour, controlled by `clock_update_interval` |
| Other readings | Every `update_interval` |

Faster readings increase serial traffic. A poll can run later if the FTC is busy or a command needs a readback. Repeated polls for the same address are combined while pending.

### Commands and connection loss

- The device processes one transaction at a time. The queue holds up to eight commands including the active write. A mode and target change must fit together. A failed mode change cancels its paired target. A newer unsent temperature can replace a consecutive pending change to the same field.
- Switches, selectors, numbers and thermostats report the state returned by the FTC. A matching readback confirms writes with a known status field. If the acknowledgement is lost, the device checks the actual value before resending, with up to three SET attempts. After a successful acknowledgement it only retries the readback.
- Raw packets, remote room temperature and `force_dhw` use acknowledgement only. These commands are sent once. The existing `force_dhw` switch reports the DHW running phase, which can differ from a boost request.
- A sustained loss of replies clears queued commands. While disconnected the device rejects new writes and retries connection with increasing delays up to 30 seconds. A full queue or a failed command produces a warning.
- On disconnection or after two consecutive misses for a critical address, affected numeric sensors report `NaN` and text sensors report `unknown`. Control entities retain their last reported values. Automations that rely on these readings should check freshness.

### Reading the diagnostics

The optional [diagnostics package](runtime-diagnostics.yaml) expects the component ID `ecodan_instance`, as used by [heatpump.yaml](heatpump.yaml). **FTC connected** tracks the serial session. **FTC critical readings fresh** also requires a valid reading from each configured fast address. Both indicators work with regular polling.

Use the response age, response time, queue depth, timeout and error counts to diagnose delays. Counters start at zero on boot. Verified commands count matching readbacks only. The package also reports free heap, largest free block, longest loop time and reset reason. To inspect validated status packets temporarily, use the `VERY_VERBOSE` logger level and keep UART logging disabled with `baud_rate: 0`.

## Cookbook
### Set room temperature from a remote sensor
*Note that this didn't work for me, I have an external Mitsubishi control panel connected. Maybe it only works when there's no external panel connected.*

It is possible to use an external temperature sensor to tell the heat pump what the room temperature is, rather than relying on its internal temperature sensor. You can do this by calling `setRemoteTemperature(float temp)` on the `ecodan` object in a lambda. Note that you can call `setRemoteTemperature(0)` to switch back to the internal temperature sensor.

There are several ways you could make use of this functionality. One is to use a sensor automation:

```yaml
ecodan:
  id: ecodan_instance
  uart_id: ecodan_uart

sensor:
  # You could use a Bluetooth temperature sensor
  - platform: atc_mithermometer
    mac_address: "XX:XX:XX:XX:XX:XX"
    temperature:
      name: "Lounge temperature"
      on_value:
        then:
          - lambda: 'id(ecodan_instance).setRemoteTemperature(x);'

  # Or you could use a HomeAssistant sensor
  - platform: homeassistant
    name: "Temperature Sensor From Home Assistant"
    entity_id: sensor.temperature_sensor
    on_value:
      then:
        - lambda: 'id(ecodan_instance).setRemoteTemperature(x);'
```

Alternatively you could define a [service](https://www.esphome.io/components/api.html#user-defined-services) that HomeAssistant can call:

```yaml
api:
  services:
    - service: set_remote_temperature
      variables:
        temperature: float
      then:
        - lambda: 'id(ecodan_instance).setRemoteTemperature(temperature);'

    - service: use_internal_temperature
      then:
        - lambda: 'id(ecodan_instance).setRemoteTemperature(0);'
```

Inspired by https://github.com/geoffdavis/esphome-mitsubishiheatpump#remote-temperature.

## Contributing

Run the deterministic transport tests from the repository root with a C++17 compiler. The Linux integration test also needs ESPHome and its host build dependencies. It compiles the local component and uses a pseudo-terminal to simulate the FTC. Neither test contacts a heat pump.

```sh
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Icomponents/ecodan \
  components/ecodan/runtime.cpp components/ecodan/parser.cpp tests/runtime_test.cpp -o /tmp/ecodan-runtime-test
/tmp/ecodan-runtime-test
python3 tests/test_host.py
```

Let me know if there is anything you are missing or if you have improvement ideas.

## Help
Join the discussions on [Gitter](https://app.gitter.im/#/room/#Mitsubishi-CN105-Protocol-Decode_community:gitter.im)

