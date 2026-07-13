#include "tr_dx12_light_query_cache.h"

#include <math.h>
#include <string.h>

static const float DX12_LIGHT_QUERY_CELL_SIZE = 32.0f;
static const float DX12_LIGHT_QUERY_REUSE_DISTANCE = 24.0f;

static int DX12_LightQueryCell(float value)
{
    return (int)floorf(value / DX12_LIGHT_QUERY_CELL_SIZE);
}

static uint32_t DX12_LightQueryHash(const int cell[3])
{
    uint32_t hash = (uint32_t)cell[0] * 0x8da6b343u;
    hash ^= (uint32_t)cell[1] * 0xd8163841u;
    hash ^= (uint32_t)cell[2] * 0xcb1ab31fu;
    hash ^= hash >> 16;
    return hash;
}

static dx12_light_query_cache_entry_t *DX12_LightQueryEntry(dx12_light_query_cache_t *cache, const int cell[3])
{
    if (!cache) {
        return NULL;
    }
    return &cache->entries[DX12_LightQueryHash(cell) % DX12_LIGHT_QUERY_CACHE_SIZE];
}

static const dx12_light_query_cache_entry_t *DX12_LightQueryEntry(const dx12_light_query_cache_t *cache, const int cell[3])
{
    if (!cache) {
        return NULL;
    }
    return &cache->entries[DX12_LightQueryHash(cell) % DX12_LIGHT_QUERY_CACHE_SIZE];
}

void DX12_ResetLightQueryCache(dx12_light_query_cache_t *cache)
{
    if (!cache) {
        return;
    }

    cache->generation++;
    if (cache->generation == 0) {
        memset(cache->entries, 0, sizeof(cache->entries));
        cache->generation = 1;
    }
}

bool DX12_FindCachedLightQuery(
    const dx12_light_query_cache_t *cache,
    const float position[3],
    int maxLights,
    float (*lightPositions)[3],
    float (*lightIntensities)[3],
    int *count)
{
    if (count) {
        *count = 0;
    }
    if (!cache || !position || !lightPositions || !lightIntensities || !count || maxLights <= 0) {
        return false;
    }

    const int cell[3] = {
        DX12_LightQueryCell(position[0]),
        DX12_LightQueryCell(position[1]),
        DX12_LightQueryCell(position[2])
    };
    const dx12_light_query_cache_entry_t *entry = DX12_LightQueryEntry(cache, cell);
    if (!entry || entry->generation != cache->generation || entry->sourceLimit < maxLights ||
        entry->cell[0] != cell[0] || entry->cell[1] != cell[1] || entry->cell[2] != cell[2]) {
        return false;
    }

    const float dx = position[0] - entry->queryPosition[0];
    const float dy = position[1] - entry->queryPosition[1];
    const float dz = position[2] - entry->queryPosition[2];
    if (dx * dx + dy * dy + dz * dz > DX12_LIGHT_QUERY_REUSE_DISTANCE * DX12_LIGHT_QUERY_REUSE_DISTANCE) {
        return false;
    }

    const int copyCount = entry->count < maxLights ? entry->count : maxLights;
    for (int i = 0; i < copyCount; i++) {
        memcpy(lightPositions[i], entry->positions[i], sizeof(entry->positions[i]));
        memcpy(lightIntensities[i], entry->intensities[i], sizeof(entry->intensities[i]));
    }
    *count = copyCount;
    return true;
}

void DX12_StoreLightQuery(
    dx12_light_query_cache_t *cache,
    const float position[3],
    int sourceLimit,
    const float (*lightPositions)[3],
    const float (*lightIntensities)[3],
    int count)
{
    if (!cache || !position || !lightPositions || !lightIntensities || sourceLimit <= 0 || count < 0) {
        return;
    }

    const int cell[3] = {
        DX12_LightQueryCell(position[0]),
        DX12_LightQueryCell(position[1]),
        DX12_LightQueryCell(position[2])
    };
    dx12_light_query_cache_entry_t *entry = DX12_LightQueryEntry(cache, cell);
    if (!entry) {
        return;
    }

    *entry = dx12_light_query_cache_entry_t();
    entry->generation = cache->generation;
    entry->cell[0] = cell[0];
    entry->cell[1] = cell[1];
    entry->cell[2] = cell[2];
    entry->sourceLimit = sourceLimit > DX12_LIGHT_QUERY_CACHE_RESULTS ? DX12_LIGHT_QUERY_CACHE_RESULTS : sourceLimit;
    entry->count = count > entry->sourceLimit ? entry->sourceLimit : count;
    memcpy(entry->queryPosition, position, sizeof(entry->queryPosition));
    for (int i = 0; i < entry->count; i++) {
        memcpy(entry->positions[i], lightPositions[i], sizeof(entry->positions[i]));
        memcpy(entry->intensities[i], lightIntensities[i], sizeof(entry->intensities[i]));
    }
}
