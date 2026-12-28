/* MEGASPUTM on the C65: the help screen (HELP key).
 *
 * Replaces gfx_helpscreen of gfx.c (:1695) behind gfx.h: the same page in 80-column text. As on the MEGA65 its code and
 * texts are loaded once at the start and stay where nothing else needs the room, there in the colour RAM, here in the RAM
 * expansion (block bank_rec_help of c65-sputm.scm); vm.c maps them to the code window. The interrupts are off all the time, so
 * no raster split, sound or input handler runs beside this code, and the page reads the keyboard itself.
 *
 * Nothing of the game's picture is lost: the planes and the two text matrices are not touched, the page has a matrix of
 * its own. Only the colour data is shared; it is saved behind this code and copied back. 80 columns are taken over at the
 * end of a character row, so one frame with black text goes before the page and one behind it.
 *
 * Code section: code_gfx_helpscreen.
 */
#include "gfx.h"
#include "vm.h"
#include "c65/gfx_c65.h"
#include <stdint.h>
#include <string.h>

#define REG(address)   (*(volatile uint8_t *)(address))
#define VIC_CTRL1      REG(0xd011)
#define VIC_RASTER     REG(0xd012)
#define VIC_SPRITES    REG(0xd015)
#define VIC_CTRL2      REG(0xd016)
#define VIC_MATRIX     REG(0xd018)
#define VIC_IRQ_FLAGS  REG(0xd019)
#define VIC_CTRLB      REG(0xd031)
#define CIA1_PRA       REG(0xdc00)   // keyboard columns 0-7, low = selected
#define CIA1_PRB       REG(0xdc01)   // rows, low = down, and joystick 1
#define PORT_E         REG(0xd607)   // bit 1: column 8 (HELP, ESC, TAB ...)

#define HELP_COLUMNS   80
#define HELP_ROWS      25
#define HELP_CELLS     (HELP_COLUMNS * HELP_ROWS)
#define HELP_MATRIX    0x2000        // window A: free, and a place $d018 can give for 80 columns
#define COLOURS        0xf800        // window B: colour data (display.s)
#define WINDOW_START   0x2000        // where this bank is mapped
#define VBLANK_LINE    252           // irq.s
#define FIRST_SPLIT    60            // irq.s: LINE_ON

#define DMA_FILL       0x03
#define BLANK          0x20

// entries of the VIC-III palette, as text_colour_map (text.c) gives them for the colours of gfx.c
#define HELP_BLACK     0
#define HELP_PURPLE    4
#define HELP_GREEN     5
#define HELP_YELLOW    7

// gfx_rec.s
extern const uint8_t help_bank_win_a, help_bank_win_b;
extern const uint8_t help_bank;            // of this code and the two copies of colour data
extern const uint16_t help_code;           // address of this code in the bank
extern const uint16_t help_colours;        // the page's colour data
extern const uint16_t help_saved_colours;  // the game's
// irq.s
extern volatile uint8_t split_next_line, irq_state;

#pragma clang section text="code_gfx_helpscreen" rodata="cdata_gfx_helpscreen" data="data_gfx_helpscreen" bss="zdata"

static void help_copy(uint16_t count, uint16_t src, uint8_t src_bank, uint16_t dst, uint8_t dst_bank);
static void help_fill(uint16_t count, uint8_t value, uint16_t dst, uint8_t dst_bank);
static void help_wait_vblank(void);
static uint8_t help_key_down(void);
static void help_wait_key(uint8_t down);
static void draw_helpscreen_border(void);
static void print_helpscreen_text(uint8_t x, uint8_t y, const char *text, uint8_t color);
static void print_helpscreen_en(void);
static void print_helpscreen_de(void);
static void print_helpscreen_es(void);

/**
  * @brief Shows the help screen until a key is pressed
  *
  * Called behind the line 252 handler with the interrupts off (vm.c, show_helpscreen). Returns at line 252 with
  * everything as that handler leaves it, so the next interrupt is the split at line 60. The key that closes the page
  * is up again by then, the game does not see it.
  *
  * Code section: code_gfx_helpscreen
  */
