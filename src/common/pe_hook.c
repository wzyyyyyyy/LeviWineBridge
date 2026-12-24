/* SPDX-License-Identifier: GPL-3.0-only */
#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)

#include "common/pe_hook.h"
#include "common/win_utils.h"

#include <string.h>

int levi_patch_iat(HMODULE mod,
                   const LeviIatHook *hooks,
                   size_t count,
                   int pin_self,
                   uint32_t *patched_mask) {
    if (!mod || !hooks || count == 0) return 0;

    BYTE *base = (BYTE *)mod;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) return 0;
    DWORD rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!rva) return 0;

    int pinned = !pin_self;
    int patched = 0;

    for (IMAGE_IMPORT_DESCRIPTOR *desc = (IMAGE_IMPORT_DESCRIPTOR *)(base + rva); desc->Name; ++desc) {
        if (!desc->OriginalFirstThunk || !desc->FirstThunk) continue;
        IMAGE_THUNK_DATA64 *lookup = (IMAGE_THUNK_DATA64 *)(base + desc->OriginalFirstThunk);
        IMAGE_THUNK_DATA64 *iat = (IMAGE_THUNK_DATA64 *)(base + desc->FirstThunk);
        for (; lookup->u1.AddressOfData; ++lookup, ++iat) {
            if (IMAGE_SNAP_BY_ORDINAL64(lookup->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME *imp = (IMAGE_IMPORT_BY_NAME *)(base + lookup->u1.AddressOfData);
            const char *sym = (const char *)imp->Name;

            for (size_t i = 0; i < count; ++i) {
                if (!hooks[i].symbol || !hooks[i].replacement) continue;
                if (strcmp(sym, hooks[i].symbol) != 0) continue;

                PVOID current = (PVOID)(ULONG_PTR)iat->u1.Function;
                if (!current) break;
                if (current == hooks[i].replacement) {
                    if (patched_mask && i < 32) *patched_mask |= (1u << i);
                    break;
                }

                if (!pinned) {
                    if (!levi_pin_self(hooks[i].replacement)) return patched;
                    pinned = 1;
                }

                if (hooks[i].original_out) {
                    (void)InterlockedCompareExchangePointer(hooks[i].original_out, current, NULL);
                }

                DWORD protection = 0;
                if (!VirtualProtect(&iat->u1.Function, sizeof(void *), PAGE_READWRITE, &protection)) {
                    break;
                }
                (void)InterlockedExchangePointer((PVOID volatile *)&iat->u1.Function, hooks[i].replacement);
                VirtualProtect(&iat->u1.Function, sizeof(void *), protection, &protection);
                if (patched_mask && i < 32) *patched_mask |= (1u << i);
                patched++;
                break;
            }
        }
    }
    return patched;
}

int levi_patch_ptr_slot(PVOID volatile *slot,
                        PVOID replacement,
                        PVOID volatile *saved_orig) {
    if (!slot || !replacement || !saved_orig) return 0;
    PVOID current = InterlockedCompareExchangePointer(slot, NULL, NULL);
    if (!current) return 0;
    if (current == replacement) return 1;

    if (!levi_pin_self(replacement)) return 0;

    /* Record the original target before swapping the slot so concurrent callers
     * never observe a NULL saved_orig pointer. */
    (void)InterlockedCompareExchangePointer(saved_orig, current, NULL);

    DWORD old_prot = 0;
    if (!VirtualProtect((LPVOID)slot, sizeof(PVOID), PAGE_READWRITE, &old_prot)) return 0;
    PVOID prev = InterlockedCompareExchangePointer(slot, replacement, current);
    VirtualProtect((LPVOID)slot, sizeof(PVOID), old_prot, &old_prot);
    return prev == current || prev == replacement;
}

#endif /* defined(_WIN32) && !defined(LEVI_UNIT_TEST) */
