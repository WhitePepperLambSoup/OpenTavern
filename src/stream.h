// Many small uploads a frame into one buffer, one after the other. Giving the buffer new contents each time makes the Switch driver
// throw the old storage away and push its work to the chip after every few of them: that was half of the picture thread's time in the shop.
#pragma once
#include "gl.h"
#include <cstring>

struct Stream {
    size_t room = 0, at = 0;
    int put(const void *p, size_t n, size_t step) {              // into the array buffer bound now; gives the first vertex
        at = (at + step - 1) / step * step;
        if (at + n > room) { if (n * 4 > room) room = n * 4 > (2u << 20) ? n * 4 : 2u << 20; pBufferData(GL_ARRAY_BUFFER, room, nullptr, GL_STREAM_DRAW); at = 0; }
        size_t first = at / step;
        if (void *d = pMapBufferRange(GL_ARRAY_BUFFER, at, n, GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT | GL_MAP_INVALIDATE_RANGE_BIT)) { memcpy(d, p, n); pUnmapBuffer(GL_ARRAY_BUFFER); }
        at += n;
        return (int)first;
    }
};
