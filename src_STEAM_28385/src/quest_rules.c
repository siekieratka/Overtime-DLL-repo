/*
  Circus quest rules. A Butcher's Circus fight is a side activity, not an expedition:
    1. No quest-end quirks or diseases.
    2. The week doesn't advance: no idle stress heal, town events or quest board reroll, and heroes
       stay in their town activities.
    3. The bank district pays no weekly gold interest.
  Circus quests are recognised by their id hash in the raid result (+0x40, plot quest flag at +0x104),
  or by the raid's dungeon id where the result is not available yet.
*/
#include "overtime.h"

#define RVA_ROLL_CALL      0x3D8FCB   /* RaidFinish: call to the quest-end quirk/disease roll */
#define RVA_FN_ROLL        0x60F7A0
#define RVA_CAVE_ROLL      0x3BD651
#define RVA_RULES_QUIRKS   0x2ADD4E4  /* rules.json: 4 success chances, per-hero limit, 4 failure chances,
                                         disease min resolve level, disease min/max chance */
#define RVA_WEEK_ARG       0x3E24ED   /* movzx ecx,byte [rax+0x2F1]: TownVisitStart(new week?) */
#define RVA_CAVE_WEEK      0x3F04E1
#define RVA_INTEREST_CHECK 0x5627AB   /* cmp byte [rdx+0x2F1],0 ; jz: bank interest listener */
#define RVA_CAVE_INTEREST  0x3F1162

UINT32 circus_quest_hashes[5];        /* filled at start-up (main.c); read by stubs.asm and provision_skip.c */
#ifdef OVERTIME_SELFTEST
volatile LONG week_skip_count;        /* incremented by stubs.asm, read by the self-test */
#endif

/* ---- 1. quest-end quirks and diseases ---- */

static void *hk_quest_end_roll(void *a, void *b, void *c, void *d)
{
    void *(*roll)(void *, void *, void *, void *) = (void *(*)(void *, void *, void *, void *))GAME(RVA_FN_ROLL);
    /* RaidFinish has already cleared the current-quest pointer, so use the raid's dungeon id. */
    if (!raid_is_circus(current_raid())) return roll(a, b, c, d);

    DWORD *rules = (DWORD *)GAME(RVA_RULES_QUIRKS), saved[12];
    for (int i = 0; i < 12; i++) saved[i] = rules[i];
    for (int i = 0; i < 12; i++) if (i != 4) rules[i] = 0;   /* chances 0.0f; [4] is the per-hero limit */
    rules[9] = 1000;                                          /* no hero reaches resolve 1000: no disease roll */
    void *result = roll(a, b, c, d);
    for (int i = 0; i < 12; i++) rules[i] = saved[i];
    return result;
}

PatchResult quest_end_roll_install(void)
{
    static const DWORD sites[1] = { RVA_ROLL_CALL };
    return redirect_calls(sites, 1, RVA_FN_ROLL, RVA_CAVE_ROLL, (const void *)hk_quest_end_roll);
}

/* ---- 2. week and 3. interest: see stubs.asm ---- */

PatchResult week_skip_install(void)
{
    static const StubSite site[1] = {
        { RVA_WEEK_ARG, { 0x0F, 0xB6, 0x88, 0xF1, 0x02, 0x00, 0x00, 0xC6 } },
    };
    return call_stub_at(site, 1, RVA_CAVE_WEEK, (const void *)week_skip_stub);
}

PatchResult interest_install(void)
{
    static const StubSite site[1] = {
        { RVA_INTEREST_CHECK, { 0x80, 0xBA, 0xF1, 0x02, 0x00, 0x00, 0x00, 0x0F } },
    };
    return call_stub_at(site, 1, RVA_CAVE_INTEREST, (const void *)interest_stub);
}
