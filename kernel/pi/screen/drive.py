#!/usr/bin/env python3
"""Boots an image in QEMU's Pi 3B with no window and drives it as a person would, over the serial line, saving pictures on the way.

    drive.py IMAGE STEPS.txt [--log FILE] [--shots FOLDER] [--size WxH] [--usb] [--sd CARD [--keep]]

What the image writes to CARD goes nowhere, unless --keep is there.

STEPS.txt has one step a line (`#` starts a comment):

    wait TEXT [SECONDS]      wait until the serial line has said TEXT (after the last wait's place); default 120 s
    sleep SECONDS
    keys TEXT                send the bytes as keys; \\r \\n \\e \\t \\xNN and \\\\ are understood
    move X Y                 the pointer goes there (a mouse report, as input.c's `M` line)
    down | up                the left button; rdown | rup the right one
    click X Y                move, down, up
    drag X0 Y0 X1 Y1 [N]     move, down, N moves on the way (default 4), up
    wheel N                  the wheel turns N notches (negative: the other way)
    sync                     wait until the image has pumped the desktop twice after everything sent so far
    footer MODULE KEY        the image says the footer value on the serial line
    block MODULE NAME        the image says the data block's text on the serial line
    shot NAME                save the screen as FOLDER/NAME.png, and say its sum
    quit                     the image says its tables and stops
    qkey KEYS [MS]           (with --usb) a key through QEMU's own USB keyboard, by QEMU's names: a, ret, shift-a ...; held for
                             MS milliseconds (QEMU's default: 100)
    qmove DX DY | qbutton N  (with --usb) QEMU's own USB mouse: a move, and the buttons held (1 left, 2 middle, 4 right)
    qto X Y                  (with --usb) the USB mouse goes to the top left corner and from there to X Y, and the image is synced
    qclick X Y               (with --usb) qto, then the left button down and up

Every pointer step waits for a sync. The serial text goes to --log. The exit status is 0 if every `wait` saw its text."""
import os, socket, subprocess, sys, tempfile, time

def fnv(data):
    total = 2166136261
    for byte in data:
        total = ((total ^ byte) * 16777619) & 0xffffffff
    return total