void gfx_helpscreen(void)
{
  uint8_t sprites = VIC_SPRITES;

  help_copy(HELP_CELLS, COLOURS, help_bank_win_b, help_saved_colours, help_bank);
  help_fill(HELP_CELLS, HELP_BLACK, COLOURS, help_bank_win_b);
  VIC_SPRITES = 0;
  VIC_CTRLB   = 0xc0;                // 80 columns, FAST, no bitplanes
  VIC_CTRL1   = 0x1b;                // 25 rows from line 51 on
  VIC_CTRL2   = 0xc9;                // 80 columns stand one pixel too far left without XSCROLL 1
  VIC_MATRIX  = 0x8c;                // HELP_MATRIX, the font at $3000

  help_fill(HELP_CELLS, BLANK, HELP_MATRIX, help_bank_win_a);
  help_fill(HELP_CELLS, HELP_BLACK, help_colours, help_bank);
  draw_helpscreen_border();
  switch (lang) {
    case LANG_DE:
      print_helpscreen_de();
      break;
    case LANG_ES:
      print_helpscreen_es();
      break;
    default:
      print_helpscreen_en();
      break;
  }
  print_helpscreen_text(71,  23, "2.1-ZAK", HELP_PURPLE);

  help_wait_vblank();
  help_copy(HELP_CELLS, help_colours, help_bank, COLOURS, help_bank_win_b);

  help_wait_key(0);                  // the HELP key is still down
  help_wait_key(1);
  help_wait_key(0);

  help_wait_vblank();
  help_fill(HELP_CELLS, HELP_BLACK, COLOURS, help_bank_win_b);
  VIC_CTRLB   = 0x40;                // the registers as the line 252 handler sets them (irq.s)
  VIC_CTRL1   = 0x1c;
  VIC_CTRL2   = 0xc8;
  VIC_MATRIX  = 0x2c;
  help_wait_vblank();                // a black frame with 40 columns
  help_copy(HELP_CELLS, help_saved_colours, help_bank, COLOURS, help_bank_win_b);
  VIC_SPRITES = sprites;
  irq_state       = 0;
  split_next_line = FIRST_SPLIT;
  VIC_RASTER      = FIRST_SPLIT;
  VIC_IRQ_FLAGS   = 0x01;            // the requests that came meanwhile
}

/** One COPY job. */
static void help_copy(uint16_t count, uint16_t src, uint8_t src_bank, uint16_t dst, uint8_t dst_bank)
{
  dma_series_list.command    = DMA_COPY;
  dma_series_list.count      = count;
  dma_series_list.src        = src;
  dma_series_list.src_bank   = src_bank;
  dma_series_list.dst        = dst;
  dma_series_list.dst_bank   = dst_bank;
  dma_series_list.command_hi = 0;
  dma_series_list.modulo     = 0;
  dma_series(1);
}

/** One FILL job. */
static void help_fill(uint16_t count, uint8_t value, uint16_t dst, uint8_t dst_bank)
{
  dma_series_list.command    = DMA_FILL;
  dma_series_list.count      = count;
  dma_series_list.src        = value;
  dma_series_list.src_bank   = 0;
  dma_series_list.dst        = dst;
  dma_series_list.dst_bank   = dst_bank;
  dma_series_list.command_hi = 0;
  dma_series_list.modulo     = 0;
  dma_series(1);
}

/** Waits for the next line 252, behind the last line of the display. */
static void help_wait_vblank(void)
{
  while (VIC_RASTER == VBLANK_LINE);
  while (VIC_RASTER != VBLANK_LINE);
}

/**
  * @brief Is any key down?
  *
  * All nine columns at once. A row that joystick or mouse in port 1 hold low does not count. Leaves the ports as
  * input_update (input.s) does.
  */
