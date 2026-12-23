/* MEGASPUTM on the C65: the colour tables of the actors, the gfx-bank part of the cel unit.
 *
 * MEGASPUTM gives every actor a palette of 16 entries (gfx.c:870-889): entry 1 black, the others the EGA colours, changed
 * by the ActorOps Color command (actor_map_palette -> gfx_copy_palette). The C65 draws actors in the room's planes and
 * palette: an actor's table maps a costume colour to a pixel value instead, which the cel decoder (cel.s) uses.
 * The tables are in zdata: the decoder (bank code_actor) and the gfx bank both read them.
 *
 * Replaces gfx_reset_actor_palette and gfx_reset_actor_drawing of gfx.c behind gfx.h; code section: code_gfx.
 */
#include "gfx.h"
#include "c65/gfx_c65.h"
#include <stdint.h>

#pragma clang section text="code_gfx" rodata="cdata_gfx" data="data_gfx" bss="zdata"

uint8_t cmap_value[CMAP_TABLES * 16];        // per table (palette - 1) and costume colour: the pixel value
uint8_t cmap_custom[CMAP_TABLES];            // the table was changed: cached cels of it have their own key
uint16_t cmap_changed;                       // bit t: table t changed since the cel cache looked (it drops its cels)
static uint8_t cmap_ready;

#define DARK_PALETTE   15                    // actor.c actor_draw

static void cmap_reset_table(uint8_t table)
{
  uint16_t base = (uint16_t)table * 16;
  uint8_t *value = &cmap_value[base];
  uint16_t table_bit = (uint16_t)1 << table;

  for (uint8_t colour = 0; colour < 16; ++colour) {
    value[colour] = colour;
  }
  value[1] = 0;                              // entry 1 is black (colour 1 opaque, drawn in colour 0)
  cmap_custom[table] = 0;
  cmap_changed |= table_bit;
}

/** Resets the colour table of an actor palette to the default (gfx.c:870). palette_idx is actor_id + 1 (1-15). */
void gfx_reset_actor_palette(uint8_t palette_idx)
{
  if (palette_idx != 0 && palette_idx <= CMAP_TABLES) {
    uint8_t table = palette_idx - 1;

    cmap_reset_table(table);
  }
}

/** Maps costume colour dst_idx of an actor palette to the pixel value src_idx (gfx_copy_palette, gfx.c:858). */
void gfx_actor_copy_palette(uint8_t dst_palette, uint8_t src_idx, uint8_t dst_idx)
{
  if (dst_palette != 0 && dst_palette <= CMAP_TABLES) {
    uint8_t value = src_idx & 15;            // first: cc6502 -O2 reuses the argument's base page byte for the index and stores the wrong value

    uint8_t table = dst_palette - 1;
    uint8_t colour = dst_idx & 15;
    uint16_t index = (uint16_t)table * 16;
    uint16_t table_bit = (uint16_t)1 << table;

    index += colour;
    cmap_value[index] = value;
    cmap_custom[table] = 1;
    cmap_changed |= table_bit;
  }
}

/** Resets the colour tables of the 13 actor palettes (gfx.c:835); the dark room's table 15 is not touched. */
void gfx_reset_palettes(void)
{
  for (uint8_t palette_idx = 1; palette_idx < 14; ++palette_idx) {
    gfx_reset_actor_palette(palette_idx);
  }
}

/**
  * @brief Starts a drawing pass of the actors.
  *
  * The C resets the RRB write positions here. The C65 has nothing to reset: the actors are blitted into the back buffer
  * when they are drawn. The first call sets up the colour tables of every palette.
  */
void gfx_reset_actor_drawing(void)
{
  if (!cmap_ready) {
    cmap_ready = 1;
    for (uint8_t table = 0; table < CMAP_TABLES; ++table) {
      cmap_reset_table(table);
    }
    // the actors in the dark (gfx.c:315): all dark grey, colour 12 black
    for (uint8_t colour = 0; colour < 16; ++colour) {
      gfx_actor_copy_palette(DARK_PALETTE, 8, colour);
    }
    gfx_actor_copy_palette(DARK_PALETTE, 0, 12);
  }
}
