//=============================================================================
//MANIAC MANSION Setup Utility
//=============================================================================
//
// Setup utility appliction for Maniac Mansion on the MEGA65.
// 
// Copyright (c) 2025 Daniel England, Robert Steffens.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.
//
//=============================================================================


#include "system.h"

#include <stdint.h>

#include "jude_widgets.h"
#include "mega65.h"
#include "hdos.h"

#include "adf.h"
#include "room54.h"

#include "jude.h"
#include "karljr.h"
#include "mmsetup.h"
#include "mmsetup_core.h"


uint8_t config_select = 0;

process_t process = PROC_NONE;
procstate_t procstate = PROCST_IDLE;

uint8_t procAbort = 0;
uint8_t procContinue = 0;
uint8_t procError = 0;

uint8_t outputDisk;
uint8_t newDisk = 0;
uint8_t roomidx = 0xff;
uint8_t roompreprep = 0xff;
uint8_t haveRoom60 = 0;
uint16_t room60size = 0;
uint8_t langidx = 0xff;
uint8_t configProcFlags = 0;
uint8_t doneProcFlags = 0;

uint32_t bootflags;

char file_extensions[3][4] = {"D81", "ADF", "D64"};

settingDetail_t dest_details[8] = {
  {SETTINGT_NONE, 0xff, ""}, 
  {SETTINGT_NONE, 0xff, ""}, 
  {SETTINGT_NONE, 0xff, ""}, 
  {SETTINGT_NONE, 0xff, ""}, 
  {SETTINGT_NONE, 0xff, ""}, 
  {SETTINGT_NONE, 0xff, ""}, 
  {SETTINGT_NONE, 0, ""}, 
  {SETTINGT_NONE, 0, ""}
};


typedef struct ROOMDATA {
  uint8_t room;
  uint32_t size;
  uint16_t check;
} roomdata_t;


roomdata_t disk1_en[] = {
  {0,   1916, 0x8213},
  {15,  39185, 0x4931},
  {20,  17350, 0x554D},
  {21,   6988, 0x9902},
  {22,  12442, 0x5F65},
  {23,  36626, 0xD479},
  {24,  12845, 0x3A20},
  {25,  38932, 0x442D},
  {26,  30920, 0xA495},
  {27,  40773, 0x7D6E},
  {28,  57392, 0x4E32},
  {30,  31893, 0x3A2B},
  {32,  29825, 0x0BA3},
  {33,  40413, 0xBC6B},
  {34,   3265, 0xE7A2},
  {35,  37441, 0xE56A},
  {36,  16901, 0x3EE4},
  {38,  40110, 0x3686},
  {46,  17743, 0x4B86},
  {47,  51542, 0x5F85},
  {49,  18839, 0xD2EA},
  {50,   6609, 0x6576},
  {51,  14260, 0xADFB},
  {55,   9814, 0x6C53},
  {56,   6651, 0x9068},
  {57,   2255, 0xCDA9},
  {58,   5405, 0x03CB},
  {0xFF, 0, 0}
};

roomdata_t disk2_en[] = {
  {1,  57303, 0x11C0},
  {2,  34650, 0xA8C1},
  {3,  37526, 0xC199},
  {4,  11566, 0x5F5C},
  {5,  13338, 0xF945},
  {6,  17567, 0x32A0},
  {7,  24242, 0xFFF8},
  {8,  25134, 0x03F2},
  {9,  14310, 0xD0F8},
  {10,  31280, 0xD8EC},
  {11,  59788, 0xAD49},
  {12,  18903, 0x0DB9},
  {13,  36323, 0x435B},
  {14,  16662, 0x94CA},
  {16,  24615, 0xBDA4},
  {17,  22552, 0xA5D7},
  {18,  23101, 0x3911},
  {19,  13946, 0xD315},
  {29,   8012, 0x683F},
  {31,  23427, 0x48BF},
  {37,  42013, 0xD041},
  {39,  28217, 0xBAF6},
  {40,  16176, 0xC372},
  {41,  16451, 0x36E2},
  {42,  37740, 0xA1D4},
  {43,  16347, 0xD9B7},
  {44,  41846, 0x364D},
  {45,   7257, 0x62D7},
  {48,   5584, 0xB163},
  {52,   6933, 0x4385},
  {53,  18545, 0xFA0E},
  {54,   5097, 0x2A29},
  {59,  18875, 0xF576},
  {0xff, 0, 0}
};


roomdata_t disk1_de[] = {
  {0,   1916, 0x4220},
  {15,  39246, 0x8C60},
  {20,  17353, 0x1173},
  {21,   7017, 0x62DE},
  {22,  12439, 0xE4D9},
  {23,  36666, 0xB08F},
  {24,  12864, 0x300A},
  {25,  39015, 0xC668},
  {26,  30977, 0x9D7B},
  {27,  40849, 0x8A7C},
  {28,  57553, 0x0B60},
  {30,  31977, 0x8437},
  {32,  29830, 0xB6C9},
  {33,  40401, 0x5E76},
  {34,   3283, 0x4462},
  {35,  37536, 0x3CFF},
  {36,  16956, 0x1E9D},
  {38,  40316, 0x83E2},
  {46,  17743, 0x2B66},
  {47,  51542, 0x5F85},
  {49,  18901, 0xA43C},
  {50,   6405, 0xCC46},
  {51,  14260, 0xADFB},
  {55,   9814, 0x6C53},
  {56,   6669, 0x3BB7},
  {57,   2255, 0xCDA9},
  {58,   5405, 0x03CB},
  {0xff, 0, 0}
};

