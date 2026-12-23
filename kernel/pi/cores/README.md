# The queue between cores, on the Pi 3B+

An image for the Pi 3B+ that starts all four cores and passes numbers between them through the proven queue, `queue/`. The crate
gets to ARM64 through C, as [../../arm](../../arm/README.md) says. **The crate's Rattle source is proven, and the image is not.**

It has only been run in QEMU's model of the Pi 3B (`-smp 4`), never on a real Pi.

## What is proven, and what this image adds

`queue::put` and `queue::take` only compute. They get the two counters as plain numbers and give the new one back, since the
translator refuses atomics. The proofs say that the two steps are safe in any order, load by load and store by store, as long as
the memory behaves as one list of loads and stores in some order, and as long as only one core is the writer at a time.

Everything that makes that true on a processor is in `main.c`, in C that nobody proved, and follows NEos's `kernel.c`:

| In `main.c` | What it has to do | From NEos |
|---|---|---|
| `load`, `store` | Load and store a counter so that the other core sees the entry before it sees the counter that covers it. gcc makes `ldar` and `stlr` of them. | `__atomic_load_n`, and the lock's release |
| `spin_lock`, `spin_unlock` | Let one writer in at a time. The swap is `ldaxr` and `stlxr`. | `spin_lock`, unchanged |
| `cpu_wfe`, `cpu_sev`, `event_stream_on` | How a core waits for work or for room, and is woken. A missed wake costs at most 0.2 ms. | `cpu_wfe`, `cpu_sev`, `event_stream_on` |
| `qpush`, `qpop` | The order of the steps: load the other side's counter, call the proven step, store the own counter. | `qpush`, `qpop` |
| `start.S`, and the three writes at 0xe0, 0xe8, 0xf0 | Start cores 1 to 3 from the firmware's stub. | `arch_smp_start`, `secondary_start` |

## What it does

- On core 0 alone, with counters that are about to wrap: 512 entries fit and the next is refused, 512 come out in order, then nothing.
- Core 1 puts 100,000 numbers and core 2 takes them, **with no lock**. The counters wrap after the first 512. Each number has to
  be the one after the last.
- NEos's way: cores 0, 1 and 3 put 100,000 numbers each **under the queue's lock**, and core 2 takes them with `qpop`. Each core's
  numbers have to come out in the order in which that core put them, and 300,000 in all.

The text goes down the mini UART, and the last line is `PASS` or `FAIL`. The green light shows the same as in [..](../README.md).

| File | What it is |
|---|---|
| `main.c` | The glue in the table above, the three cases, the UART and the light. Unproven. |
| `start.S` | `../rattle/start.S`, with an entry for cores 1 to 3. |
| `expected.txt` | The serial text. |
| `build.sh` | Makes `kernel8.img`: MIR, then C, then gcc. It uses `../link.ld`. |
| `test.sh` | Boots it in QEMU and compares, and runs `../../queue/stress.sh`. |

## How to run it

    ./test.sh                # About 45 seconds.
    ./build.sh FOLDER        # Leaves FOLDER/kernel8.img, and the C in FOLDER/kernel.c.

`test.sh` checks these:

- The image's serial text is exactly `expected.txt`.
- An image whose translated `queue::put` lets a full ring take one more entry prints `FAIL`.
- An image whose writers leave the lock out (`-DTEST_NO_LOCK`) doesn't print `PASS`. Its proven code is unchanged: three writers at
  once are outside what the proof covers, and entries get lost. What is lost differs from run to run, and some runs never end.
- An image that gives `queue::put` a ring of 100 entries stops with `FAULT`.
- `../../queue/stress.sh`: the same answers as NEos's own `qpush` and `qpop` for 2,000,000 steps on one core, then threads on this
  computer (20,000,000 entries), on ARM64 in `qemu-aarch64`, and under gcc's thread sanitizer, and a changed translation that has
  to be noticed.

## What it leaves out

- **The MMU and caches are off.** ARM doesn't promise that `ldaxr` and `stlxr` work on such memory, so the lock here may fail on a
  real Pi. QEMU doesn't show that. NEos turns the MMU and caches on, on every core, before the first lock.
- QEMU runs the four cores as four threads of this computer, which orders memory more strictly than a Cortex-A53 does. So a
  missing barrier in `main.c` could pass here and fail on the board.
- Nothing is a call yet: an entry is a number. The loop, `whole/`, doesn't use the queue.
- Interrupts stay masked, as in NEos, and there is no timer but the event stream.
