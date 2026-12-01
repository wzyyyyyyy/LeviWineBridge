/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef LEVI_WINE_BRIDGE_SOCIAL_BRIDGE_H
#define LEVI_WINE_BRIDGE_SOCIAL_BRIDGE_H

/* Wine-only Xbox HTTP and browser integration using PreLoader's hook chain. */
#include <windows.h>
#include <shellapi.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SOCIAL_LOG_PATH "C:\\xgr_social.log"
static CRITICAL_SECTION social_cs;
static INIT_ONCE social_once = INIT_ONCE_STATIC_INIT;
static HANDLE social_log_file = INVALID_HANDLE_VALUE;
static int social_trace_state = -1;

static BOOL CALLBACK social_init(PINIT_ONCE once, PVOID param, PVOID *context) {
    (void)once;
    (void)param;
    (void)context;
    InitializeCriticalSection(&social_cs);
    return TRUE;
}

static void social_lock(void) {
    InitOnceExecuteOnce(&social_once, social_init, NULL, NULL);
    EnterCriticalSection(&social_cs);
}

static void social_unlock(void) {
    LeaveCriticalSection(&social_cs);
}

static int social_trace_enabled(void) {
    if (social_trace_state < 0) {
        char value[8];
        DWORD length = GetEnvironmentVariableA("LEVI_SOCIAL_TRACE", value, sizeof value);
        social_trace_state = length > 0 && length < sizeof value && value[0] == '1';
    }
    return social_trace_state;
}