roomdata_t disk2_de[] = {
  {1,  57470, 0x6758},
  {2,  34778, 0xD77F},
  {3,  37674, 0x76C2},
  {4,  11734, 0xC076},
  {5,  13533, 0x1728},
  {6,  17691, 0xC3BD},
  {7,  24532, 0xFF42},
  {8,  25267, 0x3240},
  {9,  14367, 0x65B4},
  {10,  31412, 0x28E5},
  {11,  60090, 0x7E39},
  {12,  19042, 0x53B3},
  {13,  36410, 0xE257},
  {14,  16737, 0x2BCF},
  {16,  24834, 0x0883},
  {17,  22649, 0x34C0},
  {18,  23302, 0x0CE8},
  {19,  14022, 0xA8FF},
  {29,   8021, 0xB185},
  {31,  23505, 0xD7A3},
  {37,  42025, 0xED3A},
  {39,  28220, 0x690F},
  {40,  16328, 0xDCC6},
  {41,  16464, 0xFEFF},
  {42,  37786, 0x6D8D},
  {43,  16369, 0xFDED},
  {44,  41901, 0x98DD},
  {45,   7373, 0x9E6A},
  {48,   5591, 0xA979},
  {52,   6951, 0xBB0F},
  {53,  18559, 0xDD86},
  {54,   5097, 0x2A29},
  {59,  18875, 0xF576},
  {0xff, 0, 0}
};

roomdata_t disk1_fr[] = {
  {0,   1916, 0x1366},
  {15,  39269, 0x778E},
  {20,  17363, 0x9ADD},
  {21,   7071, 0x287C},
  {22,  12435, 0x213C},
  {23,  36643, 0x77F5},
  {24,  12914, 0x2C91},
  {25,  39080, 0x3A59},
  {26,  30911, 0x3E2B},
  {27,  40926, 0xE12B},
  {28,  57644, 0x1A41},
  {30,  31999, 0x82F2},
  {32,  29839, 0xB86B},
  {33,  40469, 0x9599},
  {34,   3274, 0x3BAD},
  {35,  37608, 0x999B},
  {36,  16971, 0x1295},
  {38,  40339, 0xAC67},
  {46,  17743, 0x437E},
  {47,  51542, 0x5F85},
  {49,  18958, 0xB11F},
  {50,   6439, 0xDE86},
  {51,  14260, 0xADFB},
  {55,   9814, 0x6C53},
  {56,   6687, 0xCD0E},
  {57,   2255, 0xCDA9},
  {58,   5405, 0x03CB},
  {0xff, 0, 0}
};

roomdata_t disk2_fr[] = {
  {1,  57617, 0x06D2},
  {2,  34964, 0x27E8},
  {3,  37690, 0x18A8},
  {4,  11894, 0xE709},
  {5,  13567, 0x5807},
  {6,  17660, 0xB85F},
  {7,  24633, 0xC0D3},
  {8,  25267, 0x7753},
  {9,  14383, 0x34BD},
  {10,  31480, 0x1BDE},
  {11,  60094, 0xAA36},
  {12,  19008, 0xA712},
  {13,  36468, 0x344A},
  {14,  16760, 0x5E90},
  {16,  24893, 0xB401},
  {17,  22721, 0xA260},
  {18,  23321, 0x76CC},
  {19,  14063, 0x8CCF},
  {29,   8080, 0xB0AE},
  {31,  23539, 0xACF1},
  {37,  42041, 0x729A},
  {39,  28220, 0x3BF8},
  {40,  16305, 0xA756},
  {41,  16429, 0xBD95},
  {42,  37820, 0x30B7},
  {43,  16385, 0x191C},
  {44,  41995, 0x8E1A},
  {45,   7502, 0xE45B},
  {48,   5593, 0x7EE2},
  {52,   6953, 0x87EA},
  {53,  18553, 0x56A0},
  {54,   5097, 0x2A29},
  {59,  18875, 0xF576},
  {0xff, 0, 0}
};

roomdata_t *langs_disk1[] = {
  disk1_en,
  disk1_de,
//  disk1_fr,
  0
};

roomdata_t *langs_disk2[] = {
  disk2_en,
  disk2_de,
//  disk2_fr,
  0
};


procbehaviour_t proc_behaviours[] = {
  {0, 0, 0, 0, 0, 0},
  {&behaviourConfigIdle, &behaviourConfigInit, &behaviourConfigWait, 0, 0, 0},
  {&behaviourExtractIdle, &behaviourExtractInit, 0, &behaviourExtractRead, &behaviourExtractWrite, &behaviourExtractFinish},
  {&behaviourBuildIdle, &behaviourBuildInit, 0, &behaviourBuildRead, &behaviourBuildWrite, &behaviourBuildFinish},
  {&behaviourValidIdle, &behaviourValidInit, 0, &behaviourValidRead, 0, &behaviourValidFinish},
  {0, 0, 0, 0, 0, 0}
}; 

char adfFileName[65];
char lflfilename[] = "00.LFL,S,W";
char lflfileread[] = "00.LFL,S,R";
char lflfileadf[] = "00.LFL";
char str_filesize[] = "                    ";

struct Device *dev;
struct Volume *vol;
struct List *list, *cell;

uint8_t __huge *file_pos;
uint32_t file_size;

uint8_t __huge *procOutput;


#define ADF_MEMORY ((uint8_t __huge *)0x08000000)
#define FILE_MEMORY ((uint8_t __huge *)0x40000)


extern uint16_t mouseXPos;
extern uint16_t mouseYPos;
extern uint8_t kernal_get_last_error(void);
extern void _prepareKernalWrite(void);
extern void _performKernalWrite(void);
extern void _prepareKernalRead(void);
extern void _performKernalRead(void);
extern void _finishKernalReadWrite(void);


int16_t new_x;
int16_t new_y;


