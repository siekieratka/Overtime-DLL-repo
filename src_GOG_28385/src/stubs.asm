; Overtime - register-exact stubs, called from patched game code through a code cave.
; Each one replaces a single 7-byte instruction: it produces the same result as that instruction
; (or a changed one for circus quests) and keeps every other register.

EXTERN circus_quest_hashes:DWORD      ; UINT32[5], defined in quest_rules.c, filled by main.c
EXTERN last_hero_icon_load:BYTE       ; defined in last_hero.c, set at every campaign load
IFDEF OVERTIME_SELFTEST
EXTERN week_skip_count:DWORD          ; LONG, test build only: counts skipped weeks for the self-test
ENDIF

CIRCUS_QUEST_COUNT  EQU 5
RESULT_QUEST_ID     EQU 40h           ; raid result: quest id hash
RESULT_IS_PLOT      EQU 104h          ; raid result: plot quest flag
RESULT_NEW_WEEK     EQU 2F1h          ; raid result: "town progression" (a week passes)
ACTOR_HERO_MODE     EQU 1306h
ACTOR_CLASS         EQU 1468h
CLASS_WEAPON        EQU 0BC0h

.code

; In:  r9d = quest id hash.  Out: ZF = 1 when it is a circus quest.  Keeps all registers.
is_circus_quest PROC PRIVATE
        push    rcx
        push    r8
        lea     r8, circus_quest_hashes
        mov     ecx, CIRCUS_QUEST_COUNT
next:   cmp     r9d, dword ptr [r8]
        je      done                        ; ZF = 1
        add     r8, 4
        dec     ecx
        jnz     next
        or      ecx, 1                      ; ZF = 0: no match
done:   pop     r8
        pop     rcx
        ret
is_circus_quest ENDP

; Replaces  movzx ecx, byte ptr [rax+2F1h]  (the argument of TownVisitStart).
; In:  rax = raid result.  Out: ecx = 0 for circus quests (no new week), else the original byte.
week_skip_stub PROC
        movzx   ecx, byte ptr [rax+RESULT_NEW_WEEK]
        test    ecx, ecx
        jz      done
        cmp     byte ptr [rax+RESULT_IS_PLOT], 0
        je      done
        push    r9
        mov     r9d, dword ptr [rax+RESULT_QUEST_ID]
        call    is_circus_quest
        pop     r9
        jne     done
IFDEF OVERTIME_SELFTEST
        lock inc dword ptr [week_skip_count]
ENDIF
        xor     ecx, ecx
done:   ret
week_skip_stub ENDP

; Replaces  cmp byte ptr [rdx+2F1h], 0  in the bank interest listener (jz follows: skip interest).
; In:  rdx = raid result.  Out: ZF = 1 (no interest) for circus quests, else the original comparison.
interest_stub PROC
        cmp     byte ptr [rdx+RESULT_NEW_WEEK], 0
        je      done                        ; no week anyway: ZF = 1
        cmp     byte ptr [rdx+RESULT_IS_PLOT], 0
        je      original
        push    r9
        mov     r9d, dword ptr [rdx+RESULT_QUEST_ID]
        call    is_circus_quest
        pop     r9
        je      done                        ; circus quest: ZF = 1
original:
        cmp     byte ptr [rdx+RESULT_NEW_WEEK], 0
done:   ret
interest_stub ENDP

; Replaces both hero-mode tests in the crit sound code (cmp byte ptr [rax+1306h], 0/dil).
; In:  rax = attacker.  Out: ZF = 1 ("not hero mode") for weaponless hero-mode enemies, so circus
; enemies play their own monster crit line instead of the arena crowd sound. Arena opponents keep
; the original answer.
crit_sound_stub PROC
        cmp     byte ptr [rax+ACTOR_HERO_MODE], 0
        je      done                        ; normal monster
        push    rcx
        mov     rcx, qword ptr [rax+ACTOR_CLASS]
        test    rcx, rcx
        jz      no_class
        cmp     qword ptr [rcx+CLASS_WEAPON], 0
        pop     rcx
        ret                                 ; ZF = 1 when there is no weapon
no_class:
        pop     rcx
        cmp     byte ptr [rax+ACTOR_HERO_MODE], 0
done:   ret
crit_sound_stub ENDP

; Replaces  cmp byte ptr [arena DLC flag], 0  before the tray_last_hero.png load (jz follows: skip the load).
; Out: ZF = 1 (skip) when last_hero_icon_load is 0 (no arena DLC and no Overtime icon in this profile). Keeps all registers.
last_hero_icon_stub PROC
        cmp     byte ptr [last_hero_icon_load], 0
        ret
last_hero_icon_stub ENDP

END
