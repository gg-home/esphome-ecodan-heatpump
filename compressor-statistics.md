# Compressor statistics

Add this entry under the existing ESPHome `packages:` alongside heatpump.yaml and flash the device.

```yaml
  compressor-statistics: github://gg-home/esphome-ecodan-heatpump/compressor-statistics.yaml@future-climate-2zone
```

Optionally override `ecodan_short_cycle_limit: "10min"` in your existing substitutions. The limit is strict. A ten-minute run is not short with the default. The separate Home Assistant package is unnecessary. Disable it if you used it previously to avoid duplicate statistics. Native entity IDs depend on the device name. For example, look for `sensor.ecodan_heatpump_heating_cycles_1h` and update any dashboard references.

Two sensors report durations in minutes outside the rolling windows. **Heating current run duration** counts from the observed start, returns zero when idle or excluded, and is unknown when timing is uncertain (including boot mid-run). **Heating last run duration** keeps the latest uninterrupted completed run until another finishes. It is unknown until a valid run completes or a saved duration is restored.

Each rolling window (1, 6 and 24 hours) has seven measurements, refreshed every 30 seconds when changed.

- Compressor cycles count observed zero-to-positive frequency transitions in all modes. Short cycles count completed runs by start time.
- Heating cycles require a start from normal idle and confirmation of Heating or Heating Eco. Defrost (including standby and waiting restart), hot water, cooling and unknown states interrupt heating timing. A return to heating while already spinning contributes runtime without inventing a new start.
- Heating short cycles use uninterrupted finished runs starting in the window. Average run minutes use full uninterrupted runs **ending** in the window. A 75-minute run ending 5 minutes ago contributes 75 minutes to the 1-hour average even though its start has aged out. With no eligible finishes the average is unknown. An interrupted start remains in the start count.
- Heating runtime is the percentage of observed eligible time spent spinning in heating mode. Normal idle and Stop are included in the denominator. Runtime clips partial runs to the window.
- Average start interval measures minutes between consecutive heating starts in the window. Intervals spanning excluded states are discarded. Averages without samples are unknown.

FTC fields arrive separately. A brief zero can split a run, and transitions between polls may be missed. A restart after a return to normal idle can count even if defrost preceded it.

On ESP32, a clean OTA reboot or safe restart saves the rolling history to NVS once at shutdown. Normal sampling causes no flash writes or extra CN105 requests. The first upgrade from RAM-only firmware starts fresh. Leave time synchronization enabled (included in heatpump.yaml). After time sync, the next 30-second refresh combines the saved history with observations since boot. Until then only post-boot observations are available. Downtime contributes no runtime or new starts. A run crossing the reboot cannot be classified as short.

A power cut or crash loses observations since the last clean save. Missing clock time at shutdown skips the save. Partition-table updates bypass the save hook. Erasing flash removes the snapshot. Expired snapshots (24 hours or more) are ignored. Other platforms keep RAM-only history.

A fixed ring stores 512 transitions. Overflow makes affected windows unknown until the missing transitions expire.