static int8_t check_mouse_movement(uint8_t pot, uint8_t old_pot) 
{
  uint8_t diff = (pot - old_pot) & 0x7f;
  if (diff < 64) {
    return (int8_t)diff >> 1; // divide by 2 but keep sign/msb
  }
  // handle negative value, add two msb sign bits and mask out noise bit
  diff |= 0xc1;
  if (diff != 0xff) {
    ++diff;
    return (int8_t)diff >> 1;
  }
  return 0;
}


static int8_t apply_acceleration(int8_t value)
{
  //uint8_t abs_diff = abs8(value);
  uint8_t abs_diff;
  __asm(" tax\n"
        " bpl done\n"
        " neg a\n"
        "done:"
        : "=Ka"(abs_diff)
        : "Ka"(value)
        : __REGA, __REGX);

  if (abs_diff > 10) {
    return (value << 2) + value;
  }
  if (abs_diff > 5) {
    return (value << 1) + value;
  }
  return value;
}

static void handle_mouse(void)
{
  static uint8_t old_potx = 0;
  static uint8_t old_poty = 0;
  uint8_t potx = SID1.ad1;
  uint8_t poty = SID1.ad2;
  // prepare CIA1 already now for joystick handling, as this takes some time
  CIA1.pra  = 0xff;

  int8_t diff = check_mouse_movement(potx, old_potx);
  if (diff) {
    new_x += apply_acceleration(diff);
    old_potx = potx;
  }
  diff = check_mouse_movement(poty, old_poty);
  if (diff) {
    new_y -= apply_acceleration(diff);
    old_poty = poty;
  }
}

/*static void handle_joystick(void)
{
  static uint8_t old_joy1;
  uint8_t joy2 = CIA1.pra;
  uint8_t joy1 = CIA1.prb;
  if (!(joy2 & 0x01)) {
    new_y -= 2;
  } 
  else if (!(joy2 & 0x02)) {
    new_y += 2;
  }
  if (!(joy2 & 0x04)) {
    new_x -= 2;
  }
  else if (!(joy2 & 0x08)) {
    new_x += 2;
  }
  if (ui_state & UI_FLAGS_ENABLE_CURSOR) {
    input_button_pressed = (!(joy2 & 0x10) || !(joy1 & 0x10)) ? INPUT_BUTTON_LEFT : 0;
  }
  
  if ((old_joy1 & 1) && !(joy1 & 1)) {
    // edge triggered right mouse button is handled as override key
    input_key_pressed = vm_read_var8(VAR_OVERRIDE_KEY);
  }
  old_joy1 = joy1;
}*/


void input_update(void) {
  new_x = mouseXPos;
  new_y = mouseYPos;

  handle_mouse();
  //handle_joystick();
  CIA1.pra = 0x40; // prepare CIA1 alredy for sampling mouse, as this takes some time

  if (new_x < 0) {
    new_x = 0;
  }
  else if (new_x > 319) {
    new_x = 319;
  }
  if (new_y < 0) {
    new_y = 0;
  }
  else if (new_y > 199) {
    new_y = 199;
  }

  mouseXPos = new_x;
  mouseYPos = new_y;
}





char toUpperCase(char data) {
  if ((data >= 97) && (data <= 122)) {
    return data - 32;
  } else {
    return data;
  }
}

void writetwodecimalstr(char *buf, uint8_t pos, uint8_t value) {
  uint8_t tens = (value / 10);
  uint8_t ones = (value - (tens * 10)) + 0x30;
  tens +=  0x30;

  buf[pos] = tens;
  buf[pos+1] = ones;
}

uint32_t places[] = {
  100000,
   10000,
    1000,
     100,
      10,
       1
};

void writesixdecimalstr(char *buf, uint8_t pos, uint32_t value) {
  uint32_t residual = (value > 999999L) ? 0 : value;
  uint8_t  values[6];

  for (uint8_t i = 0; i < 6; i++) {
    values[i] = (uint8_t)(residual / places[i]);
    residual -= (uint32_t)values[i] * places[i];
  }

  uint8_t doout = 0;
  uint8_t idx = pos;
  for (uint8_t i = 0; i < 6; i++) {
    doout = doout || (values[i] > 0) || (i == 5);
    if (doout) {
      buf[idx] = values[i] + 0x30;
    } else {
      buf[idx] = 0x20;
    }
    idx++;
  }
}

void prepareLFLFileName(uint8_t roomno) {
  writetwodecimalstr(lflfilename, 0, roomno);
  writetwodecimalstr(lflfileread, 0, roomno);
  writetwodecimalstr(lflfileadf, 0, roomno);
}


void performKernalHeaderChange(uint8_t diskNo) {
  __asm(
    " .extern _performKernalHeaderChange \n"
    "   jsr _performKernalHeaderChange \n"
    :
    : "Ka" (diskNo)
    : __REGA, __REGX, __REGY, __REGZ
  );
};

void performKernalScatchAllRooms(void) {
  __asm(
    " .extern _performKernalScatchAllRooms \n"
    "   jsr _performKernalScatchAllRooms \n"
    :
    : 
    : __REGA, __REGX, __REGY, __REGZ
  );
};

void performKernalValidate(void) {
  __asm(
    " .extern _performKernalValidate \n"
    "   jsr _performKernalValidate \n"
    :
    : 
    : __REGA, __REGX, __REGY, __REGZ
  );
};



void prepareKernalWrite(char *filename, uint8_t len) {
  __asm(
    " .extern _prepareKernalWrite \n"
    "   lda %[ln] \n"
    "   ldx %[fn] \n"
    "   ldy %[fn] + 1 \n"
    "   jsr _prepareKernalWrite \n"
    :
    : [fn] __KZ16 (filename), [ln] __KZ08 (len)
    : __REGA, __REGX, __REGY, __REGZ
  );
}

void performKernalWrite(uint32_t source, uint32_t size) {
  kernalWriteSrc = source;
  kernalWriteSiz = size;

  _performKernalWrite();
}

