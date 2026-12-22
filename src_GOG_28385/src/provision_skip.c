/*
  Provision skip. A circus quest goes straight from quest select to embark: the provision screen never
  opens, and the town's forward button reads "Embark" instead of "Provision".

  How the town moves on (TownUI::Screen::TownDisplay::ProgressForwardInternal, 0x6D37C0):
    - quest select open: the panel closes, then a callback (0x6D90E0) opens the provision panel;
    - provision panel open: the panel closes, then a callback (0x6D92E0) sets the next app state to
      town_visit_finish, which embarks. It does nothing else (shop purchases are applied at once).
  The provision panel's OnEnterStart (0x6864F0) fills the party inventory with the quest's starting
  items (0x56C150: per-length lists, hero class items, additional_provisions, minus disabled_provisions)
  and fills the shop (0x56C810, display only).

  The hook replaces the first callback for circus quests: it fills the party inventory the same way,
  then calls the second callback. The label hook wraps the forward-button label function (0x6D3570).

  Selected quest (as OnEnterStart finds it): campaign+0x1248 is the index into the generated quests
  (vector at +0x1230, 0x2F0 bytes each); an index past the end that equals +0x1220 means the quest
  stored at +0x12C0. Quest: +0x40 id hash, +0x104 plot quest flag.
*/
#include "overtime.h"

#define RVA_SLOT_OPEN_PROV    0xEA2BD8    /* quest-select close callback: _Do_call slot */
#define RVA_FN_OPEN_PROV      0x6D90E0
#define RVA_SLOT_FWD_LABEL    0xEA2630    /* TownDisplay vtable: forward-button label */
#define RVA_FN_FWD_LABEL      0x6D3570
#define RVA_FN_PARTY_ITEMS    0x56C150    /* (party inventory, quest): starting items */
#define RVA_FN_EMBARK         0x6D92E0    /* provision close callback: next state town_visit_finish */

#define CAMPAIGN_QUESTS       0x1230
#define CAMPAIGN_QUEST_SEL    0x1248
#define CAMPAIGN_QUEST_EXTRA  0x1220
#define CAMPAIGN_QUEST_SINGLE 0x12C0
#define CAMPAIGN_PARTY_INV    0x15B0
#define QUEST_SIZE            0x2F0
#define QUEST_ID_HASH         0x40
#define QUEST_IS_PLOT         0x104

static void  (*o_open_provisions)(BYTE *callback);
static char *(*o_forward_label)(BYTE *town, char *out);
static int g_skip_on = 1;

static BYTE *selected_quest(BYTE *campaign)
{
    int index = *(int *)(campaign + CAMPAIGN_QUEST_SEL);
    BYTE *begin = *(BYTE **)(campaign + CAMPAIGN_QUESTS), *end = *(BYTE **)(campaign + CAMPAIGN_QUESTS + 8);
    INT64 count = (begin && end > begin) ? (end - begin) / QUEST_SIZE : 0;
    if (index >= 0 && index < count) return begin + (INT64)index * QUEST_SIZE;
    return index == *(int *)(campaign + CAMPAIGN_QUEST_EXTRA) ? campaign + CAMPAIGN_QUEST_SINGLE : NULL;
}

static BYTE *selected_circus_quest(BYTE **campaign_out)
{
    BYTE *campaign = *(BYTE **)GAME(RVA_CAMPAIGN_PTR);
    BYTE *quest = campaign ? selected_quest(campaign) : NULL;
    if (!quest || !quest[QUEST_IS_PLOT]) return NULL;
    UINT32 id = *(UINT32 *)(quest + QUEST_ID_HASH);
    for (int i = 0; i < 5; i++) {
        if (circus_quest_hashes[i] == id) {
            if (campaign_out) *campaign_out = campaign;
            return quest;
        }
    }
    return NULL;
}

static void hk_open_provisions(BYTE *callback)
{
    BYTE *campaign = NULL, *quest = g_skip_on ? selected_circus_quest(&campaign) : NULL;
    if (!quest) { o_open_provisions(callback); return; }

    ((void (*)(BYTE *, BYTE *))GAME(RVA_FN_PARTY_ITEMS))(campaign + CAMPAIGN_PARTY_INV, quest);
    ((void (*)(void *))GAME(RVA_FN_EMBARK))(NULL);
}

static char *hk_forward_label(BYTE *town, char *out)
{
    char *r = o_forward_label(town, out);
    if (g_skip_on && str_equal(out, "town_progression_forward_provision") && selected_circus_quest(NULL))
        str_copy(out, "town_progression_forward_embark", 0x40);
    return r;
}

static const VtableHook PROVISION_HOOKS[] = {
    { RVA_SLOT_OPEN_PROV, RVA_FN_OPEN_PROV, (void *)hk_open_provisions, (void **)&o_open_provisions },
    { RVA_SLOT_FWD_LABEL, RVA_FN_FWD_LABEL, (void *)hk_forward_label,   (void **)&o_forward_label },
};

PatchResult provision_skip_install(void)
{
    g_skip_on = config_int("provision", "skip_for_circus", 1);
    PatchResult r = hook_vtable(PROVISION_HOOKS, 2);
    if (r == PATCH_PRESENT) {
        o_open_provisions = (void (*)(BYTE *))GAME(RVA_FN_OPEN_PROV);
        o_forward_label = (char *(*)(BYTE *, char *))GAME(RVA_FN_FWD_LABEL);
    }
    return r;
}
