#!/usr/bin/env python3
"""Boot the image headless and save one PPM frame per second.

The QNX console is a VGA text console, so the QEMU monitor's screendump
is the cheapest way to record what the target is showing. Frames land in
img/ and can be assembled into a video with ffmpeg.
"""
import os
import socket
import subprocess
import sys
import time

img = sys.argv[1]
out = sys.argv[2]
seconds = int(sys.argv[3])
interval = float(sys.argv[4]) if len(sys.argv) > 4 else 1.0
sock_path = "/tmp/rtprobe-mon.sock"
if os.path.exists(sock_path):
    os.unlink(sock_path)
os.makedirs(out, exist_ok=True)

args = [os.environ.get("QEMU", "qemu-system-x86_64")]
args += os.environ.get("QEMU_EXTRA", "").split()
args += ["-smp", "1", "-m", os.environ.get("MEM", "512"), "-kernel", img,
         "-display", "none", "-monitor", "unix:%s,server,nowait" % sock_path]
qemu = subprocess.Popen(args)
time.sleep(1.0)
s = socket.socket(socket.AF_UNIX)
s.connect(sock_path)
s.settimeout(10)

for i in range(seconds):
    path = os.path.join(out, "frame%04d.ppm" % i)
    s.sendall(("screendump %s\n" % path).encode())
    time.sleep(interval)

s.sendall(b"quit\n")
time.sleep(0.5)
qemu.terminate()
qemu.wait(timeout=15)
print("frames written to", out)