void finishKernalReadWrite(void) {
  _finishKernalReadWrite();
}

void prepareKernalRead(char *filename, uint8_t len) {
  __asm(
    " .extern _prepareKernalRead \n"
    "   lda %[ln] \n"
    "   ldx %[fn] \n"
    "   ldy %[fn] + 1 \n"
    "   jsr _prepareKernalRead \n"
    :
    : [fn] __KZ16 (filename), [ln] __KZ08 (len)
    : __REGA, __REGX, __REGY, __REGZ
  );
}

void performKernalRead(uint32_t *source, uint32_t *size) {
  kernalWriteSrc = *source;
  kernalWriteSiz = *size;

  _performKernalRead();

  *source = kernalWriteSrc;
  *size = kernalWriteSiz;
}



uint8_t readDirectoryFiles(const char *ext) {
  uint8_t result = 0;
  uint8_t drive, desc;
  dirent_t *entry = (dirent_t *)(0x0800);

  hdos_closeall();

  hdos_close_file();

  hdos_getdefdrive(&drive);

  if (hdos_selectdrive(drive)) {
    *(uint8_t *)(0xd020) = 3;
    return result;
  };

  if (hdos_cdrootdir(drive)) {
    *(uint8_t *)(0xd020) = 4;
    return result;
  }

  if (hdos_open_dir(&desc)) {
    *(uint8_t *)(0xd020) = 5;
    return result;
  }

  uint8_t  __huge *out = (uint8_t __huge *)(0x016000);

  while (!hdos_read_dir(desc)) {
    uint8_t found = 0;

    if (!(entry->filetype & (FT_SUBDIR | FT_HIDDEN | FT_SYSTEM  | FT_VOLLABEL))) {
      found = 1;

      for (uint8_t i = 0; i < 3; ++i) {
        if (toUpperCase(entry->fileext[i]) != ext[i]) {
          found = 0;
          break;
        }
      }

      if (found && (result < 254)) {
        result++;

        for (uint8_t i = 0; i < 64; ++i) {
          *out = entry->filename[i];
          ++out;
        }
        *out = 0;
        ++out;
        *out = entry->namelen;
        ++out;
      }
    }
  }
  hdos_close_dir(desc);
  
  return result;
}


uint8_t configurationInvalid(void) {
  uint8_t result = 0;

  if (ctl_mmsetup_welc_0_3._element._object.tag) {
    if (dest_details[0].type == SETTINGT_NONE && dest_details[1].type == SETTINGT_NONE) {
      result = 1;
    } else {
      if (dest_details[0].type != SETTINGT_NONE && dest_details[2].type == SETTINGT_NONE) {
        result = 1;
      }
      if (dest_details[1].type != SETTINGT_NONE && dest_details[3].type == SETTINGT_NONE) {
        result = 1;
      }
    }
  }

  if (result == 0 && ctl_mmsetup_welc_0_4._element._object.tag) {
    if (dest_details[4].type == SETTINGT_NONE || dest_details[5].type == SETTINGT_NONE) {
      result = 2;
    }
  }

  if (result == 0 && ctl_mmsetup_welc_0_5._element._object.tag) {
    if (dest_details[0].type == SETTINGT_NONE && dest_details[1].type == SETTINGT_NONE) {
      result = 3;
    }
  }


  return result;
}

void writeToProcOutput(char *text) {
  uint8_t i = 0;
  while (i < 40) {
    uint8_t data = text[i];
    *procOutput = data;
    ++procOutput;
    ++i;
    if (!data) {
      break;
    }
  }

  while (i < 40) {
    ++procOutput;
    ++i;
  }

  lbx_mmsetup_proc_0_11.linescnt = lbx_mmsetup_proc_0_11.linescnt + 1;

  if (lbx_mmsetup_proc_0_11.linescnt > lbx_mmsetup_proc_0_11._control._element.height) {
    lbx_mmsetup_proc_0_11.linesoff = lbx_mmsetup_proc_0_11.linescnt - lbx_mmsetup_proc_0_11._control._element.height + 1;
  }

  zptrself = (uint32_t)((karlObject_t __huge *)&lbx_mmsetup_proc_0_11);
  karlObjIncludeState(STATE_CHANGED);
}

void initiateProcess(void) {
  outputDisk = 0;
  newDisk = 1;
  roomidx = 0;
  roompreprep = 0;
  haveRoom60 = 0;
  langidx = 0xff;

  procOutput = (uint8_t __huge *)LISTBOXLINESMEM;

  lbx_mmsetup_proc_0_11.linescnt = 0;
  lbx_mmsetup_proc_0_11.currline = 0;
  lbx_mmsetup_proc_0_11.linesoff = 0;
  lbx_mmsetup_proc_0_11.hotline = 0;
  lbx_mmsetup_proc_0_11.selline = 0xff;

  uint16_t max = 0;

  if (configProcFlags & PROCFL_EXTRACT) {
    if (dest_details[0].type != SETTINGT_NONE) {
      max += (sizeof(disk1_en) / sizeof(roomdata_t)) - 1;
    }
    if (dest_details[1].type != SETTINGT_NONE) {
      max += (sizeof(disk2_en) / sizeof(roomdata_t)) - 1;
    }
  }

  if (configProcFlags & PROCFL_BUILD) {
    if (dest_details[0].type != SETTINGT_NONE) {
      max++;
    }
    if (dest_details[1].type != SETTINGT_NONE) {
      max++;
    }
  }

  if (configProcFlags & PROCFL_VALIDATE) {
    if (dest_details[0].type != SETTINGT_NONE) {
      max += (sizeof(disk1_en) / sizeof(roomdata_t)) - 1;
    }
    if (dest_details[1].type != SETTINGT_NONE) {
      max += (sizeof(disk2_en) / sizeof(roomdata_t)) - 1;
    }
  }

  zptrself = (uint32_t)((karlObject_t __huge *)&pgb_mmsetup_proc_0_4);
  progressResetMax(max);

  writeToProcOutput("PROCESSING...");

  ctl_mmsetup_proc_0_6.text_p = (karlFarPtr_t)0;
  zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_0_6);
  karlObjIncludeState(STATE_DIRTY);

  ctl_mmsetup_proc_0_10.text_p = (karlFarPtr_t)0;
  ctl_mmsetup_proc_0_10._element.colour = CLR_TEXT;
  zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_0_10);
  karlObjIncludeState(STATE_DIRTY);

  zptrself = (uint32_t)((karlObject_t __huge *)&lbx_mmsetup_proc_0_11);
  karlObjExcludeState(STATE_ENABLED);
  karlObjIncludeState(STATE_CHANGED);

  zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_1_1);
  karlObjExcludeState(STATE_ENABLED);

  zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_1_0);
  karlObjExcludeState(STATE_ENABLED);

  ctl_mmsetup_proc_1_2._element._object.tag = 1;
  ctl_mmsetup_proc_1_2.text_p = (karlFarPtr_t)str_mmsetup_buttons_1;
  zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_1_2);
  karlObjIncludeState(STATE_CHANGED);

  judeActivateCtrl();

  procAbort = 0;
  procContinue = 0;
  procError = 0;
  process = PROC_CONFIGURE;
  procstate = PROCST_IDLE;

  //configProcFlags = PROCFL_CONFIGURE | PROCFL_BUILD | PROCFL_EXTRACT;
  doneProcFlags = 0;
}


