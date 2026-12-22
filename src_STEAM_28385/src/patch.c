/*
  Code patching helpers. The exe file on disk is never changed; patches are applied in memory at
  start-up. Long jumps into this DLL go through small code caves (int3 padding between game
  functions), because a rel32 call from the game can't reach the DLL directly.
*/
#include "overtime.h"

int bytes_equal(const BYTE *a, const BYTE *b, DWORD n)
{
    for (DWORD i = 0; i < n; i++) if (a[i] != b[i]) return 0;
    return 1;
}

int is_code_cave(const BYTE *at, DWORD n)
{
    if (at[-1] != 0xC3) return 0;
    for (DWORD i = 0; i < n; i++) if (at[i] != 0xCC) return 0;
    return 1;
}

BYTE *rel32_target(const BYTE *insn, DWORD len)
{
    return (BYTE *)insn + len + *(const INT32 *)(insn + len - 4);
}

void put_rel32(BYTE *dst, const BYTE *next_ip, const BYTE *target)
{
    INT32 r = (INT32)(target - next_ip);
    for (int i = 0; i < 4; i++) dst[i] = (BYTE)((UINT32)r >> (8 * i));
}

int write_code(BYTE *at, const BYTE *bytes, DWORD len)
{
    DWORD old;
    if (!VirtualProtect(at, len, PAGE_EXECUTE_READWRITE, &old)) return 0;
    for (DWORD i = 0; i < len; i++) at[i] = bytes[i];
    VirtualProtect(at, len, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, len);
    return 1;
}

int write_far_jump(BYTE *cave, const void *target)
{
    BYTE jmp[14] = { 0xFF, 0x25, 0, 0, 0, 0 };
    UINT64 t = (UINT64)(ULONG_PTR)target;
    for (int i = 0; i < 8; i++) jmp[6 + i] = (BYTE)(t >> (8 * i));
    return write_code(cave, jmp, sizeof(jmp));
}

PatchResult hook_vtable(const VtableHook *hooks, int count)
{
    int ours = 0, original = 0;
    for (int i = 0; i < count; i++) {
        void *v = *(void **)GAME(hooks[i].slot_rva);
        if (v == hooks[i].hook) ours++;
        else if (v == (void *)GAME(hooks[i].original_rva)) original++;
    }
    if (ours == count) return PATCH_PRESENT;
    if (original != count) return PATCH_FAILED;
    for (int i = 0; i < count; i++) {
        void **slot = (void **)GAME(hooks[i].slot_rva);
        DWORD old;
        if (!VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &old)) return PATCH_FAILED;
        if (hooks[i].original) *hooks[i].original = *slot;
        *slot = hooks[i].hook;
        VirtualProtect(slot, sizeof(void *), old, &old);
    }
    return PATCH_APPLIED;
}

PatchResult redirect_calls(const DWORD *site_rvas, int count, DWORD original_rva, DWORD cave_rva, const void *hook)
{
    BYTE *cave = GAME(cave_rva);
    int ours = 0, original = 0;
    for (int i = 0; i < count; i++) {
        BYTE *site = GAME(site_rvas[i]);
        if (site[0] != 0xE8 && site[0] != 0xE9) return PATCH_FAILED;   /* call or tail jump */
        BYTE *target = rel32_target(site, 5);
        if (target == cave) ours++;
        else if (target == GAME(original_rva)) original++;
    }
    if (ours == count) return PATCH_PRESENT;
    if (original != count || !is_code_cave(cave, 14)) return PATCH_FAILED;
    if (!write_far_jump(cave, hook)) return PATCH_FAILED;
    for (int i = 0; i < count; i++) {
        BYTE *site = GAME(site_rvas[i]);
        BYTE call[5] = { site[0] };
        put_rel32(call + 1, site + 5, cave);
        if (!write_code(site, call, 5)) return PATCH_FAILED;
    }
    return PATCH_APPLIED;
}

PatchResult call_stub_at(const StubSite *sites, int count, DWORD cave_rva, const void *stub)
{
    BYTE *cave = GAME(cave_rva);
    int ours = 0, original = 0;
    for (int i = 0; i < count; i++) {
        BYTE *site = GAME(sites[i].rva);
        if (site[0] == 0xE8 && rel32_target(site, 5) == cave) ours++;
        else if (bytes_equal(site, sites[i].expect, 8)) original++;
    }
    if (ours == count) return PATCH_PRESENT;
    if (original != count || !is_code_cave(cave, 14)) return PATCH_FAILED;
    if (!write_far_jump(cave, stub)) return PATCH_FAILED;
    for (int i = 0; i < count; i++) {
        BYTE *site = GAME(sites[i].rva);
        BYTE call[7] = { 0xE8, 0, 0, 0, 0, 0x66, 0x90 };
        put_rel32(call + 1, site + 5, cave);
        if (!write_code(site, call, 7)) return PATCH_FAILED;
    }
    return PATCH_APPLIED;
}
