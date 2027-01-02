# A desktop that moves: NEos's own modules on the new kernel

A Raspberry Pi 3B image that boots in QEMU and shows a desktop that can be used: the clock ticks, the pointer moves, windows take
the focus, are dragged, opened and closed, the terminal answers what is typed, and a program written in NEos's IDE runs in a window of
its own. The desktop is NEos's: the `.nb` files in
`modules/` are byte for byte the files of NEos's `modules/`. They run on the proven crates: `built` reads them, `whole` runs every
step of them and every call between them, and `hardware` decides what the USB driver module may do to the machine.

**Nothing in this folder is proven.** Everything here is glue in C around the proven crates, written to get a picture that moves,
and checked only by booting it and looking. It runs in QEMU, and starts on a real Pi 3B+ (below).

## The kernel has no modules

`scripts/card.txt` builds the kernel, 0.24 MB. As in NEos, no module is in it: `card.c` reads every `.nb` file of the SD card's folder
`modules` at the start, in NEos's order, and the proven crate `parse` makes each one's bytes on the device. The card's drivers and the
FAT reader are NEos's own files, unchanged (`neos/pi_*.c`, `neos/fat_boot.c`; they are not proven). Writing
is in `save.c`. A file that can't be parsed is named and left out. Without a card, or without the folder, the screen says so.

    ./build.sh OUT scripts/card.txt
    ./mkcard.sh card.img FOLDER_WITH_NB_FILES [MB]          # a card for QEMU. Needs dosfstools and mtools
    qemu-system-aarch64 -M raspi3b -kernel OUT/kernel8.img -drive file=card.img,if=sd,format=raw -serial null -serial stdio

With the 261 modules of NEos's card, 52.8 MB of text, QEMU reads for 28 seconds and shows the desktop after 51. NEos reads only the top
of a file whose module waits for its first call. This kernel still reads all of it: 80.7 MB in 39 seconds with the 320 modules of
2027-01-02. On a Pi, NEos's driver reads more quickly since that day, if the card proves at the start that it can (the line `card: 32 KB`
in the log); that is not seen on a Pi yet.

**Memory.** The kernel's tables and the texts take 556 MB, and modules' memory 256 MB (`FRAMES` in `glue.h`), which ends at 811 MB; the
screen's own part begins at 944.

The other scripts name modules, and those are built into the image. That is for the tests only.

## What a step costs

