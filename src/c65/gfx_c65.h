/* MEGASPUTM on the C65: what the units of the gfx module share (gfx_bg.c: room cache; gfx_obj.c: objects;
 * gfx_picture.c: the picture).
 * Not part of MEGASPUTM's headers.
 */
#pragma once

#include <stdint.h>

#define MAX_STRIPS     120           // the widest Zak room
#define MASK_BEHIND_STRIPS 102       // the widest room whose mask plane lies behind the planes 0-3 in one 64 KB bank (5 * 128 B a strip)
#define WORK_SRCBUF    0x4400        // offsets in the decode work area (strip.s)
#define WORK_MSRC      0x4900
#define WORK_LIN       0x4b00
#define WORK_MLIN      0x4d00
#define WORK_RAW       0x5000        // raw RLE of an object image (4 KB, strip.s PADRAW)
#define WORK_RAW_SIZE  0x1000
#define MSRCMAX        264           // a mask column has at most 256 RLE bytes (strip.s)

#define DMA_COPY       0x00
#define DMA_SRC_MODULO 0x01
#define DMA_DST_MODULO 0x04

// dma.s (zdata, runtime: every bank reaches them): a series of DMA jobs that differ only by constant steps
struct dma_series_list {             // the F018B list; the caller writes every field, the jobs move count and addresses
  uint8_t command;
  uint16_t count;                    // bytes; dma_series_chunked: only the columns, its rows come from the runner
  uint16_t src;                      // FILL: the fill byte
  uint8_t src_bank;
  uint16_t dst;
  uint8_t dst_bank;
  uint8_t command_hi;
  uint16_t modulo;
};
extern struct dma_series_list dma_series_list;
extern uint16_t dma_series_step_src; // added to the addresses after each job
extern uint16_t dma_series_step_dst;
extern uint8_t dma_series_rows;      // rows of a full job of dma_series_chunked
void dma_series(uint8_t jobs);
void dma_series_chunked(uint8_t rows);

// strip.s
void strip_decode_image(uint8_t seeded, uint8_t *entry);
void strip_decode_mask(uint8_t *entry);
void strip_set_colours(const uint8_t *colours);
void strip_gather(void);
void strip_mask_cells(void);
void strip_pad_start(uint8_t rows);
void strip_clear_rows(uint8_t rows);
void strip_pad_strip(void);
extern uint16_t strip_mask_rows;
extern uint8_t strip_image_limit;
extern uint8_t strip_mask_limit;
extern uint16_t strip_pad_used;
extern uint8_t strip_pad_status;
// gfx_rec.s
extern const uint8_t gfx_bank_heap, gfx_bank_decode, gfx_bank_cache, gfx_bank_win_a, gfx_bank_win_b, gfx_bank_objects;
extern const uint16_t gfx_addr_objects;

// gfx_bg.c: the room cache (bss_gfx); room_strips and the mask rows are in zdata (the cel unit reads them)
extern uint8_t room_strips;
extern uint8_t mask_rows_lo[MAX_STRIPS];
extern uint8_t mask_rows_hi[MAX_STRIPS];
extern uint8_t cache_bank[5];
extern uint16_t cache_base[5];
extern uint16_t cache_row_stride;
void gfx_dma_copy(uint16_t count, uint16_t src, uint8_t src_bank, uint16_t dst, uint8_t dst_bank, uint8_t cmd_hi,
                  uint16_t modulo);
void gfx_strip_restore(uint8_t strip);
void gfx_strip_mask_update(uint8_t strip);

// gfx_obj.c: the objects
void objects_room_start(void);
void objects_begin_pass(uint8_t lights);
void gfx_decode_ahead(void);
extern uint8_t objects_full_redraw;  // REDRAW_*, 0: the next pass draws only what changed
#define REDRAW_ALL     1
#define REDRAW_COLOURS 2             // the picture is new as a whole: a change of the room palette goes into the pixels

// display.s (zdata): the frame of a cycle in which its picture shows; FLIP_FRAME is in display.s
#define FLIP_FRAME_LATE   4          // after a late picture, until a cycle without one. No cycle is shorter:
#define FLIP_MIN_JIFFIES  4          // 4 frames (PAL). Pictures of shorter cycles (VAR_TIMER_NEXT) are not held
extern volatile uint8_t display_flip_hold;      // frames until a flip may come, 0: at the next line 252
extern uint8_t display_flip_frame;              // this cycle's
extern uint8_t display_next_flip_frame;
extern uint8_t display_cycle_paced;             // the intro sets the length of the cycles (5 frames and more), not VAR_TIMER_NEXT
void display_start_cycle(void);

