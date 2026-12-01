/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef LEVI_WINE_BRIDGE_SOCIAL_BRIDGE_H
#define LEVI_WINE_BRIDGE_SOCIAL_BRIDGE_H

/*
 * Xbox Live social bridge.
 *
 * Microsoft.Xbox.Services.C.Thunks.dll is the GDK XSAPI implementation and
 * talks to libHttpClient for every social request (peoplehub, presence, RTA).
 * The game calls XSAPI through the image delay-import table. Under Wine the
 * Wine shim signs those requests with the Android title token, which is not
 * the running title, so title-scoped requests are rejected by Xbox Live.
 *
 * This module hooks both layers in-process:
 *   - XSAPI entry points called by the game (social manager, presence);
 *   - libHttpClient calls made by XSAPI (URL, request body, status, response);
 *   - RTA websocket connect/send.
 *
 * With LEVI_SOCIAL_TRACE=1 it writes C:\xgr_social.log, which is the first
 * step of the takeover work: it shows whether the friends UI fails locally
 * or on a rejected Xbox Live request.
 */

#include <windows.h>
#include <hstring.h>
#include <shellapi.h>
#include <winhttp.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SOCIAL_LOG_PATH "C:\\xgr_social.log"
#define SOCIAL_CALL_SLOTS 256
#define SOCIAL_URL_MAX 512
#define SOCIAL_BODY_MAX 256
#define SOCIAL_PREVIEW_MAX 240

typedef struct SocialCallInfo {
    void *call;
    char method[12];
    char url[SOCIAL_URL_MAX];
    char body[SOCIAL_BODY_MAX];
} SocialCallInfo;

static SocialCallInfo social_calls[SOCIAL_CALL_SLOTS];
static int social_call_next;
static CRITICAL_SECTION social_cs;
static INIT_ONCE social_once = INIT_ONCE_STATIC_INIT;
static HANDLE social_log_file = INVALID_HANDLE_VALUE;
static int social_trace_state = -1;
static int social_game_patched;
static int social_thunks_patched;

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

static void social_printable(const void *data, size_t size, char *out, size_t out_size) {
    const unsigned char *bytes = (const unsigned char *)data;
    size_t used = 0;
    if (out_size == 0) return;
    if (!data || size == 0) {
        out[0] = 0;
        return;
    }
    for (size_t i = 0; i < size && used + 4 < out_size; ++i) {
        unsigned char c = bytes[i];
        if (c >= 32 && c < 127) {
            out[used++] = (char)c;
        } else if (c == '\r' || c == '\n' || c == '\t') {
            out[used++] = ' ';
        } else {
            static const char hex[] = "0123456789abcdef";
            out[used++] = '\\';
            out[used++] = 'x';
            out[used++] = hex[c >> 4];
            out[used++] = hex[c & 15];
        }
    }
    out[used] = 0;
}

static int social_interesting_url(const char *url) {
    if (!url) return 0;
    return strstr(url, "xboxlive.com") != NULL ||
           strstr(url, "minecraft-services.net") != NULL ||
           strstr(url, "minecraft.net") != NULL ||
           strstr(url, "playfabapi.com") != NULL;
}

/* Caller holds the lock. */
static SocialCallInfo *social_find_call_locked(void *call, int create) {
    SocialCallInfo *empty = NULL;
    for (int i = 0; i < SOCIAL_CALL_SLOTS; ++i) {
        if (social_calls[i].call == call) return &social_calls[i];
        if (!social_calls[i].call && !empty) empty = &social_calls[i];
    }
    if (!create) return NULL;
    if (!empty) {
        empty = &social_calls[social_call_next];
        social_call_next = (social_call_next + 1) % SOCIAL_CALL_SLOTS;
    }
    memset(empty, 0, sizeof *empty);
    empty->call = call;
    return empty;
}

static int social_call_interesting(void *call) {
    int interesting = 0;
    social_lock();
    SocialCallInfo *info = social_find_call_locked(call, 0);
    if (info && social_interesting_url(info->url)) interesting = 1;
    social_unlock();
    return interesting;
}

static void social_call_url(void *call, char *out, size_t out_size) {
    if (out_size == 0) return;
    out[0] = 0;
    social_lock();
    SocialCallInfo *info = social_find_call_locked(call, 0);
    if (info && info->url[0]) snprintf(out, out_size, "%s", info->url);
    social_unlock();
}

static void social_backtrace(const char *tag) {
    static volatile LONG budget = 24;
    void *frames[12];
    USHORT count;
    if (!social_trace_enabled()) return;
    if (InterlockedDecrement(&budget) < 0) return;
    count = CaptureStackBackTrace(1, 12, frames, NULL);
    social_log("BACKTRACE %s frames=%u", tag ? tag : "?", count);
    for (USHORT i = 0; i < count; ++i) {
        HMODULE module = NULL;
        char path[MAX_PATH] = "";
        const char *name = "?";
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCWSTR)(ULONG_PTR)frames[i], &module)) {
            if (GetModuleFileNameA(module, path, sizeof path)) {
                char *slash = strrchr(path, '\\');
                name = slash ? slash + 1 : path;
            }
            social_log("  #%u %s+0x%llx", i, name,
                       (unsigned long long)((BYTE *)frames[i] - (BYTE *)module));
        } else {
            social_log("  #%u %p", i, frames[i]);
        }
    }
}

static void social_note_url(void *call, const char *method, const char *url) {
    if (!call || !url || !social_interesting_url(url)) return;
    social_lock();
    SocialCallInfo *info = social_find_call_locked(call, 1);
    snprintf(info->method, sizeof info->method, "%s", method ? method : "");
    snprintf(info->url, sizeof info->url, "%.*s", (int)sizeof info->url - 1, url);
    social_unlock();
    social_log("HTTP %s %s call=%p tid=%lu", method ? method : "?", url, call,
               (unsigned long)GetCurrentThreadId());
    if (strstr(url, "persona-secondary") || strstr(url, "gallery")) social_backtrace("seturl");
}

static void social_note_body(void *call, const void *body, size_t size) {
    if (!call || !body || size == 0) return;
    social_lock();
    SocialCallInfo *info = social_find_call_locked(call, 1);
    social_printable(body, size, info->body, sizeof info->body);
    int interesting = social_interesting_url(info->url);
    char method[sizeof info->method];
    char url[sizeof info->url];
    char preview[sizeof info->body];
    memcpy(method, info->method, sizeof method);
    memcpy(url, info->url, sizeof url);
    memcpy(preview, info->body, sizeof preview);
    social_unlock();
    if (interesting) social_log("BODY %s %s <- %s", method, url, preview);
}