static void social_log(const char *format, ...) {
    char line[900];
    va_list args;
    int length;

    if (!social_trace_enabled()) return;
    va_start(args, format);
    length = vsnprintf(line, sizeof line, format, args);
    va_end(args);
    if (length < 0) return;
    if (length >= (int)sizeof line) length = (int)sizeof line - 1;

    social_lock();
    if (social_log_file == INVALID_HANDLE_VALUE) {
        social_log_file = CreateFileA(SOCIAL_LOG_PATH, FILE_APPEND_DATA,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                      OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    if (social_log_file != INVALID_HANDLE_VALUE) {
        char record[1024];
        int record_length = snprintf(record, sizeof record, "[%lu] %s\r\n",
                                     (unsigned long)GetCurrentThreadId(), line);
        DWORD written = 0;
        if (record_length > 0 && record_length < (int)sizeof record)
            (void)WriteFile(social_log_file, record, (DWORD)record_length, &written, NULL);
    }
    social_unlock();
    OutputDebugStringA(line);
    OutputDebugStringA("\n");
}

typedef int (*SocialPlHookFn)(void *, void *, void **, int);
typedef HRESULT (WINAPI *SocialSetUrlFn)(void *, const char *, const char *);
typedef HRESULT (WINAPI *SocialPerformFn)(void *, void *);
typedef HRESULT (WINAPI *SocialGetUrlFn)(void *, const char **, const char **);
typedef HRESULT (WINAPI *SocialGetHeaderFn)(void *, const char *, const char **);
typedef HRESULT (WINAPI *SocialSetHeaderFn)(void *, const char *, const char *, unsigned char);
typedef HRESULT (WINAPI *SocialSetBodyFn)(void *, const char *);
typedef BOOL (WINAPI *SocialPreparePresenceFn)(const char *, const char *, const char *,
                                               char *, DWORD, char *, DWORD);

static SocialSetUrlFn social_original_set_url;
static SocialPerformFn social_original_perform;
static SocialGetUrlFn social_get_url;
static SocialGetHeaderFn social_get_header;
static SocialSetHeaderFn social_set_header;
static SocialSetBodyFn social_set_body;
static SocialPreparePresenceFn social_prepare_presence;

/* Title-scoped Xbox Live queries are filtered by the title in the account's
 * XSTS token, not by the titleId in the URL. The shim signs in with the MSA
 * client's title (1739947436 for Bedrock's Android title), so the game's own
 * achievements title (896928775) comes back empty. Retarget the query to the
 * title the account actually plays; the shim publishes it at sign-in. */
static int social_rewrite_achievements(const char *url, char *out, size_t out_size) {
    char title[32];
    char off[8] = "";
    DWORD length;
    const char *value;
    const char *end;
    size_t value_length;
    size_t prefix;
    char replacement[64];
    static const char service[] = "https://achievements.xboxlive.com/";
    if (!url || _strnicmp(url, service, sizeof service - 1)) return 0;
    length = GetEnvironmentVariableA("LEVI_ACH_REWRITE", off, sizeof off);
    if (length > 0 && length < sizeof off && (!_stricmp(off, "0") || !_stricmp(off, "off"))) return 0;
    length = GetEnvironmentVariableA("XGR_XBL_TITLE_ID", title, sizeof title);
    if (length == 0 || length >= sizeof title) return 0;
    if (strspn(title, "0123456789") != length) return 0;
    value = strchr(url, '?');
    while (value && strncmp(value + 1, "titleId=", sizeof "titleId=" - 1)) {
        value = strpbrk(value + 1, "&#");
        if (value && *value == '#') return 0;
    }
    if (!value) return 0;
    value += sizeof "titleId=";
    end = value;
    while (*end && *end != '&' && *end != '#') ++end;
    value_length = (size_t)(end - value);
    if (value_length == strlen(title) && !strncmp(value, title, value_length)) return 0;
    snprintf(replacement, sizeof replacement, "%.31s", title);
    prefix = (size_t)(value - url);
    if (prefix + strlen(replacement) + strlen(end) + 1 > out_size) return 0;
    memcpy(out, url, prefix);
    strcpy(out + prefix, replacement);
    strcat(out, end);
    return 1;
}

static HRESULT WINAPI social_set_url(void *call, const char *method, const char *url) {
    char rewritten[1024];
    if (method && !strcmp(method, "GET") && social_rewrite_achievements(url, rewritten, sizeof rewritten)) {
        return social_original_set_url(call, method, rewritten);
    }
    return social_original_set_url(call, method, url);
}

static HRESULT WINAPI social_perform(void *call, void *async_block) {
    const char *method = NULL, *url = NULL, *authorization = NULL, *signature = NULL;
    char body[96], new_signature[128], old_signature[128];
    static const char presence_service[] = "https://userpresence.xboxlive.com/";
    if (FAILED(social_get_url(call, &method, &url)) || !method || !url ||
        strcmp(method, "POST") || _strnicmp(url, presence_service, sizeof presence_service - 1)) {
        return social_original_perform(call, async_block);
    }

    HRESULT signature_result = social_get_header(call, "Signature", &signature);
    HRESULT auth_result = social_get_header(call, "Authorization", &authorization);
    if (FAILED(signature_result) || !signature || !*signature || strlen(signature) >= sizeof old_signature ||
        FAILED(auth_result) || !authorization) {
        social_log("Presence original headers: signature=%08lx(%d) auth=%08lx(%d)",
                   (unsigned long)signature_result, signature && *signature,
                   (unsigned long)auth_result, authorization && *authorization);
        return social_original_perform(call, async_block);
    }
    if (!social_prepare_presence(method, url, authorization, body, sizeof body, new_signature, sizeof new_signature)) {
        social_log("Presence rewrite declined by shim");
        return social_original_perform(call, async_block);
    }

    strcpy(old_signature, signature);
    HRESULT hr = social_set_header(call, "Signature", new_signature, 0);
    if (SUCCEEDED(hr)) {
        hr = social_set_body(call, body);
        if (FAILED(hr)) {
            HRESULT rollback = social_set_header(call, "Signature", old_signature, 0);
            if (FAILED(rollback)) return rollback;
        }
    }
    social_log("Presence request update hr=%08lx", (unsigned long)hr);
    return social_original_perform(call, async_block);
}

static void social_install_http(SocialPlHookFn hook, HMODULE http, HMODULE shim) {
    void *set_url = (void *)GetProcAddress(http, "HCHttpCallRequestSetUrl");
    if (set_url) hook(set_url, social_set_url, (void **)&social_original_set_url, 200);

    social_prepare_presence = (SocialPreparePresenceFn)(void *)GetProcAddress(shim, "LeviPreparePresence");
    social_get_url = (SocialGetUrlFn)(void *)GetProcAddress(http, "HCHttpCallRequestGetUrl");
    social_get_header = (SocialGetHeaderFn)(void *)GetProcAddress(http, "HCHttpCallRequestGetHeader");
    social_set_header = (SocialSetHeaderFn)(void *)GetProcAddress(http, "HCHttpCallRequestSetHeader");
    social_set_body = (SocialSetBodyFn)(void *)GetProcAddress(http, "HCHttpCallRequestSetRequestBodyString");
    void *perform = (void *)GetProcAddress(http, "HCHttpCallPerformAsync");
    if (perform && social_prepare_presence && social_get_url && social_get_header && social_set_header && social_set_body) {
        int result = hook(perform, social_perform, (void **)&social_original_perform, 200);
        social_log("Presence hook result=%d", result);
    } else {
        social_log("Presence hook unavailable: shim=%d", social_prepare_presence != NULL);
    }
}

/* ---- external-link UI handler ----
 * OreUI's "openExternalLink" event handler lives at game RVA 0x7ade390. It
 * forwards the event's URL object (a std::string at event+0x60) to the
 * platform link service, which is silent under Wine. Detour the handler,
 * defensively recover the URL and open it with ShellExecuteW, then run the
 * original handler unchanged. */
typedef uintptr_t (*SocialLinkFn)(uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                                  uintptr_t, uintptr_t, uintptr_t, uintptr_t);
typedef HINSTANCE (WINAPI *SocialLinkShellExecuteWFn)(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
static SocialLinkFn social_original_external_link;
static SocialLinkShellExecuteWFn social_link_shell_execute;

static int social_readable(const void *pointer, size_t size) {
    MEMORY_BASIC_INFORMATION info;
    const BYTE *start = (const BYTE *)pointer;
    if (!pointer || !size) return 0;
    if (!VirtualQuery(pointer, &info, sizeof info)) return 0;
    if (info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    return size <= info.RegionSize - (size_t)(start - (const BYTE *)info.BaseAddress);
}

static int social_url_text(const void *pointer, size_t length, char *out, size_t out_size) {
    if (!pointer || length < 7 || length >= out_size) return 0;
    if (!social_readable(pointer, length)) return 0;
    memcpy(out, pointer, length);
    out[length] = 0;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)out[i];
        if (c < 32 || c > 126) return 0;
    }
    return !strncmp(out, "https://", 8) || !strncmp(out, "http://", 7);
}

static int social_url_cstr(const void *pointer, size_t max, char *out, size_t out_size) {
    MEMORY_BASIC_INFORMATION info;
    if (!pointer || !social_readable(pointer, 1) || !VirtualQuery(pointer, &info, sizeof info)) return 0;
    size_t available = info.RegionSize - ((uintptr_t)pointer - (uintptr_t)info.BaseAddress);
    size_t limit = max < available ? max : available;
    if (limit > out_size) limit = out_size;
    const char *end = memchr(pointer, 0, limit);
    return end && social_url_text(pointer, (size_t)(end - (const char *)pointer), out, out_size);
}

static int social_external_url(uintptr_t event, char *out, size_t out_size) {
    uint64_t length, capacity;
    uintptr_t pointer;
    if (!event || !social_readable((const void *)(event + 0x60), 0x28)) return 0;
    length = *(const uint64_t *)(event + 0x70);
    capacity = *(const uint64_t *)(event + 0x78);
    if (capacity >= 16 && length >= 7 && length < 2048) {
        pointer = *(const uintptr_t *)(event + 0x60);
        if (social_url_text((const void *)pointer, (size_t)length, out, out_size)) return 1;
    }
    if (social_url_cstr((const void *)(event + 0x60), 384, out, out_size)) return 1;
    pointer = *(const uintptr_t *)(event + 0x60);
    if (pointer && social_url_cstr((const void *)pointer, 384, out, out_size)) return 1;
    return 0;
}

typedef uintptr_t (*SocialLinkServiceFn)(uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                                         uintptr_t, uintptr_t, uintptr_t, uintptr_t);
static SocialLinkServiceFn social_original_link_service;
static volatile LONG social_link_service_installed;

static uintptr_t social_external_link(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4,
                                      uintptr_t a5, uintptr_t a6, uintptr_t a7, uintptr_t a8) {
    char url[1024];
    int extracted;
    extracted = social_external_url(a1, url, sizeof url);
    if (social_trace_enabled() && !extracted) social_log("EXTLINK extract failed event=%p", (void *)a1);
    if (extracted) {
        WCHAR wide[1024];
        if (!InterlockedCompareExchange(&social_link_service_installed, 0, 0) && social_link_shell_execute &&
            MultiByteToWideChar(CP_UTF8, 0, url, -1, wide, 1024) > 0) {
            HINSTANCE result = social_link_shell_execute(NULL, L"open", wide, NULL, NULL, SW_SHOWNORMAL);
            social_log("EXTLINK ShellExecuteW -> %p", (void *)result);
        }
    }
    return social_original_external_link ? social_original_external_link(a1, a2, a3, a4, a5, a6, a7, a8) : 0;
}

/* Platform link service entry: called with (this, const std::string *url).
 * Every screen that opens a browser goes through this slot on GDK builds. */
static int social_std_string_url(const void *text, char *out, size_t out_size) {
    uintptr_t data;
    uint64_t length, capacity;
    if (!text || !social_readable(text, 0x20)) return 0;
    length = *(const uint64_t *)((const BYTE *)text + 0x10);
    capacity = *(const uint64_t *)((const BYTE *)text + 0x18);
    data = capacity >= 16 ? *(const uintptr_t *)text : (uintptr_t)text;
    if (length < 7 || length >= out_size) return 0;
    return social_url_text((const void *)data, (size_t)length, out, out_size);
}

typedef struct SocialOpenUrl {
    char url[1024];
} SocialOpenUrl;

static void social_open_url(const char *url) {
    WCHAR wide[1024];
    if (social_link_shell_execute && MultiByteToWideChar(CP_UTF8, 0, url, -1, wide, 1024) > 0) {
        HINSTANCE result = social_link_shell_execute(NULL, L"open", wide, NULL, NULL, SW_SHOWNORMAL);
        social_log("LINKSVC ShellExecuteW -> %p", (void *)result);
    }
}

static DWORD WINAPI social_open_url_thread(void *arg) {
    SocialOpenUrl *request = (SocialOpenUrl *)arg;
    if (request) {
        social_open_url(request->url);
        free(request);
    }
    return 0;
}

/* Keep the game's own link call (it settles the UI's launch state) and open
 * the browser from a worker thread so the UI thread never waits on macOS. */
static uintptr_t social_link_service(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4,
                                     uintptr_t a5, uintptr_t a6, uintptr_t a7, uintptr_t a8) {
    char url[1024];
    int has_url = social_std_string_url((const void *)a2, url, sizeof url);
    uintptr_t result = social_original_link_service
                           ? social_original_link_service(a1, a2, a3, a4, a5, a6, a7, a8)
                           : 0;
    if (has_url) {
        SocialOpenUrl *request = (SocialOpenUrl *)malloc(sizeof *request);
        social_log("LINKSVC opening external URL");
        if (request) {
            HANDLE thread;
            strncpy(request->url, url, sizeof request->url - 1);
            request->url[sizeof request->url - 1] = 0;
            thread = CreateThread(NULL, 0, social_open_url_thread, request, 0, NULL);
            if (thread) {
                CloseHandle(thread);
            } else {
                social_open_url(request->url);
                free(request);
            }
        } else {
            social_open_url(url);
        }
    }
    return result;
}

/* Refuse ranges outside the loaded image, including gaps between sections. */
static int social_image_range(HMODULE module, const void *ptr, size_t size, int executable) {
    uintptr_t address = (uintptr_t)ptr;
    while (size) {
        MEMORY_BASIC_INFORMATION info;
        if (!VirtualQuery((const void *)address, &info, sizeof info) || info.AllocationBase != (void *)module ||
            info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
        if (executable && !(info.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
            return 0;
        size_t available = info.RegionSize - (address - (uintptr_t)info.BaseAddress);
        if (size <= available) return 1;
        address += available;
        size -= available;
    }
    return 0;
}

/* Game builds move the global link-service object. Locate it by finding the
 * OreUI openExternalLink handler's stable opening block and the vtable+0x6B0
 * call inside it, then reading the global loaded just before that call. */
static uintptr_t social_scan_link_global(HMODULE game, BYTE **handler) {
    static const unsigned char handler_signature[28] = {
        0x55, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x58,
        0x48, 0x8D, 0x6C, 0x24, 0x50, 0x48, 0xC7, 0x45,
        0x00, 0xFE, 0xFF, 0xFF, 0xFF, 0x83, 0xB9, 0x80,
        0x00, 0x00, 0x00, 0x01
    };
    static const unsigned char slot_signature[10] = {
        0x48, 0x8B, 0x01, 0x48, 0x8B, 0x80, 0xB0, 0x06, 0x00, 0x00
    };
    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)game;
    PIMAGE_NT_HEADERS64 nt;
    PIMAGE_SECTION_HEADER section;
    if (!game || dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    nt = (PIMAGE_NT_HEADERS64)((BYTE *)game + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) return 0;
    section = IMAGE_FIRST_SECTION(nt);
    for (WORD s = 0; s < nt->FileHeader.NumberOfSections; ++s, ++section) {
        BYTE *code;
        DWORD size;
        if (!(section->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        code = (BYTE *)game + section->VirtualAddress;
        size = section->Misc.VirtualSize;
        if (size < sizeof handler_signature ||
            section->VirtualAddress >= nt->OptionalHeader.SizeOfImage ||
            size > nt->OptionalHeader.SizeOfImage - section->VirtualAddress ||
            !social_image_range(game, code, size, 1)) continue;
        for (DWORD at = 0; at + sizeof handler_signature <= size; ++at) {
            DWORD limit, k;
            if (code[at] != handler_signature[0] ||
                memcmp(code + at, handler_signature, sizeof handler_signature))
                continue;
            limit = size - at < 0x400 ? size - at : 0x400;
            for (k = 0; k + sizeof slot_signature <= limit; ++k) {
                DWORD call = at + k;
                DWORD back;
                if (memcmp(code + call, slot_signature, sizeof slot_signature)) continue;
                for (back = 3; back <= 0x100 && back <= k; ++back) {
                    DWORD load = call - back;
                    if (code[load] == 0x48 && code[load + 1] == 0x8B && code[load + 2] == 0x0D) {
                        int32_t displacement;
                        uintptr_t target;
                        memcpy(&displacement, code + load + 3, sizeof displacement);
                        target = (uintptr_t)(code + load) + 7 + (intptr_t)displacement;
                        if (social_image_range(game, (const void *)target, sizeof(uintptr_t), 0)) {
                            *handler = code + at;
                            return target;
                        }
                    }
                }
            }
        }
    }
    return 0;
}

static DWORD WINAPI social_attach_thread(void *unused) {
    (void)unused;
    HMODULE preloader = GetModuleHandleW(L"PreLoader.dll");
    if (!preloader) return 0;
    SocialPlHookFn hook = (SocialPlHookFn)(void *)GetProcAddress(preloader, "pl_hook");
    if (!hook) return 0;
    for (int i = 0; i < 2400; ++i) {
        HMODULE http = GetModuleHandleW(L"libHttpClient.dll");
        HMODULE shim = GetModuleHandleW(L"xgameruntime.dll");
        if (http && shim) {
            social_install_http(hook, http, shim);
            break;
        }
        Sleep(50);
    }

    HMODULE game = GetModuleHandleW(NULL);
    BYTE *handler = NULL;
    uintptr_t global = social_scan_link_global(game, &handler);
    if (!global) return 0;
    HMODULE shell = LoadLibraryW(L"shell32.dll");
    if (!shell) return 0;
    social_link_shell_execute = (SocialLinkShellExecuteWFn)(void *)GetProcAddress(shell, "ShellExecuteW");
    if (!social_link_shell_execute) return 0;

    /* Keep the handler as a fallback while the platform service initializes. */
    if (social_image_range(game, handler, 16, 1)) {
        hook(handler, social_external_link, (void **)&social_original_external_link, 200);
    }
    for (int i = 0; i < 7200; ++i) {
        uintptr_t object = *(const uintptr_t *)global;
        if (social_readable((const void *)object, sizeof(uintptr_t))) {
            uintptr_t vtable = *(const uintptr_t *)object;
            if (vtable && social_image_range(game, (const void *)(vtable + 0x6b0), sizeof(uintptr_t), 0)) {
                uintptr_t slot = *(const uintptr_t *)(vtable + 0x6b0);
                if (social_image_range(game, (const void *)slot, 16, 1)) {
                    int result = hook((void *)slot, social_link_service, (void **)&social_original_link_service, 200);
                    if (!result && social_original_link_service) InterlockedExchange(&social_link_service_installed, 1);
                    break;
                }
            }
        }
        Sleep(250);
    }
    return 0;
}

static void start_social_bridge(void) {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll || !GetProcAddress(ntdll, "wine_get_version")) return;
    HANDLE thread = CreateThread(NULL, 0, social_attach_thread, NULL, 0, NULL);
    if (thread) CloseHandle(thread);
}

#endif /* LEVI_WINE_BRIDGE_SOCIAL_BRIDGE_H */
