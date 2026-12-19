"""API contract: shape of every endpoint and input validation. Runs on the simulator in CI
and unchanged against a real board."""


def test_health(device):
    code, body = device.get("/api/health")
    assert code == 200 and body == "ok"


def test_status_schema(device):
    st = device.status()
    for key in ("fw", "uptime_s", "time_synced", "wifi", "reservoir_ok", "dry_run_lockout",
                "pump", "pots", "history", "ota"):
        assert key in st, key
    assert len(st["pots"]) == 3
    states = {"disabled", "idle", "pending", "watering", "soaking", "capped", "sensor_fault"}
    for i, p in enumerate(st["pots"], start=1):
        assert p["id"] == i
        assert p["state"] in states
        assert p["moisture"] is None or 0 <= p["moisture"] <= 100
        assert p["low"] < p["high"]
        assert 0 <= p["used_today_ml"] <= p["daily_cap_ml"]
    assert set(st["pump"]) >= {"running", "pot", "fault", "watchdog_trips"}


def test_history_format(device):
    code, h = device.get("/api/history?hours=24")
    assert code == 200
    assert h["order"] == "newest_first"
    assert h["fields"] == ["ts", "m1", "m2", "m3", "w1", "w2", "w3", "flags"]
    ts = [r[0] for r in h["records"]]
    assert ts == sorted(ts, reverse=True)
    for r in h["records"]:
        assert len(r) == 8
        assert all(m is None or 0 <= m <= 100 for m in r[1:4])


def test_mutations_need_token(device):
    for path, body in (("/api/water", {"pot": 1, "seconds": 2}),
                       ("/api/config", {"sample_period_s": 60}),
                       ("/api/calibrate", {"pot": 1, "point": "dry"}),
                       ("/api/fault/clear", {})):
        code, _ = device.post(path, body, token=None)
        assert code == 401, path
        code, _ = device.post(path, body, token="f" * 32)
        assert code == 401, path


def test_water_input_validation(device):
    for body in ({"pot": 0, "seconds": 2}, {"pot": 4, "seconds": 2}, {"pot": 1, "seconds": 11},
                 {"pot": 1, "seconds": 0.1}, {"pot": 1}, {"seconds": 2}):
        code, _ = device.post("/api/water", body)
        assert code == 400, body


def test_config_rejects_unsafe_values(device):
    code, before = device.get("/api/config")
    assert code == 200
    bad = [{"pots": [{"max_pump_s": 30}]},          # above the 10 s hard limit
           {"pots": [{"low": 60, "high": 55}]},      # inverted band
           {"pots": [{"low": 50, "high": 52}]}]      # less than 5 points hysteresis
    for body in bad:
        code, _ = device.post("/api/config", body)
        assert code == 400, body
    code, after = device.get("/api/config")
    assert after == before


def test_config_roundtrip(device):
    code, cfg = device.post("/api/config", {"pots": [{"low": 30, "high": 50}]})
    assert code == 200
    assert cfg["pots"][0]["low"] == 30 and cfg["pots"][0]["high"] == 50
    code, cfg = device.post("/api/config", {"pots": [{"low": 35, "high": 55}]})
    assert code == 200


def test_bad_json_rejected(device):
    code, _ = device.request("POST", "/api/water", body=None)
    assert code in (400, 401)
    code, _ = device.post("/api/water", ["not", "an", "object"])
    assert code == 400
