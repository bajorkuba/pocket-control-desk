# PlatformIO pre-build hook: regenerates icons, the embedded default config and
# the gzipped web configurator before every firmware build (stdlib only).
import os
import subprocess
import sys

Import("env")  # noqa: F821  (provided by PlatformIO/SCons)

ROOT = env.subst("$PROJECT_DIR")  # noqa: F821
script = os.path.join(ROOT, "tools", "build_web.py")
python = env.subst("$PYTHONEXE") or sys.executable  # noqa: F821
result = subprocess.run([python, script], cwd=ROOT)
if result.returncode != 0:
    sys.stderr.write("tools/build_web.py failed\n")
    env.Exit(1)  # noqa: F821
