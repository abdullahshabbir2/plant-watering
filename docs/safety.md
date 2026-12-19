# Safety design

The pump can flood a room or burn itself out running dry. Every hazard has at least two independent layers.

| Hazard | Layer 1 | Layer 2 | Layer 3 |
|---|---|---|---|
| Pump runs too long | State machine budget: 10 s burst, then soak | Pump guard cuts any run over 10.5 s (esp_timer, independent of the control task) | Daily volume cap per pot |
| Control task hangs with the pump on | Pump guard: no check in for 3 s cuts the pump and latches a fault | Task watchdog resets the chip after 15 s | Gate pull downs keep every MOSFET off during reset |
| Reservoir empty | Float switch lockout, debounced, blocks new bursts and stops a running one | Fault shown on the dashboard and LED | |
| Probe unplugged or broken | Reading outside the calibrated band pauses that pot | Alert on the dashboard and serial log | Daily cap bounds the damage if a probe reads falsely dry |
| Crash loop at boot | Outputs driven low before any other init | 100k gate pull downs hold outputs off while GPIOs float | |
| Bad OTA image | Image must pass a 90 s health check or rolls back | Version and project name checked before flashing | Pump inhibited during the download |
| Unauthorised changes on the LAN | Bearer token on every mutating endpoint, compared in constant time | Settings validated before they are stored | |
| Supply overload or short | 1.5 A polyfuse on VBUS | 470 uF bulk capacitor for pump inrush, brownout detector | |

## Pump guard details

`pump_guard.c` is pure logic; `pump.c` evaluates it from an `esp_timer` callback every 100 ms inside a critical section, so a run can never outlive the guard by more than one period plus the GPIO write.

* Runtime cut: not latched. The next burst can run.
* Stall cut: latched. `/api/fault/clear` (token required) or a reboot clears it. The state machine sees `pump_fault` and stops scheduling bursts.

The HIL build (`firmware/sdkconfig.hil`) adds `/api/debug/stall`, which blocks the control task on purpose; `tests/hil/test_safety_bench.py` uses it to prove the stall path on the bench. Release builds do not contain it.

## Valve and pump order

A run opens the valve, waits 100 ms, then starts the pump. A stop turns the pump off, waits 150 ms for the pressure to drop, then closes the valve. The pump never pushes against three closed valves.