typedef HRESULT (WINAPI *SocialSetUrlFn)(void *, const char *, const char *);
typedef HRESULT (WINAPI *SocialSetBodyStringFn)(void *, const char *);
typedef HRESULT (WINAPI *SocialSetBodyBytesFn)(void *, const uint8_t *, uint32_t);
typedef HRESULT (WINAPI *SocialBodyWriteFn)(void *, const uint8_t *, size_t, void *);
typedef HRESULT (WINAPI *SocialSetBodyWriteFn)(void *, SocialBodyWriteFn, void *);
typedef HRESULT (WINAPI *SocialPerformFn)(void *, void *);
typedef HRESULT (WINAPI *SocialStatusFn)(void *, uint32_t *);
typedef HRESULT (WINAPI *SocialResponseStringFn)(void *, const char **);
typedef HRESULT (WINAPI *SocialResponseBytesFn)(void *, const uint8_t **, size_t *);
typedef HRESULT (WINAPI *SocialResponseSizeFn)(void *, size_t *);
typedef HRESULT (WINAPI *SocialWsConnectFn)(const char *, const char *, void *, void *);
typedef HRESULT (WINAPI *SocialWsSendFn)(void *, const char *, void *);
typedef HRESULT (WINAPI *SocialAddUserFn)(void *, uint32_t, void **);
typedef HRESULT (WINAPI *SocialDoWorkFn)(const void **, size_t *);
typedef HRESULT (WINAPI *SocialGetUsersFn)(void *, const void **, size_t *);

static SocialSetUrlFn social_real_set_url;
static SocialSetBodyStringFn social_real_set_body_string;
static SocialSetBodyBytesFn social_real_set_body_bytes;
static SocialSetBodyWriteFn social_real_set_body_write;
static SocialPerformFn social_real_perform;
static SocialStatusFn social_real_status;
static SocialResponseStringFn social_real_response_string;
static SocialResponseBytesFn social_real_response_bytes;
static SocialResponseSizeFn social_real_response_size;
static SocialWsConnectFn social_real_ws_connect;
static SocialWsSendFn social_real_ws_send;
static SocialAddUserFn social_real_add_user;
static SocialDoWorkFn social_real_do_work;
static SocialGetUsersFn social_real_get_users;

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
    if (!url || !strstr(url, "achievements.xboxlive.com")) return 0;
    length = GetEnvironmentVariableA("LEVI_ACH_REWRITE", off, sizeof off);
    if (length > 0 && length < sizeof off && (!_stricmp(off, "0") || !_stricmp(off, "off"))) return 0;
    length = GetEnvironmentVariableA("XGR_XBL_TITLE_ID", title, sizeof title);
    if (length == 0 || length >= sizeof title) return 0;
    value = strstr(url, "titleId=");
    if (!value) return 0;
    value += strlen("titleId=");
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
    char rewritten[SOCIAL_URL_MAX * 2];
    const char *target = url;
    if (social_rewrite_achievements(url, rewritten, sizeof rewritten)) {
        target = rewritten;
        social_log("URL rewrite %s -> %s", url, target);
    }
    HRESULT hr = social_real_set_url ? social_real_set_url(call, method, target) : E_FAIL;
    if (SUCCEEDED(hr)) social_note_url(call, method, target);
    return hr;
}

static int social_presence_call(void *call) {
    int presence = 0;
    social_lock();
    SocialCallInfo *info = social_find_call_locked(call, 0);
    if (info && strstr(info->url, "userpresence.xboxlive.com") && strstr(info->url, "/titles/current")) presence = 1;
    social_unlock();
    return presence;
}

static const char *social_presence_body(char *buffer, size_t size) {
    char title[24];
    DWORD length = GetEnvironmentVariableA("XGR_PRESENCE_TITLE", title, sizeof title);
    const char *id = "1739947436";
    if (length > 0 && length < sizeof title) {
        const char *p = title;
        while (*p >= '0' && *p <= '9') ++p;
        if (p != title && *p == 0) id = title;
    }
    snprintf(buffer, size, "{\"id\":%s,\"placement\":\"full\",\"state\":\"active\"}", id);
    return buffer;
}

static HRESULT WINAPI social_set_body_string(void *call, const char *body) {
    char presence_body[96];
    if (body && social_presence_call(call)) {
        social_presence_body(presence_body, sizeof presence_body);
        social_log("presence body rewrite %zu -> %zu", strlen(body), strlen(presence_body));
        if (social_real_set_body_string) return social_real_set_body_string(call, presence_body);
    }
    HRESULT hr = social_real_set_body_string ? social_real_set_body_string(call, body) : E_FAIL;
    if (SUCCEEDED(hr) && body) social_note_body(call, body, strlen(body));
    return hr;
}

static HRESULT WINAPI social_set_body_bytes(void *call, const uint8_t *body, uint32_t size) {
    HRESULT hr = social_real_set_body_bytes ? social_real_set_body_bytes(call, body, size) : E_FAIL;
    if (SUCCEEDED(hr) && body) social_note_body(call, body, size);
    return hr;
}

/* The game reads every HTTP response through the libHttpClient streaming body
 * write function instead of GetResponseString/BodyBytes. Track and wrap it so
 * we can see whether the transport actually delivers the body. */
typedef struct SocialWriteEntry {
    void *call;
    SocialBodyWriteFn function;
    void *context;
    int chunks;
} SocialWriteEntry;

static SocialWriteEntry social_writes[256];

static SocialWriteEntry *social_find_write_locked(void *call, int create) {
    SocialWriteEntry *empty = NULL;
    int oldest = 0;
    for (int i = 0; i < 256; ++i) {
        if (social_writes[i].call == call) return &social_writes[i];
        if (!social_writes[i].call && !empty) empty = &social_writes[i];
        if (social_writes[i].chunks < social_writes[oldest].chunks) oldest = i;
    }
    if (!create) return NULL;
    if (!empty) empty = &social_writes[oldest];
    memset(empty, 0, sizeof *empty);
    empty->call = call;
    return empty;
}

static HRESULT WINAPI social_body_write(void *call, const uint8_t *source, size_t size, void *context) {
    SocialBodyWriteFn function = NULL;
    int chunk = 0;
    social_lock();
    SocialWriteEntry *entry = social_find_write_locked(call, 0);
    if (entry) {
        function = entry->function;
        chunk = ++entry->chunks;
    }
    social_unlock();
    if (chunk && chunk <= 4) {
        char url[SOCIAL_URL_MAX];
        social_call_url(call, url, sizeof url);
        if (social_interesting_url(url)) {
            char preview[SOCIAL_PREVIEW_MAX + 1];
            social_printable(source, size, preview, sizeof preview);
            social_log("WRITECHUNK %zu #%d call=%p url=%s <- %s", size, chunk, call, url, preview);
        }
    }
    if (function) return function(call, source, size, context);
    social_log("WRITECHUNK %zu call=%p no original function", size, call);
    return S_OK;
}

static HRESULT WINAPI social_set_body_write(void *call, SocialBodyWriteFn write_function, void *context) {
    char url[SOCIAL_URL_MAX];
    social_call_url(call, url, sizeof url);
    social_lock();
    SocialWriteEntry *entry = social_find_write_locked(call, 1);
    entry->function = write_function;
    entry->context = context;
    entry->chunks = 0;
    social_unlock();
    social_log("WRITESET call=%p url=%s fn=%p ctx=%p", call, url, write_function, context);
    return social_real_set_body_write ? social_real_set_body_write(call, social_body_write, context) : E_FAIL;
}

