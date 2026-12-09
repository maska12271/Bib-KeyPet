/* «Gallery»: photos from the phone, kept on Bib's flash. The Bib app scales each photo to a size cap, cuts it into JPEG
   tiles and sends it as one "blob"; Bib shows a grid of thumbnails, one photo at a time; two fingers zoom it (a double tap: to
   the photo's own pixels), and only the tiles under the screen are decoded, straight into the one frame buffer.

   A blob (little-endian), what the app sends and the flash keeps, whole:
     0   u32 "BIBP"            20  parts[2 + cols * rows]: u32 offset (from the blob's start), u32 length
     4   u16 w, h               part 0: the thumbnail, a 112 x 112 JPEG (the middle of the photo)
     8   u16 ow, oh             part 1: the overview, the whole photo fitted in 466 x 466
     12  u16 tile (256, or 0: no zoom)   parts 2..: the tiles of the full w x h photo, row by row, 256 px a side
     14  u8 cols, rows
   JPEGs are baseline, 4:2:0 or 4:4:4 (the decoder is TJpgDec). The photo's tiles are up to GAL_TILE a side; the last
   column and row are what is left. */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

#define GAL_MAX 32                    /* photos kept */
#define GAL_SLOT (640 * 1024)         /* flash for one: its record in the first 4 KB, the blob after */
#define GAL_BLOB (GAL_SLOT - 4096)    /* the biggest blob */
#define GAL_MAGIC 0x50424942u         /* "BIBP" */
#define GAL_THUMB 112
#define GAL_TILE 256

typedef struct { uint32_t magic; uint16_t w, h, ow, oh, tile; uint8_t cols, rows; uint32_t reserved; } gal_head_t;
typedef struct { uint32_t off, len; } gal_part_t;

/* what keeps the photos: the board's flash, the simulator's files. Photo 0 is the newest. */
typedef struct {
    int (*count)(void);
    uint32_t (*size)(int i);                                  /* the blob's bytes */
    bool (*read)(int i, uint32_t off, void *buf, uint32_t n); /* a piece of the blob */
} gal_host_t;

void gal_host(const gal_host_t *h);
void gal_changed(void); /* the set changed (the host calls it holding the UI lock) */

void gal_open(lv_obj_t *scr);
void gal_close(void);
bool gal_button(int id);
bool gal_gesture(int dir);
bool gal_held(void);
const char *gal_report(void); /* "<grid|view>:<shown>/<all>:<fit|zoom@x,y*pct>" */
void gal_touch2(bool down, int x, int y); /* a second finger (the pointer device has one): the host tells each read */
