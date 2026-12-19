"""Bench safety tests from the test plan. They need the real board on the bench with the
HIL firmware build (CONFIG_PW_DEBUG_ENDPOINTS=y), the pump outlet routed back into the
reservoir, and an operator to drain/refill the reservoir when prompted.

    PW_DEVICE_URL=http://192.168.1.50 PW_TOKEN=... pytest tests/hil -m hardware -s
"""
import time

import pytest

pytestmark = pytest.mark.hardware


def test_manual_burst_runs_and_stops_within_limit(device, on_hardware):
    code, _ = device.post("/api/water", {"pot": 1, "seconds": 3})
    assert code == 202
    device.wait_for(lambda s: s["pump"]["running"] and s["pump"]["pot"] == 1, 10)
    t0 = time.time()
    device.wait_for(lambda s: not s["pump"]["running"], 15, poll_s=0.2)
    assert time.time() - t0 < 4.5
    st = device.status()
    assert st["pots"][0]["last_stop"] == "burst_time"


def test_pump_watchdog_cuts_on_stalled_control_task(device, on_hardware):
    device.post("/api/fault/clear")
    assert device.post("/api/water", {"pot": 2, "seconds": 10})[0] == 202
    device.wait_for(lambda s: s["pump"]["running"], 10)
    assert device.post("/api/debug/stall", {"seconds": 6})[0] == 202
    # Watchdog is 3 s: pump must be off and the fault latched well before the stall ends.
    st = device.wait_for(lambda s: s["pump"]["fault"], 8, poll_s=0.2)
    assert not st["pump"]["running"]
    assert st["pump"]["watchdog_trips"] >= 1
    # Latched: a new burst is refused until the operator clears it.
    device.post("/api/water", {"pot": 2, "seconds": 2})
    time.sleep(3)
    assert not device.status()["pump"]["running"]
    assert device.post("/api/fault/clear")[0] == 200


def test_dry_run_lockout(device, on_hardware):
    input("\nDrain the reservoir until the float drops, then press Enter...")
    st = device.wait_for(lambda s: not s["reservoir_ok"], 30)
    assert st["dry_run_lockout"]
    device.post("/api/water", {"pot": 3, "seconds": 3})
    for _ in range(10):
        assert not device.status()["pump"]["running"]
        time.sleep(0.5)
    input("Refill the reservoir, then press Enter...")
    device.wait_for(lambda s: s["reservoir_ok"], 30)
