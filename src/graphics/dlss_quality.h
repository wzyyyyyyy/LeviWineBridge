/* SPDX-License-Identifier: GPL-3.0-only
 *
 * GPTK (D3DMetal 3/4) DLSS quality preset override for Minecraft Bedrock under Wine.
 */
#ifndef LEVI_WINE_BRIDGE_GRAPHICS_DLSS_QUALITY_H
#define LEVI_WINE_BRIDGE_GRAPHICS_DLSS_QUALITY_H

#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

/* NVIDIA NGX SDK NVSDK_NGX_PerfQuality_Value enum values. */
#define LEVI_NGX_PERF_QUALITY_PERFORMANCE       0
#define LEVI_NGX_PERF_QUALITY_BALANCED          1
#define LEVI_NGX_PERF_QUALITY_QUALITY           2
#define LEVI_NGX_PERF_QUALITY_ULTRA_PERFORMANCE 3
#define LEVI_NGX_PERF_QUALITY_ULTRA_QUALITY     4
#define LEVI_NGX_PERF_QUALITY_DLAA              5

#define LEVI_NGX_FEATURE_SUPER_SAMPLING 1u
#define LEVI_NGX_RESULT_SUCCESS         1u

typedef struct LeviNgxParameter LeviNgxParameter;

/* Matches MSVC / Apple D3DMetal NVSDK_NGX_Parameter virtual table layout. */
typedef struct LeviNgxParameterVtbl {
    void (*SetVoidPointer)(LeviNgxParameter *self, const char *name, void *value);
    void (*SetD3D12Resource)(LeviNgxParameter *self, const char *name, void *value);
    void (*SetD3D11Resource)(LeviNgxParameter *self, const char *name, void *value);
    void (*SetInt)(LeviNgxParameter *self, const char *name, int value);
    void (*SetUInt)(LeviNgxParameter *self, const char *name, unsigned int value);
    void (*SetDouble)(LeviNgxParameter *self, const char *name, double value);
    void (*SetFloat)(LeviNgxParameter *self, const char *name, float value);
    void (*SetULL)(LeviNgxParameter *self, const char *name, unsigned long long value);
    uint32_t (*GetVoidPointer)(const LeviNgxParameter *self, const char *name, void **out);
    uint32_t (*GetD3D12Resource)(const LeviNgxParameter *self, const char *name, void **out);
    uint32_t (*GetD3D11Resource)(const LeviNgxParameter *self, const char *name, void **out);
    uint32_t (*GetInt)(const LeviNgxParameter *self, const char *name, int *out);
    uint32_t (*GetUInt)(const LeviNgxParameter *self, const char *name, unsigned int *out);
    uint32_t (*GetDouble)(const LeviNgxParameter *self, const char *name, double *out);
    uint32_t (*GetFloat)(const LeviNgxParameter *self, const char *name, float *out);
    uint32_t (*GetULL)(const LeviNgxParameter *self, const char *name, unsigned long long *out);
    void (*Reset)(LeviNgxParameter *self);
} LeviNgxParameterVtbl;

struct LeviNgxParameter {
    const LeviNgxParameterVtbl *lpVtbl;
};

typedef uint32_t (*LeviNgxOptimalSettingsCb)(LeviNgxParameter *params);

/* Pure helpers (unit-testable on host) */
int levi_parse_gptk_dlss_quality(const char *value);
const char *levi_dlss_quality_name(int quality);
int levi_dlss_is_target_dll(const wchar_t *name);
int levi_find_rip_mov_rax_slot(const uint8_t *code, size_t max_len,
                               int32_t *out_disp, size_t *out_next_offset);
int levi_ngx_succeeded(uint32_t result);
int levi_ngx_wrap_optimal_callback(LeviNgxParameter *params,
                                   LeviNgxOptimalSettingsCb wrapper_cb,
                                   LeviNgxOptimalSettingsCb *saved_orig_cb);
void levi_ngx_apply_perf_quality(LeviNgxParameter *params, int target_quality);

#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

int start_dlss_quality(HMODULE self_module);
#endif

#endif /* LEVI_WINE_BRIDGE_GRAPHICS_DLSS_QUALITY_H */