void cancelProcess(void) {
  procAbort = 1;
}

void continueProcess(void) {
  procContinue = 1;
}


void copyFileName(uint8_t detail, char *fileName) {
  for (uint8_t i = 0; i < dest_details[detail].namelen; ++i) {
    fileName[i] = dest_details[detail].fileName[i];

    //dengland Is this debugging and can go?
    *(uint8_t *)(0x0800 + i) = dest_details[detail].fileName[i];
  }
  fileName[dest_details[detail].namelen] = 0;
}


void updateProcess(void) {
  if (process ==  PROC_COMPLETE) {
    writeToProcOutput("COMPLETE");

    if (procError) {
      ctl_mmsetup_proc_0_10.text_p = (karlFarPtr_t)str_mmsetup_proc_9;
      ctl_mmsetup_proc_0_10._element.colour = CLR_SYSS_TEXT | 0x0A;
    } else {
      ctl_mmsetup_proc_0_10.text_p = (karlFarPtr_t)str_mmsetup_proc_10;
      ctl_mmsetup_proc_0_10._element.colour = CLR_TEXT;
    }

    zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_0_10);
    karlObjIncludeState(STATE_DIRTY);

    zptrself = (uint32_t)((karlObject_t __huge *)&lbx_mmsetup_proc_0_11);
    karlObjIncludeState(STATE_ENABLED);

    zptrself = (uint32_t)((karlObject_t __huge *)&pnl_mmsetup_proc_0);
    karlObjIncludeState(STATE_DIRTY);

    zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_0_2);
    karlObjExcludeState(STATE_VISIBLE);
    
    ctl_mmsetup_proc_1_2._element._object.tag = 0;
    ctl_mmsetup_proc_1_2.text_p = (karlFarPtr_t)str_mmsetup_buttons_6;
    zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_1_2);
    karlObjIncludeState(STATE_CHANGED);

    zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_1_1);
    karlObjExcludeState(STATE_ENABLED);

    zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_1_0);
    karlObjIncludeState(STATE_ENABLED);

    judeActivateCtrl();

    judeSetPointer(MPTR_NORMAL);

    process = PROC_NONE;
  } else if (process != PROC_NONE) {
    void (* behaviour)(void) = proc_behaviours[process][procstate];

    if (behaviour) {
      behaviour();
    } else {
      writeToProcOutput("INTERNAL ERROR");
      process = PROC_NONE;
    }
  }
}

void processError(char *reason) {
  process = PROC_COMPLETE;
  procstate = PROCST_IDLE;

  procError = 1;

  writeToProcOutput(reason);
}


uint16_t chks = 0;

uint8_t verifyMemory(uint8_t __huge *mem, uint32_t size, uint16_t check) {
  uint32_t nw = size >> 1;
  uint16_t num_words = (uint16_t)nw;
  
  if (size & 0x00000001) {
    mem[size] = 0;
    num_words++;
  }
  
  uint8_t __huge *ptr = mem;
  chks = 0;

  
  uint8_t b;
  uint16_t word;

  for (uint16_t i = 0; i < num_words; i++) {
    b = *ptr++;
    word = b ^ 0xff;
  
    b = *ptr++;
    word |= (uint16_t)(b ^ 0xff) << 8;

    chks += word;
  } 
  
  return chks == check;
}


void behaviourConfigIdle(void) {
  procstate = PROCST_INIT;
}