The interpreter is `machine::run`. A step took about 440 instructions, and takes about 81 now (counted in QEMU on the checker's init).
Two things did it, and what the modules do is the same, step for step:

- `machine::stay`, proven like the rest, goes on inside one function without looking the function, its locals and its blocks up again.
- `clang` compiles the translated crates. `gcc` leaves in most of the copies that the translation makes. Without clang, `build.sh`
  takes gcc and says so.

This decides whether a USB keyboard works on a real Pi. Its keyboard hangs behind a hub that wants to be asked for its answer within a few
eighths of a millisecond. The module takes about 2,100 steps for that. At the old speed a real Pi found the keyboard and never got a key
(39,497 of 39,499 reads given up). **Whether the new speed is enough is not known yet:** QEMU has no such hub.

![the terminal has answered `help` and `count`](shots/17_terminal_count.png)

## Run it

    ./run.sh [live|usb]                   # for a person: builds, and opens QEMU's window (below)
    ./build.sh OUT [scripts/NAME.txt]     # OUT/kernel8.img
    ./shot.sh [NAME] [OUT.png]            # builds scripts/NAME.txt, boots it in QEMU, saves the screen, prints the serial text
    ./drive.py IMAGE STEPS [--usb] ...    # boots an image without a window and drives it: keys, pointer, pictures on the way
    ./test.sh [PART...]                   # boots six images and checks them (below). Parts can run at the same time.

They need `aarch64-linux-gnu-gcc`, `clang`, `qemu-system-aarch64`, a `gcc` for this computer, `python3` with Pillow, and the Rattle compiler
that `../../arm/mir.sh` uses. The screen is 1024x768 (`SCREEN_W`, `SCREEN_H` for `build.sh` and `run.sh`, `--size` for `shot.py`
and `drive.py`).

To measure the USB timing on a real Pi, build with `-DMETER` (`meter.c`): five lines, which the terminal's `read meter` prints (with
`-DMETER_SHOWN` they are drawn over the screen's top twice a second, which itself takes time between two polls), say how long the hub waits for
each answer, how much of that is the kernel's round, and what the processor did meanwhile. QEMU has no split transactions, so there the lines
stay at 0; `-DMETER_TEST` counts QEMU's plain reads instead, which only shows that the counting works. `-DUSB_NO_SLEEP` leaves out the sleep
between polls while a keyboard or a mouse is there. Both are off unless asked for. On a Pi 3B+ the reads that were given up went from 94 of 100 to 15 with them and a faster interpreter.
`-DNATIVE` runs modules as ARM64 machine code (the crate `native`, and `native.c` here); `-DNATIVE_SAYS` names each module that stays
interpreted, and why. `KERNEL_FLAGS="-DNATIVE" ./test.sh` runs the tests with it. Counted in QEMU, the first picture then takes 252
million instructions and not 782; a call of a native function still costs about 1,500, and that is most of what is left. On a Pi 3B+
typing and the pointer were right with it (card 10), which they were not quite before.
`-DPUMP_SAYS` says a line for each pump that had a key or a pointer event; on a Pi the serial line takes about 8 ms for it.
`-DUSB_BETWEEN` asks the USB module from inside a pump too, each time the module that runs asks for a native function and 120
microseconds have passed (`usb_between` in `usb.c`). A pump that draws takes milliseconds, and the hub keeps an answer for a quarter of
one. NEos has other cores for the drawing; this kernel has one. `read MOD` in the terminal works for every module: `host_mod_lines` and
`host_mod_line` are no longer stubs.

A script (`scripts/NAME.txt`) says which modules the image carries and what it does with them: `module PATH`, `init` (start the
modules as NEos starts them), `call NAME [numbers, "texts", W, H]`, `wait MS`, `say TEXT`, and `loop [MS]` (pump the desktop as
NEos's kernel does, for that long or for ever).

### For a person

    ./run.sh live     # the keyboard is this terminal: what is typed here goes down the serial line as keys. No mouse.
    ./run.sh usb      # click into QEMU's window: its keyboard and mouse are QEMU's USB keyboard and mouse. The terminal works too.

which is, after `./build.sh OUT scripts/usb.txt`:

    qemu-system-aarch64 -M raspi3b -kernel OUT/kernel8.img -global bcm2835-fb.xres=1024 -global bcm2835-fb.yres=768 \
        -serial null -serial mon:stdio -usb -device usb-kbd -device usb-mouse

(`live`: `scripts/live.txt`, and without the last three words.) Ctrl-A x ends QEMU. With `usb`, the keyboard is found 6 to 6.5
seconds after the start: NEos waits 4 seconds before it starts USB, and finding the hub, the keyboard and the mouse takes the rest.
The serial line says a line for each pump that took a key or a click, with its steps and milliseconds. QEMU's window itself was
not opened where this was written, which has no screen: the same command line was run with `-display none`, and the pictures
below were taken through QEMU's monitor.

## The three rungs

### 1. The loop

`loop.c` pumps as NEos's `init/kernel_main.c` does: call `desktop_pump`, copy what was drawn to the screen, sleep until a key or
a pointer event comes or the milliseconds that the pump answered have passed (at most 60000), and again. It sleeps as NEos does:
the processor's timer is set and a `WFI` waits for it, 10 ms at a time while it looks for input. `shots/10_clock_a.png` and
`shots/10_clock_b.png` are three seconds apart.

A pump in which nothing changed takes 1,348 steps and 1 ms. One that draws the clock's and sysinfo's new second takes 62,000 steps
and 35 ms. As in NEos, changed modules are saved to the card once the keyboard has been quiet for 1.5 seconds (`save.c`;
`../../ARCHITECTURE.md`, "Writing the card"). An image that carries its modules has no card, and saves nothing.

### 2. Keys and a pointer over the serial line: A STAND-IN

What the modules see is NEos's, exactly: `host_key_poll` with NEos's decoding of the ESC sequences, `host_pointer`,
`host_pointer_event` with NEos's queue of 32, `host_person_done`, `host_input_stat` (`input.c`, copied from NEos's
`host/host_sys.c`, `host/host_time.c` and the pointer's bookkeeping in `init/kernel_main.c`).

**Where they come from is a stand-in.** NEos takes keys from the serial line too, so that half is NEos's own way. The pointer is
not: NEos has no pointer over the serial line. Here the byte 0x1C starts a line for the glue, which ends at `;`, and
`M X Y BUTTONS WHEEL` is what a mouse driver would say. It goes into NEos's `pointer_set` as the USB mouse's report does. The other
lines are for tests: `S N` (pump twice and say so), `G MODULE KEY` (say a footer value), `B MODULE BLOCK` (say a data block),
`Q` (say the tables and stop). `drive.py` sends them.

The pointer on the screen is NEos's way too, and it is the one thing on the screen that no module's call drew: NEos's kernel asks
the module that has `pointer_shape` for the shape (rows of text in the `pointer` module's data block) and puts it over the
finished screen, never into the canvas. `loop.c` does the same.

`scripts/tour.steps`, with `scripts/live.txt`:

| picture | what was done | what it shows |
|---|---|---|
| `shots/10_clock_a.png`, `10_clock_b.png` | nothing, for three seconds | the clock, sysinfo's uptime: three seconds on |
| `shots/11_pointer.png`, `11_pointer_moved.png` | the mouse reports 300, 300 and then 640, 420 | the pointer appears, and moves |
| `shots/12_bar_clock_focused.png` | a click on the bar's "clock" button | the clock has the focus: its frame glows, its button is blue |
| `shots/13_todo_dragged.png` | todo's title dragged by 120, -104, in four moves | the window is there; its footer's x, y went from 133, 473 to 253, 369 |
| `shots/14_calc_opened_6x7.png` | a click on the calc icon, then `6*7` and Enter | calc is open and shows `6 * 7 = 42` |
| `shots/15_launcher.png` | a click on the NEos badge | the launcher's list of all 28 modules |
| `shots/16_terminal_help.png` | Esc, a click in the terminal, `help` and Enter | the terminal module's answer |
| `shots/17_terminal_count.png` | `count` and Enter | `29`: the 28 modules and the native one |
| `shots/18_terminal_wheel.png` | the wheel, three notches | the terminal scrolled back to its first line |
| `shots/19_two_closed.png` | clicks on the x of the clock and of sysinfo | both are closed; the bar shows the keys' hints |

`shots/19_tour.serial.txt` is the serial text of that run. What each cost, from it (QEMU on one core of the computer that built it;
MMU and caches on, which QEMU does not feel):

| | steps | ms |
|---|---|---|
| a pump in which nothing changed | 1,348 | 1 |
| a pump that draws a new second | 62,000 | 35 |
| a mouse press that changes the focus (everything is drawn again) | 117,000 to 146,000 | 100 to 230 |
| a mouse release | 1,400 | 1 |
| a move while dragging | 1,477 | 1 to 2 |
| a key typed into the terminal, notes or calc | 1,800 to 4,300 | 1 to 5 |
| `help` and Enter (5 keys, 18 lines printed and drawn) | 322,000 to 393,000 | 140 to 230 |
| `count` and Enter (6 keys) | 422,858 | 179 |
| the wheel, three notches | 118,826 | 57 |

A lone Esc is known as one only after a quarter of a second, and NEos's loop does not sleep while it waits to know: it pumps about
400 times in that time, here as in NEos.

### 3. A real keyboard and mouse: NEos's USB driver module, unchanged

On its exo kernel NEos has no USB driver in the kernel. The driver is a module, `usb.nb`: CherryUSB and NEos's keyboard and mouse
glue, translated from C to NB, 1.3 MB of text. `scripts/usb.txt` carries it as the 29th module, and it works: it brings up the
Pi's USB controller in QEMU, finds QEMU's hub, USB keyboard and USB mouse, and reads their reports.

- The module reaches the hardware only through seven native functions: `host_mmio_read`, `host_mmio_write`, `host_mmio_wait`,
  `host_dma_open`, `host_dma_put`, `host_dma_get`, `host_fw_prop` (`usb.c`). Each asks **the proven crate `hardware`** whether the
  module's own footer allows it (`mmio: 3F980000 3F990000`, `dma: 262144`, `dma_regs: 3F980514 20 10`, `fw_tags: 28001`), and does
  what the crate orders: `is_given`, `write`, `wait`, `firmware`, `area_for`, `may_move`, `take`, `first`. The kernel's own list of
  registers that hold a transfer is the controller's sixteen channels (address register, size register, the size's 19 bits). In
  a whole run the module made 56,301 reads, 60,851 writes, 2,007 waits and 7,336 copies to and from its transfer area, and **none
  was refused**. The crate is stricter than NEos in three places (`../../README.md`, "The hardware check"), and the unchanged
  driver stays inside all three.
- The kernel's side is NEos's `drivers/usb/usb_call.c` and the `usb_getc` and `mouse_poll` of `init/kernel_main.c`, copied: one
  call of the module by name for each poll, and keys and the pointer made of what it hands back, with NEos's key map.
- `usb.nb` is the only module whose `init` copies its C data into place itself: 12 data blocks, 896,821 steps.

`scripts/usb.steps`, with `scripts/usb.txt` and `drive.py --usb`, which moves QEMU's own mouse and presses QEMU's own keys through
QEMU's monitor. Nothing but the test's questions goes over the serial line:

| picture | what was done | what it shows |
|---|---|---|
| `shots/20_usb_before.png` | nothing | the desktop before USB is up; sysinfo says "usb keys starting" |
| `shots/21_usb_pointer.png` | the USB mouse moved to 300, 300 | the pointer; sysinfo says "usb keys ok", "usb mouse ok" with the reports counted |
| `shots/22_usb_clock_focused.png` | a click on the bar's "clock" button | the clock has the focus |
| `shots/23_usb_typed_count.png` | a click in the terminal, `count` and Enter on the USB keyboard | `30`: one module more |
| `shots/24_usb_calc.png` | a click on the calc icon, `6`, Shift-`8`, `7`, Enter | `6 * 7 = 42` |
| `shots/25_usb_two_closed.png` | clicks on the two x | both closed |

`shots/25_usb.serial.txt` is the serial text of that run, with the driver's own lines (`[module usb] ...`).

**How fast.** The first `usb_kbd_init` and `usb_mouse_init` take 288,385 and 474,272 steps, and 0.8 and 1.0 seconds, most of it
the driver's own waits for the hub. The keyboard is found 6.2 to 6.6 seconds after the start, 4 of which are NEos's wait before it
starts USB. After that the kernel polls as NEos does, the keyboard and the mouse once in each 10 ms slice of its sleep. One poll is
12,300 steps and 7 to 10 ms here (it depends on how busy the computer under QEMU is), so the two polls and the slice make a round
of 24 to 30 ms: the keyboard and the mouse are looked at 33 to 42 times a second, where NEos, whose modules are machine code,
looks 100 times. It is enough for keys and clicks: the 10
keys and 5 clicks of the test all arrived, and the pointer follows. It is not enough for a quick Shift: NEos's kernel takes Shift
from the last report of a poll, and at this pace the report that lets Shift go can be read in the same poll as the key's. Shift-8
held for 0.1 s gave `8`, and held for 0.4 s gave `*`, which is what the test does. A pump with one key takes about 42,000 steps and 28 ms, of which 25,000 steps are
the two polls inside `host_key_poll`.

**On a real Pi 3B+ (2026-12-24).** The full image with 259 modules started on the device: every module loaded and every init ran. The
desktop's first pump then never ended, and the screen went black. The cause that gives the same two pictures in QEMU: the serial
line's RX pin had no pull-up, and without a cable it feeds noise in as key presses. Now it has one, as in NEos. One pump takes at
most 1024 keys, a pump that is cut off is not shown, the USB module is only called between pumps, and the last two lines of the log
are over the screen's top for two minutes. The second image showed the
desktop on the device, with the clock running. It found the keyboard and the mouse, and got nothing from them (above).

**The MMU and the caches.** `mmu.c` turns them on at the start, as NEos's `arch/arm64/mmu.c` does (the same table: RAM cached,
peripherals as device memory, the framebuffer uncached, the mailbox's and the transfer area's bytes written out of the cache
before the firmware or the controller reads them). `MMU=0 ./build.sh ...` leaves them off. **In QEMU there is no gain to report:**
QEMU has no caches, and the same run took the same time both ways (a poll 16.8 ms on and 15.9 ms off on a busy computer, the
modules' start 1,151 and 1,155 ms). On a real Pi the caches are what makes it tens of times faster, by NEos's own notes.

## What `test.sh` checks

- `gfx`: its picture has the sum kept in `test.sh`.
- `desktop`: every call finishes, the picture is not blank and has text.
- `live` with `tour.steps`: the clock's window differs between the two pictures three seconds apart; the pointer's white is where
  the reports put it, and gone from where it was; the bar's clock button turns blue with the click; todo's footer moves by exactly
  the drag; calc's footer `open` goes from 0 to 1 and a window is drawn; the terminal's block has the answers to `help` and
  `count`; the wheel changes the terminal's picture; the x closes the clock.
- `usb` with `usb.steps`: the module finds the keyboard and the mouse; nothing was refused; the pointer follows the USB mouse; the
  click gives the focus; the line typed on the USB keyboard is answered.
- `ide` with `ide.steps`: a program is typed in the IDE. RUN shows its moving picture in a window of its own, RUN again replaces it and
  leaves the tables as full as before, one module more than there is room for is refused, STOP gives back all that it took, the name
  of a kept module and a wrong program are refused, SAVE keeps it, and it opens again from the list of examples.
- In all five, no call fails, and the sum that the image says of what it shows is the sum of the last screenshot.

## The first pictures

Each is a screenshot of QEMU's screen. One module, or one group that only works together, was added at a time.

| picture | script | what was added |
|---|---|---|
| `shots/1_pattern.png` | (`pattern.c`, no module) | the framebuffer, with a test pattern drawn in C |
| `shots/2_gfx_demo.png` | `gfx` | `gfx_demo`: NEos's smallest module that draws |
| `shots/3_desktop_wallpaper.png` | `step1` | `cas10`, `register`, `wallpaper`, `desktop` |
| `shots/4_taskbar.png` | `step2` | `button`, `taskbar` |
| `shots/5_window_clock_icons.png` | `step3` | `pointer`, `scroller`, `frame`, `icon`, `winedit`, `clock` |
| `shots/6_sysinfo.png` | `step4` | `sysinfo` |
| `shots/7_terminal_no_field.png` | `step5` | `terminal` |
| `shots/8_terminal_todo.png` | `step6` | `field`, `list`, `progress`, `confirm`, `todo` |
| `shots/9_desktop.png` | `desktop` | `launcher`, `openlist`, `folder`, `source`, `screenfit`, `settings`, `notes`, `calc`, `doc` |

Pictures 1 to 8 are from before there was input: `host_pointer` and the others were stubs then. `shots/9_desktop.serial.txt` is the
serial text of the ninth as it is now.

**The terminal's window is not empty by a fault.** NEos's terminal shows its history and then its edit line. `term_init` starts
with no history, nothing in NEos prints into the terminal at the start, and an empty edit line is the cursor mark alone, which
`winedit` draws as the orange bar. That bar is all NEos's terminal shows before the first key, and it is what ours shows. No
module or service is missing for it: `field`, which makes the edit line, is carried. With a line typed, it answers.

## What is real

- The modules: 28 of NEos's, unchanged, and `usb.nb` as the 29th in the `usb` image, or `checker.nb` and `ide.nb` in the `ide` image. Their text is in the image, and beside it
  the NBW1 bytes that NEos's own parser and bytecode maker (`tool/`, copied from NEos's `nb/`) made of that text on the computer
  that built the image.
- Reading the bytes (`built::read`, `built::lay`), every step of every module, every call between modules with its texts
  carried across the bridge, the modules' memory, and the decision on every register, transfer and firmware request of a driver
  module (`hardware`): the proven crates, translated to C by `../../arm/mir2c.py`.
- The drawing: `neos/draw_shapes.c` is NEos's file, and the raster in `canvas.c` is copied from NEos's `host/host_draw.c`. With `draw.nb`
  loaded that module draws, as in NEos; without it `neos/draw_shapes.c` does (`../../ARCHITECTURE.md`, "Drawing").
  The font is NEos's 8x16 one, with its notice (`neos/font_8x16.NOTICE.txt`).
- The start of the modules (`init`): as NEos's `shell_init_modules`, with NEos's `register` and `cas10` modules handing out
  the shared footer defaults.
- The loop, the sleep, the keys' decoding, the pointer's queue and picture, the USB polls and the key map: NEos's code, copied.
- These native functions, written after NEos's: all `host_draw_*`; `host_time_ms`, `host_time_us`; `host_print*` (to the
  serial line); `host_cas10_num`, `_str`, `_get`, `_has`, `_count`, `_key`, `_val`, `_set`, `_put`, `_default` and
  `host_cas9_get`, which read each module's own footer and header from its text; `host_data_read`, `_size`, `_read_at`,
  `_write`; `host_dirty_seq`; `host_kmod_count`, `_name`, `host_kfn_count`, `_name`; `host_providers`, `host_mod_domain_of`,
  `host_call`, `host_call_ok`; `host_screen_stat`; `host_key_poll`, `host_person_done`, `host_pointer`, `host_pointer_event`,
  `host_input_stat`; `host_load_source`, `host_run_source`, `host_replace_source`, `host_load_last`, `host_mod_unload` (`source.c`);
  `host_post`, `host_mod_trust`, `host_mem_copy`, `host_random`, `host_kmod_index`, `host_kfn_params`; `host_mmio_read`, `_write`, `_wait`, `host_dma_open`, `_put`, `_get`, `host_fw_prop`, `host_mem_of`.

