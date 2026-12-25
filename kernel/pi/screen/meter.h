/* meter.c: nothing unless the image is built with -DMETER. */
#ifdef METER
#define METER_ROWS 5
void meter_start(void);
void meter_wait_ends(int has_bit);
void meter_write(uint32_t address, uint32_t value);
void meter_read(uint32_t address, uint32_t value);
const char* meter_text(int row);
#else
#define meter_start() ((void)0)
#define meter_wait_ends(has_bit) ((void)0)
#define meter_write(address, value) ((void)0)
#define meter_read(address, value) ((void)0)
#endif
