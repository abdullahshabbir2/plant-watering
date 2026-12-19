# Architecture

## Tasks

| Task | Priority | Period | Job |
|---|---|---|---|
| esp_timer (pump guard callback) | 22 | 100 ms | Cuts the pump on a runtime overrun or a stalled control task |
| control | 6 | every sensor sample, at least 1 s | State machine, pump outputs, history log, command queue |
| sensor | 5 | settings `sample_period_s` (60 s), 1 s while watering | Probe and float sampling, calibration, publish |
| httpd | 5 | on request | Dashboard, JSON API, setup portal |
| main | 1 | 125 ms | LED, setup button, OTA health window |

The sensor task notifies the control task directly (`xTaskNotifyGive`) after each sample. The event group carries state other tasks wait on: Wi-Fi connected, time synced, fast sampling requested, a reading available, control loop alive, portal open.

Shared live state (`components/core/app_state.c`) is a struct behind a mutex. The web server never touches the state machine: it posts commands (manual burst, reload settings, clear fault, inhibit for OTA) to a queue the control task drains every cycle.

## Watering state machine

```mermaid
stateDiagram-v2
  [*] --> IDLE
  IDLE --> PENDING: moisture < low or manual request
  PENDING --> WATERING: pump free, reservoir ok, driest pot first
  PENDING --> IDLE: moisture >= high
  WATERING --> IDLE: reached high / manual burst done
  WATERING --> SOAKING: burst time (10 s), reservoir empty, pump fault
  WATERING --> CAPPED: daily cap used up
  SOAKING --> PENDING: soak over and still below high
  SOAKING --> IDLE: soak over and at or above high
  CAPPED --> IDLE: next day
  IDLE --> SENSOR_FAULT: reading invalid
  SENSOR_FAULT --> IDLE: reading valid again
```

The state machine (`watering.c`) is a pure function of its inputs: fresh moisture values, the reservoir state, the pump fault flag, a monotonic millisecond clock and a day index. It returns which pot should run and for how long, plus event flags. It never touches hardware, which is why it can be tested on a PC, including a six week simulation.

Volume is estimated from pump time multiplied by a per pot flow calibration (microlitres per second) and kept in microlitres so rounding never drifts over weeks.

## Flash layout

| Partition | Offset | Size | Use |
|---|---|---|---|
| nvs | 0x9000 | 24 KB | settings, calibration, Wi-Fi credentials |
| otadata | 0xF000 | 8 KB | OTA slot selection |
| ota_0 / ota_1 | 0x20000 / 0x1B0000 | 1.56 MB each | application (current image is about 1.1 MB) |
| history | 0x340000 | 256 KB | 32 byte records, 8064 retained, 56 days at 10 min |
| coredump | 0x380000 | 64 KB | ELF core dump after a panic |

## History ring

Every record has a sequence number and a CRC-16. At boot the ring scans all slots and continues after the highest valid sequence number, so there is no index to keep consistent. The sector after the write head is erased just before it is entered, which drops the oldest sector. A write torn by power loss leaves a slot that is neither erased nor valid; the scan skips it and the head moves past it. The unit tests cover garbage flash, wrap around, remount and a torn write.

The control task appends with a 20 ms lock timeout. If an HTTP client is streaming history and holds the lock, the record waits for the next cycle instead of blocking the task that feeds the pump watchdog.

## Boot order

1. Pump and valve outputs low, guard timer running.
2. NVS, network stack, event loop.
3. Settings, calibration, ADC and load switch, history partition.
4. OTA state check (pending verify or not).
5. Control and sensor tasks.
6. HTTP server, then Wi-Fi (station or portal) and SNTP.
7. After 90 s, a pending image confirms itself or rolls back.