`host_input_stat` gives what NEos gives where this image has it: the serial bytes read as keys (4), the stand-in's pointer reports
(7), and with the USB module its state and counters as NEos fills them. Without the USB module it says "USB not started" (-99)
for ever, where NEos would say "looking". The firmware's power flags (15) are not read: it says 0, which sysinfo shows as "ok".

## Programs from the IDE

`source.c` follows NEos's `shell_host.c`. RUN, SAVE and STOP in the IDE are `host_run_source`, `host_load_source` and `host_mod_unload`:

1. Text without `// cas9:` or `export func` is Opcode. The module that has `oc_compile` makes NB of it, and the footer is written as
   NEos writes it. That module is `genesis_opcode.nb`, which the full image carries. The smaller `ide` image doesn't, and there the IDE shows
   "this is not NB text, and no module provides oc_compile to compile Opcode".
2. NEos's `checker.nb` parses and checks the text, and its words are the error messages.
3. The proven crate `parse` makes the bytes. The serial line says whether the loader module made the same ones.
4. The old module of that name goes out with `load::take_out`, and the new one comes in with `load::load_new`. Both are proven to keep
   the running tables right under the calls that are open. A module that a call is in isn't taken out.
5. Its `init` runs, and the desktop opens its window. A program from RUN goes when its window closes.

