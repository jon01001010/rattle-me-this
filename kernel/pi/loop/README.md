# The kernel's loop on the Pi 3B+

An image for the Pi 3B+ that runs the proven loop, `whole/`, with all that it decides through: the gate, the clamps, the routing, the
interpreter, the bridge and the modules' memory. They get to ARM64 through C, as [../../arm](../../arm/README.md) says. **The crates' Rattle source
is proven, and the image is not:** the translator, gcc, the startup code and `tied.rt` are unproven.

It has only been run in QEMU's model of the Pi 3B, never on a real Pi.

## What it does

`tied.rt` fills the tables with four small modules, and gives each case to the loop. Unlike [../rattle](../rattle/README.md), it carries
no numbers itself and starts no interpreter: `whole::start`, `turn`, `resume` and `drive` do all of it.

- A calls B by name, and B calls back into A. The same again with 12 steps at a time, so that it pauses with a call open and goes on.
- A and B each write address 16 of their own memory. Each then has its own value there, and C has nothing.
- A may make one call a second and makes two: the second gives it -1, and it goes on.
- C is fenced and calls B: nobody provides that for it.
- B's function divides by 0: A stops too, and no call stays open.
- A and B call each other without end: it stops at 32 deep.
- A calls a function of the native module: the loop hands it out, and takes the answer back.
- Then A calls B again, and it works as at first.
- A hands B a text, and B reads it in its own bridge. A hands B room, and B's four bytes arrive in A.
- A text outside A's memory is refused: A gets -1 and goes on.
- B, with A's text, calls A, which hands B another text: the second lies above the first. With B's bridge full, that call gets -1.

The text goes down the mini UART, and the image compares it with `expected.txt`. The last line is `PASS` or `FAIL`, and the green light
shows the same as in [..](../README.md). `expected.txt` is what the same `tied.rt` prints when Rattle's own compiler builds it for
x86-64, and the same as `../../reference/whole.txt`.

| File | What it is |
|---|---|
| `tied.rt` | Fills the tables and writes the text. Unproven. |
| `tied_main.rt` | Runs it on this computer. |
| `expected.txt` | Its text. |
| `main.c` | The UART, the light, the tables' memory, `rt_fault`, and the call of `tied::run`. |
| `build.sh` | Makes `kernel8.img`: MIR, then C, then gcc. It uses `../link.ld` and `../rattle/start.S`. |
| `test.sh` | Boots it in QEMU and compares. |

## How to run it

    ./test.sh                # About 40 seconds.
    ./build.sh FOLDER        # Leaves FOLDER/kernel8.img, and the C in FOLDER/kernel.c.

`test.sh` checks four things:

- `expected.txt` is what Rattle's own build of `tied.rt` prints, and what the loop's own run test prints.
- The image's serial text is exactly `Booted at EL1`, then `expected.txt`, then `PASS`.
- An image whose translated `clamp::enter` stops at 20 deep, where the source says 32, prints another text and `FAIL`.
- An image that gives `tied::run` a buffer of 100 bytes stops with `FAULT`.

## What it leaves out

- The modules' bytecode is written by `tied.rt`. Nothing is loaded from a card, and nothing is parsed.
- The native module's function does nothing but give the number back to the text.
- One core, at EL1, with the MMU and caches off, no interrupts and no timer.
