# Test plan

## Automated (CI, no hardware)

| Suite | Tests | Covers |
|---|---|---|
| `firmware/test/test_watering.c` | 17 | thresholds, hysteresis, soak, 10 s cap, one pot at a time, driest first, pump rest, dry run lockout, pump fault, sensor fault and recovery, daily cap and rollover, manual bursts, disable while running, late ticks, six week simulation |
| `test_pump_guard.c` | 6 | runtime cut, stall cut and latch, priorities |
| `test_history_ring.c` | 8 | CRC reference value, mount on garbage, ordering, wrap around, remount, torn write after power loss, geometry checks |
| `test_calib.c` | 8 | mapping, rounding, clamping, out of range alerts, validation, monotonicity |
| `test_captive_dns.c` | 4 | A answers, AAAA empty answers, EDNS, malformed packets |
| `test_http_util.c` | 4 | URL decoding, form parsing, HTML escaping |
| `test_settings.c` | 8 | defaults, periods, pot configs, URL and host name rules, token format and comparison |
| `test_median.c` | 5 | spikes, even windows, bounds |
| `tests/hil/test_api_contract.py` | 8 | every endpoint against the simulator: schema, auth, validation |

Host tests build with `-Wall -Wextra -Wpedantic -Werror`, AddressSanitizer and UndefinedBehaviorSanitizer.

## Bench (needs the assembled board)

Flash the HIL build (`idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.hil" build flash`), route the pump outlet back into the reservoir, then:

```sh
PW_DEVICE_URL=http://<board ip> PW_TOKEN=<token> pytest tests/hil -m hardware -s
```

| Test | Pass criterion |
|---|---|
| `test_manual_burst_runs_and_stops_within_limit` | 3 s burst ends in under 4.5 s with `last_stop = burst_time` |
| `test_pump_watchdog_cuts_on_stalled_control_task` | 6 s forced stall: pump off and fault latched within 3 s; new bursts refused until cleared |
| `test_dry_run_lockout` | reservoir drained: lockout reported, manual burst never starts the pump |

Also by hand with a scope on the pump MOSFET drain: valve opens before the pump starts and closes after it stops; no output glitch during reset or flashing.

## Soak (six weeks)

```sh
python3 tools/soak_logger.py record --url http://<board ip> --out soak.csv --every 300
python3 tools/soak_logger.py report soak.csv
```

The report counts missed waterings (a pot below its low threshold for more than 2 hours without a lockout or cap to explain it), time inside the band and total water. The results go into the README table.