void behaviourConfigInit(void) {
  //find next job or disk
  if (procAbort || (outputDisk > 1)) {
    process = PROC_COMPLETE;
    procstate = PROCST_IDLE;
  } else {
    if (dest_details[outputDisk].type != SETTINGT_NONE) {
      if (newDisk) {
        if (dest_details[outputDisk].type == SETTINGT_DISK) {

          char text[20] = "REQUIRE DISK  #00";
      
          writetwodecimalstr(text, 15, outputDisk + 1);
          writeToProcOutput(text);
      
          procstate = PROCST_WAIT;
          procContinue = 0;
      
          zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_0_2);
          karlObjIncludeState(STATE_VISIBLE);
      
          zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_1_1);
          karlObjIncludeState(STATE_ENABLED);

          return;
        } else {
          writeToProcOutput("MOUNT   IMAGE...");
          
          procstate = PROCST_WAIT;
          return;
        }
      } else {
        if (configProcFlags & PROCFL_EXTRACT && !(doneProcFlags & PROCFL_EXTRACT)) {
          process = PROC_EXTRACT;
          procstate = PROCST_IDLE;
          return;
        } else if (configProcFlags & PROCFL_BUILD && !(doneProcFlags & PROCFL_BUILD)) {
          process = PROC_BUILD;
          procstate = PROCST_IDLE;
          return;
        } else if (configProcFlags & PROCFL_VALIDATE && !(doneProcFlags & PROCFL_VALIDATE)) {
          process = PROC_VALIDATE;
          procstate = PROCST_IDLE;
          return;
        }
      }
    }

    //try next disk   
    newDisk = 1;   
    outputDisk++;
    doneProcFlags = 0;
    procstate = PROCST_IDLE;
  }
}

void behaviourConfigWait(void) {
  if (!procAbort && dest_details[outputDisk].type == SETTINGT_IMGE) {
    copyFileName(outputDisk, adfFileName);

    if (hdos_set_filename(adfFileName)) {
      writeToProcOutput(adfFileName);
      
      processError("SETNAME D81 ERROR");
      return;
    } else if (hdos_attachD810()) {
      writeToProcOutput(adfFileName);
      processError("MOUNT D81 ERROR");
      return;
    } else {    
      performKernalHeaderChange(outputDisk + 1);
      
      if (configProcFlags & PROCFL_EXTRACT) {
        performKernalScatchAllRooms();
      }

      performKernalValidate();

      procstate = PROCST_INIT;
      newDisk = 0;
      return;
    }
  }
  else if (procContinue) {
    zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_1_1);
    karlObjExcludeState(STATE_ENABLED);
    
    zptrself = (uint32_t)((karlObject_t __huge *)&pnl_mmsetup_proc_0);
    karlObjIncludeState(STATE_DIRTY);

    zptrself = (uint32_t)((karlObject_t __huge *)&ctl_mmsetup_proc_0_2);
    karlObjExcludeState(STATE_VISIBLE);

    performKernalHeaderChange(outputDisk + 1);

    if (configProcFlags & PROCFL_EXTRACT) {
      performKernalScatchAllRooms();
    }

    performKernalValidate();

    newDisk = 0;
    procstate = PROCST_INIT;
    procContinue = 0;
  } else if (procAbort) {
    process = PROC_COMPLETE;
    procstate = PROCST_IDLE;
  }
}

void behaviourBuildIdle(void) {
  procstate = PROCST_INIT;
}

void behaviourBuildInit(void) {
  if (!haveRoom60) {
    writeToProcOutput("BUILD   READ  D64 IMAGES");
    judeSetPointer(MPTR_WAIT);

    procstate = PROCST_READ;

  } else {
    judeSetPointer(MPTR_WAIT);

    file_size = room60size;
    file_pos = (uint8_t __huge *)(0x0001B000);

    writesixdecimalstr(str_filesize, 14, file_size);
    ctl_mmsetup_proc_0_6.text_p = (karlFarPtr_t)((char __huge *)str_filesize);
    zptrself = (uint32_t)((karlFarPtr_t)&ctl_mmsetup_proc_0_6);
    karlObjIncludeState(STATE_DIRTY);
  
    writeToProcOutput("BUILD   WRITE 60.LFL");

    zptrself = (uint32_t)((karlObject_t __huge *)&pgb_mmsetup_proc_0_8);
    progressResetMax(file_size);
  
    prepareLFLFileName(60);
    prepareKernalWrite(lflfilename, 10);

    procstate = PROCST_WRITE;
  }
}

void behaviourBuildRead(void) {
  copyFileName(4, adfFileName);

  if (hdos_set_filename(adfFileName)) {
    //error and finish
    processError("HDOS SETFN FAIL #1");
    return;
  };
  hdos_load_file_attic(0);

  copyFileName(5, adfFileName);
  if (hdos_set_filename(adfFileName)) {
    processError("HDOS SETFN FAIL #2");
    return;
  };
  hdos_load_file_attic(0x32000);
  
  if (readIndexFile((uint8_t __huge *)(0x08000000))) {
    processError("INDX INVALID");
    return;
  }
  
  uint8_t __huge *image1 = (uint8_t __huge *)(0x08000000);
  uint8_t __huge *image2 = (uint8_t __huge *)(0x08032000);
  uint8_t __huge *dest = (uint8_t __huge *)(0x0001B000);
  
  room60size = makeRoom54(image1, image2, dest);

  haveRoom60 = 1;
  judeSetPointer(MPTR_NORMAL);
  procstate = PROCST_INIT;
}

void behaviourBuildWrite(void) {
  uint32_t next_size = 254;

  if (next_size > file_size) {
    next_size = file_size;
  }

  judeSetPointer(MPTR_WAIT);

  if (!procAbort) {
    performKernalWrite((uint32_t)file_pos, next_size);

    uint8_t error = kernal_get_last_error();

    if (error) {
      processError("D81 WRITE ERROR");
      finishKernalReadWrite();
      
      return;
    }
  }
  
  file_size -= next_size;
  file_pos += next_size;
  zptrself = (uint32_t)((karlObject_t __huge *)&pgb_mmsetup_proc_0_8);
  progressIncValue(next_size);

  if (file_size == 0) {
    finishKernalReadWrite();

    if (kernal_get_status()) {
      processError("FILE CLOSE ERROR");
      return;
    }

    zptrself = (uint32_t)((karlObject_t __huge *)&pgb_mmsetup_proc_0_4);
    progressIncValue(1);
    procstate = PROCST_FINISH;
  }

  judeSetPointer(MPTR_NORMAL);
}

