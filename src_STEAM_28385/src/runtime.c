/*
  Minimal runtime. The DLL links no C runtime (smaller, no extra dependencies), but the compiler may
  still emit calls to memset/memcpy for struct and array initialisers, and wants _fltused once floats
  are used.
*/
#include "overtime.h"

int _fltused = 0;

#pragma function(memset, memcpy)
void *memset(void *dst, int value, size_t n)
{
    volatile BYTE *p = (volatile BYTE *)dst;   /* volatile: keeps the compiler from calling memset here */
    while (n--) *p++ = (BYTE)value;
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    volatile BYTE *p = (volatile BYTE *)dst;
    const BYTE *q = (const BYTE *)src;
    while (n--) *p++ = *q++;
    return dst;
}
