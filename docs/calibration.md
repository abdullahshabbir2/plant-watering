# Probe calibration

Capacitive v2 probes give a higher voltage in dry air and a lower one in wet soil. Each pot stores two reference voltages in NVS and maps readings linearly to 0..100 %:

```
moisture % = (dry_mv - reading_mv) * 100 / (dry_mv - wet_mv), rounded, clamped to 0..100
```

## Procedure

Do it with the probe in the pot it will live in: cable length and the 1k / 100 nF filter shift the readings a little.

1. **Dry point.** Pull the probe out, wipe it dry, hold it in free air by the cable. On the dashboard press **Capture dry** for that pot.
2. **Wet point.** Fill a cup with the same soil, soak it until water stands on top, let it drain for a minute, push the probe in to the line. Press **Capture wet**.
3. Put the probe back. The pot card shows the new millivolt values; `calibrated` is now true in `/api/status`.

Or with curl:

```sh
curl -X POST -H "Authorization: Bearer $TOKEN" -d '{"pot":1,"point":"dry"}' http://plantwater/api/calibrate
curl -X POST -H "Authorization: Bearer $TOKEN" -d '{"pot":1,"point":"wet"}' http://plantwater/api/calibrate
```

Each capture triggers a fresh reading (probe powered, 120 ms settle, median of 9 samples) and saves only if the pair is sane.

## Validation rules (`calib_math.c`)

| Rule | Value | Why |
|---|---|---|
| dry must exceed wet by at least | 300 mV | smaller spans mean a capture mistake or a dead probe |
| references inside | 100 .. 3000 mV | outside means shorted or floating |
| readings accepted up to | 20 % of the span beyond either point | soil can get a little drier than the dry capture; anything further is a fault |

A reading outside the accepted band is reported as `reading out of range`, the pot goes to `sensor_fault` and is not watered until the reading comes back. This catches unplugged probes (the input floats high), crushed cables and probes pulled out of the soil.

## Flow calibration

Volume is pump time times flow. Measure flow per pot once: run a 10 s manual burst into a measuring jug and enter `flow_ml_per_s` = ml / 10 in the settings table. The default is 2.0 ml/s.

Until a pot is calibrated it uses factory defaults (dry 2450 mV, wet 1150 mV), typical for a v2 probe at 3.3 V.
