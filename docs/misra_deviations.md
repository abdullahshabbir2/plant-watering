# MISRA C:2012 subset

`tools/static_analysis.sh` runs the cppcheck MISRA addon on the platform independent modules (the code that decides when the pump runs and what is stored): `median.c`, `calib_math.c`, `watering.c`, `pump_guard.c`, `history_ring.c`, `captive_dns.c`, `http_util.c`, `settings_logic.c`. CI fails on any violation outside this list.

ESP IDF glue (`soil.c`, `pump.c`, `wifi_prov.c`, ...) is checked by plain cppcheck only, because it is written against vendor headers that are not MISRA clean.

| Rule | Category | Deviation | Rationale |
|---|---|---|---|
| 15.5 | Advisory | Early `return` for argument checks | Guard clauses keep the main path unindented and easier to review than a single exit with nested ifs |
| 15.4 | Advisory | More than one `break` in a loop | Used in parsers (`captive_dns.c`, `http_util.c`) and the flash scan where a loop ends on success or on error |
| 21.6 | Required | `snprintf` in `settings_logic.c` | Formats the validation message returned to the API; bounded, no `%s` from untrusted input beyond fixed strings |

Everything else the addon checks is clean, including the essential type rules (10.x), which were fixed rather than suppressed.

The addon does not cover every MISRA rule and this is not a compliance claim; it is a subset used as a coding standard.