static uint8_t help_key_down(void)
{
  CIA1_PRA = 0xff;
  PORT_E   = 0xff;
  CIA1_PRB;                          // the lines settle
  uint8_t port1 = CIA1_PRB;
  CIA1_PRA = 0x00;
  PORT_E   = 0xfd;
  CIA1_PRB;
  uint8_t rows = CIA1_PRB;
  CIA1_PRA = 0x40;
  PORT_E   = 0x02;

  uint8_t keys = ~rows;
  keys &= port1;
  if (keys) {
    return 1;
  }
  return 0;
}

/** Waits until a key is down (1) or all are up (0), in two frames in a row. */
static void help_wait_key(uint8_t down)
{
  uint8_t frames = 0;

  while (frames < 2) {
    help_wait_vblank();
    if (help_key_down() == down) {
      ++frames;
    }
    else {
      frames = 0;
    }
  }
}

static void draw_helpscreen_border(void)
{
  const uint16_t last_row = (HELP_ROWS - 1) * HELP_COLUMNS;

  help_fill(HELP_COLUMNS, HELP_YELLOW, help_colours, help_bank);
  help_fill(HELP_COLUMNS, HELP_YELLOW, help_colours + last_row, help_bank);
  help_fill(HELP_COLUMNS, 0x1b, HELP_MATRIX, help_bank_win_a);
  help_fill(HELP_COLUMNS, 0x1b, HELP_MATRIX + last_row, help_bank_win_a);

  uint16_t offset = HELP_COLUMNS;
  for (uint8_t y = 1; y < HELP_ROWS - 1; ++y) {
    help_fill(1, 0x1a, HELP_MATRIX + offset, help_bank_win_a);
    help_fill(1, HELP_YELLOW, help_colours + offset, help_bank);
    offset += HELP_COLUMNS - 1;
    help_fill(1, 0x1a, HELP_MATRIX + offset, help_bank_win_a);
    help_fill(1, HELP_YELLOW, help_colours + offset, help_bank);
    ++offset;
  }

  help_fill(1, 0x0d, HELP_MATRIX, help_bank_win_a);
  help_fill(1, 0x0e, HELP_MATRIX + HELP_COLUMNS - 1, help_bank_win_a);
  help_fill(1, 0x10, HELP_MATRIX + last_row, help_bank_win_a);
  help_fill(1, 0x0f, HELP_MATRIX + last_row + HELP_COLUMNS - 1, help_bank_win_a);
}

static void print_helpscreen_text(uint8_t x, uint8_t y, const char *text, uint8_t color)
{
  uint16_t offset = y;
  offset <<= 2;
  offset += y;
  offset <<= 4;                      // y * HELP_COLUMNS
  offset += x;
  uint16_t length = strlen(text);
  uint16_t text_offset = (uint16_t)text - WINDOW_START;

  help_copy(length, help_code + text_offset, help_bank, HELP_MATRIX + offset, help_bank_win_a);
  help_fill(length, color, help_colours + offset, help_bank);
}