typedef HRESULT (WINAPI *SocialCloseCallFn)(void *);
static SocialCloseCallFn social_real_close_call;

static HRESULT WINAPI social_close_call(void *call) {
    social_lock();
    SocialWriteEntry *entry = social_find_write_locked(call, 0);
    if (entry) memset(entry, 0, sizeof *entry);
    social_unlock();
    return social_real_close_call ? social_real_close_call(call) : E_FAIL;
}

typedef struct SocialAsyncView { void *queue; void *context; void *callback; } SocialAsyncView;

static HRESULT WINAPI social_perform(void *call, void *async_block) {
    if (social_call_interesting(call)) {
        SocialAsyncView *view = (SocialAsyncView *)async_block;
        char url[SOCIAL_URL_MAX];
        social_call_url(call, url, sizeof url);
        if (view) {
            social_log("PERFORM %p block=%p cb=%p queue=%p ctx=%p url=%s", call, async_block,
                       view->callback, view->queue, view->context, url);
        } else {
            social_log("PERFORM %p block=(null) cb=(null block) url=%s", call, url);
        }
        if (strstr(url, "persona-secondary") || strstr(url, "gallery")) social_backtrace("perform");
    }
    return social_real_perform ? social_real_perform(call, async_block) : E_FAIL;
}

static HRESULT WINAPI social_status(void *call, uint32_t *status) {
    social_log("STATUS_ENTER %p %p", call, status);
    HRESULT hr = social_real_status ? social_real_status(call, status) : E_FAIL;
    if (SUCCEEDED(hr) && status) {
        char method[12] = "?";
        char url[SOCIAL_URL_MAX] = "?";
        social_lock();
        SocialCallInfo *info = social_find_call_locked(call, 0);
        if (info) {
            snprintf(method, sizeof method, "%s", info->method);
            snprintf(url, sizeof url, "%s", info->url);
        }
        social_unlock();
        social_log("STATUS %u %p %s %s", *status, call, method, url);
        if (strstr(url, "persona-secondary") || strstr(url, "gallery")) social_backtrace("status");
    }
    return hr;
}

static HRESULT WINAPI social_response_string(void *call, const char **body) {
    char url[SOCIAL_URL_MAX];
    social_call_url(call, url, sizeof url);
    social_log("RESPSTR_ENTER %p %p url=%s", call, body, url);
    HRESULT hr = social_real_response_string ? social_real_response_string(call, body) : E_FAIL;
    if (SUCCEEDED(hr) && body && *body) {
        char preview[SOCIAL_PREVIEW_MAX + 1];
        social_printable(*body, strlen(*body), preview, sizeof preview);
        social_log("BODYRESP %zu %p url=%s <- %s", strlen(*body), call, url, preview);
    }
    return hr;
}

static HRESULT WINAPI social_response_bytes(void *call, const uint8_t **body, size_t *size) {
    char url[SOCIAL_URL_MAX];
    social_call_url(call, url, sizeof url);
    social_log("RESPBYTES_ENTER %p %p %p url=%s", call, body, size, url);
    HRESULT hr = social_real_response_bytes ? social_real_response_bytes(call, body, size) : E_FAIL;
    if (SUCCEEDED(hr) && body && *body && size) {
        char preview[SOCIAL_PREVIEW_MAX + 1];
        social_printable(*body, *size, preview, sizeof preview);
        social_log("BYTESRESP %zu %p url=%s <- %s", *size, call, url, preview);
    }
    return hr;
}

static HRESULT WINAPI social_response_size(void *call, size_t *size) {
    char url[SOCIAL_URL_MAX];
    social_call_url(call, url, sizeof url);
    social_log("RESPSIZE_ENTER %p %p url=%s", call, size, url);
    HRESULT hr = social_real_response_size ? social_real_response_size(call, size) : E_FAIL;
    if (SUCCEEDED(hr) && size && social_call_interesting(call)) social_log("SIZE %zu %p", *size, call);
    return hr;
}

static HRESULT WINAPI social_ws_connect(const char *uri, const char *sub_protocol, void *socket, void *async_block) {
    social_log("WS CONNECT %s (%s)", uri ? uri : "?", sub_protocol ? sub_protocol : "");
    return social_real_ws_connect ? social_real_ws_connect(uri, sub_protocol, socket, async_block) : E_FAIL;
}

static HRESULT WINAPI social_ws_send(void *socket, const char *message, void *async_block) {
    if (message) {
        char preview[SOCIAL_PREVIEW_MAX + 1];
        social_printable(message, strlen(message), preview, sizeof preview);
        social_log("WS SEND %s", preview);
    }
    return social_real_ws_send ? social_real_ws_send(socket, message, async_block) : E_FAIL;
}

typedef BOOL (WINAPI *SocialShellExecuteExWFn)(SHELLEXECUTEINFOW *);
static SocialShellExecuteExWFn social_real_shell_execute_ex;

typedef HRESULT (WINAPI *SocialRoGetActivationFactoryFn)(HSTRING, REFIID, void **);
static SocialRoGetActivationFactoryFn social_real_ro_get_factory;

static HRESULT WINAPI social_ro_get_factory(HSTRING class_id, REFIID iid, void **factory) {
    HRESULT hr = social_real_ro_get_factory ? social_real_ro_get_factory(class_id, iid, factory) : E_FAIL;
    if (social_trace_enabled()) {
        WCHAR name[128] = L"?";
        HMODULE combase = GetModuleHandleW(L"combase.dll");
        if (combase && class_id) {
            typedef const WCHAR *(WINAPI *SocialHStringTextFn)(HSTRING, UINT32 *);
            void *text_address = (void *)GetProcAddress(combase, "WindowsGetStringRawBuffer");
            SocialHStringTextFn get_text = (SocialHStringTextFn)text_address;
            if (get_text) {
                UINT32 length = 0;
                const WCHAR *text = get_text(class_id, &length);
                if (text) {
                    UINT32 copy = length < 127 ? length : 127;
                    for (UINT32 i = 0; i < copy; ++i) name[i] = text[i];
                    name[copy] = 0;
                }
            }
        }
        void *caller = __builtin_return_address(0);
        HMODULE game = GetModuleHandleW(NULL);
        social_log("ROGET \"%ls\" hr=%08lx caller=%p off=%llx", name, (unsigned long)hr, caller,
                   (unsigned long long)(game ? (uintptr_t)caller - (uintptr_t)game : 0));
    }
    return hr;
}

