/* Keys and the pointer (input.c), the pointer's picture on the screen (cursor.c), and the loop that pumps the desktop (loop.c). */
#ifndef SCREEN_INPUT_H
#define SCREEN_INPUT_H
#include "glue.h"

void input_start(void);
void input_poll(void);                 /* takes what has come in on the serial line */
int input_key_pending(void);           /* 1 if host_key_poll would give a key now */
int input_pointer_pending(void);       /* how many pointer events wait */
void input_person_clear(void);
service_fn input_service(const uint8_t* name, size_t len);
extern int pointer_state[5];           /* NEos's host_pointer_state: x, y, buttons, present, source */
extern int pointer_moved, pointer_dragged;
extern int input_stats[20];
extern int input_sync, input_quit;     /* a test's `S N` and `Q` lines */
extern uint64_t input_keys_taken, input_events_taken;

/* What a mouse driver says: NEos's pointer_set. */
void input_pointer_set(int x, int y, int buttons, int pressed, int released, int wheel);

/* usb.c: the hardware services for a driver module, and the USB keyboard and mouse through the module usb.nb. */
struct usb_times { uint64_t calls, steps, us, worst_us, worst_steps, failed; };
extern struct usb_times usb_times[4];
extern uint64_t usb_keys;
service_fn usb_service(const uint8_t* name, size_t len);
void usb_start(void);
int usb_is_up(void);
void usb_between(void);    /* for run.c: another module asks for a native function */                   /* a keyboard or a mouse was found */
int usb_getc(void);                    /* the next key from the USB keyboard, or -1; the mouse is polled on the way */
void usb_report(void);

void cursor_load(void);                /* asks the module that has pointer_shape for the shape */
void cursor_show(void);                /* puts back what the pointer covered, and draws it where it is now */

/* Pumps the desktop as NEos's kernel does, for `ms` milliseconds, or for ever if `ms` is 0. Returns when the time is over or a
 * `Q` line came. */
void loop_run(uint64_t ms);
#endif
