/* POOP COLOUR for the colour Tamagotchis (2026-12-31, Discord: "pink poop for all colour tamas"). Every COLOUR TMGC firmware
 * (Plus Color, Hexagontchi, iD L and editions, P's, 4U, 4U+, M!X, Meets, On, Some) has the same four poop pictures - a yellow
 * and a brown pile, big and small - and the iD / iD Lovely Melody one picture holding them; found by the checksum of their
 * pixels (no picture of the game is in TamaNest). Recolouring = the colour list of each picture rewritten in a PSRAM copy of
 * its 64 KB ROM block that the emulator reads instead (never saved or exported). */
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define POOP_MAX 8
/* the poop pictures in a ROM given as 64 KB blocks (NULL = empty): their start offsets; returns how many */
int poop_find(const uint8_t *const blk[128], uint32_t size, uint32_t *at, int max);
/* the picture at offset `at` (header + colour list lie in one block, `pic` = its first byte in that block): writes its
 * colours as `mode` (0 = the original from `orig`, 1 = pink) into `pic`. False if the colour list leaves the block. */
bool poop_colours(uint8_t *pic, const uint8_t *orig, uint32_t at, int mode);
