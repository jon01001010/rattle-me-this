# The proven crates on the Pi 3B+

An image for the Pi 3B+ that runs the kernel's proven crates. They get to ARM64 through C, as [../../arm](../../arm/README.md) says, and
that page also says what stands between the proofs and this image. In short: **the crates' Rattle source is proven, and the image is
not.** The translator, gcc, the startup code and the loop in `demo.rt` are all unproven.

It has only been run in QEMU's model of the Pi 3B, never on a real Pi.

## What it does

`demo.rt` is a Rattle program with no `std`. It holds the tables, and calls the proven crates for every decision:

1. Two modules register with `registry::add_module`: `asks` and `maths`. A second `asks` is refused.
2. `maths` says that it provides `times`, with `route::declare`. Both become ready.
3. `asks` calls `times`. `route::send` refuses, since a fenced module sees nobody.
4. A module asks to trust `asks`. `route::trust` refuses. The person asks, and it accepts. The call is still refused, since `maths` is
   fenced. The person trusts `maths` too.
5. A call with three numbers is refused, since `times` takes two.
6. `asks` runs as NB bytecode in `machine::run`. It stores 6 in its memory, loads it, and calls `times` with it and 7. The interpreter
   stops with `Exit::Out`.
7. `route::send` routes the call by name to the function of `maths`. `maths` runs in `machine::run` in its own room and answers 42.
   `route::finish` closes the call.
8. `asks` goes on, adds 100, and ends with 142.

The text of all this goes down the mini UART, and the image compares it with `expected.txt`. The last line is `PASS` or `FAIL`, and the
green light shows the same as in [..](../README.md).

`expected.txt` is what the same `demo.rt` prints when Rattle's own compiler builds it for x86-64, with `demo_main.rt` around it.

| File | What it is |
|---|---|
| `demo.rt` | The demo. Unproven. |
| `demo_main.rt` | Runs it on this computer, to make `expected.txt`. |
| `expected.txt` | Its text. |
| `main.c` | The UART, the light, the tables' memory, `rt_fault`, and the call of `demo::run`. |
| `start.S` | `../start.S` with two changes: EL1 may use the floating-point registers, and the text to compare is `expected.txt`. |
| `build.sh` | Makes `kernel8.img`: MIR, then C, then gcc. It uses `../link.ld`. |
| `test.sh` | Boots it in QEMU and compares. |

## How to run it

It needs `rattle/build/rattle`, python3, `aarch64-linux-gnu-gcc` and `qemu-system-aarch64`.

    ./test.sh                # About 15 seconds.
    ./build.sh FOLDER        # Leaves FOLDER/kernel8.img, and the C in FOLDER/kernel.c.

`test.sh` checks four things:

- `expected.txt` is what Rattle's own build of `demo.rt` prints.
- The image's serial text is exactly `Booted at EL1`, then `expected.txt`, then `PASS`.
- An image whose translated `route::trust` no longer looks at who asks prints another text and `FAIL`.
- An image that gives `demo::run` a buffer of 100 bytes stops with `FAULT`, at the bounds check that the translated code keeps.

For a real Pi, put `kernel8.img` on the card with the firmware and `../config.txt`, as [..](../README.md) says. That has not been tried.

## What it leaves out

- `bridge` is not in the image. The two numbers of the call are plain numbers, and `demo.rt` copies them from one stack to the other.
- The modules' bytecode is two arrays in `demo.rt`. Nothing is loaded from a card.
- One core, at EL1, with the MMU and caches off, no interrupts and no timer. The modules are kept apart by the interpreter alone.
- The f32 words are in the image, and the demo's bytecode uses none of them.
