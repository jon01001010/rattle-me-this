# A picture: NEos's own modules drawing on the new kernel

A Raspberry Pi 3B image that boots in QEMU and shows a desktop. The desktop is drawn by NEos's modules: the `.nb` files in
`modules/` are byte for byte the files of NEos's `modules/`. They run on the proven crates: `built` reads them, and `whole` runs
every step of them and every call between them.

**Nothing in this folder is proven.** Everything here is glue in C around the proven crates, written to get a picture, and checked
only by booting it and looking. The crates themselves are not changed.

![the desktop](shots/9_desktop.png)

## Run it

    ./build.sh OUT [scripts/NAME.txt]     # OUT/kernel8.img
    ./shot.sh [NAME] [OUT.png]            # builds scripts/NAME.txt, boots it in QEMU, saves the screen, prints the serial text
    ./test.sh                             # boots `gfx` and `desktop` and checks them (below)

They need `aarch64-linux-gnu-gcc`, `qemu-system-aarch64`, a `gcc` for this computer, `python3` with Pillow, and the Rattle compiler
that `../../arm/mir.sh` uses. The screen is 1024x768 (`SCREEN_W`, `SCREEN_H` for `build.sh`, and `--size` for `shot.py`).

A script (`scripts/`) says which modules the image carries and what it does with them: `module PATH`, `init` (start the modules as
NEos starts them), `call NAME [numbers, "texts", W, H]`, `wait MS`, `say TEXT`.

`test.sh` checks that `gfx`'s picture has the sum kept in it, that every call of `desktop` finishes, that its picture is not blank
and has text, and for both that the sum the image prints of its canvas is the sum of the screenshot.

## The pictures

Each is a screenshot of QEMU's screen. One module, or one group that only works together, was added at a time.

| picture | script | what was added | stubs that were called |
|---|---|---|---|
| `shots/1_pattern.png` | (`pattern.c`, no module) | the framebuffer, with a test pattern drawn in C | |
| `shots/2_gfx_demo.png` | `gfx` | `gfx_demo`: NEos's smallest module that draws | none |
| `shots/3_desktop_wallpaper.png` | `step1` | `cas10`, `register`, `wallpaper`, `desktop` | `host_pointer_event`, `host_person_done` |
| `shots/4_taskbar.png` | `step2` | `button`, `taskbar` | the same |
| `shots/5_window_clock_icons.png` | `step3` | `pointer`, `scroller`, `frame`, `icon`, `winedit`, `clock` | and `host_pointer` |
| `shots/6_sysinfo.png` | `step4` | `sysinfo` | and `host_kstat` (-1), `host_input_stat`, `host_card_status`, `host_load_failed` (-1) |
| `shots/7_terminal_no_field.png` | `step5` | `terminal` | and `field_show`, which no carried module had |
| `shots/8_terminal_todo.png` | `step6` | `field`, `list`, `progress`, `confirm`, `todo` | as `step4` |
| `shots/9_desktop.png` | `desktop` | `launcher`, `openlist`, `folder`, `source`, `screenfit`, `settings`, `notes`, `calc`, `doc` | as `step4` |

`shots/9_desktop.serial.txt` is the serial text of the last one, with the whole table of calls.

## What is real