**SAVE writes the program to the card** when there is one: into its own file in MODULES (`save.c`). In an image that carries its modules it
is a module of the system until the image stops, and then it is gone. The IDE says "a module with its own file" either way.

A program is the system's own, as in NEos: only the person reaches the IDE. A module with `unload: no` is kept.

What doesn't come back: the names of functions, and room between two modules until those after it are gone too. A full table
refuses the program, and what was there goes on. RUN takes the old program out first, as NEos does, so if the new one is then refused,
the old one is gone.

![a program from the IDE in its window](shots/32_ide_run.png)

## What is a stub

Every other name that a module's code asks for. A stub does nothing and answers what NEos answers when it can't do it or has nothing
to give (`absent` in `services.c`), so that none looks like success: the IDE said "is running" when `host_run_source` was a stub that
answered 0. The rest answer 0, where 0 is that answer. The image counts every call of every stub and prints the table at the
end. There are 14 stubs for host functions and 15 for functions of modules that are not carried, in both images:

| stub | calls in the tour | calls in the USB run | |
|---|---|---|---|
| `host_kstat` | 870 | 961 | answers -1: `sysinfo` shows no core's modules |
| `host_card_status` | 29 | 31 | `sysinfo`'s "card" row is empty because of it |
| `host_load_failed` | 29 | 31 | answers -1 |