static BOOL WINAPI social_shell_execute_ex(SHELLEXECUTEINFOW *info) {
    if (info) {
        social_log("SHELLEXEC fMask=%lx verb=%ls file=%ls params=%ls dir=%ls show=%d",
                   (unsigned long)info->fMask,
                   info->lpVerb ? info->lpVerb : L"(null)",
                   info->lpFile ? info->lpFile : L"(null)",
                   info->lpParameters ? info->lpParameters : L"",
                   info->lpDirectory ? info->lpDirectory : L"",
                   info->nShow);
    }
    BOOL ok = social_real_shell_execute_ex ? social_real_shell_execute_ex(info) : FALSE;
    social_log("SHELLEXEC -> %d err=%lu hInst=%p", (int)ok,
               ok ? 0 : (unsigned long)GetLastError(), info ? info->hInstApp : NULL);
    return ok;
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
static volatile LONG social_link_self_test;

static int social_readable(const void *pointer, size_t size) {
    MEMORY_BASIC_INFORMATION info;
    const BYTE *start = (const BYTE *)pointer;
    if (!pointer || !size) return 0;
    if (!VirtualQuery(pointer, &info, sizeof info)) return 0;
    if (info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    return start + size <= (const BYTE *)info.BaseAddress + info.RegionSize;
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
    size_t length = 0;
    const char *text = (const char *)pointer;
    if (!pointer || !social_readable(pointer, max < 64 ? max : 64)) return 0;
    while (length < max && length + 1 < out_size && text[length]) ++length;
    return social_url_text(pointer, length, out, out_size);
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
static int social_link_service_installed;

static uintptr_t social_external_link(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4,
                                      uintptr_t a5, uintptr_t a6, uintptr_t a7, uintptr_t a8) {
    char url[1024];
    int extracted;
    if (social_trace_enabled()) {
        social_log("EXTLINK enter event=%p a2=%p a3=%p a4=%p", (void *)a1, (void *)a2, (void *)a3, (void *)a4);
        if (a1 && social_readable((const void *)a1, 0x100)) {
            const uint64_t *words = (const uint64_t *)a1;
            social_log("EXTLINK ev[00..78] %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx",
                       (unsigned long long)words[0], (unsigned long long)words[1],
                       (unsigned long long)words[2], (unsigned long long)words[3],
                       (unsigned long long)words[4], (unsigned long long)words[5],
                       (unsigned long long)words[6], (unsigned long long)words[7]);
            social_log("EXTLINK ev[80..f8] %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx",
                       (unsigned long long)words[16], (unsigned long long)words[17],
                       (unsigned long long)words[18], (unsigned long long)words[19],
                       (unsigned long long)words[20], (unsigned long long)words[21],
                       (unsigned long long)words[22], (unsigned long long)words[23],
                       (unsigned long long)words[24], (unsigned long long)words[25],
                       (unsigned long long)words[26], (unsigned long long)words[27],
                       (unsigned long long)words[28], (unsigned long long)words[29],
                       (unsigned long long)words[30], (unsigned long long)words[31]);
        }
    }
    extracted = social_external_url(a1, url, sizeof url);
    if (social_trace_enabled() && !extracted) social_log("EXTLINK extract failed event=%p", (void *)a1);
    if (extracted) {
        WCHAR wide[1024];
        social_log("EXTLINK %s", url);
        if (!social_link_service_installed && social_link_shell_execute &&
            MultiByteToWideChar(CP_UTF8, 0, url, -1, wide, 1024) > 0) {
            HINSTANCE result = social_link_shell_execute(NULL, L"open", wide, NULL, NULL, SW_SHOWNORMAL);
            social_log("EXTLINK ShellExecuteW -> %p", (void *)result);
        }
    }
    if (InterlockedCompareExchange(&social_link_self_test, 0, 0)) return 0;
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
        social_log("LINKSVC open %s", url);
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

/* The OreUI openExternalLink handler uses the game's platform link service:
 * a global object at game+0x128bf580 whose vtable slot +0x6B0 is the link
 * call. Probe it once the UI initializes so the shared service entry can be
 * hooked for every screen that opens a browser. */
static void social_probe_link_service(HMODULE game) {
    static int logged;
    BYTE *base = (BYTE *)game;
    BYTE *flag;
    uintptr_t reference, object, vtable = 0, slot = 0;
    if (logged || !game) return;
    flag = base + 0x128bf570;
    if (!social_readable(flag, 0x18)) return;
    reference = *(uintptr_t *)(base + 0x128bf578);
    object = *(uintptr_t *)(base + 0x128bf580);
    if (!*flag && !reference && !object) return;
    if (object && social_readable((const void *)object, sizeof(uintptr_t))) {
        vtable = *(uintptr_t *)object;
        if (vtable && social_readable((const void *)(vtable + 0x6b0), sizeof(uintptr_t)))
            slot = *(uintptr_t *)(vtable + 0x6b0);
    }
    social_log("LINKSVC flag=%d ref=%p obj=%p vtable=%p slot6b0=%p slot_game_off=%llx",
               (int)*flag, (void *)reference, (void *)object, (void *)vtable, (void *)slot,
               (unsigned long long)(slot ? slot - (uintptr_t)base : 0));
    logged = 1;
}

typedef HINTERNET (WINAPI *SocialOpenRequestFn)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD);
typedef BOOL (WINAPI *SocialReadDataFn)(HINTERNET, LPVOID, DWORD, LPDWORD);
typedef BOOL (WINAPI *SocialCloseHandleFn)(HINTERNET);

static SocialOpenRequestFn social_real_open_request;
static SocialReadDataFn social_real_read_data;

typedef struct SocialRequestPath {
    HINTERNET request;
    char path[SOCIAL_URL_MAX];
} SocialRequestPath;

static SocialRequestPath social_paths[128];
static int social_path_next;

static SocialRequestPath *social_find_path_locked(HINTERNET request, int create) {
    SocialRequestPath *empty = NULL;
    for (int i = 0; i < 128; ++i) {
        if (social_paths[i].request == request) return &social_paths[i];
        if (!social_paths[i].request && !empty) empty = &social_paths[i];
    }
    if (!create) return NULL;
    if (!empty) {
        empty = &social_paths[social_path_next];
        social_path_next = (social_path_next + 1) % 128;
    }
    memset(empty, 0, sizeof *empty);
    empty->request = request;
    return empty;
}

static HINTERNET WINAPI social_open_request(HINTERNET connect, LPCWSTR verb, LPCWSTR object,
                                             LPCWSTR version, LPCWSTR referrer, LPCWSTR *accept_types,
                                             DWORD flags) {
    HINTERNET request = social_real_open_request ? social_real_open_request(connect, verb, object, version,
                                                                            referrer, accept_types, flags) : NULL;
    if (request && object) {
        char path[SOCIAL_URL_MAX];
        int length = WideCharToMultiByte(CP_UTF8, 0, object, -1, path, sizeof path, NULL, NULL);
        if (length > 0) {
            char *query = strchr(path, '?');
            if (query) *query = 0;
            social_lock();
            SocialRequestPath *slot = social_find_path_locked(request, 1);
            snprintf(slot->path, sizeof slot->path, "%s", path);
            social_unlock();
            if (social_interesting_url(path)) social_log("OPEN %s", path);
        }
    }
    return request;
}

static BOOL WINAPI social_read_data(HINTERNET request, LPVOID buffer, DWORD to_read, LPDWORD read) {
    BOOL ok = social_real_read_data ? social_real_read_data(request, buffer, to_read, read) : FALSE;
    if (ok && buffer && read && *read > 0) {
        char path[SOCIAL_URL_MAX] = "";
        social_lock();
        SocialRequestPath *slot = social_find_path_locked(request, 0);
        if (slot) snprintf(path, sizeof path, "%s", slot->path);
        social_unlock();
        {
            char preview[SOCIAL_PREVIEW_MAX + 1];
            social_printable(buffer, *read, preview, sizeof preview);
            social_log("READ %lu %s <- %s", (unsigned long)*read, path[0] ? path : "?", preview);
        }
    }
    return ok;
}

static HRESULT WINAPI social_add_user(void *user, uint32_t detail, void **group) {
    HRESULT hr = social_real_add_user ? social_real_add_user(user, detail, group) : E_FAIL;
    social_log("XblSocialManagerAddLocalUser detail=%u -> %08lx group=%p",
               detail, (unsigned long)hr, group ? *group : NULL);
    return hr;
}

static HRESULT WINAPI social_do_work(const void **events, size_t *count) {
    static volatile LONG calls;
    HRESULT hr = social_real_do_work ? social_real_do_work(events, count) : E_FAIL;
    if (SUCCEEDED(hr)) {
        LONG call = InterlockedIncrement(&calls);
        size_t events_count = count ? *count : 0;
        if (events_count || call == 1 || call % 200 == 0)
            social_log("XblSocialManagerDoWork call=%ld events=%zu", call, events_count);
    }
    if (SUCCEEDED(hr) && count && *count) {
        struct { void *user; uint32_t type; HRESULT result; } *event =
            (void *)(events && *events ? *events : NULL);
        social_log("XblSocialManagerDoWork events=%zu first=%p type=%u result=%08lx",
                   *count, (void *)event, event ? event->type : 0,
                   event ? (unsigned long)event->result : 0);
    }
    return hr;
}

static HRESULT WINAPI social_get_users(void *group, const void **users, size_t *count) {
    HRESULT hr = social_real_get_users ? social_real_get_users(group, users, count) : E_FAIL;
    social_log("XblSocialManagerUserGroupGetUsers group=%p -> %08lx count=%zu",
               group, (unsigned long)hr, SUCCEEDED(hr) && count ? *count : 0);
    return hr;
}

typedef struct SocialHook {
    const char *name;
    void *replacement;
    void **original;
} SocialHook;

static int social_patch_thunk_array(BYTE *module_base, int use_rva, DWORD thunk_rva, DWORD iat_rva,
                                    const SocialHook *hooks, size_t count) {
    IMAGE_THUNK_DATA64 *lookup;
    IMAGE_THUNK_DATA64 *iat;
    int patched = 0;

    if (!thunk_rva || !iat_rva) return 0;
    lookup = (IMAGE_THUNK_DATA64 *)(use_rva ? module_base + thunk_rva : (BYTE *)(ULONG_PTR)thunk_rva);
    iat = (IMAGE_THUNK_DATA64 *)(use_rva ? module_base + iat_rva : (BYTE *)(ULONG_PTR)iat_rva);
    for (; lookup->u1.AddressOfData; ++lookup, ++iat) {
        IMAGE_IMPORT_BY_NAME *import_name;
        const char *symbol;
        if (IMAGE_SNAP_BY_ORDINAL64(lookup->u1.Ordinal)) continue;
        import_name = (IMAGE_IMPORT_BY_NAME *)(use_rva ? module_base + (DWORD)lookup->u1.AddressOfData
                                                       : (BYTE *)(ULONG_PTR)lookup->u1.AddressOfData);
        symbol = (const char *)import_name->Name;
        for (size_t i = 0; i < count; ++i) {
            void *current;
            DWORD protection;
            if (strcmp(symbol, hooks[i].name)) continue;
            if (!hooks[i].replacement) break;
            current = (void *)(ULONG_PTR)iat->u1.Function;
            if (current == hooks[i].replacement) break;
            if (!VirtualProtect(&iat->u1.Function, sizeof(void *), PAGE_READWRITE, &protection)) break;
            if (!*(hooks[i].original)) *(hooks[i].original) = current;
            InterlockedExchangePointer((PVOID volatile *)&iat->u1.Function, hooks[i].replacement);
            (void)VirtualProtect(&iat->u1.Function, sizeof(void *), protection, &protection);
            social_log("HOOK %s", symbol);
            ++patched;
            break;
        }
    }
    return patched;
}

static int social_patch_module(HMODULE module, const wchar_t *target_dll,
                               const SocialHook *hooks, size_t count) {
    BYTE *base = (BYTE *)module;
    IMAGE_DOS_HEADER *dos;
    IMAGE_NT_HEADERS64 *nt;
    DWORD import_rva;
    int patched = 0;

    if (!module || !base) return 0;
    dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    nt = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) return 0;

    import_rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (import_rva) {
        int seen = 0;
        for (IMAGE_IMPORT_DESCRIPTOR *desc = (IMAGE_IMPORT_DESCRIPTOR *)(base + import_rva); desc->Name; ++desc) {
            const char *dll = (const char *)(base + desc->Name);
            WCHAR wide[128];
            ++seen;
            if (!MultiByteToWideChar(CP_ACP, 0, dll, -1, wide, 128)) continue;
            if (lstrcmpiW(wide, target_dll)) continue;
            social_log("regular import target %s at %p", dll, module);
            patched += social_patch_thunk_array(base, 1, desc->OriginalFirstThunk, desc->FirstThunk, hooks, count);
        }
        social_log("module %p regular imports scanned=%d", module, seen);
    }

    {
        DWORD delay_rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress;
        if (delay_rva) {
            struct SocialDelayDesc {
                DWORD attrs;
                DWORD dll_name;
                DWORD module;
                DWORD iat;
                DWORD int_table;
                DWORD bound_iat;
                DWORD unload_iat;
                DWORD timestamp;
            };
            int delay_seen = 0;
            for (struct SocialDelayDesc *desc = (struct SocialDelayDesc *)(base + delay_rva);
                 desc->dll_name; ++desc) {
                int use_rva = (desc->attrs & 1) != 0;
                const char *dll = (const char *)(use_rva ? base + desc->dll_name
                                                         : (BYTE *)(ULONG_PTR)desc->dll_name);
                WCHAR wide[128];
                ++delay_seen;
                if (!MultiByteToWideChar(CP_ACP, 0, dll, -1, wide, 128)) continue;
                if (lstrcmpiW(wide, target_dll)) continue;
                social_log("delay import target %s at %p attrs=%lx int=%lx iat=%lx", dll, module,
                           (unsigned long)desc->attrs, (unsigned long)desc->int_table,
                           (unsigned long)desc->iat);
                patched += social_patch_thunk_array(base, use_rva, desc->int_table, desc->iat, hooks, count);
            }
            social_log("module %p delay imports scanned=%d", module, delay_seen);
        }
    }
    return patched;
}

static void *social_resolve(HMODULE module, const char *name) {
    return module ? (void *)GetProcAddress(module, name) : NULL;
}

static void social_resolve_http(HMODULE http) {
    social_real_set_url = (SocialSetUrlFn)social_resolve(http, "HCHttpCallRequestSetUrl");
    social_real_set_body_string = (SocialSetBodyStringFn)social_resolve(http, "HCHttpCallRequestSetRequestBodyString");
    social_real_set_body_bytes = (SocialSetBodyBytesFn)social_resolve(http, "HCHttpCallRequestSetRequestBodyBytes");
    social_real_set_body_write = (SocialSetBodyWriteFn)social_resolve(http, "HCHttpCallResponseSetResponseBodyWriteFunction");
    social_real_close_call = (SocialCloseCallFn)social_resolve(http, "HCHttpCallCloseHandle");
    social_real_perform = (SocialPerformFn)social_resolve(http, "HCHttpCallPerformAsync");
    social_real_status = (SocialStatusFn)social_resolve(http, "HCHttpCallResponseGetStatusCode");
    social_real_response_string = (SocialResponseStringFn)social_resolve(http, "HCHttpCallResponseGetResponseString");
    social_real_response_bytes = (SocialResponseBytesFn)social_resolve(http, "HCHttpCallResponseGetResponseBodyBytes");
    social_real_response_size = (SocialResponseSizeFn)social_resolve(http, "HCHttpCallResponseGetResponseBodyBytesSize");
    social_real_ws_connect = (SocialWsConnectFn)social_resolve(http, "HCWebSocketConnectAsync");
    social_real_ws_send = (SocialWsSendFn)social_resolve(http, "HCWebSocketSendMessageAsync");
}

static const SocialHook social_winhttp_hooks[] = {
    {"WinHttpOpenRequest", (void *)&social_open_request, (void **)&social_real_open_request},
    {"WinHttpReadData", (void *)&social_read_data, (void **)&social_real_read_data},
};

static const SocialHook social_shell_hooks[] = {
    {"ShellExecuteExW", (void *)&social_shell_execute_ex, (void **)&social_real_shell_execute_ex},
};

static const SocialHook social_winrt_hooks[] = {
    {"RoGetActivationFactory", (void *)&social_ro_get_factory, (void **)&social_real_ro_get_factory},
};

static const SocialHook social_http_hooks[] = {
    {"HCHttpCallRequestSetUrl", (void *)&social_set_url, (void **)&social_real_set_url},
    {"HCHttpCallRequestSetRequestBodyString", (void *)&social_set_body_string, (void **)&social_real_set_body_string},
    {"HCHttpCallRequestSetRequestBodyBytes", (void *)&social_set_body_bytes, (void **)&social_real_set_body_bytes},
    {"HCHttpCallResponseSetResponseBodyWriteFunction", (void *)&social_set_body_write, (void **)&social_real_set_body_write},
    {"HCHttpCallCloseHandle", (void *)&social_close_call, (void **)&social_real_close_call},
    {"HCHttpCallPerformAsync", (void *)&social_perform, (void **)&social_real_perform},
    {"HCHttpCallResponseGetStatusCode", (void *)&social_status, (void **)&social_real_status},
    {"HCHttpCallResponseGetResponseString", (void *)&social_response_string, (void **)&social_real_response_string},
    {"HCHttpCallResponseGetResponseBodyBytes", (void *)&social_response_bytes, (void **)&social_real_response_bytes},
    {"HCHttpCallResponseGetResponseBodyBytesSize", (void *)&social_response_size, (void **)&social_real_response_size},
    {"HCWebSocketConnectAsync", (void *)&social_ws_connect, (void **)&social_real_ws_connect},
    {"HCWebSocketSendMessageAsync", (void *)&social_ws_send, (void **)&social_real_ws_send},
};

static void social_patch_game(HMODULE game) {
    static const SocialHook hooks[] = {
        {"XblSocialManagerAddLocalUser", (void *)&social_add_user, (void **)&social_real_add_user},
        {"XblSocialManagerDoWork", (void *)&social_do_work, (void **)&social_real_do_work},
        {"XblSocialManagerUserGroupGetUsers", (void *)&social_get_users, (void **)&social_real_get_users},
    };
    HMODULE xsapi = GetModuleHandleW(L"Microsoft.Xbox.Services.C.Thunks.dll");
    if (!social_game_patched) {
        if (xsapi) {
            social_real_add_user = (SocialAddUserFn)social_resolve(xsapi, "XblSocialManagerAddLocalUser");
            social_real_do_work = (SocialDoWorkFn)social_resolve(xsapi, "XblSocialManagerDoWork");
            social_real_get_users = (SocialGetUsersFn)social_resolve(xsapi, "XblSocialManagerUserGroupGetUsers");
            if (social_real_add_user && social_real_do_work && social_real_get_users) {
                int patched = social_patch_module(game, L"Microsoft.Xbox.Services.C.Thunks.dll", hooks,
                                                  sizeof hooks / sizeof hooks[0]);
                HMODULE http = GetModuleHandleW(L"libHttpClient.dll");
                if (http) {
                    social_resolve_http(http);
                    patched += social_patch_module(game, L"libHttpClient.dll", social_http_hooks,
                                                   sizeof social_http_hooks / sizeof social_http_hooks[0]);
                    social_real_open_request = (SocialOpenRequestFn)social_resolve(http, "WinHttpOpenRequest");
                    social_real_read_data = (SocialReadDataFn)social_resolve(http, "WinHttpReadData");
                    patched += social_patch_module(http, L"WINHTTP.dll", social_winhttp_hooks,
                                                   sizeof social_winhttp_hooks / sizeof social_winhttp_hooks[0]);
                }
                HMODULE shell = GetModuleHandleW(L"SHELL32.dll");
                if (shell && !social_real_shell_execute_ex)
                    social_real_shell_execute_ex = (SocialShellExecuteExWFn)social_resolve(shell, "ShellExecuteExW");
                if (social_real_shell_execute_ex) {
                    patched += social_patch_module(game, L"SHELL32.dll", social_shell_hooks,
                                                   sizeof social_shell_hooks / sizeof social_shell_hooks[0]);
                    HMODULE winapp = GetModuleHandleW(L"Microsoft.WindowsAppRuntime.dll");
                    if (winapp)
                        patched += social_patch_module(winapp, L"SHELL32.dll", social_shell_hooks,
                                                       sizeof social_shell_hooks / sizeof social_shell_hooks[0]);
                }
                patched += social_patch_module(game, L"api-ms-win-core-winrt-l1-1-0.dll", social_winrt_hooks,
                                               sizeof social_winrt_hooks / sizeof social_winrt_hooks[0]);
                social_game_patched = 1;
                social_log("social game hooks: %d", patched);
            }
        }
    }
}

static void social_patch_thunks(HMODULE thunks) {
    HMODULE http = GetModuleHandleW(L"libHttpClient.dll");
    if (!social_thunks_patched) {
        if (http) {
            social_resolve_http(http);
            if (social_real_set_url && social_real_perform && social_real_status) {
                int patched = social_patch_module(thunks, L"libHttpClient.dll", social_http_hooks,
                                                  sizeof social_http_hooks / sizeof social_http_hooks[0]);
                social_thunks_patched = 1;
                social_log("social XSAPI hooks: %d", patched);
            }
        }
    }
}

/* ---- Xbox Services client (Microsoft.Xbox.Services.C.Thunks.dll) hooks ----
 * These are the social manager internals behind the in-game friends data:
 * the Peoplehub dependency loader, the presenceDetail fetch, its parser and
 * the user-group validity check. They are hooked through PreLoader's Detours
 * wrapper (pl_hook), so the hook engine stays the same one LeviLamina uses. */

typedef int (*SocialPlHookFn)(void *target, void *detour, void **original, int priority);
typedef uintptr_t (*SocialClientFn)(uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                                    uintptr_t, uintptr_t, uintptr_t, uintptr_t);

static SocialPlHookFn social_pl_hook;

/* Game builds move the global link-service object. Locate it by finding the
 * OreUI openExternalLink handler's stable opening block and the vtable+0x6B0
 * call inside it, then reading the global loaded just before that call. */
static uintptr_t social_scan_link_global(HMODULE game) {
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
        if (size < sizeof handler_signature) continue;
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
                for (back = 3; back <= 0x100 && back <= call; ++back) {
                    DWORD load = call - back;
                    if (code[load] == 0x48 && code[load + 1] == 0x8B && code[load + 2] == 0x0D) {
                        int32_t displacement;
                        uintptr_t target;
                        memcpy(&displacement, code + load + 3, sizeof displacement);
                        target = (uintptr_t)(code + load) + 7 + (intptr_t)displacement;
                        if (target >= (uintptr_t)game &&
                            target + sizeof(uintptr_t) <= (uintptr_t)game + nt->OptionalHeader.SizeOfImage)
                            return target;
                    }
                }
            }
        }
    }
    return 0;
}

