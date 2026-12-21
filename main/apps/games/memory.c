// SMARTPHONEMINI - Copyright (c) 2026 Xuan.NHT - GPL-3.0 (see LICENSE)
#include "apps/games/memory.h"

#include <string.h>

void memory_new(memory_t *m, uint32_t seed)
{
    memset(m, 0, sizeof(*m));
    for (int i = 0; i < MEM_CARDS; i++) {
        m->face[i] = (uint8_t)(i / 2);
    }
    uint32_t x = seed | 1u;
    for (int i = MEM_CARDS - 1; i > 0; i--) {   // Fisher-Yates
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        int j = (int)(x % (uint32_t)(i + 1));
        uint8_t t = m->face[i];
        m->face[i] = m->face[j];
        m->face[j] = t;
    }
    m->first = m->second = -1;
}

int memory_flip(memory_t *m, int i)
{
    if (i < 0 || i >= MEM_CARDS || m->up[i] || m->second >= 0) {
        return MEM_NONE;
    }
    m->up[i] = true;
    if (m->first < 0) {
        m->first = i;
        return MEM_FIRST;
    }
    int a = m->first;
    m->first = -1;
    m->moves++;
    if (m->face[a] == m->face[i]) {
        m->done[a] = m->done[i] = true;
        m->pairs++;
        return MEM_MATCH;
    }
    m->second = i;
    m->first = a;   // giữ để úp lại
    return MEM_MISS;
}

void memory_hide_miss(memory_t *m)
{
    if (m->second < 0) {
        return;
    }
    m->up[m->first] = false;
    m->up[m->second] = false;
    m->first = m->second = -1;
}

bool memory_won(const memory_t *m)
{
    return m->pairs == MEM_CARDS / 2;
}
