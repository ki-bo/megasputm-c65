//=============================================================================
//Ultimate SID Edition Room Builder
//=============================================================================
//
// Room file builder for Maniac Mansion Ultimate SID Edition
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


#include "room54.h"
#include <stdint.h>

#define NUM_ROOMS 59
#define NUM_SOUNDS 127
#define NUM_GLOBOBJS 775
#define NUM_COSTUMES 38
#define NUM_SCRIPTS 155

struct {
  uint8_t diskno[NUM_ROOMS];
  uint8_t roomno[NUM_ROOMS];
  uint32_t offset[NUM_ROOMS];
} rooms;

struct {
  uint8_t diskno[NUM_SOUNDS];
  uint8_t roomno[NUM_SOUNDS];
  uint32_t offset[NUM_SOUNDS];
} sounds;

uint16_t sectorOffsets[] = {
  0,
  0, 21, 42, 63, 84, 105, 126, 147, 168, 189, 210, 231, 252, 273, 294, 315, 336,
  357, 376, 395, 414, 433, 452, 471,
  490, 508, 526, 544, 562, 580,
  598, 615, 632, 649, 666
};

uint8_t mapAmigaSnds[] = {
       0,       //Reserved
       102,     //0
       2,
       0,   //>> 3 to 82 was 118
       0,   //>> 4 to 104 was 117
       0,   //>> 5 to 51 was 120 (duplicate)
       6,
       7,
       8,       //7
       9,
       10,      //68,47,119
       11,      //47
       12,
       13,
       14,
       15,
       16,
       17,
       18,
       19,
       20,
       21,      //18
       22,
       23,
       24,
       25,
       26,
       27,      //2
       28,
       29,
       30,
       31,
       32,
       33,
       34,
       35,
       36,
       37,
       38,
       39,
       40,
       41,
       42,      //122
       43,
       44,
       45,
       46,
       47,
       48,
       49,     
       50,
       120,    //<< 51 from 5 (is duplicate)
       52,
       53,
       54,
       55,
       56,
       57,
       58,
       59,
       60,
       61,
       62,
       63,
       64,
       65,
       66,
       67,
       19,      //68
       69,
       70,
       71,
       72,
       73,
       74,
       75,
       76,
       77,
       78,    //116,11,10
       79,
       80,
       81,
       118,     //<<82 from 3
       83,
       84,
       85,
       86,
       87,
       88,
       89,    //124
       90,
       91,
       92,
       93,
       94,
       95,    //104,103,102,95
       96,    //The database says 97 but its wrong
       97,
       98,
       99,
       100,
       101,
       122,
       123,
       117,     //<<104 from 4
       105,
       106,
       107,
       108,
       109,
       110,
       103,     //
       112,
       113,
       114,
       16,
       17,
       115,   //111
       121,
       104      //0
};



uint8_t readIndexFile(uint8_t __huge *image) {
  uint8_t __huge *f = image;

  //magic
  if ((*f++ != 0x31) || (*f++ != 0x0a)) {
    return 1;
  }

  //f += 2;     

  //object state
  f += NUM_GLOBOBJS;  

  //disk numbers
  for (uint8_t i = 0; i < NUM_ROOMS; ++i) {
    rooms.roomno[i] = i;
    rooms.diskno[i] = *f;
    f++;
  }

  //room offsets
  for (uint8_t i = 0; i < NUM_ROOMS; ++i) {
    uint8_t s = *f;
    f++;
    uint8_t t = *f;
    f++;

    uint32_t offs;

    if (i == 0) {
      offs = 0;
    } else {
      offs = (uint32_t)(sectorOffsets[t] + s) * 256;
    }

    rooms.offset[i] = offs;
  }

  //costume room numbers
  f += NUM_COSTUMES;

  //costume offsets
  f += NUM_COSTUMES * 2; 

  //script rooms
  f += NUM_SCRIPTS;

  //script offsets
  f += NUM_SCRIPTS * 2;

  //sound rooms
  for (uint8_t i = 0; i < NUM_SOUNDS; ++i) {
    sounds.roomno[i] = *f;
    f++;
  }

  //sound offsets
  for (uint8_t i = 0; i < NUM_SOUNDS; ++i) {
    uint16_t offs = *((uint16_t __huge *)f);
    f += 2;
    sounds.offset[i] = offs;
  }

  return 0;
}


uint8_t __huge *pushSound(uint8_t __huge *data, uint16_t *offs, uint8_t __huge **index, uint8_t __huge *dest) {
  uint16_t size;
  uint8_t __huge *q = dest;

  if (!data) {
    size = 0;
    *((uint16_t __huge *)(*index)) = 0;
  } else {
    size = *((uint16_t __huge *)data);

    if (size) {
      *((uint16_t __huge *)(*index)) = *offs;
    } else {
      *((uint16_t __huge *)(*index)) = 0;
    }
  }

  *index += 2;
  *offs += size;

  for (uint16_t i = 0; i < size; i++) {
    *q = data[i];
    q++;
  }

  return q;
}

uint16_t makeRoom54(uint8_t __huge *image1, uint8_t __huge *image2, uint8_t __huge *dest) {
  uint16_t sndcnt = sizeof(mapAmigaSnds);  //NUM_SOUNDS
  
  //space for size and index
  uint16_t offs = 4 + sndcnt * 2;
  uint8_t __huge *m = dest + offs;
  uint8_t __huge *p = dest + 4;

  for (uint8_t j = 0; j < sndcnt; j++) {
    uint8_t i = mapAmigaSnds[j];

    if (!i) {
      m = pushSound(0, &offs, &p, m);
      continue;
    }

    uint8_t __huge *data;
    
    uint8_t room = sounds.roomno[i];
    uint32_t resoffs = sounds.offset[i];

    uint32_t o;
    
    if  (resoffs < 0xffff) {
      o = resoffs + rooms.offset[room];

      if (rooms.diskno[room] == 0x32) {
        data = &image2[o];
      } else {
        data = &image1[o];
      }
    } else {
      data = 0;
      o = 0;
    }

    uint16_t size = *((uint16_t __huge *)data);

    m = pushSound(data, &offs, &p, m);
  }

  *(uint32_t __huge *)dest = (uint32_t)offs;

  for (uint16_t i = 0; i < offs; i++) {
    dest[i] = dest[i] ^ 0xff;
  }

  return offs;
}
