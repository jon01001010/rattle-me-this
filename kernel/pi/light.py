"""light.py IMAGE FLASHES ON OFF PAUSE: times the green light in QEMU, and checks it. Times are in milliseconds."""
import re, socket, subprocess, sys, tempfile, time

image, (count, on, off, pause) = sys.argv[1], map(int, sys.argv[2:])
with tempfile.TemporaryDirectory() as folder:
    machine = subprocess.Popen(
        ["qemu-system-aarch64", "-M", "raspi3b", "-kernel", image, "-display", "none", "-serial", "null", "-serial", "null",
         "-monitor", f"unix:{folder}/monitor,server,nowait"])
    try:
        monitor = socket.socket(socket.AF_UNIX)
        while monitor.connect_ex(f"{folder}/monitor"):
            time.sleep(0.02)
        monitor.settimeout(5)

        def is_on():
            """Reads the pin's level from the GPIO registers."""
            monitor.sendall(b"xp /1wx 0x3f200034\n")
            text = b""
            while not (found := re.search(rb"3f200034: 0x([0-9a-f]{8})", text)):
                text += monitor.recv(4096)
            return bool(int(found[1], 16) >> 29 & 1)

        start = last = time.monotonic()
        state, spans = False, []
        while len(spans) < 1 + 2 * (count + 1) and last - start < 30:
            now = is_on()
            if now != state:
                moment = time.monotonic()
                spans.append(round((moment - last) * 1000))
                state, last = now, moment
            if time.monotonic() - start > 30:
                break
            time.sleep(0.005)
    finally:
        machine.kill()
        machine.wait()

# The dark start is a second for checking the timer, then three. After it come the flashes, and the last dark one of a group has the pause.
expected = [4000] + [on, off] * count + [on, off]
expected[2 * count] += pause
if count == 1:
    expected[-1] += pause
good = len(spans) == len(expected) and all(abs(it - want) <= (500 if i == 0 else 100)
                                           for i, (it, want) in enumerate(zip(spans, expected)))
print("measured", spans, "expected", expected, "ok" if good else "WRONG")
sys.exit(not good)
