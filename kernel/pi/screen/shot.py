#!/usr/bin/env python3
"""Boots an image in QEMU's Pi 3B with no window, waits for a line on the serial line, and saves the screen as a PNG.

    shot.py IMAGE OUT.png [--until TEXT] [--timeout SECONDS] [--log FILE] [--size WxH]

The serial text goes to --log (default OUT.png + ".log"). The exit status is 0 if TEXT came, 1 if not (the picture is saved anyway).
It prints a sum of the picture, worked out as the image works out the sum of what its modules drew."""
import os, socket, subprocess, sys, tempfile, time

def main():
    args = sys.argv[1:]
    image, out = args[0], args[1]
    until, timeout, log, size = "DONE", 120.0, out + ".log", "1024x768"
    i = 2
    while i < len(args):
        if args[i] == "--until": until = args[i + 1]
        elif args[i] == "--timeout": timeout = float(args[i + 1])
        elif args[i] == "--log": log = args[i + 1]
        elif args[i] == "--size": size = args[i + 1]
        else: sys.exit("unknown option " + args[i])
        i += 2
    width, height = size.split("x")
    work = tempfile.mkdtemp()
    monitor = os.path.join(work, "monitor")
    ppm = os.path.join(work, "screen.ppm")
    open(log, "wb").close()
    qemu = subprocess.Popen([
        "qemu-system-aarch64", "-M", "raspi3b", "-kernel", image, "-display", "none",
        "-global", "bcm2835-fb.xres=" + width, "-global", "bcm2835-fb.yres=" + height,
        "-monitor", "unix:%s,server,nowait" % monitor, "-serial", "null", "-serial", "file:" + log,
    ], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    came = False
    try:
        end = time.time() + timeout
        while time.time() < end and qemu.poll() is None:
            if until.encode() in open(log, "rb").read():
                came = True
                break
            time.sleep(0.2)
        time.sleep(0.3)
        s = socket.socket(socket.AF_UNIX)
        s.connect(monitor)
        s.sendall(("screendump %s\n" % ppm).encode())
        for _ in range(50):
            time.sleep(0.1)
            if os.path.exists(ppm) and os.path.getsize(ppm) > 100: break
        time.sleep(0.3)
        s.close()
    finally:
        qemu.kill()
        qemu.wait()
    from PIL import Image
    picture = Image.open(ppm).convert("RGB")
    picture.save(out, optimize=True)
    os.remove(ppm)
    # The same sum that the image prints of its canvas (canvas.c), and how many pixels are not the colour of the first.
    data = picture.tobytes()
    total = 2166136261
    for byte in data:
        total = ((total ^ byte) * 16777619) & 0xffffffff
    first = data[0:3]
    varied = sum(1 for at in range(0, len(data), 3) if data[at:at + 3] != first)
    print("screenshot: %d pixels differ from the first, sum %08x" % (varied, total))
    return 0 if came else 1

if __name__ == "__main__":
    sys.exit(main())