static void print_helpscreen_en(void)
{
  uint8_t y = 1;
  const uint8_t color1 = HELP_GREEN;
  const uint8_t color2 = HELP_PURPLE;

  print_helpscreen_text(14, y, "MEGASPUTM/C65 - Graphic Adventure Engine for the C65", color1);
  y = 3;
  print_helpscreen_text( 2, y  , "Coding:", color2);
  print_helpscreen_text(16, y++, "Robert Steffens (kibo), Daniel England (M3wP)", color1);
  print_helpscreen_text( 2, y  , "Testers:", color2);
  print_helpscreen_text(16, y++, "Nico, Robert Hennig (kjubert), Sarah, Thomas Runge (Lefty64)", color1);
  print_helpscreen_text( 2, y  , "L10n Support:", color2);
  print_helpscreen_text(16, y  , "Bieno", color1);
  y += 2;
  print_helpscreen_text( 2, y++, "Special Thanks:", color2);
  print_helpscreen_text( 2, y++, "ScummVM Team - This project was made possible thanks to their extensive", color1);
  print_helpscreen_text( 2, y++, "wiki and codebase, which provided invaluable insights into the details ", color1);
  print_helpscreen_text( 2, y  , "of SCUMM games.", color1);
  y = 12;
  print_helpscreen_text( 2, y++, "Key Controls:", color2);
  print_helpscreen_text( 2, y++, "F1,F3,F5     Select kid", color1);
  print_helpscreen_text( 2, y++, "F8           Restart game", color1);
  print_helpscreen_text( 2, y++, "F9           Load/save game", color1);
  print_helpscreen_text( 2, y++, "ESC,STOP,F4  Skip cutscene", color1);
  print_helpscreen_text( 2, y++, "<,>          Change text rate", color1);
  print_helpscreen_text( 2, y++, "SPACE        Pause game", color1);
  print_helpscreen_text( 2, y++, "RETURN       Execute sentence", color1);
  y = 13;
  print_helpscreen_text(40, y++, "Q,W,E,R,T   Select verb 1st row", color1);
  print_helpscreen_text(40, y++, "A,S,D,F,G   Select verb 2nd row", color1);
  print_helpscreen_text(40, y++, "Z,X,C,V,B   Select verb 3rd row", color1);
  print_helpscreen_text(40, y++, "U,J         Scroll inventory up/down", color1);
  print_helpscreen_text(40, y++, "I,O         Upper left/right inventory", color1);
  print_helpscreen_text(40, y++, "K,L         Lower left/right inventory", color1);
  y += 2;
  print_helpscreen_text(22, y++, "Port 1 - Mouse     Port 2 - Joystick", color1);
  print_helpscreen_text( 2,  23, "github.com/ki-bo/megasputm-c65", color2);
  print_helpscreen_text(63,  23, "Version", color2);
}

// strings of their own: as6502 takes the \x5c in the name that the compiler makes from a literal for an escape
static const char select_kid_de[] = "F1,F3,F5     Charakter ausw\x5chlen";
static const char text_rate_de[] = "<,>          Texttempo \x5cndern";

static void print_helpscreen_de(void)
{
  uint8_t y = 1;
  const uint8_t color1 = HELP_GREEN;
  const uint8_t color2 = HELP_PURPLE;

  print_helpscreen_text(13, y, "MEGASPUTM/C65 - Grafische Adventure-Engine f\x5br den C65", color1);
  y = 3;
  print_helpscreen_text( 2, y  , "Programmierung:", color2);
  print_helpscreen_text(18, y++, "Robert Steffens (kibo), Daniel England (M3wP)", color1);
  print_helpscreen_text( 2, y  , "Tester:", color2);
  print_helpscreen_text(18, y++, "Nico, Robert Hennig (kjubert), Sarah, Thomas Runge (Lefty64)", color1);
  print_helpscreen_text( 2, y  , "L10n Helfer:", color2);
  print_helpscreen_text(18, y  , "Bieno", color1);
  y += 2;
  print_helpscreen_text( 2, y++, "Besonderer Dank an:", color2);
  print_helpscreen_text( 2, y++, "Das ScummVM-Team - Dieses Projekt wurde durch das umfassende ScummVM-Wiki", color1);
  print_helpscreen_text( 2, y++, "und den ScummVM-Quellcode erm\x7bglicht, die wertvolle Einblicke in die", color1);
  print_helpscreen_text( 2, y++, "Details von SCUMM-Spielen lieferten.", color1);
  y = 12;
  print_helpscreen_text( 2, y++, "Steuerung:", color2);
  print_helpscreen_text( 2, y++, select_kid_de, color1);
  print_helpscreen_text( 2, y++, "F8           Spiel neu starten", color1);
  print_helpscreen_text( 2, y++, "F9           Spiel laden/speichern", color1);
  print_helpscreen_text( 2, y++, "ESC,STOP,F4  Szene \x5b""berspringen", color1);
  print_helpscreen_text( 2, y++, text_rate_de, color1);
  print_helpscreen_text( 2, y++, "Leertaste    Spiel pausieren", color1);
  print_helpscreen_text( 2, y++, "RETURN       Befehl ausf\x5bhren", color1);
  y = 13;
  print_helpscreen_text(40, y++, "Q,W,E,R,T  Verb 1. Reihe", color1);
  print_helpscreen_text(40, y++, "A,S,D,F,G  Verb 2. Reihe", color1);
  print_helpscreen_text(40, y++, "Z,X,C,V,B  Verb 3. Reihe", color1);
  print_helpscreen_text(40, y++, "U,J        Inventar scrollen", color1);
  print_helpscreen_text(40, y++, "I,O        Inventar oben links/rechts", color1);
  print_helpscreen_text(40, y++, "K,L        Inventar unten links/rechts", color1);
  y += 2;
  print_helpscreen_text(22, y++, "Port 1 - Maus     Port 2 - Joystick", color1);
  print_helpscreen_text( 2,  23, "github.com/ki-bo/megasputm-c65", color2);
  print_helpscreen_text(63,  23, "Version", color2);
}