void behaviourBuildFinish(void) {
  
  doneProcFlags |= PROCFL_BUILD;
  process = PROC_CONFIGURE;
  procstate = PROCST_IDLE;
}


void behaviourValidIdle(void) {
  roomidx = 0;
  roompreprep = 0;

  procstate = PROCST_INIT;
}

void behaviourValidInit(void) {
  if (outputDisk > 1) {
    process = PROC_COMPLETE;
    procstate = PROCST_IDLE;
    return;
  } else if  (dest_details[outputDisk].type == SETTINGT_NONE) {
    procstate = PROCST_FINISH;
    return;
  }

  roomdata_t *rooms;
  
  if (outputDisk == 0) {
    rooms = langs_disk1[0];
  } else {
    rooms = langs_disk2[0];
  }

  if (rooms[roomidx].room == 0xff) {
    roomidx = 0;
    procstate = PROCST_FINISH;
    return;
  }

  judeSetPointer(MPTR_WAIT);

  char text[] = "VERIFY  READ  00.LFL";
  writetwodecimalstr(text, 14, rooms[roomidx].room);
  writeToProcOutput(text);

  prepareLFLFileName(rooms[roomidx].room);

  file_pos = FILE_MEMORY;
  file_size = 0;

  prepareKernalRead(lflfileread, 10);
  if (kernal_get_last_error()) {
    processError("D81 PREPARE ERROR");
    return;
  }

  judeSetPointer(MPTR_NORMAL);
  procstate = PROCST_READ;
}

void behaviourValidRead(void) {
  roomdata_t *rooms;
  
  if (outputDisk == 0) {
    rooms = langs_disk1[0];
  } else {
    rooms = langs_disk2[0];
  }
  
  uint32_t nextpos = (uint32_t)(file_pos);
  uint32_t nextsz = 253;
  performKernalRead(&nextpos, &nextsz);
  file_pos = (uint8_t __huge *)nextpos;
  file_size += 253 - nextsz;

  if (file_size > 80000) {
    processError("INTERNAL ERROR");
    return;
  }

  writesixdecimalstr(str_filesize, 14, file_size);
  ctl_mmsetup_proc_0_6.text_p = (karlFarPtr_t)((char __huge *)str_filesize);
  zptrself = (uint32_t)((karlFarPtr_t)&ctl_mmsetup_proc_0_6);
  karlObjIncludeState(STATE_DIRTY);

  if (nextsz > 0) {
    finishKernalReadWrite();

    if (langidx != 0xff) {
      if (outputDisk == 0) {
        rooms = langs_disk1[langidx];
      } else {
        rooms = langs_disk2[langidx];
      }

      if (file_size != rooms[roomidx].size || !verifyMemory(FILE_MEMORY, file_size, rooms[roomidx].check)) {
        processError("VERIFY  FAIL");
        return;
      } else {
        writeToProcOutput("VERIFY  PASS");
      }
    } else {
      uint8_t nextlang = 0;

      while (1) {
        if (outputDisk == 0) {
          rooms = langs_disk1[nextlang];
        } else {
          rooms = langs_disk2[nextlang];
        }

        if (!rooms) {
          break;
        }

        if (file_size == rooms[roomidx].size && verifyMemory(FILE_MEMORY, file_size, rooms[roomidx].check)) {
          break;
        }

        nextlang++;
      }
      
      if (!rooms) {
        processError("VERIFY  FAIL");
        return;
      } else if (nextlang == 0) {
        writeToProcOutput("VERIFY  PASS ENGLISH");
      } else if (nextlang == 1) {
        writeToProcOutput("VERIFY  PASS GERMAN");
      } else {
        writeToProcOutput("VERIFY  PASS FRENCH");
      }
    }

    roomidx++;
    procstate = PROCST_INIT;

    zptrself = (uint32_t)((karlObject_t __huge *)&pgb_mmsetup_proc_0_4);
    progressIncValue(1);
  }
}

void behaviourValidFinish(void) {
  writeToProcOutput("VERIFY  FINISH");
  judeSetPointer(MPTR_NORMAL);
  
  doneProcFlags |= PROCFL_VALIDATE;
 
  process = PROC_CONFIGURE;
  procstate = PROCST_IDLE;
}


void behaviourExtractIdle(void) {
    procstate = PROCST_INIT;
}