`host_pointer`, `host_pointer_event`, `host_person_done` and `host_input_stat` were stubs in the first pictures, and are real now.

Asked for by the modules' code and never called: `host_time_unix host_mem_stat host_restart_note host_kstat_fn host_mod_lines host_mod_line host_load_genesis host_mod_delete host_card_append host_card_read host_card_rescan`, and these functions of modules that the image does not
carry: `ip_filter_stat net_take net_line api_say api_grant api_state api_asking agent_info api_set_key api_use_local
api_use_claude api_stop api_clear web_open api_tick`. So the terminal's `read`, `web`, `>` and `calls`
would meet a stub: none of them was typed in a test, nor were `load`, `run`, `new` and `try`, which meet real functions now.

An image that carries its modules has no card: a footer value or a data block that a module writes is lost at its end there. Apart from the pointer, nothing is ever drawn by the glue itself: a
pixel on the screen is one that a module's call drew.

## How this differs from NEos

- The NB text of the modules that the image carries is parsed and made into bytecode when the image is built, and NEos's checker
  doesn't look at them. A text that is loaded later is checked and built on the device. Nothing is made into machine code: everything is interpreted. Modules wait for their first call as in NEos, but one
  that was woken is never put to rest again (NEos: `awake: 8`), and every module's data is placed at the start.