static void print_helpscreen_es(void)
{
  uint8_t y = 1;
  const uint8_t color1 = HELP_GREEN;
  const uint8_t color2 = HELP_PURPLE;

  print_helpscreen_text(14, y, "MEGASPUTM/C65 - Graphic Adventure Engine para el C65", color1);
  y = 3;
  print_helpscreen_text( 2, y  , "Programaci\xfbn:", color2);
  print_helpscreen_text(16, y++, "Robert Steffens (kibo), Daniel England (M3wP)", color1);
  print_helpscreen_text( 2, y  , "Testeo:", color2);
  print_helpscreen_text(16, y++, "Nico, Robert Hennig (kjubert), Sarah, Thomas Runge (Lefty64)", color1);
  print_helpscreen_text( 2, y  , "Soporte L10n:", color2);
  print_helpscreen_text(16, y  , "Bieno", color1);
  y += 2;
  print_helpscreen_text( 2, y++, "Agradecimientos especiales:", color2);
  print_helpscreen_text( 2, y++, "ScummVM Team - Este proyecto fue posible gracias a su completa WIKI y", color1);
  print_helpscreen_text( 2, y++, "base de datos que nos han dado todos los detalles impagables de sus", color1);
  print_helpscreen_text( 2, y++, "juegos en SCUMM.", color1);
  y = 12;
  print_helpscreen_text( 2, y++, "Controles de las teclas:", color2);
  print_helpscreen_text( 2, y++, "F1,F3,F5     Seleccionar personaje", color1);
  print_helpscreen_text( 2, y++, "F8           Reiniciar partida", color1);
  print_helpscreen_text( 2, y++, "F9           Cargar/Grabar partida", color1);
  print_helpscreen_text( 2, y++, "ESC,STOP,F4  Esquivar entreactos", color1);
  print_helpscreen_text( 2, y++, "<,>          Velocidad de los textos", color1);
  print_helpscreen_text( 2, y++, "SPACE        Pausar la partida", color1);
  print_helpscreen_text( 2, y++, "RETURN       Ejecutar frase", color1);
  y = 13;
  print_helpscreen_text(40, y++, "Q,W,E,R,T   Verbos de la 1a l\xfanea", color1);
  print_helpscreen_text(40, y++, "A,S,D,F,G   Verbos de la 2a l\xfanea", color1);
  print_helpscreen_text(40, y++, "Z,X,C,V,B   Verbos de la 3a l\xfanea", color1);
  print_helpscreen_text(40, y++, "U,J         Subir/bajar en el inv", color1);
  print_helpscreen_text(40, y++, "I,O         Ir Arriba IZQ/DER del inv", color1);
  print_helpscreen_text(40, y++, "K,L         Ir Abajo IZQ/DER del inv", color1);
  y += 2;
  print_helpscreen_text(22, y++, "Port 1 - Rat\xfbn     Port 2 - Joystick", color1);
  print_helpscreen_text( 2,  23, "github.com/ki-bo/megasputm-c65", color2);
  print_helpscreen_text(63,  23, "Version", color2);
}