class Machine:
    def __init__(self, image, log, size, usb, sd=None, keep=False):
        width, height = size.split("x")
        self.work = tempfile.mkdtemp()
        self.log_path = log
        self.log = open(log, "wb")
        self.text = b""
        self.seen = 0
        self.buttons = 0
        self.x = self.y = 0
        self.syncs = 0
        monitor = os.path.join(self.work, "monitor")
        serial = os.path.join(self.work, "serial")
        command = ["qemu-system-aarch64", "-name", "neos,debug-threads=on", "-M", "raspi3b", "-kernel", image, "-display", "none",
                   "-global", "bcm2835-fb.xres=" + width, "-global", "bcm2835-fb.yres=" + height,
                   "-monitor", "unix:%s,server,nowait" % monitor, "-serial", "null", "-serial", "unix:%s,server" % serial]
        if sd: command += ["-drive", "file=%s,if=sd,format=raw,snapshot=%s" % (sd, "off" if keep else "on")]
        if usb: command += ["-usb", "-device", "usb-kbd", "-device", "usb-mouse"]
        self.qemu = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.serial = self.connect(serial)
        self.serial.setblocking(False)
        self.calm()
        self.monitor = self.connect(monitor)
        self.monitor.setblocking(False)

    def calm(self):
        """The image runs on core 0. The other three spin in QEMU's own start code, so they get the least of the machine."""
        threads = "/proc/%d/task" % self.qemu.pid
        for _ in range(50):
            spinning = [t for t in os.listdir(threads) if open("%s/%s/comm" % (threads, t)).read()[:5] in ("CPU 1", "CPU 2", "CPU 3")]
            if len(spinning) == 3: break
            time.sleep(0.1)
        for t in spinning: os.setpriority(os.PRIO_PROCESS, int(t), 19)

    def connect(self, path):
        for _ in range(100):
            try:
                s = socket.socket(socket.AF_UNIX)
                s.connect(path)
                return s
            except OSError:
                time.sleep(0.1)
        raise SystemExit("QEMU did not open " + path)

    def read(self):
        try:
            while True:
                data = self.serial.recv(65536)
                if not data: break
                self.text += data
                self.log.write(data)
                self.log.flush()
        except BlockingIOError:
            pass
        try:
            while self.monitor.recv(65536): pass
        except (BlockingIOError, OSError):
            pass

    def wait(self, what, seconds=120.0):
        end = time.time() + seconds
        what = what.encode()
        while True:
            self.read()
            at = self.text.find(what, self.seen)
            if at >= 0:
                self.seen = at + len(what)
                return True
            if time.time() > end or self.qemu.poll() is not None: return False
            time.sleep(0.02)

    def send(self, data):
        self.serial.setblocking(True)
        self.serial.sendall(data)
        self.serial.setblocking(False)

    def glue(self, line):
        self.send(b"\x1c" + line.encode() + b";")

    def sync(self):
        self.syncs += 1
        self.glue("S %d" % self.syncs)
        return self.wait("sync %d:" % self.syncs, 300)

    def settle(self, dx, dy):
        self.ask("mouse_move %d %d" % (dx, dy))
        time.sleep(0.2)
        return all([self.sync() for _ in range(max(abs(dx), abs(dy)) // 127 // 2 + 2)])

    def report(self, wheel=0):
        self.glue("M %d %d %d %d" % (self.x, self.y, self.buttons, wheel))
        return self.sync()

    def ask(self, line):
        self.monitor.setblocking(True)
        self.monitor.sendall((line + "\n").encode())
        self.monitor.setblocking(False)

    def shot(self, path):
        ppm = os.path.join(self.work, "screen.ppm")
        if os.path.exists(ppm): os.remove(ppm)
        time.sleep(0.2)
        self.ask("screendump " + ppm)
        size = -1
        for _ in range(100):
            time.sleep(0.1)
            self.read()  # else QEMU waits for room for what the kernel says, which goes out byte by byte, and takes no picture
            if os.path.exists(ppm) and os.path.getsize(ppm) > 100:
                if os.path.getsize(ppm) == size: break
                size = os.path.getsize(ppm)
        from PIL import Image
        picture = Image.open(ppm).convert("RGB")
        picture.save(path, optimize=True)
        print("shot %s: sum %08x" % (os.path.basename(path), fnv(picture.tobytes())), flush=True)

    def stop(self):
        self.read()
        self.qemu.kill()
        self.qemu.wait()
        self.log.close()

def unescape(text):
    out, i = bytearray(), 0
    while i < len(text):
        c = text[i]
        if c == "\\" and i + 1 < len(text):
            n = text[i + 1]
            i += 2
            if n == "r": out.append(13)
            elif n == "n": out.append(10)
            elif n == "e": out.append(27)
            elif n == "t": out.append(9)
            elif n == "x": out.append(int(text[i:i + 2], 16)); i += 2
            else: out += n.encode()
        else:
            out += c.encode()
            i += 1
    return bytes(out)

def main():
    args = sys.argv[1:]
    image, steps = args[0], args[1]
    log, shots, size, usb, sd, keep = "drive.log", ".", "1024x768", False, None, False
    i = 2
    while i < len(args):
        if args[i] == "--log": log = args[i + 1]; i += 2
        elif args[i] == "--shots": shots = args[i + 1]; i += 2
        elif args[i] == "--size": size = args[i + 1]; i += 2
        elif args[i] == "--usb": usb = True; i += 1
        elif args[i] == "--sd": sd = args[i + 1]; i += 2
        elif args[i] == "--keep": keep = True; i += 1
        else: sys.exit("unknown option " + args[i])
    os.makedirs(shots, exist_ok=True)
    m = Machine(image, log, size, usb, sd, keep)
    good = True
    try:
        for raw in open(steps):
            line = raw.strip()
            if not line or line.startswith("#"): continue
            word, _, rest = line.partition(" ")
            rest = rest.strip()
            ok = True
            if word == "wait":
                parts = rest.rsplit(" ", 1)
                if len(parts) == 2 and parts[1].replace(".", "").isdigit(): ok = m.wait(parts[0], float(parts[1]))
                else: ok = m.wait(rest)
            elif word == "sleep":
                end = time.time() + float(rest)
                while time.time() < end: m.read(); time.sleep(0.05)
            elif word == "keys": m.send(unescape(rest))
            elif word == "move": m.x, m.y = map(int, rest.split()); ok = m.report()
            elif word in ("down", "up", "rdown", "rup"):
                bit = 1 if word in ("down", "up") else 2
                m.buttons = m.buttons | bit if word.endswith("down") else m.buttons & ~bit
                ok = m.report()
            elif word == "click":
                m.x, m.y = map(int, rest.split())
                ok = m.report()
                m.buttons |= 1; ok = m.report() and ok
                m.buttons &= ~1; ok = m.report() and ok
            elif word == "drag":
                n = list(map(int, rest.split()))
                count = n[4] if len(n) > 4 else 4
                m.x, m.y = n[0], n[1]
                ok = m.report()
                m.buttons |= 1; ok = m.report() and ok
                for k in range(1, count + 1):
                    m.x = n[0] + (n[2] - n[0]) * k // count
                    m.y = n[1] + (n[3] - n[1]) * k // count
                    ok = m.report() and ok
                m.buttons &= ~1; ok = m.report() and ok
            elif word == "wheel": ok = m.report(int(rest))
            elif word == "sync": ok = m.sync()
            elif word == "footer": m.glue("G " + rest); ok = m.wait("footer " + rest, 30)
            elif word == "block": m.glue("B " + rest); ok = m.wait("block end", 30)
            elif word == "shot": m.read(); m.shot(os.path.join(shots, rest + ".png"))
            elif word == "quit": m.glue("Q"); ok = m.wait("SCRIPT DONE", 60)
            elif word == "qkey":
                m.ask("sendkey " + rest)
                parts = rest.split()
                time.sleep(0.2 + (int(parts[1]) / 1000 if len(parts) > 1 else 0))
            elif word == "qmove": m.ask("mouse_move " + rest); time.sleep(0.1)
            elif word == "qbutton": m.ask("mouse_button " + rest); time.sleep(0.1)
            elif word in ("qto", "qclick"):
                # QEMU adds a move to the one before it while that one still waits to be read (at most 127 a report), so the
                # way to the corner has to be read before the next move is made.
                ok = m.settle(-3000, -3000) and m.settle(*map(int, rest.split()[:2]))
                if word == "qclick":
                    m.ask("mouse_button 1"); time.sleep(0.3)
                    m.ask("mouse_button 0"); time.sleep(0.3)
                    ok = m.sync() and ok
            else: sys.exit("drive.py: not understood: " + line)
            if not ok:
                print("drive.py: this step did not finish: " + line, flush=True)
                good = False
                break
    finally:
        m.stop()
    return 0 if good else 1

if __name__ == "__main__":
    sys.exit(main())
