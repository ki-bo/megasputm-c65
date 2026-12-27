/* MEGASPUTM - Graphic Adventure Engine for the MEGA65
 *
 * MEGASPUTM is the legal property of its developers, whose names
 * are too numerous to list here. Please refer to the COPYRIGHT
 * file distributed with this source distribution.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "ui_strings.h"
#ifdef C65
#include "c65/save_disk_config.h"
#endif
#include "vm.h"
#include <stdlib.h>
#include <string.h>

#pragma clang section bss="zdata"
char *ui_strings[UI_STR_COUNT];

static char *add_string(const char *str);

#pragma clang section text="code_init" data="data_init" rodata="cdata_init" bss="bss_init"
void init_strings_en(void)
{
  ui_strings[UI_STR_PREP_IN]     = add_string("in");
  ui_strings[UI_STR_PREP_WITH]   = add_string("with");
  ui_strings[UI_STR_PREP_ON]     = add_string("on");
  ui_strings[UI_STR_PREP_TO]     = add_string("to");
  ui_strings[UI_STR_PAUSED]      = add_string("Game paused, press SPACE to continue.");
  ui_strings[UI_STR_SWITCH_DISK] = add_string("Please Insert Disk %d.  Press RETURN");
  ui_strings[UI_STR_RESTART]     = add_string("Are you sure you want to restart? (y/n)");
  ui_strings[UI_STR_KEY_CODE]    = add_string("Code:");
#ifdef C65
  ui_strings[UI_STR_DISK_ERROR]  = add_string("Disk error.  Press RETURN to try again.");
#ifdef SAVES_ON_DISK_1
  ui_strings[UI_STR_SAVE_DISK]      = add_string("Insert disk 1 or a save disk. RETURN/ESC");
#else
  ui_strings[UI_STR_SAVE_DISK]      = add_string("Please insert a save disk.  RETURN/ESC");
#endif
  ui_strings[UI_STR_SAVE_PROTECTED] = add_string("Disk is write protected.  RETURN/ESC");
  ui_strings[UI_STR_SAVE_FULL]      = add_string("The disk is full.  RETURN/ESC");
  ui_strings[UI_STR_SAVE_ERROR]     = add_string("Disk error.  RETURN/ESC");
  ui_strings[UI_STR_SAVE_REPLACE]   = add_string("Overwrite the saved game?  RETURN/ESC");
#endif

  restart_key_yes = 'y';
}

void init_strings_de(void)
{
  ui_strings[UI_STR_PREP_IN]     = add_string("mit");
  ui_strings[UI_STR_PREP_WITH]   = add_string("mit");
  ui_strings[UI_STR_PREP_ON]     = add_string("mit");
  ui_strings[UI_STR_PREP_TO]     = add_string("zu");
  ui_strings[UI_STR_PAUSED]      = add_string("PAUSE - Zum Spielen Leertaste dr\x5b""cken.");
  ui_strings[UI_STR_SWITCH_DISK] = add_string("Diskette %d einlegen.  Best\x5ctige EINGABE.");
  ui_strings[UI_STR_RESTART]     = add_string("Wollen Sie neu starten? (j/n)");
  ui_strings[UI_STR_KEY_CODE]    = add_string("Code:");
#ifdef C65
  ui_strings[UI_STR_DISK_ERROR]  = add_string("Diskettenfehler.  Best\x5ctige EINGABE.");
#ifdef SAVES_ON_DISK_1
  ui_strings[UI_STR_SAVE_DISK]      = add_string("Disk 1 oder Speicherdisk.  EINGABE/ESC");
#else
  ui_strings[UI_STR_SAVE_DISK]      = add_string("Speicherdiskette einlegen.  EINGABE/ESC");
#endif
  ui_strings[UI_STR_SAVE_PROTECTED] = add_string("Diskette schreibgesch\x5b""tzt.  EINGABE/ESC");
  ui_strings[UI_STR_SAVE_FULL]      = add_string("Die Diskette ist voll.  EINGABE/ESC");
  ui_strings[UI_STR_SAVE_ERROR]     = add_string("Diskettenfehler.  EINGABE/ESC");
  ui_strings[UI_STR_SAVE_REPLACE]   = add_string("Alten Spielstand ersetzen?  EINGABE/ESC");
#endif

  restart_key_yes = 'j';
}

void init_strings_es(void)
{
  ui_strings[UI_STR_PREP_IN]     = add_string("en");
  ui_strings[UI_STR_PREP_WITH]   = add_string("con");
  ui_strings[UI_STR_PREP_ON]     = add_string("en");
  ui_strings[UI_STR_PREP_TO]     = add_string("a");
  ui_strings[UI_STR_PAUSED]      = add_string("Juego pausado. ESPACIO para continuar");
  ui_strings[UI_STR_SWITCH_DISK] = add_string("Inserta el disco %d y pulsa RETURN.");
  ui_strings[UI_STR_RESTART]     = add_string("?Quieres reiniciar? (s/n)");
  ui_strings[UI_STR_KEY_CODE]    = add_string("C\xfb""digo:");
#ifdef C65
  ui_strings[UI_STR_DISK_ERROR]  = add_string("Error de disco.  Pulsa RETURN.");
#ifdef SAVES_ON_DISK_1
  ui_strings[UI_STR_SAVE_DISK]      = add_string("Disco 1 o de partidas.  RETURN/ESC");
#else
  ui_strings[UI_STR_SAVE_DISK]      = add_string("Inserta un disco de partidas. RETURN/ESC");
#endif
  ui_strings[UI_STR_SAVE_PROTECTED] = add_string("Disco protegido.  RETURN/ESC");
  ui_strings[UI_STR_SAVE_FULL]      = add_string("Disco sin espacio.  RETURN/ESC");
  ui_strings[UI_STR_SAVE_ERROR]     = add_string("Error de disco.  RETURN/ESC");
  ui_strings[UI_STR_SAVE_REPLACE]   = add_string("?Borrar la partida anterior? RETURN/ESC");
#endif

  restart_key_yes = 's';
}

static char *add_string(const char *str)
{
  char *ptr = malloc(strlen(str) + 1);
  if (!ptr) {
    fatal_error(ERR_OUT_OF_HEAP_MEMORY);
  }
  strcpy(ptr, str);
  return ptr;
}