- `built` leaves "which function does this call mean" to its user. The proven crate `load` does it as NEos's `nb_program_link` does.
- Which numbers of a call are texts is on the caller's `extern` line in NEos. `whole` keeps it for each function. `load.c` takes
  the first caller's line.
- NEos's `host_call` lets a native function call a module's function. So does `whole::call_in`, and `run.c` uses it, with texts and
  buffers. It takes at most 32 numbers and 16,384 bytes. A full bridge refuses the call; NEos wraps around. When the steps run
  out, the whole outer call is given up; NEos ends only the inner one.
- If the first call to a waiting module is its own init, the init runs twice.
- A name that no module has is a counted stub here. In NEos the call fails.
- Modules load in the script's order. All are on one domain, and no clamp is on. "The person acting" is kept as NEos keeps it,
  and nothing asks for it. `host_mod_trust` says that every module is the system's, and changes nothing.
- `host_post` calls at once, as NEos does on one core. NEos has other cores to leave a posted call to.
- `host_load_source` doesn't look for a card, and nothing merges a saved file with a newer one.
- The footer's keys are listed in the text's order, not in the shared defaults' order.
- `sin`, `cos`, `floor`, `fmod`, `trunc` and `lround` are short stand-ins (`libm.c`), not NEos's library.
- The hardware check is the crate's, not NEos's C. It reads the footer's numbers again only when some footer changed. There is one
  transfer area, 1 MB at most, so one driver module. Before the driver goes on, each channel's two registers are set to an empty
  transfer, which NEos does not do.
