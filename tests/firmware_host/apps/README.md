# App checks

One file per app, named after its key: `<key>.c` defines `static void <key>_checks(void)`.
`../run.py` finds it by name and `test_parsers.c` runs it with the other checks, so it can use
`check()`, `telemetry()` and `telemetry_full` from there. docs/ADDING-AN-APP.md has an example.
