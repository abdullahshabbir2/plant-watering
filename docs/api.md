# HTTP API

Base URL: the board's address. Responses are JSON. Mutating endpoints need `Authorization: Bearer <token>`; without it they return 401.

| Method | Path | Body | Returns |
|---|---|---|---|
| GET | `/api/health` | | `ok` |
| GET | `/api/status` | | live state (below) |
| GET | `/api/history?hours=24` | | records newest first |
| GET | `/api/config` | | settings without the token |
| POST | `/api/config` | partial settings | the merged settings, or 400 with the reason |
| POST | `/api/calibrate` | `{"pot":1,"point":"dry"}` | captured and stored millivolts, or 409 |
| POST | `/api/water` | `{"pot":1,"seconds":5}` | 202, burst queued (0.5..10 s) |
| POST | `/api/fault/clear` | `{}` | clears a latched pump watchdog fault |
| POST | `/api/ota` | `{"url":"https://..."}` (optional) | 202, update started |

## `/api/status`

```json
{
  "fw": "1.0.0", "uptime_s": 5231, "time_synced": true, "time": 1798000000, "heap_free": 151232,
  "wifi": {"connected": true, "portal": false, "ip": "192.168.1.50", "rssi": -61},
  "reservoir_ok": true, "dry_run_lockout": false,
  "pump": {"running": false, "pot": null, "fault": false, "watchdog_trips": 0},
  "pots": [{"id": 1, "moisture": 47, "raw_mv": 1840, "sensor": "ok", "calibrated": true,
            "state": "idle", "low": 35, "high": 55, "used_today_ml": 40, "daily_cap_ml": 500,
            "bursts_today": 2, "last_watered": 1797990000, "last_stop": "reached_high"}],
  "history": {"records": 812, "capacity": 8064, "period_s": 600},
  "ota": {"progress": 0, "status": "idle"}
}
```

`state` is one of `disabled idle pending watering soaking capped sensor_fault`. `last_stop` is one of `none reached_high burst_time daily_cap reservoir sensor pump_fault disabled`.

## `/api/history`

```json
{"order": "newest_first", "fields": ["ts","m1","m2","m3","w1","w2","w3","flags"],
 "records": [[1798000000, 47, 52, null, 0, 20, 0, 4]]}
```

`m1..m3` are moisture % (`null` when the probe was faulted), `w1..w3` water in ml since the previous record. Flag bits: 0 reservoir low, 1 pump fault, 2 time valid, 3..5 probe fault per pot. Before the clock syncs, `ts` is seconds since boot and flag bit 2 is clear.

## Settings (`/api/config`)

```json
{"sample_period_s": 60, "log_period_s": 600, "tz": "CET-1CEST,M3.5.0,M10.5.0/3",
 "hostname": "plantwater", "ota_url": "",
 "pots": [{"enabled": true, "low": 35, "high": 55, "max_pump_s": 10, "soak_min": 30,
           "daily_cap_ml": 500, "flow_ml_per_s": 2.0}]}
```

Validation: `low >= 1`, `high <= 100`, at least 5 points between them, bursts 0.5..10 s, soak 10 s..24 h, cap 10..20000 ml, sampling 5..3600 s, logging 60..3600 s and not faster than sampling, `ota_url` empty or `https://`.