- NEos shows the USB driver's status line at the screen's bottom left. Here it goes to the serial line. `host_key_held` is not
  there (no carried module asks for it). The pointer is shown from the USB mouse's first report on, not from its first poll.
- While a pump runs, bytes wait in the UART: QEMU holds them back. A real UART would lose bytes that come during a long pump, as
  there is no interrupt.

## All of NEos's modules

`modules/` holds 253 of NEos's modules, unchanged, and `gfx_demo.nb`: 196 from its `modules/shell`, the 29 example programs of the
IDE, and the 28 of `modules/genesis`, the Opcode compiler among them. `order.py` writes `scripts/full.txt`, which loads them all in
NEos's own order. 202 wait until they are first called.

    SCREEN_W=1024 SCREEN_H=600 ./build.sh OUT scripts/full.txt
    ./drive.py OUT/kernel8.img scripts/full.steps --usb --size 1024x600 --shots OUT/shots --log OUT/log

Tried in QEMU: every one of the 194 opened its window, and all 29 examples ran. An Opcode program was typed, run and stopped in the
IDE. Not every function of every module was called.

![the example programs](shots/42_examples.png)

Not here: `cyw43455_fw.nb`. It holds the Wi-Fi chip's firmware under Cypress's licence and board settings under the GPL-2.0, so
Wi-Fi can't start from this folder alone. Modules that were made from other people's C carry its sources and notices in their
blocks (`source`, `libc`).

## The files

`start.S`, `base.c`, `mmu.c`, `fb.c` boot and bring up the serial line, the timer, the MMU and the framebuffer. `pattern.c` is the
first picture's program. `load.c` puts the modules into the kernel's tables, `run.c` runs a function through `whole`,
`services.c` has the native functions, `source.c` loads and unloads programs, `files.c` reads footers and data blocks, `canvas.c` draws, `input.c` has the keys, the
pointer and the serial stand-in, `usb.c` the hardware services and the USB polls, `loop.c` the loop and the pointer's picture,
`main.c` reads the script. `libc/` and `libm.c` are what NEos's drawing code needs of the C library. `shot.py` boots QEMU without
a window and saves its screen, `drive.py` drives a booted image, `run.sh` is for a person.

`modules/usb.nb` holds other people's work, translated: CherryUSB (Apache-2.0), parts of musl 1.2.5 (MIT) and picolibc 1.8.9's
malloc (BSD). The file carries their sources and licences in its blocks `source` and `libc`, and `modules/usb.NOTICE.txt` says
where they are.
