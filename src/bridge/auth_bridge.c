/* SPDX-License-Identifier: GPL-3.0-only */
#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)

#include "bridge/auth_bridge.h"
#include "bridge/protocol.h"
#include "common/pe_hook.h"
#include "common/win_utils.h"
#include "compat/heap_guard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int (WINAPI *MessageBoxFn)(HWND, LPCWSTR, LPCWSTR, UINT);
typedef void *(__cdecl *OpenFileFn)(const char *, const char *);
typedef int (__cdecl *PutStringFn)(const char *, void *);
typedef int (__cdecl *CloseFileFn)(void *);

static MessageBoxFn volatile original_message_box;
static OpenFileFn volatile original_open;
static PutStringFn volatile original_put;
static CloseFileFn volatile original_close;
static PVOID volatile sign_in_file;
static char endpoint[256];
static char token[96];
static int result_events;

static int post_json(const char *suffix, const char *body) {
    const char *prefix = "http://127.0.0.1:";
    if (strncmp(endpoint, prefix, strlen(prefix))) return 0;
    char *path;
    unsigned long port = strtoul(endpoint + strlen(prefix), &path, 10);
    if (port == 0 || port > 65535 || strncmp(path, "/v1/game-login/", 15)) return 0;
    char full_path[160];
    int path_length = snprintf(full_path, sizeof full_path, "%s%s", path, suffix);
    if (path_length < 0 || path_length >= (int)sizeof full_path) return 0;
    return levi_http_post_loopback((unsigned short)port, full_path, token, body, NULL, 0, 1000, 1500);
}

static int forward_code(const char *code) {
    char body[96];
    snprintf(body, sizeof body, "{\"code\":\"%s\",\"expiresIn\":900,\"resultEvents\":%s}",
             code, result_events ? "true" : "false");
    return post_json("", body);
}

static void *__cdecl bridge_open(const char *path, const char *mode) {
    void *file = original_open(path, mode);
    if (file && path && !_stricmp(path, "C:\\xgr_signin.txt")) {
        InterlockedExchangePointer(&sign_in_file, file);
    }
    return file;
}

static int __cdecl bridge_put(const char *text, void *file) {
    int result = original_put(text, file);
    if (file == sign_in_file && text) {
        if (!strncmp(text, "Signed in as ", 13)) {
            (void)post_json("/result", "{\"phase\":\"success\"}");
        } else {
            char error[9];
            if (sscanf(text, "Sign-in did not complete (hr=%8[0123456789abcdefABCDEF])", error) == 1 &&
                strlen(error) == 8) {
                char body[80];
                snprintf(body, sizeof body, "{\"phase\":\"failed\",\"errorCode\":\"%s\"}", error);
                (void)post_json("/result", body);
            }
        }
    }
    return result;
}

static int __cdecl bridge_close(void *file) {
    InterlockedCompareExchangePointer(&sign_in_file, NULL, file);
    return original_close(file);
}

static int WINAPI bridge_message_box(HWND owner, LPCWSTR text, LPCWSTR title, UINT flags) {
    char code[9];
    if (title && !lstrcmpW(title, L"Minecraft - Microsoft account sign-in") &&
        levi_device_code(text, code) && forward_code(code)) {
        return IDOK;
    }
    return original_message_box(owner, text, title, flags);
}

static int install_bridge(HMODULE runtime) {
    const LeviIatHook hooks[] = {
        { "MessageBoxW", (PVOID)&bridge_message_box, (PVOID volatile *)&original_message_box },
        { "fopen",       (PVOID)&bridge_open,        (PVOID volatile *)&original_open },
        { "fputs",       (PVOID)&bridge_put,         (PVOID volatile *)&original_put },
        { "fclose",      (PVOID)&bridge_close,       (PVOID volatile *)&original_close },
    };
    (void)levi_patch_iat(runtime, hooks, sizeof hooks / sizeof hooks[0], 1, NULL);
    result_events = original_open && original_put && original_close;
    if (original_message_box) OutputDebugStringA("LeviWineBridge: game account bridge ready\n");
    return original_message_box != NULL;
}

static DWORD WINAPI attach_runtime(void *unused) {
    (void)unused;
    install_heap_guard();
    for (int i = 0; i < 600; ++i) {
        HMODULE runtime = GetModuleHandleW(L"xgameruntime.dll");
        if (runtime && install_bridge(runtime)) return 0;
        Sleep(100);
    }
    return 0;
}

int start_auth_bridge(void) {
    DWORD a = GetEnvironmentVariableA("LEVI_GAME_AUTH_URL", endpoint, sizeof endpoint);
    DWORD b = GetEnvironmentVariableA("LEVI_GAME_AUTH_TOKEN", token, sizeof token);
    /* Inert on ordinary Windows launches, or when no launcher bridge exists. */
    if (!a || a >= sizeof endpoint || !b || b >= sizeof token) return 0;
    HANDLE thread = CreateThread(NULL, 0, attach_runtime, NULL, 0, NULL);
    if (!thread) return 0;
    CloseHandle(thread);
    return 1;
}

#endif /* defined(_WIN32) && !defined(LEVI_UNIT_TEST) */
