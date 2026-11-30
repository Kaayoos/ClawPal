"""ClawPal's plugin tool lives in the SDK: plugins/sdk/plugin.py. This runs it, so
`python scripts/plugin.py build plugins/examples/hello` keeps working, and importing this module
gives the tool's functions."""
import pathlib
import runpy
import sys

tool = pathlib.Path(__file__).resolve().parents[1] / "plugins" / "sdk" / "plugin.py"
if __name__ == "__main__":
    sys.argv[0] = str(tool)
    runpy.run_path(str(tool), run_name="__main__")
else:
    globals().update({k: v for k, v in runpy.run_path(str(tool)).items() if not k.startswith("__")})
