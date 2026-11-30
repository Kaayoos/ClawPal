# ClawPal plugin SDK

Everything needed to write, build and install a native plugin for a ClawPal display. Start with
[docs/FIRST-PLUGIN.md](../../docs/FIRST-PLUGIN.md) (in the SDK zip: `docs/FIRST-PLUGIN.md`).

| Path | What it is |
| --- | --- |
| `plugin.py` | The tool: `new`, `build`, `run`, `install`, `list`, `remove`, `sign` |
| `include/clawpal_plugin.h` | The API: the app's hooks and every `cp_*` call, with the API version |
| `include/sdkconfig.h` | LVGL's configuration in the firmware (generated; the same on every board) |
| `clawpal_exports.h` | Every function a plugin may call, by API minor; `plugin.py` checks against it |
| `API.md` | The stable API list per version, and the manifest's settings |
| `template/` | What `plugin.py new` copies: `plugin.json` and `main.c` |
| `cjson/` | cJSON's header as the firmware has it (MIT), for `#include "cJSON.h"` |
| `lvgl/` | (SDK zip only) LVGL 8.4's headers, with its licence |
| `examples/hello/` | (SDK zip only; in the source tree it is `plugins/examples/hello`) |
| `LICENSE`, `LICENSE-plugin-exception.txt` | (SDK zip only) GPLv3, and the exception that lets your plugin use any licence |

## Licence

The SDK is GPLv3 with the [plugin exception](../../LICENSES/Plugin-exception.txt): a plugin that
uses ClawPal only through this SDK may be released under any licence you choose. See
[docs/PLUGINS.md](../../docs/PLUGINS.md#licence-of-plugins).

## Quick start

```
python plugin.py new weather_station --name "Weather station"
python plugin.py build weather_station
python plugin.py run weather_station
```

`run` builds the plugin, sends it to the display the ClawPal PC app is paired with, and opens it.
The display asks for a Trust tap the first time.

Requirements:

- Python 3.10 or newer.
- ESP-IDF 5.5.2's Xtensa compiler, `xtensa-esp32s3-elf-gcc`. `plugin.py` finds it on `PATH`, in
  `IDF_TOOLS_PATH` or `~/.espressif`, or at `CLAWPAL_XTENSA_GCC`. ESP-IDF's installer puts it
  there, and `idf_tools.py install xtensa-esp-elf` installs just the compiler.
- For `run`, `install`, `list` and `remove`: Windows with the ClawPal PC app paired to a
  display. `plugin.py` reads the pairing and never prints or stores its token.

In ClawPal's source tree the same tool also answers as `scripts/plugin.py`.
