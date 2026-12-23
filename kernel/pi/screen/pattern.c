/* Rung 1: the path from this image to a picture file, with no module in it. Eight bars of known colours and a white border, written
 * straight into the framebuffer. test.sh reads the colours back from QEMU's screenshot. */
#include "base.h"
#include "fb.h"

void kernel_main(void) {
    static struct fb fb;
    uart_start();
    say("\nscreen: pattern\n");
    int answer = fb_start(&fb, SCREEN_W, SCREEN_H);
    if (answer != 0) { say("no framebuffer: "); say_signed(answer); say("\n"); stop(); }
    say("framebuffer "); say_number((uint64_t)fb.width); say("x"); say_number((uint64_t)fb.height);
    say(", "); say_number((uint64_t)fb.pitch); say(" bytes a row\n");
    static const uint8_t bars[8][3] = {
        {255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}, {0, 255, 255}, {255, 0, 255}, {128, 128, 128}, {16, 18, 26},
    };
    for (int y = 0; y < fb.height; y++) {
        for (int x = 0; x < fb.width; x++) {
            const uint8_t* c = bars[x * 8 / fb.width];
            int edge = x < 4 || y < 4 || x >= fb.width - 4 || y >= fb.height - 4;
            uint8_t* p = fb.pixels + y * fb.pitch + x * 4;
            p[0] = edge ? 255 : c[0]; p[1] = edge ? 255 : c[1]; p[2] = edge ? 255 : c[2]; p[3] = 255;
        }
    }
    say("PATTERN DONE\n");
    stop();
}
