# Automated Plant Watering Controller

An ESP32 controller that keeps soil moisture in range for three pots, waters through one pump and three valves with hard safety limits, and logs moisture and water use to a dashboard served by the device itself.

![Driver board rev A, KiCad 3D render with all parts populated](hardware/driver_board/fab/render-iso.png)

## Status

| Part | State | How it was checked |
|---|---|---|
| Firmware (ESP IDF 5.3, FreeRTOS) | Complete | Builds for ESP32 in CI with zero warnings, release and HIL variants |
| Control logic, calibration, history log, captive DNS, settings | Complete | 60 Unity tests on the host with ASan and UBSan, 94 % line coverage |
| Static analysis | Complete | clang-format, cppcheck, MISRA C:2012 subset (deviations documented) |
| Web dashboard and JSON API | Complete | API contract tests against the device simulator |
| Driver board schematic | Complete | KiCad 9 ERC: 0 errors, 0 warnings |
| Driver board layout | Routed (Freerouting), ground pours, stitching vias | KiCad 9 DRC: 0 errors, 0 unconnected; schematic parity clean; Gerbers exported |
| Bench and soak tests | Written, **not run** | Need the assembled board (see [docs/testing.md](docs/testing.md)) |

Nothing in this repository has run on real hardware yet. Every figure under [Results](#results) is a build target, not a measurement.

## Architecture

```mermaid
flowchart LR
  subgraph Board
    P1[Probe 1] & P2[Probe 2] & P3[Probe 3] -->|RC filter| ADC[ESP32 ADC1]
    LS[P-FET load switch] -.powers only while reading.-> P1 & P2 & P3
    FLT[Float switch] --> GPIO35
    ESP[ESP32-WROOM-32E] --> Q[4x AO3400A] --> PUMP[Pump] & V[3 valves]
  end
  subgraph Firmware
    ST[sensor task<br/>median + calibration] -->|notify| CT[control task<br/>watering state machine]
    CT --> PD[pump driver]
    G[pump guard<br/>esp_timer, 100 ms] -->|cuts on overrun or stall| PD
    CT --> H[(history ring<br/>256 KB flash)]
    W[web server<br/>dashboard + JSON API] -->|command queue| CT
    W --> H
  end
  ADC --> ST
  PD --> Q
```

Data flow, as in the project summary: three capacitive probes on ADC1, sampled on a timer, go through a median filter and two point calibration; a per pot control loop with hysteresis drives the pump and valves through logic level MOSFETs; water volume is estimated from pump runtime; history lives in a flash ring and is served to the dashboard and the JSON API.

More detail: [docs/architecture.md](docs/architecture.md).

## Features

**Control** (`firmware/components/control/watering.c`)
* Water below the low threshold, stop at the high threshold.
* Bursts of at most 10 s, then a 30 minute soak before rechecking.
* Daily volume cap per pot, reset at local midnight once SNTP has synced.
* One pot at a time on the shared pump, driest pot first, with a 5 s pump rest between bursts.
* Manual bursts from the dashboard still obey the reservoir lockout, the cap and the 10 s limit.

**Safety** ([docs/safety.md](docs/safety.md))
* Dry run lockout from the reservoir float switch (debounced).
* Pump guard on an independent `esp_timer` callback every 100 ms: a run longer than 10.5 s is cut, and if the control task stops checking in for 3 s the pump is cut and a fault is latched until an operator clears it.
* The task watchdog resets the chip if the control task stalls for 15 s.
* Pump outputs are driven low before anything else at boot; 100k gate pull downs hold them off during reset.
* A probe reading outside its calibrated band raises an alert and pauses that pot.

**Connectivity**
* Wi-Fi station with a captive portal for provisioning (SoftAP, DNS that answers every query, setup page with a network scan).
* SNTP time sync, POSIX time zone setting.
* `esp_http_server` dashboard with Chart.js (embedded, works without internet) and a JSON API.
* HTTPS OTA through `esp_https_ota` into the inactive slot. A new image must pass a 90 s health check (control loop alive, sensors reading, Wi-Fi up) or the bootloader rolls back.
* Changes need a bearer token generated on first boot.

## Repository layout

```
plant-watering/
  firmware/                      ESP IDF project
    main/                        boot sequence, sensor task, control task, Kconfig
    components/sensors/          soil.c (ADC1, power gating), median.c, calib*.c
    components/control/          watering.c (state machine), pump.c, pump_guard.c
    components/storage/          history_ring.c (flash ring), history.c (partition binding)
    components/net/              wifi_prov.c, web_server.c, ota.c, captive_dns.c, dns_server.c
    components/core/             settings, shared state and command queue
    partitions.csv               two OTA slots, history and core dump partitions
    test/                        Unity tests for the platform independent modules
  web/index.html                 dashboard (Chart.js vendored under web/vendor)
  hardware/driver_board/         KiCad schematic, PCB, BOM, reports, renders
  hardware/build.sh              regenerate schematic, PCB, checks and outputs
  tools/                         simulator, soak logger, static analysis, PCB generator
  tests/hil/                     API contract tests and bench safety tests (pytest)
  docs/                          architecture, calibration, safety, API, testing, results
```

## Build

Firmware (needs Docker, or a local ESP IDF 5.3 install):

```sh
tools/idf_build.sh                       # build/firmware/plant_watering.bin
idf.py -C firmware -p /dev/ttyUSB0 flash monitor
```

Host unit tests:

```sh
cmake -S firmware/test -B build/host -G Ninja
cmake --build build/host && ctest --test-dir build/host --output-on-failure
```

Static analysis: `tools/static_analysis.sh`. Hardware outputs: `hardware/build.sh` (see [hardware/README.md](hardware/README.md)).

## First start

1. Power the board from USB-C. With no saved network it opens the access point `PlantWater-XXXX`.
2. Join it; the phone shows the setup page (or open `http://192.168.4.1/setup`). Pick the network and save.
3. The success page shows the API token once. It is also printed on the serial console at every boot.
4. Open the dashboard at the address your router gives the board, paste the token under Access.
5. Calibrate each probe: dry air, then a cup of saturated soil ([docs/calibration.md](docs/calibration.md)).

Holding BOOT for 5 s forgets the Wi-Fi credentials and reopens the portal.

## Testing

| Level | What | Where | Runs in CI |
|---|---|---|---|
| Unit | calibration math, median filter, watering state machine (including a simulated six week run), pump guard, flash ring with torn writes, captive DNS, form parsing, settings | `firmware/test` | yes |
| Static | clang-format, cppcheck, MISRA C:2012 subset | `tools/static_analysis.sh` | yes |
| Contract | every endpoint, auth, input validation | `tests/hil/test_api_contract.py` against `tools/mock_device.py` | yes |
| Bench | manual burst limit, pump watchdog via a forced control task stall, dry run lockout | `tests/hil/test_safety_bench.py` | no, needs the board |
| Soak | six weeks of logged moisture and pump time per pot | `tools/soak_logger.py` | no, needs the board |

The simulator is a separate Python model of the device for dashboard work and for exercising the test suite. It does not prove anything about the firmware; the Unity tests and the bench tests do that.

## Hardware

Custom two layer driver board, 90 x 65 mm: ESP32-WROOM-32E, three capacitive v2 probes powered through an AO3401A load switch (off between reads), AO3400A low side switches for the 5 V pump and three solenoid valves with SS14 flyback diodes, float switch input, USB-C 5 V input with a 1.5 A polyfuse and ESD protection, CH340C USB serial with auto reset.

* Schematic: [driver_board-schematic.pdf](hardware/driver_board/fab/driver_board-schematic.pdf)
* BOM: [bom.csv](hardware/driver_board/fab/bom.csv) (35 lines, 72 parts). Check stock and current MPNs before ordering.
* 3D renders (every part has its KiCad 3D model): [isometric](hardware/driver_board/fab/render-iso.png), [top](hardware/driver_board/fab/render-top.png), [bottom](hardware/driver_board/fab/render-bottom.png)
* Gerbers and drill files: [gerbers.zip](hardware/driver_board/fab/gerbers.zip), pick and place: [positions.csv](hardware/driver_board/fab/positions.csv)
* Reports: [ERC](hardware/driver_board/reports/erc.md), [DRC](hardware/driver_board/reports/drc.md)

The board was autorouted with Freerouting (628 track segments, 163 vias of which 123 are ground stitching) and passes DRC with no errors. It has not been fabricated or reviewed by a second engineer; review the pump current paths and the USB pair by eye before ordering. See [hardware/README.md](hardware/README.md).

## Results

Targets from the project plan. Measured values will replace "pending" after the hardware runs.

| Target | Goal | Measured |
|---|---|---|
| Missed watering over 6 weeks | 0 | pending |
| Water used over 6 weeks | about 12 l | pending |
| Moisture inside the set band | 95 % of the time | pending |
| Dry run lockout (bench) | pump never starts with the float down | pending |
| Pump watchdog (bench) | pump cut within 3 s of a control task stall | pending |

Results already obtained in this repository, all from host builds and CI: 60 of 60 unit tests pass; the simulated six week run in `test_watering.c` keeps every pot inside its band at least 95 % of the time with no burst over 10 s and no day over the cap (a model, not a plant); line coverage of the logic modules is 94 %.

Demo video: pending hardware.

## License

MIT, see [LICENSE](LICENSE). Chart.js is MIT licensed, see `web/vendor/CHARTJS_LICENSE.md`.