void behaviourExtractInit(void) {
  if (outputDisk > 1) {
    process = PROC_COMPLETE;
    procstate = PROCST_IDLE;
    return;
  } else if  (dest_details[outputDisk].type == SETTINGT_NONE) {
    procstate = PROCST_FINISH;
    return;
  }

  writeToProcOutput("EXTRACT INIT");
            
  judeSetPointer(MPTR_WAIT);
  roomidx = 0;
  roompreprep = 0;
  
  copyFileName(outputDisk + 2, adfFileName);
  if (hdos_set_filename(adfFileName) ) {
    processError("HDOS SETFN FAIL");
    return;
  };
  hdos_load_file_attic(0);

  if (adf_init(ADF_MEMORY) != ADF_OK) {
    processError("ADF INIT ERROR");
    return;
  }
  
  if (adf_chdir("rooms") != ADF_OK) {
    processError("ADF CHDIR ERROR");
    return;
  }

  if (langidx == 0xff) {
    prepareLFLFileName(0);
    if (adf_read_file(lflfileadf, FILE_MEMORY, &file_size) != ADF_OK) {
      processError("ADF READ INDEX ERROR");
      return;
    }

    //fixme dengland use langs_disk1 and loop

    if (file_size == disk1_en[0].size && verifyMemory(FILE_MEMORY, file_size, disk1_en[0].check)) {
      writeToProcOutput("ENGLISH LANGUAGE DETECTED");
      langidx = 0;
    } else if (file_size == disk1_de[0].size && verifyMemory(FILE_MEMORY, file_size, disk1_de[0].check)) {
      writeToProcOutput("GERMAN  LANGUAGE DETECTED");
      langidx = 1;
    // } else if (file_size == disk1_fr[0].size && verifyMemory(FILE_MEMORY, file_size, disk1_fr[0].check)) {
    //   writeToProcOutput("FRENCH LANGUAGE DETECTED");
    //   langidx = 2;
    } else {
      writesixdecimalstr(str_filesize, 14, chks);
      ctl_mmsetup_proc_0_6.text_p = (karlFarPtr_t)((char __huge *)str_filesize);
      zptrself = (uint32_t)((karlFarPtr_t)&ctl_mmsetup_proc_0_6);
      karlObjIncludeState(STATE_DIRTY);
    
      processError("ADF INDEX UNKNOWN LANG");
      return;
    }
  }

  roomdata_t *rooms;
  if (outputDisk == 0) {
    rooms = langs_disk1[langidx];
  } else {
    rooms = langs_disk2[langidx];
  }
  
  while (rooms[roompreprep].room != 0xff) {
    prepareLFLFileName(rooms[roompreprep].room);

    if (adf_read_file(lflfileadf, FILE_MEMORY, &file_size) != ADF_OK) {
      processError("ADF PREFETCH ERROR");
      return;
    }

    if (file_size != rooms[roompreprep].size) {
      processError("ADF SIZE CHECK INVALID");
      return;
    }

    if (!verifyMemory(FILE_MEMORY, file_size, rooms[roompreprep].check)) {
      writesixdecimalstr(str_filesize, 14, roompreprep);
      ctl_mmsetup_proc_0_6.text_p = (karlFarPtr_t)((char __huge *)str_filesize);
      zptrself = (uint32_t)((karlFarPtr_t)&ctl_mmsetup_proc_0_6);
      karlObjIncludeState(STATE_DIRTY);
      
      processError("ADF CHECKSUM INVALID");
      return;
    }

    roompreprep++;
  }

  procstate = PROCST_READ;
  judeSetPointer(MPTR_NORMAL);
}

void behaviourExtractRead(void) {
  roomdata_t *rooms;
  
  if (outputDisk == 0) {
    rooms = langs_disk1[langidx];
  } else {
    rooms = langs_disk2[langidx];
  }

  if (rooms[roomidx].room == 0xff) {
    roomidx = 0;
    procstate = PROCST_FINISH;
    return;
  }

  char text[] = "EXTRACT READ  00.LFL";
  writetwodecimalstr(text, 14, rooms[roomidx].room);
  writeToProcOutput(text);

  prepareLFLFileName(rooms[roomidx].room);

  if (adf_read_file(lflfileadf, FILE_MEMORY, &file_size) != ADF_OK) {
    processError("ADF READ ERROR");
    return;
  }

  writesixdecimalstr(str_filesize, 14, file_size);
  ctl_mmsetup_proc_0_6.text_p = (karlFarPtr_t)((char __huge *)str_filesize);
  zptrself = (uint32_t)((karlFarPtr_t)&ctl_mmsetup_proc_0_6);
  karlObjIncludeState(STATE_DIRTY);
  
  prepareKernalWrite(lflfilename, 10);
  if (kernal_get_last_error()) {
    processError("D81 PREPARE ERROR");
    return;
  }

  file_pos = FILE_MEMORY;

  zptrself = (uint32_t)((karlObject_t __huge *)&pgb_mmsetup_proc_0_8);
  progressResetMax(file_size);

  char text2[] = "EXTRACT WRITE 00.LFL";
  writetwodecimalstr(text2, 14, rooms[roomidx].room);
  writeToProcOutput(text2);

  procstate = PROCST_WRITE;
}

void behaviourExtractWrite(void) {
  uint32_t next_size = 254;

  if (next_size > file_size) {
    next_size = file_size;
  }

  judeSetPointer(MPTR_WAIT);

  if (!procAbort) {
    performKernalWrite((uint32_t)file_pos, next_size);

    uint8_t error = kernal_get_last_error();

    if (error) {
      processError("D81 WRITE ERROR");
      finishKernalReadWrite();
      return;
    }
  }
  
  file_size -= next_size;
  file_pos += next_size;
  zptrself = (uint32_t)((karlObject_t __huge *)&pgb_mmsetup_proc_0_8);
  progressIncValue(next_size);

  if (file_size == 0) {
    finishKernalReadWrite();

    if (kernal_get_status()) {
      processError("FILE CLOSE ERROR");
      return;
    }

    if (!procAbort) {
      roomidx++;
      procstate = PROCST_READ;

      zptrself = (uint32_t)((karlObject_t __huge *)&pgb_mmsetup_proc_0_4);
      progressIncValue(1);
    } else {
      procstate = PROCST_FINISH;
    }
  }

  judeSetPointer(MPTR_NORMAL);
}


void behaviourExtractFinish(void) {
  writeToProcOutput("EXTRACT FINISH");
  judeSetPointer(MPTR_NORMAL);
  
  doneProcFlags |= PROCFL_EXTRACT;
 
  process = PROC_CONFIGURE;
  procstate = PROCST_IDLE;
}


#define UART_E_PRA  (*(volatile uint8_t *)              0xd607)
#define UART_E_DDR  (*(volatile uint8_t *)              0xd608)


void core_init(void) {
  CIA1.ddra   = 0xff; // set CIA1 port A as output
  CIA1.ddrb   = 0xff; // set CIA1 port B as output
  CIA1.pra    = 0xff; // connect mouse port 1 to SID1
  CIA1.prb    = 0xff; // pull all pins of port B high
  UART_E_DDR |= 0x02; // set UART_E pin as output
  UART_E_PRA |= 0x02; // set UART_E pin to high (controlling keyboard column C8 on the C65/MEGA65)
}
