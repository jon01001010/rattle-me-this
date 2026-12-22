# Booting on the Pi 3B+

This boots, runs the call gate's 1,008 cases on the board, and compares each answer with `../reference/answers.txt`.
**The gate here is still the C from `../reference`. Nothing is proven.** It is to be replaced by the Rattle version.

**Status: it passes in QEMU's `raspi3b`. It has not run on a real board.**

```sh
./test.sh         # boots a good kernel in QEMU, and two broken ones that have to be noticed
./build.sh out    # writes out/kernel8.img
```

They need `gcc-aarch64-linux-gnu` and `qemu-system-arm`.

## On the board

1. Use a spare microSD card, so that nothing on a card you need is lost. Write Raspberry Pi OS Lite (64-bit) to it with Raspberry
   Pi Imager. This gives it the Pi's own boot files.
2. On its small `bootfs` partition, replace `kernel8.img` with ours, and `config.txt` with the one here.
3. Put it in the Pi and turn it on. The screen shows nothing of ours. The green light has the result.

| Green light, after flickering while the card is read | Means |
|---|---|
| Dark for about 4 seconds, then one second on, one second off | All cases passed |
| 3 flashes, then 2 seconds dark, again and again | A case failed |
| 5 flashes, then 2 seconds dark, again and again | The processor reported an error |
| Anything else | It didn't get that far |

The times come from the Pi's system timer, which runs at 1 MHz whatever the processor's speed. `test.sh` measures them in QEMU.
The text on the serial cable also says how long a second was by the processor's own timer.

A serial cable shows the text too, and is needed to find out why it failed. **It has to be a 3.3 V one, since 5 V can damage the Pi.** Use 115200 baud.

| Cable | Pi header |
|---|---|
| GND | Pin 6 |
| RX | Pin 8 |
| TX | Pin 10 |
| Power | Leave it unconnected |

## What is here

Core 0 drops from EL2 to EL1, clears its memory, and starts the mini UART. The other cores sleep. The MMU, caches, interrupts and
timer interrupt aren't set up yet. An exception is reported and ends the run.
