// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
// Logic lật thẻ (thuần): 16 thẻ = 8 cặp.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define MEM_CARDS 16

enum { MEM_NONE = 0, MEM_FIRST, MEM_MATCH, MEM_MISS };

typedef struct {
    uint8_t face[MEM_CARDS];   // 0..7
    bool up[MEM_CARDS];        // đang ngửa (gồm cặp đã khớp)
    bool done[MEM_CARDS];      // đã khớp
    int first;                 // thẻ lật đầu trong lượt, -1 nếu chưa
    int second;                // thẻ thứ hai khi trượt (chờ úp lại), -1
    int moves, pairs;
} memory_t;

void memory_new(memory_t *m, uint32_t seed);
int memory_flip(memory_t *m, int i);   // MEM_NONE (bỏ qua) / FIRST / MATCH / MISS
void memory_hide_miss(memory_t *m);    // úp lại 2 thẻ trượt
bool memory_won(const memory_t *m);