static void social_install_link_service(HMODULE game) {
    static int failed;
    static int global_resolved;
    static uintptr_t global_address;
    BYTE *base;
    uintptr_t object, vtable, slot;
    HMODULE pre;
    if (social_link_service_installed || failed || !game) return;
    base = (BYTE *)game;
    if (!global_resolved) {
        uintptr_t scanned = social_scan_link_global(game);
        global_address = scanned ? scanned : (uintptr_t)(base + 0x128bf580);
        global_resolved = 1;
        social_log("LINKSVC global %p (%s)", (void *)global_address, scanned ? "scan" : "fixed");
    }
    if (!social_readable((const void *)global_address, sizeof(uintptr_t))) return;
    object = *(uintptr_t *)global_address;
    if (!object || !social_readable((const void *)object, sizeof(uintptr_t))) return;
    vtable = *(uintptr_t *)object;
    if (!vtable || !social_readable((const void *)(vtable + 0x6b0), sizeof(uintptr_t))) return;
    slot = *(uintptr_t *)(vtable + 0x6b0);
    if (!slot || !social_readable((const void *)slot, 16)) return;
    pre = GetModuleHandleW(L"PreLoader.dll");
    if (!pre) return;
    if (!social_pl_hook) social_pl_hook = (SocialPlHookFn)social_resolve(pre, "pl_hook");
    if (!social_pl_hook) return;
    {
        void *original = NULL;
        int status = social_pl_hook((void *)slot, (void *)social_link_service, &original, 200);
        if (status == 0 && original) {
            social_original_link_service = (SocialLinkServiceFn)original;
            social_link_service_installed = 1;
            social_log("LINKSVC hook @ %p game_off=%llx", (void *)slot,
                       (unsigned long long)((BYTE *)slot >= base &&
                                            (BYTE *)slot < base + 0x10000000
                                                ? (unsigned long long)((BYTE *)slot - base)
                                                : 0));
        } else {
            social_log("LINKSVC hook failed status=%d original=%p", status, original);
            failed = 1;
        }
    }
}