// palette.s (zdata)
extern uint8_t room_palette[16];     // the game's: the engine colour (0-15) a colour of the room and the objects is shown in
extern uint8_t display_palette[16];  // the engine colour of the VIC's entries 16-31
extern volatile uint8_t room_palette_changed;   // set 1 with a change; the flip of the next picture shows it

// gfx_cmap.c: the actors' colour tables, zdata
#define CMAP_TABLES    15            // palettes 1-15: the actors' 1-13 and the dark room's 15
extern uint8_t cmap_value[CMAP_TABLES * 16];
extern uint8_t cmap_custom[CMAP_TABLES];
extern uint16_t cmap_changed;
// gfx_cel.c: the poses of actors, kept by what they show, in the bank of rec_decode above the decoders' area
#define POSES          32
#define POSE_BASE      0x6000U
#define POSE_SIZE      0x7800U       // 30 KB; the rest of the bank holds half of the copy of PICTURE_CHECK (gfx_picture.c)
#define POSE_NEW       0x80          // pose_get: the pose has to be composed
#define POSE_NONE      0xff          // a pose number that no pose has
uint8_t pose_get_far(uint8_t local_id, uint8_t width, uint8_t height);          // map.s
extern uint16_t cel_get_addr;        // zdata: the result of cel_get, and the address that pose_get found or chose
void gfx_actor_copy_palette(uint8_t dst_palette, uint8_t src_idx, uint8_t dst_idx);

// gfx_picture.c (zdata): the picture in the back set
extern uint8_t picture_set;
extern uint8_t picture_open;
extern uint8_t picture_whole[2];
extern uint8_t canvas_stale[MAX_STRIPS];
extern uint8_t stale_top[2];
extern uint8_t stale_bottom[2];
// a new room, no room, a lights op: what the plane sets hold is not of this canvas
#define PICTURE_INVALIDATE() do { picture_whole[0] = 1; picture_whole[1] = 1; } while (0)
void gfx_picture_end(void);

// gfx_light.c: the flashlight in the back set, called from the bank of gfx_picture.c through map.s
struct light_change {                // what light_draw changed, in window cells; col0 > col1: none
  uint8_t changed;
  uint8_t old_col0, old_col1, old_row0, old_row1;   // the light the set held
  uint8_t new_col0, new_col1, new_row0, new_row1;
  uint8_t keep_col0, keep_col1;      // columns of both that did not change in any row
};
extern struct light_change light_change;             // zdata
void light_draw_far(uint8_t whole);
void light_restore_far(uint8_t col0, uint8_t col1, uint8_t row0, uint8_t row1);
void picture_add_actor(uint8_t local_id, int16_t window_x, int16_t window_y, uint8_t masking);
uint8_t picture_lists_actor(uint8_t local_id);
void picture_draw_all(void);
void picture_pose_replaced(uint8_t pose);

// Checks of the drawing's rules, in development and PICTURE_CHECK builds: a broken rule stops the
// engine with its number in picture_fault (irq.s)
#if defined(IRQ_LATE_CHECK) || defined(PICTURE_CHECK)
#define PICTURE_DEBUG
#define FAULT_SET      1             // a plane set written outside a picture, or the shown one
#define FAULT_CANVAS   2             // the canvas changed within a picture
#define FAULT_RECORD   3             // PICTURE_CHECK: the picture made by the records is not the whole one
#define FAULT_FLIP     6             // a flip requested within a picture
#define FAULT_PASS     7             // after a pass: the queue not empty, or strip flags left that it should have worked off
#define FAULT_BOX      8             // an actor's box out of the window
#define FAULT_POSE     9             // PICTURE_CHECK: a pose found in the cache is not what the actor's cels give
extern volatile uint8_t display_shown_buffer;
void picture_stop(uint8_t rule);     // irq.s; does not return
// PICTURE_CHECK: a MIX that compares only; $d703 reads TEST_EQUAL if every result was 0
#define DMA_MIX_TEST   0x09
#define MIN_XOR        0x60
#define TEST_EQUAL     0x52
#define DMA_STATUS     (*(volatile uint8_t *)0xd703)
#define PICTURE_GUARD() do { if (!picture_open || picture_set == display_shown_buffer) { picture_stop(FAULT_SET); } } while (0)
#define CANVAS_GUARD() do { if (picture_open) { picture_stop(FAULT_CANVAS); } } while (0)
#else
#define PICTURE_GUARD()
#define CANVAS_GUARD()
#endif
