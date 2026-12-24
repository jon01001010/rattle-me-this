/* fat_boot.h — the tiny read-only FAT reader for the boot (kernelout 6).
 *
 * fat.c's read half, no more: on kernel8-exo.img FAT lives in the module
 * storage.nb, and the kernel reads only what comes before it (the module
 * MODULES/STORAGE.NB) with this. It mounts the same volume fat_mount
 * would (an MBR entry, a GPT partition, or no table; FAT16 or FAT32),
 * finds a file in the root or one folder down by its 8.3 name (any
 * case), reads a file at an offset and lists a folder. Never writes;
 * no allocation (two static sectors), no printf, no 64-bit division.
 */
#ifndef NEOS_FAT_BOOT_H
#define NEOS_FAT_BOOT_H

#include <stdint.h>
#include "pi_block.h"

typedef struct {
    pi_block_dev* dev;
    int      bits;          /* 16 or 32 */
    uint32_t spc;           /* sectors per cluster */
    uint32_t fat_lba;       /* first FAT */
    uint32_t root_lba;      /* FAT16: fixed root directory */
    uint32_t root_sectors;
    uint32_t root_cluster;  /* FAT32: root directory chain */
    uint32_t data_lba;      /* sector of cluster 2 */
    uint32_t n_clusters;
} fatb_fs;

/* Mount the volume fat_mount would. 0, or -1 and *why (if not NULL) a
 * few words: "no card", "not formatted", "exFAT: format it FAT32", ...
 * Mount again after anything else wrote the card (what is kept is
 * forgotten then). */
int fatb_mount(fatb_fs* fs, pi_block_dev* dev, const char** why);

/* n bytes from byte off of dir/name ("" is the root) into buf; *got how
 * many (fewer at the end), *size (if not NULL) the file's size. 0, or -1
 * if missing or unreadable. Reading a file onward in pieces walks its
 * chain once (the place reached is kept). */
int fatb_read_at(fatb_fs* fs, const char* dir, const char* name, uint32_t off,
                 uint8_t* buf, uint32_t n, uint32_t* got, uint32_t* size);

/* Every file and folder in dir ("." and ".." left out), as fat_list_all:
 * cb(user, "NAME.EXT", size, is_dir); non-zero from cb stops. 0, or -1
 * if dir is not there. */
typedef int (*fatb_list_cb)(void* user, const char* name, uint32_t size, int is_dir);
int fatb_list(fatb_fs* fs, const char* dir, fatb_list_cb cb, void* user);

#endif
