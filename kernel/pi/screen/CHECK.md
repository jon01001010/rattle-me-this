# Checking this image

The image builds the same, byte for byte, each time. So a reader can build it and compare, without trusting a file that was sent.

## The Pi image (29 modules, USB, 1024x600)

    SCREEN_W=1024 SCREEN_H=600 ./build.sh OUT scripts/usb.txt
    sha256sum OUT/kernel8.img

    0291541123cec458cf60d711772c591eca31d76bd9807b7eeb6362e6f4836b2d

Built twice here with the same result, from the tree at commit `19ea5f4a02d733e6eb68a4169ecf0e128f14a361`, with:

- the Rattle compiler that `kernel/arm/mirread.py` accepts (`178810e5606b0129`), built from this repository;
- `aarch64-linux-gnu-gcc` 13.3.0 (Ubuntu 13.3.0-6ubuntu2~24.04.2);
- NEos's parser and bytecode maker as copied in `tool/`, built by the PC's gcc.

Another gcc version will most likely give other bytes. Then compare what the image does instead:

## What it does

    ./test.sh

It boots four images in QEMU's Pi 3B and has to end with `PASS`. The sums it prints here, where they are the same each time:

| Part | Sum |
|---|---|
| gfx: one module paints | picture `04f4b57d` |
| desktop: 28 modules, scripted | no fixed sum: the clock and the uptime are in the picture |
| live: clock, pointer, click, drag, typed lines, wheel | screen `96ed4b38` |
| usb: NEos's `usb.nb` finds QEMU's keyboard and mouse | screen `04525ae3` |

Each screen sum is taken twice, by the image of its own canvas and by the test of QEMU's screenshot, and the two have to agree.

## What a matching sum says, and what it doesn't

It says that this source gives this image. It doesn't say that the image is right: only the crates named in `kernel/README.md` are
proven, and the translation to C, gcc, and everything in this folder are not. The proofs are checked by
`bazel build //gate //clamp //registry //memory //bridge //words //steps //machine //route //call //built //hardware //whole //queue //parse //literal`
in `kernel/`, which has to end without an error.

Not run on a real Pi yet.