- The modules: 28 of NEos's, unchanged. Their text is in the image, and beside it the NBW1 bytes that NEos's own parser and
  bytecode maker (`tool/`, copied from NEos's `nb/`) made of that text on the computer that built the image.
- Reading the bytes (`built::read`, `built::lay`), every step of every module, every call between modules with its texts
  carried across the bridge, and the modules' memory: the proven crates, translated to C by `../../arm/mir2c.py`.
- The drawing: `neos/draw_shapes.c` is NEos's file, and the raster in `canvas.c` is copied from NEos's `host/host_draw.c`.
  The font is NEos's 8x16 one, with its notice (`neos/font_8x16.NOTICE.txt`).
- The start of the modules (`init`): as NEos's `shell_init_modules`, with NEos's `register` and `cas10` modules handing out
  the shared footer defaults.
- These native functions, written after NEos's: all `host_draw_*`; `host_time_ms`, `host_time_us`; `host_print*` (to the
  serial line); `host_cas10_num`, `_str`, `_get`, `_has`, `_count`, `_key`, `_val`, `_set`, `_put`, `_default` and
  `host_cas9_get`, which read each module's own footer and header from its text; `host_data_read`, `_size`, `_read_at`,
  `_write`; `host_dirty_seq`; `host_kmod_count`, `_name`, `host_kfn_count`, `_name`; `host_providers`, `host_mod_domain_of`,
  `host_call`, `host_call_ok`; `host_screen_stat`; `host_key_poll`, which always says "no key".

## What is a stub

Every other name that a module's code asks for. A stub does nothing and answers 0. Ten of them answer -1 instead, because NEos
answers -1 when it has nothing to give and 0 would mean something (`absent` in `services.c`; `sysinfo` counts cores with
`host_kstat` until it says -1, and looped for ever on 0). The image counts every call of every stub and prints the table at the
end. For the desktop:

| stub | calls | |
|---|---|---|
| `host_pointer` | 20 | so the pointer is at 0, 0 and is a mouse |
| `host_pointer_event` | 4 | so there is never a click |
| `host_person_done` | 4 | |
| `host_kstat` | 120 | answers -1: `sysinfo` shows no core's modules |
| `host_input_stat` | 72 | `sysinfo`'s "usb" rows are zeros because of it |
| `host_card_status` | 4 | `sysinfo`'s "card" row is empty because of it |
| `host_load_failed` | 4 | answers -1 |

Asked for by the modules' code and never called: `host_post host_mod_unload host_load_source host_time_unix host_mem_stat
host_restart_note host_run_source host_load_last host_kmod_index host_kstat_fn host_mod_lines host_mod_line host_load_genesis
host_mod_delete host_card_append host_card_read host_card_rescan`, and these functions of modules that the image does not
carry: `ip_filter_stat net_take net_line api_say api_grant api_state api_asking agent_info api_set_key api_use_local
api_use_claude api_stop api_clear web_open api_tick`.

Also not there: a keyboard, a mouse, a card. A footer value or a data block that a module writes is kept in memory and lost at the
end. Nothing is ever drawn by the glue itself: a pixel on the screen is one that a module's call drew.

## How this differs from NEos

- The NB text is parsed and made into bytecode when the image is built, not on the device. NEos's checker (`nb_validate`) does
  not run. No module is parked, loaded lazily, or made into machine code.
- `built` leaves "which function does this call mean" to its user. `load.c` does it as NEos's `nb_program_link` does.
- Which numbers of a call are texts is on the caller's `extern` line in NEos. `whole` keeps it for each function. `load.c` takes
  the first caller's line.
- NEos's `host_call` lets a native function call a module's function. `whole` has no such thing: a native function can only
  answer. `run.c` runs the called function on a second set of stacks ("levels", up to 6) while the first waits.
- A name that no module has is a counted stub here. In NEos the call fails.
- Modules load in the script's order. All are on one domain, and no clamp is on.
- The footer's keys are listed in the text's order, not in the shared defaults' order.
- `sin`, `cos`, `floor`, `fmod`, `trunc` and `lround` are short stand-ins (`libm.c`), not NEos's library.
- The processor's caches and MMU stay off.

## The files

`start.S`, `base.c`, `fb.c` boot and bring up the serial line and the framebuffer. `pattern.c` is the first picture's program.
`load.c` puts the modules into the kernel's tables, `run.c` runs a function through `whole`, `services.c` has the native
functions, `files.c` reads footers and data blocks, `canvas.c` draws, `main.c` reads the script. `libc/` and `libm.c` are what
NEos's drawing code needs of the C library. `shot.py` boots QEMU without a window and saves its screen.
