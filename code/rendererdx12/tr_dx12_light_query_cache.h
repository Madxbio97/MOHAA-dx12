#pragma once

#include <stdint.h>

static const int DX12_LIGHT_QUERY_CACHE_SIZE = 256;
static const int DX12_LIGHT_QUERY_CACHE_RESULTS = 8;

struct dx12_light_query_cache_entry_t {
    uint32_t generation = 0;
    int cell[3] = {};
    int sourceLimit = 0;
    int count = 0;
    float queryPosition[3] = {};
    float positions[DX12_LIGHT_QUERY_CACHE_RESULTS][3] = {};
    float intensities[DX12_LIGHT_QUERY_CACHE_RESULTS][3] = {};
};

struct dx12_light_query_cache_t {
    uint32_t generation = 1;
    dx12_light_query_cache_entry_t entries[DX12_LIGHT_QUERY_CACHE_SIZE] = {};
};

void DX12_ResetLightQueryCache(dx12_light_query_cache_t *cache);
bool DX12_FindCachedLightQuery(
    const dx12_light_query_cache_t *cache,
    const float position[3],
    int maxLights,
    float (*lightPositions)[3],
    float (*lightIntensities)[3],
    int *count);
void DX12_StoreLightQuery(
    dx12_light_query_cache_t *cache,
    const float position[3],
    int sourceLimit,
    const float (*lightPositions)[3],
    const float (*lightIntensities)[3],
    int count);