static SocialClientFn social_original_dep_load;
static SocialClientFn social_original_ph_fetch;
static SocialClientFn social_original_ph_parse;
static SocialClientFn social_original_group_check;
static SocialClientFn social_original_fetch_complete;
static int social_client_patched;

static uintptr_t social_dep_load(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
static uintptr_t social_ph_fetch(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
static uintptr_t social_ph_parse(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
static uintptr_t social_group_check(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
static uintptr_t social_fetch_complete(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);

static const struct {
    const char *name;
    uintptr_t rva;
    unsigned char signature[16];
    void *detour;
    SocialClientFn *original;
} social_client_targets[] = {
    {"PeoplehubDependencyLoad", 0xc1dd0,
     {0x48,0x89,0x5c,0x24,0x18,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57},
     (void *)&social_dep_load, &social_original_dep_load},
    {"PeoplehubPresenceDetailFetch", 0xc4300,
     {0x48,0x89,0x5c,0x24,0x18,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57},
     (void *)&social_ph_fetch, &social_original_ph_fetch},
    {"PresenceDetailParse", 0xc2ab0,
     {0x48,0x89,0x5c,0x24,0x18,0x55,0x56,0x57,0x41,0x56,0x41,0x57,0x48,0x8d,0xac,0x24},
     (void *)&social_ph_parse, &social_original_ph_parse},
    {"SocialGroupCheck", 0x20430,
     {0x48,0x89,0x5c,0x24,0x08,0x4c,0x89,0x44,0x24,0x18,0x55,0x56,0x57,0x48,0x81,0xec},
     (void *)&social_group_check, &social_original_group_check},
    {"PeoplehubFetchComplete", 0xcc8d0,
     {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x55,0x57,0x41,0x56,0x48,0x8d},
     (void *)&social_fetch_complete, &social_original_fetch_complete},
};

static uintptr_t social_dep_load(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4,
                                 uintptr_t a5, uintptr_t a6, uintptr_t a7, uintptr_t a8) {
    social_log("XSAPI PeoplehubDependencyLoad this=%p a2=%p a3=%p a4=%p a5=%p a6=%p", (void *)a1, (void *)a2, (void *)a3, (void *)a4, (void *)a5, (void *)a6);
    uintptr_t result = social_original_dep_load ? social_original_dep_load(a1, a2, a3, a4, a5, a6, a7, a8) : 0;
    social_log("XSAPI PeoplehubDependencyLoad -> %p", (void *)result);
    return result;
}

static uintptr_t social_ph_fetch(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4,
                                 uintptr_t a5, uintptr_t a6, uintptr_t a7, uintptr_t a8) {
    social_log("XSAPI PresenceDetailFetch this=%p user=%p mode=%llu flags=%llu a5=%p a6=%p", (void *)a1, (void *)a2, (unsigned long long)a3, (unsigned long long)a4, (void *)a5, (void *)a6);
    uintptr_t result = social_original_ph_fetch ? social_original_ph_fetch(a1, a2, a3, a4, a5, a6, a7, a8) : 0;
    social_log("XSAPI PresenceDetailFetch -> %p", (void *)result);
    return result;
}

static uintptr_t social_ph_parse(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4,
                                 uintptr_t a5, uintptr_t a6, uintptr_t a7, uintptr_t a8) {
    social_log("XSAPI PresenceDetailParse out=%p json=%p a3=%p a4=%p", (void *)a1, (void *)a2, (void *)a3, (void *)a4);
    uintptr_t result = social_original_ph_parse ? social_original_ph_parse(a1, a2, a3, a4, a5, a6, a7, a8) : 0;
    social_log("XSAPI PresenceDetailParse -> %p", (void *)result);
    return result;
}

static uintptr_t social_fetch_complete(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4,
                                       uintptr_t a5, uintptr_t a6, uintptr_t a7, uintptr_t a8) {
    void *context = a1 ? ((void **)a1)[1] : NULL;
    social_log("XSAPI FetchComplete block=%p ctx=%p", (void *)a1, context);
    uintptr_t result = social_original_fetch_complete ? social_original_fetch_complete(a1, a2, a3, a4, a5, a6, a7, a8) : 0;
    social_log("XSAPI FetchComplete -> %p", (void *)result);
    return result;
}

static uintptr_t social_group_check(uintptr_t a1, uintptr_t a2, uintptr_t a3, uintptr_t a4,
                                    uintptr_t a5, uintptr_t a6, uintptr_t a7, uintptr_t a8) {
    social_log("XSAPI SocialGroupCheck this=%p a2=%p a3=%p a4=%p", (void *)a1, (void *)a2, (void *)a3, (void *)a4);
    uintptr_t result = social_original_group_check ? social_original_group_check(a1, a2, a3, a4, a5, a6, a7, a8) : 0;
    social_log("XSAPI SocialGroupCheck -> %p", (void *)result);
    return result;
}

static void social_patch_client(void) {
    HMODULE pre, thunks;
    if (social_client_patched) return;
    if (!social_link_shell_execute) {
        HMODULE shell = GetModuleHandleW(L"SHELL32.dll");
        if (shell) social_link_shell_execute = (SocialLinkShellExecuteWFn)social_resolve(shell, "ShellExecuteW");
    }
    pre = GetModuleHandleW(L"PreLoader.dll");
    thunks = GetModuleHandleW(L"Microsoft.Xbox.Services.C.Thunks.dll");
    if (!pre || !thunks) return;
    if (!social_pl_hook) social_pl_hook = (SocialPlHookFn)social_resolve(pre, "pl_hook");
    if (!social_pl_hook) {
        social_log("XSAPI client hooks: pl_hook unavailable");
        social_client_patched = 1;
        return;
    }
    for (size_t i = 0; i < sizeof social_client_targets / sizeof social_client_targets[0]; ++i) {
        BYTE *target = (BYTE *)thunks + social_client_targets[i].rva;
        if (memcmp(target, social_client_targets[i].signature, 16)) {
            social_log("XSAPI client hook %s: signature mismatch at %p", social_client_targets[i].name, target);
            continue;
        }
        void *original = NULL;
        int status = social_pl_hook(target, social_client_targets[i].detour, &original, 200);
        if (status == 0 && original) {
            *social_client_targets[i].original = (SocialClientFn)original;
            social_log("XSAPI client hook %s @ %p", social_client_targets[i].name, target);
        } else {
            social_log("XSAPI client hook %s failed status=%d original=%p", social_client_targets[i].name, status, original);
        }
    }
    {
        static const unsigned char link_signature[16] = {
            0x55, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x58,
            0x48, 0x8D, 0x6C, 0x24, 0x50, 0x48, 0xC7, 0x45
        };
        HMODULE game = GetModuleHandleW(NULL);
        if (game && !social_original_external_link) {
            BYTE *target = (BYTE *)game + 0x7ade390;
            if (!memcmp(target, link_signature, sizeof link_signature)) {
                void *original = NULL;
                int status = social_pl_hook(target, social_external_link, &original, 200);
                if (status == 0 && original) {
                    social_original_external_link = (SocialLinkFn)original;
                    social_log("EXTLINK hook @ %p", target);
                    {
                        char selftest[8];
                        if (social_trace_enabled() &&
                            GetEnvironmentVariableA("LEVI_LINK_SELFTEST", selftest, sizeof selftest) == 1 &&
                            selftest[0] == '1') {
                            BYTE *event = (BYTE *)calloc(1, 0x100);
                            char *text = (char *)malloc(128);
                            if (event && text) {
                                strcpy(text, "https://example.com/levi-link-test");
                                *(char **)(event + 0x60) = text;
                                *(uint64_t *)(event + 0x70) = strlen(text);
                                *(uint64_t *)(event + 0x78) = strlen(text);
                                *(uint32_t *)(event + 0x80) = 1;
                                InterlockedExchange(&social_link_self_test, 1);
                                ((SocialLinkFn)target)((uintptr_t)event, 0, 0, 0, 0, 0, 0, 0);
                                InterlockedExchange(&social_link_self_test, 0);
                                social_log("EXTLINK self-test done");
                            }
                            free(text);
                            free(event);
                        }
                    }
                } else {
                    social_log("EXTLINK hook failed status=%d original=%p", status, original);
                }
            } else {
                social_log("EXTLINK hook signature mismatch at %p", target);
            }
        }
    }
    social_client_patched = 1;
}

static DWORD WINAPI social_attach_thread(void *unused) {
    (void)unused;
    social_log("social bridge starting (game=%p)", (void *)GetModuleHandleW(NULL));
    for (int i = 0; i < 2400; ++i) {
        HMODULE game = GetModuleHandleW(NULL);
        HMODULE thunks = GetModuleHandleW(L"Microsoft.Xbox.Services.C.Thunks.dll");
        if (game) social_patch_game(game);
        if (thunks) social_patch_thunks(thunks);
        social_patch_client();
        if (social_game_patched && social_thunks_patched) break;
        Sleep(50);
    }
    social_log("social bridge ready game=%d xsapi=%d",
               social_game_patched, social_thunks_patched);
    return 0;
}

static DWORD WINAPI social_link_probe_thread(void *unused) {
    (void)unused;
    for (int i = 0; i < 7200 && !social_link_service_installed; ++i) {
        HMODULE game = GetModuleHandleW(NULL);
        if (game) {
            social_probe_link_service(game);
            social_install_link_service(game);
        }
        Sleep(250);
    }
    return 0;
}

static int social_is_wine(void) {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    return ntdll && GetProcAddress(ntdll, "wine_get_version");
}

static void start_social_bridge(void) {
    HANDLE thread;
    if (!social_is_wine()) return;
    thread = CreateThread(NULL, 0, social_attach_thread, NULL, 0, NULL);
    if (thread) CloseHandle(thread);
    thread = CreateThread(NULL, 0, social_link_probe_thread, NULL, 0, NULL);
    if (thread) CloseHandle(thread);
}

#endif /* LEVI_WINE_BRIDGE_SOCIAL_BRIDGE_H */
