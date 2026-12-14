# PlatformIO extra script: upload ESP32 firmware through the ESP-Prog-2 Wi-Fi
# programmer (RFC2217 bridge on port 4000).
#
# Copy this file into your project and add to its platformio.ini env:
#
#   upload_port = rfc2217://espprog2.local:4000?ign_set_control
#   upload_speed = 2000000        ; 921600 on long or noisy target wires
#   board_upload.before_reset = no-reset
#   extra_scripts = espprog2_upload.py
#   ; optional: custom_espprog2_host = 192.168.5.106   (default espprog2.local)
#
# What it does, for both "upload" and "uploadfs":
#  1. Asks the programmer for its status and refuses to start if a session is
#     busy (another upload, avrdude, or an image replay).
#  2. Resets the ESP32 into its bootloader through the programmer's web API
#     (POST /api/reset?boot=1). That is why platformio.ini sets
#     before_reset = no-reset: esptool must not reset it again.
#  3. Runs esptool through a small wrapper that makes pyserial's RFC2217 client
#     fast. Unpatched, pyserial re-sends every port setting each time esptool
#     changes the read timeout (twice per command) and polls for the answers
#     in 50 ms steps: about 300 ms lost per command, ~15 s on "Configuring
#     flash size" alone. The wrapper only re-sends settings when they change
#     and polls in 5 ms steps. esptool itself is not modified.
#
# Works with the stock espressif32 platform and with pioarduino.

Import("env")

import json
import os
import socket
import time
import urllib.request

DEFAULT_HOST = "espprog2.local"
FALLBACK_IP = "192.168.5.106"  # used only if the .local name does not resolve

# Runs in esptool's own process: patch pyserial's rfc2217 client, then start
# esptool. argv: the original upload command (python + esptool.py, or the
# esptool executable) followed by esptool's arguments.
WRAPPER = r'''
import os, sys, time

args = sys.argv[1:]
if args and os.path.basename(args[0]).lower().startswith("python"):
    args = args[1:]
tool, args = args[0], args[1:]

import serial.rfc2217 as rfc

class _FastTime:
    """time module for pyserial's rfc2217: same, but short sleeps."""
    def __getattr__(self, name):
        return getattr(time, name)
    @staticmethod
    def sleep(s):
        time.sleep(min(s, 0.005))

rfc.time = _FastTime()

_reconfigure = rfc.Serial._reconfigure_port

def _reconfigure_if_changed(self, *a, **kw):
    key = (id(self._socket), self._baudrate, self._bytesize, self._parity, self._stopbits)
    # Unchanged settings: nothing to tell the bridge. A write timeout still goes
    # through, so pyserial raises NotImplementedError as esptool expects.
    if self._write_timeout is None and getattr(self, "_espprog2_cfg", None) == key:
        return
    _reconfigure(self, *a, **kw)
    self._espprog2_cfg = key

rfc.Serial._reconfigure_port = _reconfigure_if_changed

pkg = os.environ.get("ESPPROG2_ESPTOOL_DIR", "")
for d in (os.path.dirname(os.path.abspath(tool)) if tool.endswith(".py") else "", pkg):
    if d and d not in sys.path:
        sys.path.insert(0, d)
try:
    import esptool
except ImportError:
    import subprocess
    print("espprog2: esptool not importable, running it unpatched (slower)")
    sys.exit(subprocess.call([tool] + args))

sys.argv = ["esptool"] + args
sys.exit(esptool._main())
'''


def programmer_host():
    name = env.GetProjectOption("custom_espprog2_host", DEFAULT_HOST)
    try:
        return socket.gethostbyname(name)
    except OSError:
        print("espprog2: %s does not resolve, using %s" % (name, FALLBACK_IP))
        return FALLBACK_IP


def espprog2_bootloader(source, target, env):
    host = programmer_host()
    base = "http://%s" % host
    with urllib.request.urlopen(base + "/api/status", timeout=5) as r:
        status = json.load(r)
    if status.get("uart", {}).get("busy") or status.get("job", {}).get("state") != "idle":
        env.Exit("ESP-Prog-2 is busy (another upload or job running) -- not uploading")
    req = urllib.request.Request(base + "/api/reset?boot=1", data=b"", method="POST")
    with urllib.request.urlopen(req, timeout=10) as r:
        r.read()
    print("ESP-Prog-2 %s: ESP32 reset into bootloader" % host)
    time.sleep(1)
    env.Replace(UPLOAD_PORT="rfc2217://%s:4000?ign_set_control" % host)


def install_wrapper():
    build_dir = env.subst("$BUILD_DIR")
    os.makedirs(build_dir, exist_ok=True)
    path = os.path.join(build_dir, "espprog2_esptool.py")
    with open(path, "w", encoding="utf-8") as f:
        f.write(WRAPPER)
    pkg = env.PioPlatform().get_package_dir("tool-esptoolpy") or ""
    env["ENV"]["ESPPROG2_ESPTOOL_DIR"] = pkg
    cmd = env.get("UPLOADCMD", "")
    if cmd and "espprog2_esptool.py" not in cmd:
        env.Replace(UPLOADCMD='"$PYTHONEXE" "%s" %s' % (path, cmd))


env["ENV"]["PYTHONIOENCODING"] = "utf-8"  # esptool's progress bar crashes a cp1252 console
install_wrapper()
env.AddPreAction("upload", espprog2_bootloader)
env.AddPreAction("uploadfs", espprog2_bootloader)
