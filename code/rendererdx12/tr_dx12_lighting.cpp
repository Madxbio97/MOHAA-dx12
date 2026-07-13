#include "tr_dx12_private.h"

#include <math.h>
#include <string.h>

static const int DX12_MAX_DX_LIGHTS = MAX_DLIGHTS;
static const int DX12_MAX_STATIC_TEXTURE_LIGHTS = 1024;
static const int DX12_GPU_POINT_LIGHTS = 24;
static const int DX12_GPU_LIGHT_FADE_CACHE = 48;
static const int DX12_SUN_SHADOW_CASCADES = 3;
static const float DX12_DYNAMIC_SHADOW_TEXEL = 1.0f / 1024.0f;
static const int DX12_STATIC_SHADOW_SOURCE_BASE = -2;

struct dx12_dynamic_light_t {
    vec3_t origin = {};
    vec3_t normal = {};
    vec3_t color = {};
    float radius = 0.0f;
    float projection = 0.0f;
    float bloom = 0.0f;
    int type = 0;
    qboolean additive = qfalse;
};

struct dx12_static_texture_light_t {
    vec3_t origin = {};
    vec3_t normal = {};
    vec3_t color = {};
    float radius = 0.0f;
    float intensity = 0.0f;
    float projection = 0.0f;
    float bloom = 0.0f;
};

struct dx12_gpu_light_candidate_t {
    vec3_t origin = {};
    vec3_t normal = {};
    vec3_t color = {};
    float radius = 0.0f;
    float projection = 0.0f;
    float bloom = 0.0f;
    int sourceIndex = -1;
    qboolean additive = qfalse;
    float score = 0.0f;
};

struct dx12_gpu_light_fade_t {
    int sourceIndex = -1;
    dx12_gpu_light_candidate_t candidate = {};
    float fade = 0.0f;
    int lastSeenTime = 0;
    qboolean seen = qfalse;
};

struct dx12_sky_lighting_profile_t {
    qboolean active = qfalse;
    vec3_t ambient = {};
    vec3_t sunColor = {};
    vec3_t sunDirection = {};
    vec3_t fogColor = {};
    float specular = 0.0f;
    float dlightWarmth = 0.0f;
    float fogStrength = 0.0f;
    float fogStartFrac = 0.18f;
};

struct dx12_gpu_lighting_constants_t {
    float ambientPointCount[4];
    float sunDirectionSpecular[4];
    float sunColorShadow[4];
    float viewOriginFlags[4];
    float fogColorDensity[4];
    float fogDistances[4];
    float shadowInfo[DX12_SUN_SHADOW_CASCADES][4];
    float shadowOriginSize[DX12_SUN_SHADOW_CASCADES][4];
    float shadowForwardDepth[DX12_SUN_SHADOW_CASCADES][4];
    float shadowRightScale[DX12_SUN_SHADOW_CASCADES][4];
    float shadowUpScale[DX12_SUN_SHADOW_CASCADES][4];
    float shadowCascadeDepths[4];
    float viewForwardCascade[4];
    float dynamicShadowInfo[4];
    float dynamicShadowOriginRadius[4];
    float dynamicShadowForwardDepth[4];
    float dynamicShadowRightScale[4];
    float dynamicShadowUpScale[4];
    float pointPosRadius[DX12_GPU_POINT_LIGHTS][4];
    float pointColorType[DX12_GPU_POINT_LIGHTS][4];
    float pointDirProjection[DX12_GPU_POINT_LIGHTS][4];
};

struct dx12_shadow_projection_t {
    qboolean enabled = qfalse;
    int sourceIndex = -1;
    vec3_t origin = {};
    vec3_t forward = {};
    vec3_t right = {};
    vec3_t up = {};
    float halfSpan = 1.0f;
    float invDepth = 1.0f;
    float radius = 1.0f;
    float viewDepthFar = 0.0f;
    float texel = 1.0f / 1024.0f;
    float strength = 0.0f;
    float bias = 0.0025f;
};

static dx12_dynamic_light_t dx12_dynamicLights[DX12_MAX_DX_LIGHTS];
static int dx12_numDynamicLights = 0;
static dx12_static_texture_light_t dx12_staticTextureLights[DX12_MAX_STATIC_TEXTURE_LIGHTS];
static int dx12_numStaticTextureLights = 0;
static dx12_gpu_lighting_constants_t dx12_lightConstants;
static dx12_shadow_projection_t dx12_shadowCascades[DX12_SUN_SHADOW_CASCADES];
static dx12_shadow_projection_t dx12_dynamicShadowProjection;
static dx12_sky_lighting_profile_t dx12_skyLighting;
static dx12_gpu_light_fade_t dx12_gpuLightFades[DX12_GPU_LIGHT_FADE_CACHE];
static int dx12_numGpuLightFades = 0;
static int dx12_lastGpuLightFadeTime = -1;
static dx12_gpu_light_candidate_t dx12_cachedGpuLights[DX12_GPU_POINT_LIGHTS];
static int dx12_cachedGpuLightCount = 0;
static UINT64 dx12_cachedGpuLightFrame = 0;
static int dx12_cachedGpuLightTime = -1;
static qboolean dx12_cachedGpuLightsValid = qfalse;
static ComPtr<ID3D12Resource> dx12_lightUpload[DX12_FRAME_COUNT];
static byte *dx12_lightMapped[DX12_FRAME_COUNT] = {};
static UINT64 dx12_lightStride = 0;
static cvar_t *r_dx12DynamicLighting = NULL;
static cvar_t *r_dx12DynamicLightScale = NULL;
static cvar_t *r_dx12GpuPointLights = NULL;
static cvar_t *r_dx12TextureLights = NULL;
static cvar_t *r_dx12TextureLightRadius = NULL;
static cvar_t *r_dx12TextureLightStrength = NULL;
static cvar_t *r_dx12TextureLightMax = NULL;
static cvar_t *r_dx12SkyLighting = NULL;
static cvar_t *r_dx12SkyLightScale = NULL;
static cvar_t *r_dx12Atmosphere = NULL;
static cvar_t *r_dx12AtmosphereFogScale = NULL;
static cvar_t *r_dx12LightBloom = NULL;
static cvar_t *r_dx12LightBloomScale = NULL;
static cvar_t *r_dx12LightOcclusion = NULL;
static cvar_t *r_dx12LightTraceBudget = NULL;
static qhandle_t dx12_lightBloomMaterial = 0;
static dx12_light_query_cache_t dx12_lightQueryCache;
static int dx12_lightTraceTestsThisFrame = 0;

static void DX12_InvalidateGpuLightSelectionCache()
{
    dx12_cachedGpuLightsValid = qfalse;
    dx12_cachedGpuLightCount = 0;
    dx12_cachedGpuLightTime = -1;
}

static void DX12_InvalidateLightQueryCache()
{
    DX12_ResetLightQueryCache(&dx12_lightQueryCache);
}

static void DX12_UpdateGpuLightSelectionCache(const refdef_t *fd, const dx12_gpu_light_candidate_t *selected, int selectedCount)
{
    if (!selected || selectedCount < 0) {
        DX12_InvalidateGpuLightSelectionCache();
        return;
    }

    if (selectedCount > DX12_GPU_POINT_LIGHTS) {
        selectedCount = DX12_GPU_POINT_LIGHTS;
    }
    for (int i = 0; i < selectedCount; i++) {
        dx12_cachedGpuLights[i] = selected[i];
    }
    dx12_cachedGpuLightCount = selectedCount;
    dx12_cachedGpuLightFrame = dx12_stats.frameNumber;
    dx12_cachedGpuLightTime = fd ? fd->time : -1;
    dx12_cachedGpuLightsValid = qtrue;
}

static qboolean DX12_ReadGpuLightSelectionCache(const refdef_t *fd, dx12_gpu_light_candidate_t *selected, int *selectedCount)
{
    if (!selected || !selectedCount || !dx12_cachedGpuLightsValid) {
        return qfalse;
    }
    if (dx12_cachedGpuLightFrame != dx12_stats.frameNumber) {
        return qfalse;
    }
    if ((fd ? fd->time : -1) != dx12_cachedGpuLightTime) {
        return qfalse;
    }

    *selectedCount = dx12_cachedGpuLightCount;
    for (int i = 0; i < *selectedCount; i++) {
        selected[i] = dx12_cachedGpuLights[i];
    }
    return qtrue;
}

static UINT64 DX12_AlignConstantBufferSize(UINT64 size)
{
    return (size + 255u) & ~255u;
}

static float DX12_ClampFloat(float value, float low, float high)
{
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

static int DX12_ClampInt(int value, int low, int high)
{
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

static int DX12_ActiveGpuPointLightLimit()
{
    return DX12_ClampInt(r_dx12GpuPointLights ? r_dx12GpuPointLights->integer : 18, 1, DX12_GPU_POINT_LIGHTS);
}

static int DX12_StaticShadowSourceIndex(int staticIndex)
{
    return DX12_STATIC_SHADOW_SOURCE_BASE - staticIndex;
}

static char DX12_LowerAscii(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return (char)(c - 'A' + 'a');
    }
    return c;
}

static qboolean DX12_StringContainsNoCase(const char *text, const char *needle)
{
    if (!text || !needle || !needle[0]) {
        return qfalse;
    }

    const size_t needleLen = strlen(needle);
    if (needleLen == 0) {
        return qfalse;
    }

    for (const char *p = text; *p; p++) {
        size_t i = 0;
        while (i < needleLen && p[i] && DX12_LowerAscii(p[i]) == DX12_LowerAscii(needle[i])) {
            i++;
        }
        if (i == needleLen) {
            return qtrue;
        }
    }

    return qfalse;
}

static qboolean DX12_NameHasAnyToken(const char *a, const char *b, const char *const *tokens, int tokenCount)
{
    for (int i = 0; i < tokenCount; i++) {
        if (DX12_StringContainsNoCase(a, tokens[i]) || DX12_StringContainsNoCase(b, tokens[i])) {
            return qtrue;
        }
    }
    return qfalse;
}

static void DX12_BasenameNoExtensionLower(const char *name, char *base, size_t baseSize)
{
    if (!base || baseSize == 0) {
        return;
    }
    base[0] = '\0';
    if (!name || !name[0]) {
        return;
    }

    const char *start = name;
    for (const char *p = name; *p; p++) {
        if (*p == '/' || *p == '\\') {
            start = p + 1;
        }
    }

    const char *dot = strrchr(start, '.');
    size_t copyLen = dot && dot > start ? (size_t)(dot - start) : strlen(start);
    if (copyLen >= baseSize) {
        copyLen = baseSize - 1;
    }
    for (size_t i = 0; i < copyLen; i++) {
        base[i] = DX12_LowerAscii(start[i]);
    }
    base[copyLen] = '\0';
}

static qboolean DX12_LightcasterFileExists(const char *name)
{
    if (!name || !name[0] || !ri.FS_FileExists) {
        return qfalse;
    }

    char base[DX12_MAX_ASSET_PATH];
    DX12_BasenameNoExtensionLower(name, base, sizeof(base));
    if (!base[0]) {
        return qfalse;
    }

    struct dx12_lightcaster_cache_t {
        char base[DX12_MAX_ASSET_PATH] = "";
        qboolean exists = qfalse;
    };
    static dx12_lightcaster_cache_t cache[512];
    static int cacheCount = 0;

    for (int i = 0; i < cacheCount; i++) {
        if (_stricmp(cache[i].base, base) == 0) {
            return cache[i].exists;
        }
    }

    static const char *const extensions[] = { ".tga", ".TGA", ".dds", ".DDS", ".jpg", ".JPG", ".png", ".PNG", ".pcx", ".bmp" };
    char candidate[DX12_MAX_ASSET_PATH];
    qboolean exists = qfalse;
    for (size_t i = 0; i < sizeof(extensions) / sizeof(extensions[0]); i++) {
        Com_sprintf(candidate, sizeof(candidate), "textures/lightcasters/%s%s", base, extensions[i]);
        if (ri.FS_FileExists(candidate)) {
            exists = qtrue;
            break;
        }
    }

    if (cacheCount < (int)(sizeof(cache) / sizeof(cache[0]))) {
        DX12_CopyString(cache[cacheCount].base, sizeof(cache[cacheCount].base), base);
        cache[cacheCount].exists = exists;
        cacheCount++;
    }
    return exists;
}

static void DX12_NormalizeVec3(vec3_t v, const vec3_t fallback)
{
    const float lenSq = DotProduct(v, v);
    if (lenSq <= 0.000001f) {
        VectorCopy(fallback, v);
        return;
    }

    const float invLen = 1.0f / sqrtf(lenSq);
    VectorScale(v, invLen, v);
}

static void DX12_DefaultLightingProfile(vec3_t ambient, vec3_t sunColor, vec3_t sunDirection, float *specular)
{
    if (ambient) {
        VectorSet(ambient, 0.58f, 0.58f, 0.55f);
    }
    if (sunColor) {
        VectorSet(sunColor, 0.56f, 0.55f, 0.50f);
    }
    if (sunDirection) {
        VectorSet(sunDirection, 0.35f, -0.45f, -0.82f);
    }
    if (specular) {
        *specular = 0.12f;
    }
}

static void DX12_ResetSkyLightingProfile()
{
    dx12_skyLighting = dx12_sky_lighting_profile_t();
    DX12_DefaultLightingProfile(dx12_skyLighting.ambient, dx12_skyLighting.sunColor, dx12_skyLighting.sunDirection, &dx12_skyLighting.specular);
    VectorSet(dx12_skyLighting.fogColor, 0.50f, 0.52f, 0.54f);
    dx12_skyLighting.fogStrength = 0.32f;
    dx12_skyLighting.fogStartFrac = 0.20f;
}

void DX12_GetActiveSunDirection(vec3_t direction)
{
    if (!direction) {
        return;
    }

    const vec3_t fallback = { 0.35f, -0.45f, -0.82f };
    VectorCopy(fallback, direction);
    if ((!r_dx12SkyLighting || r_dx12SkyLighting->integer) && dx12_skyLighting.active) {
        VectorCopy(dx12_skyLighting.sunDirection, direction);
    }
    DX12_NormalizeVec3(direction, fallback);
}

static qboolean DX12_TextureLightNameIsBlocked(const char *name)
{
    if (!name || !name[0]) {
        return qtrue;
    }

    static const char *const blockedTokens[] = {
        "sky",
        "water",
        "fog",
        "smoke",
        "sprite",
        "particle",
        "decal",
        "bullet",
        "blood",
        "ui",
        "hud",
        "menu",
        "lightmap",
        "lightgrid",
        "highlight",
        "moonlight",
        "sunlight"
    };
    return DX12_NameHasAnyToken(name, NULL, blockedTokens, (int)(sizeof(blockedTokens) / sizeof(blockedTokens[0])));
}

static qboolean DX12_TextureLightNameHasStrongToken(const char *name)
{
    static const char *const strongTokens[] = {
        "lamp",
        "lamppost",
        "lamp_post",
        "lamp-post",
        "postlamp",
        "lantern",
        "streetlight",
        "street_light",
        "street-light",
        "lightpost",
        "light_post",
        "light-post",
        "lightbulb",
        "light_bulb",
        "light-bulb",
        "bulblight",
        "bulb_light",
        "bulb-light",
        "bulb",
        "ceilinglight",
        "ceiling_light",
        "ceilinglamp",
        "ceiling_lamp",
        "walllight",
        "wall_light",
        "walllamp",
        "wall_lamp",
        "spotlight",
        "spot_light",
        "floodlight",
        "flood_light",
        "sconce",
        "chandelier",
        "fixture",
        "fluor",
        "fluorescent",
        "tube_light",
        "tube-light",
        "lighttube",
        "light_tube",
        "globe",
        "torch",
        "candle",
        "candl",
        "cangle",
        "flame",
        "fire"
    };
    return DX12_NameHasAnyToken(name, NULL, strongTokens, (int)(sizeof(strongTokens) / sizeof(strongTokens[0])));
}

qboolean DX12_TextureLightInfoForName(const char *name, float *radius, vec3_t color, float *intensity)
{
    if (!name || !name[0] || !radius || !color || !intensity) {
        return qfalse;
    }

    const qboolean listedLightcaster =
        DX12_StringContainsNoCase(name, "textures/lightcasters/") ||
        DX12_LightcasterFileExists(name);
    if (!listedLightcaster && DX12_TextureLightNameIsBlocked(name)) {
        return qfalse;
    }

    const qboolean strong = DX12_TextureLightNameHasStrongToken(name);
    const qboolean explosion =
        DX12_StringContainsNoCase(name, "expl") ||
        DX12_StringContainsNoCase(name, "airexp") ||
        DX12_StringContainsNoCase(name, "bang") ||
        DX12_StringContainsNoCase(name, "tankhit") ||
        DX12_StringContainsNoCase(name, "hit0") ||
        DX12_StringContainsNoCase(name, "flamer");
    const qboolean flame =
        DX12_StringContainsNoCase(name, "candle") ||
        DX12_StringContainsNoCase(name, "candl") ||
        DX12_StringContainsNoCase(name, "cangle") ||
        DX12_StringContainsNoCase(name, "flame") ||
        DX12_StringContainsNoCase(name, "aflame") ||
        DX12_StringContainsNoCase(name, "torch") ||
        DX12_StringContainsNoCase(name, "fire") ||
        DX12_StringContainsNoCase(name, "lantern");
    const qboolean mushroom =
        DX12_StringContainsNoCase(name, "mush") ||
        DX12_StringContainsNoCase(name, "mushroom");
    const qboolean generic =
        DX12_StringContainsNoCase(name, "light") ||
        DX12_StringContainsNoCase(name, "/lite") ||
        DX12_StringContainsNoCase(name, "_lite") ||
        DX12_StringContainsNoCase(name, "lite_") ||
        DX12_StringContainsNoCase(name, "emissive") ||
        DX12_StringContainsNoCase(name, "emit") ||
        DX12_StringContainsNoCase(name, "glow") ||
        DX12_StringContainsNoCase(name, "halo") ||
        DX12_StringContainsNoCase(name, "flare") ||
        DX12_StringContainsNoCase(name, "beam") ||
        DX12_StringContainsNoCase(name, "spark") ||
        DX12_StringContainsNoCase(name, "neon") ||
        DX12_StringContainsNoCase(name, "glare") ||
        DX12_StringContainsNoCase(name, "glint") ||
        DX12_StringContainsNoCase(name, "shine") ||
        DX12_StringContainsNoCase(name, "bright") ||
        DX12_StringContainsNoCase(name, "hotspot") ||
        DX12_StringContainsNoCase(name, "corona") ||
        DX12_StringContainsNoCase(name, "_lit") ||
        DX12_StringContainsNoCase(name, "lit_");

    if ((DX12_StringContainsNoCase(name, "window") || DX12_StringContainsNoCase(name, "glass")) &&
        !listedLightcaster &&
        !strong &&
        !DX12_StringContainsNoCase(name, "window_light") &&
        !DX12_StringContainsNoCase(name, "windowlight") &&
        !DX12_StringContainsNoCase(name, "litwindow") &&
        !DX12_StringContainsNoCase(name, "window_lit")) {
        return qfalse;
    }

    if (explosion) {
        *radius = 760.0f;
        *intensity = listedLightcaster ? 0.70f : 0.82f;
        VectorSet(color, 1.00f, 0.48f, 0.18f);
    } else if (mushroom) {
        *radius = 300.0f;
        *intensity = 0.34f;
        VectorSet(color, 0.42f, 0.70f, 0.96f);
    } else if (flame) {
        if (DX12_StringContainsNoCase(name, "torch") || DX12_StringContainsNoCase(name, "fire")) {
            *radius = 560.0f;
            *intensity = listedLightcaster ? 0.72f : 0.82f;
            VectorSet(color, 1.00f, 0.54f, 0.22f);
        } else {
            *radius = 320.0f;
            *intensity = 0.56f;
            VectorSet(color, 1.00f, 0.60f, 0.30f);
        }
    } else if (DX12_StringContainsNoCase(name, "neon")) {
        *radius = 680.0f;
        *intensity = 0.66f;
        VectorSet(color, 0.50f, 0.72f, 0.96f);
    } else if (DX12_StringContainsNoCase(name, "streetlight") ||
               DX12_StringContainsNoCase(name, "street_light") ||
               DX12_StringContainsNoCase(name, "lightpost") ||
               DX12_StringContainsNoCase(name, "light_post") ||
               DX12_StringContainsNoCase(name, "floodlight") ||
               DX12_StringContainsNoCase(name, "spotlight")) {
        *radius = 920.0f;
        *intensity = 0.82f;
        VectorSet(color, 0.98f, 0.78f, 0.52f);
    } else if (DX12_StringContainsNoCase(name, "fluor") || DX12_StringContainsNoCase(name, "tube_light") || DX12_StringContainsNoCase(name, "light_tube")) {
        *radius = 760.0f;
        *intensity = 0.68f;
        VectorSet(color, 0.74f, 0.88f, 1.00f);
    } else if (strong || generic || listedLightcaster) {
        *radius = listedLightcaster ? 760.0f : (strong ? 680.0f : 440.0f);
        *intensity = listedLightcaster ? 0.72f : (strong ? 0.68f : 0.44f);
        VectorSet(color, 0.96f, 0.76f, 0.54f);
    } else {
        return qfalse;
    }

    if (DX12_StringContainsNoCase(name, "blue")) {
        VectorSet(color, 0.50f, 0.66f, 0.96f);
    } else if (DX12_StringContainsNoCase(name, "green")) {
        VectorSet(color, 0.54f, 0.90f, 0.58f);
    } else if (DX12_StringContainsNoCase(name, "red")) {
        VectorSet(color, 0.96f, 0.42f, 0.32f);
    } else if (DX12_StringContainsNoCase(name, "white")) {
        VectorSet(color, 0.94f, 0.88f, 0.78f);
    }

    return qtrue;
}

void DX12_TextureLightStyleForName(const char *name, float *projection, float *bloom)
{
    if (projection) {
        *projection = 0.22f;
    }
    if (bloom) {
        *bloom = 0.14f;
    }
    if (!name || !name[0]) {
        return;
    }

    const qboolean listedLightcaster =
        DX12_StringContainsNoCase(name, "textures/lightcasters/") ||
        DX12_LightcasterFileExists(name);
    const qboolean explosion =
        DX12_StringContainsNoCase(name, "expl") ||
        DX12_StringContainsNoCase(name, "airexp") ||
        DX12_StringContainsNoCase(name, "bang") ||
        DX12_StringContainsNoCase(name, "tankhit") ||
        DX12_StringContainsNoCase(name, "hit0") ||
        DX12_StringContainsNoCase(name, "flamer");
    const qboolean flame =
        DX12_StringContainsNoCase(name, "flame") ||
        DX12_StringContainsNoCase(name, "fire") ||
        DX12_StringContainsNoCase(name, "torch") ||
        DX12_StringContainsNoCase(name, "candle") ||
        DX12_StringContainsNoCase(name, "lantern");
    const qboolean fixture =
        DX12_TextureLightNameHasStrongToken(name) ||
        DX12_StringContainsNoCase(name, "cagelight") ||
        DX12_StringContainsNoCase(name, "wallsconce") ||
        DX12_StringContainsNoCase(name, "worklamp") ||
        DX12_StringContainsNoCase(name, "bulbcover");

    if (explosion) {
        if (projection) {
            *projection = 0.06f;
        }
        if (bloom) {
            *bloom = listedLightcaster ? 0.34f : 0.30f;
        }
    } else if (flame) {
        if (projection) {
            *projection = 0.24f;
        }
        if (bloom) {
            *bloom = 0.26f;
        }
    } else if (fixture || listedLightcaster) {
        if (projection) {
            *projection = 0.34f;
        }
        if (bloom) {
            *bloom = 0.16f;
        }
    }
}

void DX12_SetLightingSkyShader(const char *shaderName, const char *envBase)
{
    DX12_ResetSkyLightingProfile();
    if ((!shaderName || !shaderName[0]) && (!envBase || !envBase[0])) {
        return;
    }

    dx12_skyLighting.active = qtrue;
    static const char *const nightTokens[] = { "night", "moon", "dark", "dusk", "blackout" };
    static const char *const stormTokens[] = { "rain", "storm", "overcast", "cloud", "fog", "mist", "grey", "gray" };
    static const char *const snowTokens[] = { "snow", "winter", "ice", "frost", "ardennes" };
    static const char *const hotTokens[] = { "desert", "afrika", "africa", "tunisia", "sicily", "summer", "hot", "sun", "midday", "noon" };
    static const char *const morningTokens[] = { "dawn", "morning", "sunrise", "early" };

    if (DX12_NameHasAnyToken(shaderName, envBase, nightTokens, (int)(sizeof(nightTokens) / sizeof(nightTokens[0])))) {
        VectorSet(dx12_skyLighting.ambient, 0.27f, 0.30f, 0.38f);
        VectorSet(dx12_skyLighting.sunColor, 0.27f, 0.34f, 0.48f);
        VectorSet(dx12_skyLighting.sunDirection, 0.18f, -0.36f, -0.92f);
        VectorSet(dx12_skyLighting.fogColor, 0.10f, 0.12f, 0.18f);
        dx12_skyLighting.specular = 0.08f;
        dx12_skyLighting.dlightWarmth = 0.12f;
        dx12_skyLighting.fogStrength = 0.42f;
        dx12_skyLighting.fogStartFrac = 0.14f;
    } else if (DX12_NameHasAnyToken(shaderName, envBase, stormTokens, (int)(sizeof(stormTokens) / sizeof(stormTokens[0])))) {
        VectorSet(dx12_skyLighting.ambient, 0.42f, 0.45f, 0.49f);
        VectorSet(dx12_skyLighting.sunColor, 0.38f, 0.42f, 0.46f);
        VectorSet(dx12_skyLighting.sunDirection, 0.22f, -0.35f, -0.91f);
        VectorSet(dx12_skyLighting.fogColor, 0.46f, 0.50f, 0.56f);
        dx12_skyLighting.specular = 0.07f;
        dx12_skyLighting.dlightWarmth = 0.06f;
        dx12_skyLighting.fogStrength = 0.74f;
        dx12_skyLighting.fogStartFrac = 0.10f;
    } else if (DX12_NameHasAnyToken(shaderName, envBase, snowTokens, (int)(sizeof(snowTokens) / sizeof(snowTokens[0])))) {
        VectorSet(dx12_skyLighting.ambient, 0.60f, 0.64f, 0.70f);
        VectorSet(dx12_skyLighting.sunColor, 0.58f, 0.62f, 0.68f);
        VectorSet(dx12_skyLighting.sunDirection, 0.30f, -0.42f, -0.86f);
        VectorSet(dx12_skyLighting.fogColor, 0.74f, 0.80f, 0.90f);
        dx12_skyLighting.specular = 0.13f;
        dx12_skyLighting.dlightWarmth = 0.02f;
        dx12_skyLighting.fogStrength = 0.52f;
        dx12_skyLighting.fogStartFrac = 0.16f;
    } else if (DX12_NameHasAnyToken(shaderName, envBase, hotTokens, (int)(sizeof(hotTokens) / sizeof(hotTokens[0])))) {
        VectorSet(dx12_skyLighting.ambient, 0.56f, 0.52f, 0.46f);
        VectorSet(dx12_skyLighting.sunColor, 0.70f, 0.60f, 0.46f);
        VectorSet(dx12_skyLighting.sunDirection, 0.42f, -0.34f, -0.84f);
        VectorSet(dx12_skyLighting.fogColor, 0.62f, 0.55f, 0.44f);
        dx12_skyLighting.specular = 0.14f;
        dx12_skyLighting.dlightWarmth = 0.09f;
        dx12_skyLighting.fogStrength = 0.28f;
        dx12_skyLighting.fogStartFrac = 0.22f;
    } else if (DX12_NameHasAnyToken(shaderName, envBase, morningTokens, (int)(sizeof(morningTokens) / sizeof(morningTokens[0])))) {
        VectorSet(dx12_skyLighting.ambient, 0.52f, 0.50f, 0.46f);
        VectorSet(dx12_skyLighting.sunColor, 0.72f, 0.55f, 0.38f);
        VectorSet(dx12_skyLighting.sunDirection, 0.50f, -0.30f, -0.72f);
        VectorSet(dx12_skyLighting.fogColor, 0.64f, 0.56f, 0.46f);
        dx12_skyLighting.specular = 0.11f;
        dx12_skyLighting.dlightWarmth = 0.10f;
        dx12_skyLighting.fogStrength = 0.40f;
        dx12_skyLighting.fogStartFrac = 0.15f;
    } else {
        VectorSet(dx12_skyLighting.ambient, 0.54f, 0.55f, 0.55f);
        VectorSet(dx12_skyLighting.sunColor, 0.58f, 0.56f, 0.51f);
        VectorSet(dx12_skyLighting.sunDirection, 0.35f, -0.45f, -0.82f);
        VectorSet(dx12_skyLighting.fogColor, 0.50f, 0.52f, 0.54f);
        dx12_skyLighting.specular = 0.12f;
        dx12_skyLighting.dlightWarmth = 0.04f;
        dx12_skyLighting.fogStrength = 0.34f;
        dx12_skyLighting.fogStartFrac = 0.20f;
    }
}

static qboolean DX12_FogColorValid(const vec3_t color)
{
    return (color &&
            color[0] >= 0.0f && color[1] >= 0.0f && color[2] >= 0.0f &&
            color[0] <= 2.0f && color[1] <= 2.0f && color[2] <= 2.0f) ? qtrue : qfalse;
}

static void DX12_SetAtmosphereConstants(const refdef_t *fd)
{
    dx12_lightConstants.fogColorDensity[0] = 0.0f;
    dx12_lightConstants.fogColorDensity[1] = 0.0f;
    dx12_lightConstants.fogColorDensity[2] = 0.0f;
    dx12_lightConstants.fogColorDensity[3] = 0.0f;
    dx12_lightConstants.fogDistances[0] = 0.0f;
    dx12_lightConstants.fogDistances[1] = 1.0f;
    dx12_lightConstants.fogDistances[2] = 0.0f;
    dx12_lightConstants.fogDistances[3] = 0.0f;

    if (!fd || (fd->rdflags & RDF_NOWORLDMODEL) || (r_dx12Atmosphere && !r_dx12Atmosphere->integer)) {
        return;
    }

    const float sceneFar = DX12_FarDepthForView(fd);
    const qboolean hasExplicitFarplane = fd->farplane_distance > DX12_DEPTH_NEAR + 64.0f ? qtrue : qfalse;
    float fogEnd = hasExplicitFarplane ? fd->farplane_distance * 0.96f : sceneFar * 0.82f;
    fogEnd = DX12_ClampFloat(fogEnd, 1800.0f, hasExplicitFarplane ? 32768.0f : 14000.0f);

    vec3_t fogColor;
    VectorCopy(dx12_skyLighting.fogColor, fogColor);
    qboolean usedLevelColor = qfalse;
    if (DX12_FogColorValid(fd->farplaneColorOverride)) {
        VectorCopy(fd->farplaneColorOverride, fogColor);
        usedLevelColor = qtrue;
    } else if (DX12_FogColorValid(fd->farplane_color)) {
        VectorCopy(fd->farplane_color, fogColor);
        usedLevelColor = qtrue;
    }
    if (usedLevelColor && dx12_skyLighting.active) {
        for (int i = 0; i < 3; i++) {
            fogColor[i] = fogColor[i] * 0.72f + dx12_skyLighting.fogColor[i] * 0.28f;
        }
    }

    const float profileStartFrac = DX12_ClampFloat(dx12_skyLighting.fogStartFrac, 0.04f, 0.42f);
    float fogStart = fogEnd * profileStartFrac;
    if (fd->farplane_bias > 1.0f) {
        fogStart = Q_min(fd->farplane_bias, fogEnd * 0.42f);
    }
    fogStart = DX12_ClampFloat(fogStart, 64.0f, fogEnd * 0.68f);
    if (fogStart >= fogEnd - 256.0f) {
        fogStart = fogEnd * 0.45f;
    }

    const float fogScale = DX12_ClampFloat(r_dx12AtmosphereFogScale ? r_dx12AtmosphereFogScale->value : 1.0f, 0.0f, 2.0f);
    float strength = dx12_skyLighting.active ? dx12_skyLighting.fogStrength : 0.24f;
    if (hasExplicitFarplane) {
        strength = Q_max(strength, 0.54f);
    }
    strength = DX12_ClampFloat(strength * fogScale, 0.0f, 0.92f);
    if (strength <= 0.001f) {
        return;
    }

    const float invRange = 1.0f / Q_max(fogEnd - fogStart, 1.0f);
    dx12_lightConstants.fogColorDensity[0] = DX12_ClampFloat(fogColor[0], 0.0f, 1.4f);
    dx12_lightConstants.fogColorDensity[1] = DX12_ClampFloat(fogColor[1], 0.0f, 1.4f);
    dx12_lightConstants.fogColorDensity[2] = DX12_ClampFloat(fogColor[2], 0.0f, 1.4f);
    dx12_lightConstants.fogColorDensity[3] = strength;
    dx12_lightConstants.fogDistances[0] = fogStart;
    dx12_lightConstants.fogDistances[1] = fogEnd;
    dx12_lightConstants.fogDistances[2] = invRange;
    dx12_lightConstants.fogDistances[3] = DX12_ClampFloat(1.10f + strength * 1.85f, 0.45f, 2.8f);
}

static float DX12_LightScoreForView(const vec3_t origin, float radius, const vec3_t color, const refdef_t *fd)
{
    if (!origin || !color || !fd) {
        return 0.0f;
    }

    vec3_t delta;
    VectorSubtract(origin, fd->vieworg, delta);
    const float distSq = DotProduct(delta, delta);
    const float lightRadius = radius > 1.0f ? radius : 1.0f;
    const float colorPower = color[0] + color[1] + color[2];
    float score = (lightRadius * lightRadius * (0.25f + colorPower)) / (distSq + 4096.0f);
    const float forwardDist = DotProduct(delta, fd->viewaxis[0]);
    if (forwardDist < -lightRadius * 0.50f) {
        score *= 0.30f;
    }
    return score;
}

static void DX12_InsertGpuLightCandidate(dx12_gpu_light_candidate_t *selected, int maxSelected, int *selectedCount, const dx12_gpu_light_candidate_t *candidate)
{
    if (!selected || !selectedCount || !candidate || maxSelected <= 0 || candidate->score <= 0.0f) {
        return;
    }

    int count = *selectedCount;
    int insertAt = count;
    while (insertAt > 0 && selected[insertAt - 1].score < candidate->score) {
        if (insertAt < maxSelected) {
            selected[insertAt] = selected[insertAt - 1];
        }
        insertAt--;
    }
    if (insertAt < maxSelected) {
        selected[insertAt] = *candidate;
        if (count < maxSelected) {
            count++;
        }
    }

    *selectedCount = count;
}

static qboolean DX12_StaticTextureLightsEnabled()
{
    return (!r_dx12TextureLights || r_dx12TextureLights->integer) ? qtrue : qfalse;
}

static int DX12_FindGpuLightFade(int sourceIndex)
{
    for (int i = 0; i < dx12_numGpuLightFades; i++) {
        if (dx12_gpuLightFades[i].sourceIndex == sourceIndex) {
            return i;
        }
    }
    return -1;
}

static int DX12_AllocGpuLightFade(int sourceIndex)
{
    int index = DX12_FindGpuLightFade(sourceIndex);
    if (index >= 0) {
        return index;
    }

    if (dx12_numGpuLightFades < DX12_GPU_LIGHT_FADE_CACHE) {
        index = dx12_numGpuLightFades++;
    } else {
        index = 0;
        for (int i = 1; i < dx12_numGpuLightFades; i++) {
            if (dx12_gpuLightFades[i].fade < dx12_gpuLightFades[index].fade) {
                index = i;
            }
        }
    }

    dx12_gpuLightFades[index] = dx12_gpu_light_fade_t();
    dx12_gpuLightFades[index].sourceIndex = sourceIndex;
    return index;
}

static qboolean DX12_GpuLightStillVisible(const refdef_t *fd, const dx12_gpu_light_candidate_t *candidate)
{
    if (!fd || !candidate || candidate->sourceIndex == -1) {
        return qfalse;
    }
    if (!DX12_WorldPointVisibleFromView(fd, candidate->origin)) {
        return qfalse;
    }

    vec3_t delta;
    VectorSubtract(candidate->origin, fd->vieworg, delta);
    const float forwardDist = DotProduct(delta, fd->viewaxis[0]);
    return forwardDist > -candidate->radius * 0.65f ? qtrue : qfalse;
}

static void DX12_RemoveGpuLightFade(int index)
{
    if (index < 0 || index >= dx12_numGpuLightFades) {
        return;
    }
    dx12_numGpuLightFades--;
    if (index < dx12_numGpuLightFades) {
        dx12_gpuLightFades[index] = dx12_gpuLightFades[dx12_numGpuLightFades];
    }
}

static void DX12_StabilizeGpuLights(const refdef_t *fd, const dx12_gpu_light_candidate_t *raw, int rawCount, dx12_gpu_light_candidate_t *selected, int *selectedCount)
{
    if (!selected || !selectedCount) {
        return;
    }
    *selectedCount = 0;
    if (!fd || !raw) {
        dx12_lastGpuLightFadeTime = fd ? fd->time : -1;
        return;
    }

    const int time = fd->time;
    qboolean reset = qfalse;
    int dt = 16;
    if (dx12_lastGpuLightFadeTime >= 0) {
        if (time < dx12_lastGpuLightFadeTime || time - dx12_lastGpuLightFadeTime > 1000) {
            reset = qtrue;
        } else {
            dt = time - dx12_lastGpuLightFadeTime;
        }
    }
    if (reset) {
        dx12_numGpuLightFades = 0;
        dt = 16;
    }
    const qboolean coldStart = (dx12_lastGpuLightFadeTime < 0 || reset) ? qtrue : qfalse;
    dx12_lastGpuLightFadeTime = time;
    dt = DX12_ClampInt(dt, 0, 100);

    for (int i = 0; i < dx12_numGpuLightFades; i++) {
        dx12_gpuLightFades[i].seen = qfalse;
    }

    const float fadeIn = dt > 0 ? (float)dt / 230.0f : 0.0f;
    const float fadeOut = dt > 0 ? (float)dt / 420.0f : 0.0f;
    for (int i = 0; i < rawCount; i++) {
        const int index = DX12_AllocGpuLightFade(raw[i].sourceIndex);
        dx12_gpu_light_fade_t *fade = &dx12_gpuLightFades[index];
        if (fade->fade <= 0.001f) {
            fade->fade = coldStart ? 1.0f : 0.18f;
        }
        fade->candidate = raw[i];
        fade->lastSeenTime = time;
        fade->seen = qtrue;
        fade->fade = DX12_ClampFloat(fade->fade + fadeIn, 0.0f, 1.0f);
    }

    for (int i = 0; i < dx12_numGpuLightFades;) {
        dx12_gpu_light_fade_t *fade = &dx12_gpuLightFades[i];
        if (!fade->seen) {
            if (!DX12_GpuLightStillVisible(fd, &fade->candidate)) {
                DX12_RemoveGpuLightFade(i);
                continue;
            }
            fade->fade = DX12_ClampFloat(fade->fade - fadeOut, 0.0f, 1.0f);
        }
        if (fade->fade <= 0.015f) {
            DX12_RemoveGpuLightFade(i);
            continue;
        }

        dx12_gpu_light_candidate_t candidate = fade->candidate;
        const float softFade = fade->fade * fade->fade * (3.0f - 2.0f * fade->fade);
        VectorScale(candidate.color, softFade, candidate.color);
        candidate.bloom *= softFade;
        candidate.score *= 0.25f + softFade * 0.75f;
        DX12_InsertGpuLightCandidate(selected, DX12_ActiveGpuPointLightLimit(), selectedCount, &candidate);
        i++;
    }
}

static void DX12_SelectGpuLights(const refdef_t *fd, dx12_gpu_light_candidate_t *selected, int *selectedCount)
{
    dx12_gpu_light_candidate_t dynamicSelected[DX12_GPU_POINT_LIGHTS] = {};
    dx12_gpu_light_candidate_t staticSelected[DX12_GPU_POINT_LIGHTS] = {};
    int dynamicCount = 0;
    int staticCount = 0;

    if (!selected || !selectedCount || !fd) {
        return;
    }

    const qboolean dynamicEnabled = (!r_dx12DynamicLighting || r_dx12DynamicLighting->integer) ? qtrue : qfalse;
    const float dynamicScale = DX12_ClampFloat(r_dx12DynamicLightScale ? r_dx12DynamicLightScale->value : 1.55f, 0.0f, 4.0f);
    const float dlightWarmth = ((!r_dx12SkyLighting || r_dx12SkyLighting->integer) && dx12_skyLighting.active) ? DX12_ClampFloat(dx12_skyLighting.dlightWarmth, 0.0f, 0.35f) : 0.0f;
    if (dynamicEnabled) {
        for (int i = 0; i < dx12_numDynamicLights; i++) {
            const dx12_dynamic_light_t *light = &dx12_dynamicLights[i];
            if (!DX12_WorldPointVisibleFromView(fd, light->origin)) {
                continue;
            }
            const float radius = light->radius > 1.0f ? light->radius : 1.0f;
            const float additiveScale = (light->additive ? 1.55f : 1.22f) * dynamicScale;
            dx12_gpu_light_candidate_t candidate;
            VectorCopy(light->origin, candidate.origin);
            VectorCopy(light->normal, candidate.normal);
            VectorSet(candidate.color,
                DX12_ClampFloat(light->color[0] * additiveScale * (1.0f + dlightWarmth), 0.0f, 2.5f),
                DX12_ClampFloat(light->color[1] * additiveScale * (1.0f + dlightWarmth * 0.20f), 0.0f, 2.5f),
                DX12_ClampFloat(light->color[2] * additiveScale * (1.0f - dlightWarmth * 0.30f), 0.0f, 2.5f));
            candidate.radius = radius;
            candidate.projection = DotProduct(candidate.normal, candidate.normal) > 0.001f ? light->projection : 0.0f;
            candidate.bloom = light->bloom;
            candidate.sourceIndex = i;
            candidate.additive = light->additive;
            candidate.score = DX12_LightScoreForView(candidate.origin, candidate.radius, candidate.color, fd);
            if (dx12_dynamicShadowProjection.enabled && candidate.sourceIndex == dx12_dynamicShadowProjection.sourceIndex) {
                candidate.score *= 3.0f;
            }
            DX12_InsertGpuLightCandidate(dynamicSelected, DX12_ActiveGpuPointLightLimit(), &dynamicCount, &candidate);
        }
    }

    if (DX12_StaticTextureLightsEnabled()) {
        const float radiusScale = DX12_ClampFloat(r_dx12TextureLightRadius ? r_dx12TextureLightRadius->value : 1.0f, 0.10f, 2.50f);
        const float strengthScale = DX12_ClampFloat(r_dx12TextureLightStrength ? r_dx12TextureLightStrength->value : 1.0f, 0.0f, 3.0f);
        const int maxStatic = DX12_ClampInt(r_dx12TextureLightMax ? r_dx12TextureLightMax->integer : 14, 0, DX12_ActiveGpuPointLightLimit());
        for (int i = 0; i < dx12_numStaticTextureLights && maxStatic > 0; i++) {
            const dx12_static_texture_light_t *light = &dx12_staticTextureLights[i];
            if (!DX12_WorldPointVisibleFromView(fd, light->origin)) {
                continue;
            }
            const float radius = DX12_ClampFloat(light->radius * radiusScale, 64.0f, 1800.0f);
            dx12_gpu_light_candidate_t candidate;
            VectorCopy(light->origin, candidate.origin);
            VectorCopy(light->normal, candidate.normal);
            VectorSet(candidate.color,
                DX12_ClampFloat(light->color[0] * light->intensity * strengthScale, 0.0f, 2.5f),
                DX12_ClampFloat(light->color[1] * light->intensity * strengthScale, 0.0f, 2.5f),
                DX12_ClampFloat(light->color[2] * light->intensity * strengthScale, 0.0f, 2.5f));
            candidate.radius = radius;
            candidate.projection = DotProduct(candidate.normal, candidate.normal) > 0.001f ? light->projection : 0.0f;
            candidate.bloom = light->bloom;
            candidate.sourceIndex = DX12_StaticShadowSourceIndex(i);
            candidate.additive = qfalse;
            candidate.score = DX12_LightScoreForView(candidate.origin, candidate.radius, candidate.color, fd) * (candidate.projection > 0.25f ? 0.92f : 0.72f);
            if (dx12_dynamicShadowProjection.enabled && candidate.sourceIndex == dx12_dynamicShadowProjection.sourceIndex) {
                candidate.score *= 3.25f;
            }
            DX12_InsertGpuLightCandidate(staticSelected, maxStatic, &staticCount, &candidate);
        }
    }

    dx12_gpu_light_candidate_t rawSelected[DX12_GPU_POINT_LIGHTS] = {};
    int count = 0;
    const int activeLimit = DX12_ActiveGpuPointLightLimit();
    for (int i = 0; i < dynamicCount; i++) {
        DX12_InsertGpuLightCandidate(rawSelected, activeLimit, &count, &dynamicSelected[i]);
    }
    for (int i = 0; i < staticCount; i++) {
        DX12_InsertGpuLightCandidate(rawSelected, activeLimit, &count, &staticSelected[i]);
    }
    DX12_StabilizeGpuLights(fd, rawSelected, count, selected, selectedCount);
}

static void DX12_WriteLightingConstants(const refdef_t *fd)
{
    dx12_lightConstants = dx12_gpu_lighting_constants_t();

    const qboolean fullbright = (fd && (fd->rdflags & RDF_NOWORLDMODEL)) ? qtrue : qfalse;
    vec3_t ambient;
    vec3_t sunColor;
    vec3_t sunDir;
    float sunSpecular = 0.12f;
    DX12_DefaultLightingProfile(ambient, sunColor, sunDir, &sunSpecular);
    if ((!r_dx12SkyLighting || r_dx12SkyLighting->integer) && dx12_skyLighting.active) {
        VectorCopy(dx12_skyLighting.ambient, ambient);
        VectorCopy(dx12_skyLighting.sunColor, sunColor);
        VectorCopy(dx12_skyLighting.sunDirection, sunDir);
        sunSpecular = dx12_skyLighting.specular;
    }

    const float skyScale = DX12_ClampFloat(r_dx12SkyLightScale ? r_dx12SkyLightScale->value : 1.0f, 0.25f, 1.50f);
    dx12_lightConstants.ambientPointCount[0] = fullbright ? 1.0f : DX12_ClampFloat(ambient[0] * skyScale, 0.04f, 1.20f);
    dx12_lightConstants.ambientPointCount[1] = fullbright ? 1.0f : DX12_ClampFloat(ambient[1] * skyScale, 0.04f, 1.20f);
    dx12_lightConstants.ambientPointCount[2] = fullbright ? 1.0f : DX12_ClampFloat(ambient[2] * skyScale, 0.04f, 1.20f);

    const vec3_t fallbackDir = { 0.35f, -0.45f, -0.82f };
    DX12_NormalizeVec3(sunDir, fallbackDir);
    dx12_lightConstants.sunDirectionSpecular[0] = sunDir[0];
    dx12_lightConstants.sunDirectionSpecular[1] = sunDir[1];
    dx12_lightConstants.sunDirectionSpecular[2] = sunDir[2];
    dx12_lightConstants.sunDirectionSpecular[3] = fullbright ? 0.0f : DX12_ClampFloat(sunSpecular * skyScale, 0.0f, 0.30f);

    dx12_lightConstants.sunColorShadow[0] = fullbright ? 0.02f : DX12_ClampFloat(sunColor[0] * skyScale, 0.0f, 1.30f);
    dx12_lightConstants.sunColorShadow[1] = fullbright ? 0.02f : DX12_ClampFloat(sunColor[1] * skyScale, 0.0f, 1.30f);
    dx12_lightConstants.sunColorShadow[2] = fullbright ? 0.02f : DX12_ClampFloat(sunColor[2] * skyScale, 0.0f, 1.30f);
    dx12_lightConstants.sunColorShadow[3] = 0.0f;

    if (fd) {
        dx12_lightConstants.viewOriginFlags[0] = fd->vieworg[0];
        dx12_lightConstants.viewOriginFlags[1] = fd->vieworg[1];
        dx12_lightConstants.viewOriginFlags[2] = fd->vieworg[2];
    }
    dx12_lightConstants.viewOriginFlags[3] = 1.0f;
    DX12_SetAtmosphereConstants(fd);

    int activeCascades = 0;
    for (int cascade = 0; cascade < DX12_SUN_SHADOW_CASCADES; cascade++) {
        const dx12_shadow_projection_t *shadow = &dx12_shadowCascades[cascade];
        dx12_lightConstants.shadowInfo[cascade][0] = shadow->texel > 0.0f ? shadow->texel : (1.0f / 1024.0f);
        dx12_lightConstants.shadowInfo[cascade][1] = shadow->texel > 0.0f ? shadow->texel : (1.0f / 1024.0f);
        dx12_lightConstants.shadowInfo[cascade][2] = shadow->enabled ? shadow->bias : 0.0f;
        dx12_lightConstants.shadowInfo[cascade][3] = shadow->enabled ? shadow->strength : 0.0f;
        dx12_lightConstants.shadowCascadeDepths[cascade] = shadow->enabled ? shadow->viewDepthFar : 0.0f;

        if (shadow->enabled) {
            activeCascades = cascade + 1;
            dx12_lightConstants.shadowOriginSize[cascade][0] = shadow->origin[0];
            dx12_lightConstants.shadowOriginSize[cascade][1] = shadow->origin[1];
            dx12_lightConstants.shadowOriginSize[cascade][2] = shadow->origin[2];
            dx12_lightConstants.shadowOriginSize[cascade][3] = shadow->halfSpan;

            dx12_lightConstants.shadowForwardDepth[cascade][0] = shadow->forward[0];
            dx12_lightConstants.shadowForwardDepth[cascade][1] = shadow->forward[1];
            dx12_lightConstants.shadowForwardDepth[cascade][2] = shadow->forward[2];
            dx12_lightConstants.shadowForwardDepth[cascade][3] = shadow->invDepth;

            dx12_lightConstants.shadowRightScale[cascade][0] = shadow->right[0];
            dx12_lightConstants.shadowRightScale[cascade][1] = shadow->right[1];
            dx12_lightConstants.shadowRightScale[cascade][2] = shadow->right[2];
            dx12_lightConstants.shadowRightScale[cascade][3] = shadow->halfSpan > 1.0f ? 1.0f / shadow->halfSpan : 1.0f;

            dx12_lightConstants.shadowUpScale[cascade][0] = shadow->up[0];
            dx12_lightConstants.shadowUpScale[cascade][1] = shadow->up[1];
            dx12_lightConstants.shadowUpScale[cascade][2] = shadow->up[2];
            dx12_lightConstants.shadowUpScale[cascade][3] = shadow->halfSpan > 1.0f ? 1.0f / shadow->halfSpan : 1.0f;
        }
    }
    dx12_lightConstants.shadowCascadeDepths[3] = (float)activeCascades;
    if (fd) {
        dx12_lightConstants.viewForwardCascade[0] = fd->viewaxis[0][0];
        dx12_lightConstants.viewForwardCascade[1] = fd->viewaxis[0][1];
        dx12_lightConstants.viewForwardCascade[2] = fd->viewaxis[0][2];
    } else {
        dx12_lightConstants.viewForwardCascade[0] = 1.0f;
        dx12_lightConstants.viewForwardCascade[1] = 0.0f;
        dx12_lightConstants.viewForwardCascade[2] = 0.0f;
    }
    dx12_lightConstants.viewForwardCascade[3] = 0.0f;

    dx12_lightConstants.dynamicShadowInfo[0] = DX12_DYNAMIC_SHADOW_TEXEL;
    dx12_lightConstants.dynamicShadowInfo[1] = DX12_DYNAMIC_SHADOW_TEXEL;
    dx12_lightConstants.dynamicShadowInfo[2] = dx12_dynamicShadowProjection.enabled ? dx12_dynamicShadowProjection.bias : 0.0f;
    dx12_lightConstants.dynamicShadowInfo[3] = dx12_dynamicShadowProjection.enabled ? dx12_dynamicShadowProjection.strength : 0.0f;
    if (dx12_dynamicShadowProjection.enabled) {
        dx12_lightConstants.dynamicShadowOriginRadius[0] = dx12_dynamicShadowProjection.origin[0];
        dx12_lightConstants.dynamicShadowOriginRadius[1] = dx12_dynamicShadowProjection.origin[1];
        dx12_lightConstants.dynamicShadowOriginRadius[2] = dx12_dynamicShadowProjection.origin[2];
        dx12_lightConstants.dynamicShadowOriginRadius[3] = dx12_dynamicShadowProjection.radius;

        dx12_lightConstants.dynamicShadowForwardDepth[0] = dx12_dynamicShadowProjection.forward[0];
        dx12_lightConstants.dynamicShadowForwardDepth[1] = dx12_dynamicShadowProjection.forward[1];
        dx12_lightConstants.dynamicShadowForwardDepth[2] = dx12_dynamicShadowProjection.forward[2];
        dx12_lightConstants.dynamicShadowForwardDepth[3] = dx12_dynamicShadowProjection.invDepth;

        dx12_lightConstants.dynamicShadowRightScale[0] = dx12_dynamicShadowProjection.right[0];
        dx12_lightConstants.dynamicShadowRightScale[1] = dx12_dynamicShadowProjection.right[1];
        dx12_lightConstants.dynamicShadowRightScale[2] = dx12_dynamicShadowProjection.right[2];
        dx12_lightConstants.dynamicShadowRightScale[3] = dx12_dynamicShadowProjection.halfSpan > 1.0f ? 1.0f / dx12_dynamicShadowProjection.halfSpan : 1.0f;

        dx12_lightConstants.dynamicShadowUpScale[0] = dx12_dynamicShadowProjection.up[0];
        dx12_lightConstants.dynamicShadowUpScale[1] = dx12_dynamicShadowProjection.up[1];
        dx12_lightConstants.dynamicShadowUpScale[2] = dx12_dynamicShadowProjection.up[2];
        dx12_lightConstants.dynamicShadowUpScale[3] = dx12_dynamicShadowProjection.halfSpan > 1.0f ? 1.0f / dx12_dynamicShadowProjection.halfSpan : 1.0f;
    }

    dx12_gpu_light_candidate_t selected[DX12_GPU_POINT_LIGHTS] = {};
    int selectedCount = 0;
    DX12_SelectGpuLights(fd, selected, &selectedCount);
    DX12_UpdateGpuLightSelectionCache(fd, selected, selectedCount);
    dx12_lightConstants.ambientPointCount[3] = (float)selectedCount;

    for (int out = 0; out < selectedCount; out++) {
        const dx12_gpu_light_candidate_t *light = &selected[out];
        const float radius = light->radius > 1.0f ? light->radius : 1.0f;

        dx12_lightConstants.pointPosRadius[out][0] = light->origin[0];
        dx12_lightConstants.pointPosRadius[out][1] = light->origin[1];
        dx12_lightConstants.pointPosRadius[out][2] = light->origin[2];
        dx12_lightConstants.pointPosRadius[out][3] = radius;

        dx12_lightConstants.pointColorType[out][0] = DX12_ClampFloat(light->color[0], 0.0f, 2.5f);
        dx12_lightConstants.pointColorType[out][1] = DX12_ClampFloat(light->color[1], 0.0f, 2.5f);
        dx12_lightConstants.pointColorType[out][2] = DX12_ClampFloat(light->color[2], 0.0f, 2.5f);
        dx12_lightConstants.pointColorType[out][3] = (dx12_dynamicShadowProjection.enabled && light->sourceIndex == dx12_dynamicShadowProjection.sourceIndex) ? 1.0f : 0.0f;
        dx12_lightConstants.pointDirProjection[out][0] = light->normal[0];
        dx12_lightConstants.pointDirProjection[out][1] = light->normal[1];
        dx12_lightConstants.pointDirProjection[out][2] = light->normal[2];
        dx12_lightConstants.pointDirProjection[out][3] = light->projection;
    }

    if (dx12_lightMapped[dx12.frameIndex]) {
        memcpy(dx12_lightMapped[dx12.frameIndex], &dx12_lightConstants, sizeof(dx12_lightConstants));
    }
}

void DX12_InitLightingModule()
{
    r_dx12DynamicLighting = ri.Cvar_Get("r_dx12DynamicLighting", "1", CVAR_ARCHIVE);
    r_dx12DynamicLightScale = ri.Cvar_Get("r_dx12DynamicLightScale", "1.55", CVAR_ARCHIVE);
    r_dx12GpuPointLights = ri.Cvar_Get("r_dx12GpuPointLights", "18", CVAR_ARCHIVE);
    r_dx12TextureLights = ri.Cvar_Get("r_dx12TextureLights", "1", CVAR_ARCHIVE);
    r_dx12TextureLightRadius = ri.Cvar_Get("r_dx12TextureLightRadius", "1.00", CVAR_ARCHIVE);
    r_dx12TextureLightStrength = ri.Cvar_Get("r_dx12TextureLightStrength", "0.84", CVAR_ARCHIVE);
    r_dx12TextureLightMax = ri.Cvar_Get("r_dx12TextureLightMax", "14", CVAR_ARCHIVE);
    r_dx12SkyLighting = ri.Cvar_Get("r_dx12SkyLighting", "1", CVAR_ARCHIVE);
    r_dx12SkyLightScale = ri.Cvar_Get("r_dx12SkyLightScale", "1.00", CVAR_ARCHIVE);
    r_dx12Atmosphere = ri.Cvar_Get("r_dx12Atmosphere", "1", CVAR_ARCHIVE);
    r_dx12AtmosphereFogScale = ri.Cvar_Get("r_dx12AtmosphereFogScale", "1.00", CVAR_ARCHIVE);
    r_dx12LightBloom = ri.Cvar_Get("r_dx12LightBloom", "1", CVAR_ARCHIVE);
    r_dx12LightBloomScale = ri.Cvar_Get("r_dx12LightBloomScale", "0.62", CVAR_ARCHIVE);
    r_dx12LightOcclusion = ri.Cvar_Get("r_dx12LightOcclusion", "1", CVAR_ARCHIVE);
    r_dx12LightTraceBudget = ri.Cvar_Get("r_dx12LightTraceBudget", "96", CVAR_ARCHIVE);
    DX12_ResetSkyLightingProfile();
    dx12_lightStride = DX12_AlignConstantBufferSize(sizeof(dx12_gpu_lighting_constants_t));
    if (!dx12.device || dx12_lightStride == 0) {
        return;
    }

    D3D12_HEAP_PROPERTIES uploadHeap = DX12_HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
    D3D12_RESOURCE_DESC bufferDesc = DX12_BufferDesc(dx12_lightStride);

    for (UINT i = 0; i < DX12_FRAME_COUNT; i++) {
        if (!DX12_Check(dx12.device->CreateCommittedResource(
                &uploadHeap,
                D3D12_HEAP_FLAG_NONE,
                &bufferDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ,
                NULL,
                IID_PPV_ARGS(&dx12_lightUpload[i])), "CreateCommittedResource(light constants)")) {
            dx12_lightUpload[i].Reset();
            continue;
        }

        D3D12_RANGE readRange = {};
        if (!DX12_Check(dx12_lightUpload[i]->Map(0, &readRange, (void **)&dx12_lightMapped[i]), "Map(light constants)")) {
            dx12_lightUpload[i].Reset();
            dx12_lightMapped[i] = NULL;
        }
    }

    DX12_WriteLightingConstants(NULL);
}

void DX12_ShutdownLightingModule()
{
    for (UINT i = 0; i < DX12_FRAME_COUNT; i++) {
        if (dx12_lightUpload[i] && dx12_lightMapped[i]) {
            dx12_lightUpload[i]->Unmap(0, NULL);
            dx12_lightMapped[i] = NULL;
        }
        dx12_lightUpload[i].Reset();
    }
    dx12_numDynamicLights = 0;
    dx12_numStaticTextureLights = 0;
    DX12_InvalidateGpuLightSelectionCache();
    DX12_InvalidateLightQueryCache();
    DX12_ClearLightingShadowCascades();
    dx12_dynamicShadowProjection = dx12_shadow_projection_t();
    DX12_ResetSkyLightingProfile();
}

void DX12_BeginLightingFrame()
{
    dx12_stats.dynamicLights = dx12_numDynamicLights + dx12_numStaticTextureLights;
    dx12_lightTraceTestsThisFrame = 0;
}

void DX12_ClearDynamicLights()
{
    dx12_numDynamicLights = 0;
    dx12_stats.dynamicLights = dx12_numStaticTextureLights;
    DX12_InvalidateGpuLightSelectionCache();
    DX12_InvalidateLightQueryCache();
}

void DX12_ClearStaticTextureLights()
{
    dx12_numStaticTextureLights = 0;
    DX12_InvalidateGpuLightSelectionCache();
    DX12_InvalidateLightQueryCache();
}

void DX12_AddStaticTextureLight(const vec3_t org, const vec3_t normal, float radius, float r, float g, float b, float intensity)
{
    DX12_AddStaticTextureLightEx(org, normal, radius, r, g, b, intensity, 0.22f, 0.14f);
}

void DX12_AddStaticTextureLightEx(const vec3_t org, const vec3_t normal, float radius, float r, float g, float b, float intensity, float projection, float bloom)
{
    if (!org || radius <= 1.0f || intensity <= 0.0f) {
        return;
    }

    vec3_t lightNormal = { 0.0f, 0.0f, 1.0f };
    if (normal) {
        VectorCopy(normal, lightNormal);
    }
    const vec3_t up = { 0.0f, 0.0f, 1.0f };
    DX12_NormalizeVec3(lightNormal, up);

    const float clampedRadius = DX12_ClampFloat(radius, 64.0f, 1800.0f);
    const float clampedIntensity = DX12_ClampFloat(intensity, 0.02f, 2.50f);
    const float newScore = clampedRadius * clampedIntensity * (0.25f + r + g + b);
    for (int i = 0; i < dx12_numStaticTextureLights; i++) {
        dx12_static_texture_light_t *existing = &dx12_staticTextureLights[i];
        vec3_t delta;
        VectorSubtract(existing->origin, org, delta);
        const float minDist = DX12_ClampFloat((existing->radius + clampedRadius) * 0.12f, 48.0f, 160.0f);
        if (DotProduct(delta, delta) > minDist * minDist) {
            continue;
        }

        const float existingScore = existing->radius * existing->intensity * (0.25f + existing->color[0] + existing->color[1] + existing->color[2]);
        if (existingScore >= newScore) {
            return;
        }

        VectorCopy(org, existing->origin);
        VectorCopy(lightNormal, existing->normal);
        VectorSet(existing->color,
            DX12_ClampFloat(r, 0.0f, 2.0f),
            DX12_ClampFloat(g, 0.0f, 2.0f),
            DX12_ClampFloat(b, 0.0f, 2.0f));
        existing->radius = clampedRadius;
        existing->intensity = clampedIntensity;
        existing->projection = DX12_ClampFloat(projection, 0.0f, 1.0f);
        existing->bloom = DX12_ClampFloat(bloom, 0.0f, 1.0f);
        DX12_InvalidateGpuLightSelectionCache();
        DX12_InvalidateLightQueryCache();
        return;
    }

    if (dx12_numStaticTextureLights >= DX12_MAX_STATIC_TEXTURE_LIGHTS) {
        return;
    }

    dx12_static_texture_light_t *light = &dx12_staticTextureLights[dx12_numStaticTextureLights++];
    VectorCopy(org, light->origin);
    VectorCopy(lightNormal, light->normal);
    VectorSet(light->color,
        DX12_ClampFloat(r, 0.0f, 2.0f),
        DX12_ClampFloat(g, 0.0f, 2.0f),
        DX12_ClampFloat(b, 0.0f, 2.0f));
    light->radius = clampedRadius;
    light->intensity = clampedIntensity;
    light->projection = DX12_ClampFloat(projection, 0.0f, 1.0f);
    light->bloom = DX12_ClampFloat(bloom, 0.0f, 1.0f);
    DX12_InvalidateGpuLightSelectionCache();
    DX12_InvalidateLightQueryCache();
}

void DX12_AddDynamicLight(const vec3_t org, float intensity, float r, float g, float b, int type, qboolean additive)
{
    DX12_AddDynamicLightEx(org, intensity, r, g, b, type, additive, NULL, 0.0f, additive ? 0.30f : 0.10f);
}

void DX12_AddDynamicLightEx(const vec3_t org, float intensity, float r, float g, float b, int type, qboolean additive, const vec3_t normal, float projection, float bloom)
{
    if (!org || intensity <= 0.0f || dx12_numDynamicLights >= DX12_MAX_DX_LIGHTS) {
        return;
    }

    dx12_dynamic_light_t *light = &dx12_dynamicLights[dx12_numDynamicLights++];
    VectorCopy(org, light->origin);
    VectorClear(light->normal);
    if (normal) {
        VectorCopy(normal, light->normal);
        const vec3_t up = { 0.0f, 0.0f, 1.0f };
        DX12_NormalizeVec3(light->normal, up);
    }
    light->radius = intensity;
    light->projection = DX12_ClampFloat(projection, 0.0f, 1.0f);
    light->bloom = DX12_ClampFloat(bloom, 0.0f, 1.0f);
    light->type = type;
    light->additive = additive;

    const float maxColor = r > g ? (r > b ? r : b) : (g > b ? g : b);
    const float colorScale = maxColor > 8.0f ? (1.0f / 255.0f) : 1.0f;
    light->color[0] = DX12_ClampFloat(r * colorScale, 0.0f, 3.0f);
    light->color[1] = DX12_ClampFloat(g * colorScale, 0.0f, 3.0f);
    light->color[2] = DX12_ClampFloat(b * colorScale, 0.0f, 3.0f);
    DX12_InvalidateGpuLightSelectionCache();
    DX12_InvalidateLightQueryCache();
}

static float DX12_MaxColorComponent(const vec3_t color)
{
    return Q_max(color[0], Q_max(color[1], color[2]));
}

static void DX12_NormalizeGatheredColor(vec3_t color)
{
    const float maxValue = DX12_MaxColorComponent(color);
    if (maxValue > 1.0f) {
        VectorScale(color, 1.0f / maxValue, color);
    }
}

static qboolean DX12_LightLineVisible(const vec3_t start, const vec3_t end)
{
    if (!start || !end || !ri.CM_BoxTrace) {
        return qtrue;
    }

    vec3_t delta;
    VectorSubtract(end, start, delta);
    if (DotProduct(delta, delta) <= 48.0f * 48.0f) {
        return qtrue;
    }

    trace_t trace;
    ri.CM_BoxTrace(&trace, start, end, vec3_origin, vec3_origin, 0,
        CONTENTS_SOLID | CONTENTS_DETAIL | CONTENTS_STRUCTURAL, qfalse);
    if (trace.allsolid || trace.startsolid) {
        return qfalse;
    }
    return trace.fraction >= 0.995f ? qtrue : qfalse;
}

struct dx12_gathered_light_source_t {
    vec3_t origin = {};
    vec3_t intensity = {};
    float score = 0.0f;
};

static void DX12_InsertGatheredLight(dx12_gathered_light_source_t *lights, int maxLights, int *count, const dx12_gathered_light_source_t *candidate)
{
    if (!lights || !count || !candidate || maxLights <= 0 || candidate->score <= 0.0f) {
        return;
    }

    int slot = *count;
    if (slot < maxLights) {
        (*count)++;
    } else if (candidate->score > lights[maxLights - 1].score) {
        slot = maxLights - 1;
    } else {
        return;
    }

    while (slot > 0 && candidate->score > lights[slot - 1].score) {
        lights[slot] = lights[slot - 1];
        slot--;
    }
    lights[slot] = *candidate;
}

static qboolean DX12_EvaluateGatheredLight(const vec3_t pos, const vec3_t origin, const vec3_t normal, float radius, const vec3_t color, float projection, dx12_gathered_light_source_t *out)
{
    if (!pos || !origin || !color || !out || radius <= 1.0f) {
        return qfalse;
    }

    vec3_t toPoint;
    VectorSubtract(pos, origin, toPoint);
    const float distSq = DotProduct(toPoint, toPoint);
    const float radiusSq = radius * radius;
    if (distSq >= radiusSq) {
        return qfalse;
    }

    const float normDist = sqrtf(DX12_ClampFloat(distSq / radiusSq, 0.0f, 1.0f));
    float atten = 1.0f - normDist * normDist;
    atten *= atten;
    atten *= DX12_ClampFloat((1.0f - normDist) * 8.0f, 0.0f, 1.0f);

    if (normal && projection > 0.01f && DotProduct(normal, normal) > 0.001f && distSq > 1.0f) {
        vec3_t dir;
        VectorCopy(toPoint, dir);
        VectorNormalize(dir);
        const float facing = DX12_ClampFloat((DotProduct(normal, dir) + 0.18f) / 1.18f, 0.0f, 1.0f);
        atten *= (1.0f - projection) + projection * facing;
    }

    if (atten <= 0.001f) {
        return qfalse;
    }

    VectorCopy(origin, out->origin);
    VectorSet(out->intensity,
        DX12_ClampFloat(color[0] * atten, 0.0f, 2.5f),
        DX12_ClampFloat(color[1] * atten, 0.0f, 2.5f),
        DX12_ClampFloat(color[2] * atten, 0.0f, 2.5f));
    DX12_NormalizeGatheredColor(out->intensity);
    out->score = DX12_MaxColorComponent(out->intensity) * (0.35f + radius * 0.0012f);
    return out->score > 0.002f ? qtrue : qfalse;
}

int DX12_GatherLightSources(const vec3_t pos, vec3_t *lightPos, vec3_t *lightIntensity, int maxLights)
{
    if (!pos || !lightPos || !lightIntensity || maxLights <= 0) {
        return 0;
    }

    const int outLimit = DX12_ClampInt(maxLights, 0, 8);
    if (outLimit <= 0) {
        return 0;
    }

    dx12_stats.lightQueries++;
    int cachedCount = 0;
    if (DX12_FindCachedLightQuery(&dx12_lightQueryCache, pos, outLimit, lightPos, lightIntensity, &cachedCount)) {
        dx12_stats.lightQueryCacheHits++;
        return cachedCount;
    }

    static const int prefilterLimit = 24;
    dx12_gathered_light_source_t candidates[prefilterLimit] = {};
    int candidateCount = 0;

    const qboolean dynamicEnabled = (!r_dx12DynamicLighting || r_dx12DynamicLighting->integer) ? qtrue : qfalse;
    const float dynamicScale = DX12_ClampFloat(r_dx12DynamicLightScale ? r_dx12DynamicLightScale->value : 1.55f, 0.0f, 4.0f);
    if (dynamicEnabled) {
        for (int i = 0; i < dx12_numDynamicLights; i++) {
            const dx12_dynamic_light_t *light = &dx12_dynamicLights[i];
            vec3_t scaledColor;
            const float additiveScale = (light->additive ? 1.55f : 1.22f) * dynamicScale;
            VectorSet(scaledColor,
                DX12_ClampFloat(light->color[0] * additiveScale, 0.0f, 2.5f),
                DX12_ClampFloat(light->color[1] * additiveScale, 0.0f, 2.5f),
                DX12_ClampFloat(light->color[2] * additiveScale, 0.0f, 2.5f));

            dx12_gathered_light_source_t candidate;
            if (DX12_EvaluateGatheredLight(pos, light->origin, light->normal, light->radius, scaledColor, light->projection, &candidate)) {
                DX12_InsertGatheredLight(candidates, prefilterLimit, &candidateCount, &candidate);
            }
        }
    }

    if (DX12_StaticTextureLightsEnabled()) {
        const float radiusScale = DX12_ClampFloat(r_dx12TextureLightRadius ? r_dx12TextureLightRadius->value : 1.0f, 0.10f, 2.50f);
        const float strengthScale = DX12_ClampFloat(r_dx12TextureLightStrength ? r_dx12TextureLightStrength->value : 1.0f, 0.0f, 3.0f);
        for (int i = 0; i < dx12_numStaticTextureLights; i++) {
            const dx12_static_texture_light_t *light = &dx12_staticTextureLights[i];
            const float radius = DX12_ClampFloat(light->radius * radiusScale, 64.0f, 1800.0f);
            vec3_t scaledColor;
            VectorSet(scaledColor,
                DX12_ClampFloat(light->color[0] * light->intensity * strengthScale, 0.0f, 2.5f),
                DX12_ClampFloat(light->color[1] * light->intensity * strengthScale, 0.0f, 2.5f),
                DX12_ClampFloat(light->color[2] * light->intensity * strengthScale, 0.0f, 2.5f));

            dx12_gathered_light_source_t candidate;
            if (DX12_EvaluateGatheredLight(pos, light->origin, light->normal, radius, scaledColor, light->projection, &candidate)) {
                DX12_InsertGatheredLight(candidates, prefilterLimit, &candidateCount, &candidate);
            }
        }
    }

    int count = 0;
    const qboolean occlusionEnabled = (!r_dx12LightOcclusion || r_dx12LightOcclusion->integer) ? qtrue : qfalse;
    const int traceBudget = DX12_ClampInt(r_dx12LightTraceBudget ? r_dx12LightTraceBudget->integer : 96, 0, 1024);
    for (int i = 0; i < candidateCount && count < outLimit; i++) {
        if (occlusionEnabled) {
            if (dx12_lightTraceTestsThisFrame >= traceBudget) {
                break;
            }
            dx12_lightTraceTestsThisFrame++;
            dx12_stats.lightTraceTests++;
            if (!DX12_LightLineVisible(pos, candidates[i].origin)) {
                continue;
            }
        }
        VectorCopy(candidates[i].origin, lightPos[count]);
        VectorCopy(candidates[i].intensity, lightIntensity[count]);
        count++;
    }
    DX12_StoreLightQuery(&dx12_lightQueryCache, pos, outLimit, lightPos, lightIntensity, count);
    return count;
}

static void DX12_ClampLightBytes(vec3_t light)
{
    if (!light) {
        return;
    }
    const float maxValue = DX12_MaxColorComponent(light);
    if (maxValue > 255.0f) {
        VectorScale(light, 255.0f / maxValue, light);
    }
    light[0] = DX12_ClampFloat(light[0], 0.0f, 255.0f);
    light[1] = DX12_ClampFloat(light[1], 0.0f, 255.0f);
    light[2] = DX12_ClampFloat(light[2], 0.0f, 255.0f);
}

void DX12_GetLightingForDecal(vec3_t light, const vec3_t facing, const vec3_t origin)
{
    if (!light) {
        return;
    }

    if (!origin) {
        VectorSet(light, 255.0f, 255.0f, 255.0f);
        return;
    }

    DX12_LightGridValue(origin, light);

    vec3_t lightPos[8];
    vec3_t lightIntensity[8];
    const int lightCount = DX12_GatherLightSources(origin, lightPos, lightIntensity, 8);
    for (int i = 0; i < lightCount; i++) {
        float facingScale = 1.0f;
        if (facing && DotProduct(facing, facing) > 0.001f) {
            vec3_t toLight;
            VectorSubtract(lightPos[i], origin, toLight);
            if (VectorNormalize(toLight) > 0.0f) {
                facingScale = DX12_ClampFloat(DotProduct(facing, toLight), 0.0f, 1.0f);
            }
        }
        light[0] += lightIntensity[i][0] * 112.0f * facingScale;
        light[1] += lightIntensity[i][1] * 112.0f * facingScale;
        light[2] += lightIntensity[i][2] * 112.0f * facingScale;
    }

    DX12_ClampLightBytes(light);
}

void DX12_GetLightingForSmoke(vec3_t light, const vec3_t origin)
{
    if (!light) {
        return;
    }

    if (!origin) {
        VectorSet(light, 1.0f, 1.0f, 1.0f);
        return;
    }

    DX12_LightGridValue(origin, light);

    vec3_t lightPos[8];
    vec3_t lightIntensity[8];
    const int lightCount = DX12_GatherLightSources(origin, lightPos, lightIntensity, 8);
    for (int i = 0; i < lightCount; i++) {
        light[0] += lightIntensity[i][0] * 176.0f;
        light[1] += lightIntensity[i][1] * 176.0f;
        light[2] += lightIntensity[i][2] * 176.0f;
    }

    DX12_ClampLightBytes(light);
    light[0] *= 1.0f / 255.0f;
    light[1] *= 1.0f / 255.0f;
    light[2] *= 1.0f / 255.0f;
}

void DX12_ApplyLighting(const refdef_t *fd)
{
    DX12_WriteLightingConstants(fd);
    dx12_stats.dynamicLights = dx12_numDynamicLights + dx12_numStaticTextureLights;
}

void DX12_BindLightingResources()
{
    if (!dx12.commandList) {
        return;
    }

    if (dx12_lightUpload[dx12.frameIndex]) {
        dx12.commandList->SetGraphicsRootConstantBufferView(2, dx12_lightUpload[dx12.frameIndex]->GetGPUVirtualAddress());
    }
    if (DX12_ShadowResourcesReady()) {
        dx12.commandList->SetGraphicsRootDescriptorTable(3, DX12_ShadowSrvHandle());
    }
}

static qhandle_t DX12_LightBloomMaterial()
{
    if (dx12_lightBloomMaterial) {
        return dx12_lightBloomMaterial;
    }

    static const char *const candidates[] = {
        "textures/lightcasters/flare",
        "textures/lightcasters/flare_main",
        "textures/lightcasters/flare_orange_dots",
        "textures/lightcasters/bulb.blend"
    };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        if (DX12_ImageExists(candidates[i])) {
            dx12_lightBloomMaterial = DX12_RegisterShader(candidates[i]);
            if (dx12_lightBloomMaterial) {
                break;
            }
        }
    }
    return dx12_lightBloomMaterial;
}

static void DX12_DrawLightBloomBillboard(const refdef_t *fd, const dx12_gpu_light_candidate_t *light, qhandle_t material, float bloomScale)
{
    if (!fd || !light || !material || light->bloom <= 0.001f || light->radius <= 1.0f) {
        return;
    }

    vec3_t center;
    VectorCopy(light->origin, center);
    if (DotProduct(light->normal, light->normal) > 0.001f) {
        VectorMA(center, 10.0f, light->normal, center);
    }
    if (!DX12_WorldPointVisibleFromView(fd, center)) {
        return;
    }

    vec3_t toView;
    VectorSubtract(center, fd->vieworg, toView);
    const float viewDepth = DotProduct(toView, fd->viewaxis[0]);
    if (viewDepth < 4.0f || viewDepth > DX12_FarDepthForView(fd)) {
        return;
    }

    const float colorPower = DX12_ClampFloat((light->color[0] + light->color[1] + light->color[2]) * 0.333f, 0.05f, 2.0f);
    float size = light->radius * (0.045f + light->bloom * 0.055f) * bloomScale * (0.85f + colorPower * 0.24f);
    size = DX12_ClampFloat(size, 14.0f, 120.0f);
    const float alpha = DX12_ClampFloat(light->bloom * bloomScale * 0.24f, 0.015f, 0.26f);

    vec3_t right;
    vec3_t up;
    VectorNegate(fd->viewaxis[1], right);
    VectorCopy(fd->viewaxis[2], up);
    VectorScale(right, size, right);
    VectorScale(up, size, up);

    vec3_t points[4];
    for (int i = 0; i < 3; i++) {
        points[0][i] = center[i] + up[i] - right[i];
        points[1][i] = center[i] + up[i] + right[i];
        points[2][i] = center[i] - up[i] - right[i];
        points[3][i] = center[i] - up[i] + right[i];
    }

    static const float uv[4][2] = {
        { 0.0f, 0.0f },
        { 1.0f, 0.0f },
        { 0.0f, 1.0f },
        { 1.0f, 1.0f }
    };
    dx12_vertex_t corners[4] = {};
    for (int i = 0; i < 4; i++) {
        corners[i].x = points[i][0];
        corners[i].y = points[i][1];
        corners[i].z = points[i][2];
        corners[i].w = 1.0f;
        corners[i].u = uv[i][0];
        corners[i].v = uv[i][1];
        corners[i].r = DX12_ClampFloat(light->color[0] * 1.15f, 0.0f, 1.6f);
        corners[i].g = DX12_ClampFloat(light->color[1] * 1.15f, 0.0f, 1.6f);
        corners[i].b = DX12_ClampFloat(light->color[2] * 1.15f, 0.0f, 1.6f);
        corners[i].a = alpha;
        corners[i].wx = points[i][0];
        corners[i].wy = points[i][1];
        corners[i].wz = points[i][2];
        corners[i].worldValid = 1.0f;
    }

    dx12_vertex_t tri[6] = {};
    tri[0] = corners[0];
    tri[1] = corners[2];
    tri[2] = corners[1];
    tri[3] = corners[1];
    tri[4] = corners[2];
    tri[5] = corners[3];
    DX12_DrawWorldSpaceTriangleListEx(fd, material, tri, 6, qtrue, qtrue);
}

void DX12_RenderLightBlooms(const refdef_t *fd)
{
    if (!fd || !dx12.frameOpen || !dx12.commandList || (r_dx12LightBloom && !r_dx12LightBloom->integer)) {
        return;
    }

    const qhandle_t material = DX12_LightBloomMaterial();
    if (!material) {
        return;
    }

    dx12_gpu_light_candidate_t selected[DX12_GPU_POINT_LIGHTS] = {};
    int selectedCount = 0;
    if (!DX12_ReadGpuLightSelectionCache(fd, selected, &selectedCount)) {
        DX12_SelectGpuLights(fd, selected, &selectedCount);
        DX12_UpdateGpuLightSelectionCache(fd, selected, selectedCount);
    }
    const float bloomScale = DX12_ClampFloat(r_dx12LightBloomScale ? r_dx12LightBloomScale->value : 1.0f, 0.0f, 2.0f);
    if (bloomScale <= 0.001f) {
        return;
    }

    for (int i = selectedCount - 1; i >= 0; i--) {
        DX12_DrawLightBloomBillboard(fd, &selected[i], material, bloomScale);
    }
}

int DX12_CurrentDynamicLightCount()
{
    return dx12_numDynamicLights;
}

int DX12_CurrentStaticTextureLightCount()
{
    return dx12_numStaticTextureLights;
}

qboolean DX12_SelectDynamicShadowLight(const refdef_t *fd, vec3_t origin, float *radius, float color[3], int *lightIndex)
{
    if (!fd || !origin || !radius || !color || !lightIndex || (dx12_numDynamicLights <= 0 && dx12_numStaticTextureLights <= 0)) {
        return qfalse;
    }
    if (r_dx12DynamicLighting && !r_dx12DynamicLighting->integer && !DX12_StaticTextureLightsEnabled()) {
        return qfalse;
    }

    int best = -1;
    float bestScore = 0.0f;
    for (int i = 0; i < dx12_numDynamicLights; i++) {
        const dx12_dynamic_light_t *light = &dx12_dynamicLights[i];
        if (!DX12_WorldPointVisibleFromView(fd, light->origin)) {
            continue;
        }
        const float lightRadius = light->radius > 1.0f ? light->radius : 1.0f;
        const float colorPower = light->color[0] + light->color[1] + light->color[2];
        if (lightRadius < 96.0f || colorPower < 0.08f) {
            continue;
        }

        vec3_t toLight;
        VectorSubtract(light->origin, fd->vieworg, toLight);
        const float forwardDist = DotProduct(toLight, fd->viewaxis[0]);
        if (forwardDist < -lightRadius * 0.45f) {
            continue;
        }

        float score = DX12_LightScoreForView(light->origin, lightRadius, light->color, fd);
        if (dx12_dynamicShadowProjection.enabled && dx12_dynamicShadowProjection.sourceIndex == i) {
            score *= 1.42f;
        }
        if (light->additive) {
            score *= 1.20f;
        }
        if (score > bestScore) {
            bestScore = score;
            best = i;
        }
    }

    if (DX12_StaticTextureLightsEnabled()) {
        const float radiusScale = DX12_ClampFloat(r_dx12TextureLightRadius ? r_dx12TextureLightRadius->value : 1.0f, 0.10f, 2.50f);
        const float strengthScale = DX12_ClampFloat(r_dx12TextureLightStrength ? r_dx12TextureLightStrength->value : 1.0f, 0.0f, 3.0f);
        for (int i = 0; i < dx12_numStaticTextureLights; i++) {
            const dx12_static_texture_light_t *light = &dx12_staticTextureLights[i];
            if (!DX12_WorldPointVisibleFromView(fd, light->origin)) {
                continue;
            }
            const float lightRadius = DX12_ClampFloat(light->radius * radiusScale, 96.0f, 1800.0f);
            vec3_t scaledColor;
            VectorSet(scaledColor,
                DX12_ClampFloat(light->color[0] * light->intensity * strengthScale, 0.0f, 2.5f),
                DX12_ClampFloat(light->color[1] * light->intensity * strengthScale, 0.0f, 2.5f),
                DX12_ClampFloat(light->color[2] * light->intensity * strengthScale, 0.0f, 2.5f));
            const float colorPower = scaledColor[0] + scaledColor[1] + scaledColor[2];
            if (lightRadius < 128.0f || colorPower < 0.10f) {
                continue;
            }

            vec3_t toLight;
            VectorSubtract(light->origin, fd->vieworg, toLight);
            const float forwardDist = DotProduct(toLight, fd->viewaxis[0]);
            if (forwardDist < -lightRadius * 0.35f) {
                continue;
            }

            const int staticSourceIndex = DX12_StaticShadowSourceIndex(i);
            float score = DX12_LightScoreForView(light->origin, lightRadius, scaledColor, fd) * 0.68f;
            if (dx12_dynamicShadowProjection.enabled && dx12_dynamicShadowProjection.sourceIndex == staticSourceIndex) {
                score *= 1.55f;
            }
            if (score > bestScore) {
                bestScore = score;
                best = staticSourceIndex;
            }
        }
    }

    if (best == -1) {
        return qfalse;
    }

    if (best >= 0) {
        const dx12_dynamic_light_t *light = &dx12_dynamicLights[best];
        VectorCopy(light->origin, origin);
        *radius = light->radius > 1.0f ? light->radius : 1.0f;
        color[0] = light->color[0];
        color[1] = light->color[1];
        color[2] = light->color[2];
        *lightIndex = best;
        return qtrue;
    }

    const int staticIndex = DX12_STATIC_SHADOW_SOURCE_BASE - best;
    if (staticIndex < 0 || staticIndex >= dx12_numStaticTextureLights) {
        return qfalse;
    }
    const dx12_static_texture_light_t *light = &dx12_staticTextureLights[staticIndex];
    const float radiusScale = DX12_ClampFloat(r_dx12TextureLightRadius ? r_dx12TextureLightRadius->value : 1.0f, 0.10f, 2.50f);
    const float strengthScale = DX12_ClampFloat(r_dx12TextureLightStrength ? r_dx12TextureLightStrength->value : 1.0f, 0.0f, 3.0f);
    VectorCopy(light->origin, origin);
    *radius = DX12_ClampFloat(light->radius * radiusScale, 96.0f, 1800.0f);
    color[0] = DX12_ClampFloat(light->color[0] * light->intensity * strengthScale, 0.0f, 2.5f);
    color[1] = DX12_ClampFloat(light->color[1] * light->intensity * strengthScale, 0.0f, 2.5f);
    color[2] = DX12_ClampFloat(light->color[2] * light->intensity * strengthScale, 0.0f, 2.5f);
    *lightIndex = best;
    return qtrue;
}

void DX12_SetLightingShadowProjection(qboolean enabled, const vec3_t origin, const vec3_t forward, const vec3_t right, const vec3_t up, float halfSpan, float invDepth, float strength, float bias)
{
    DX12_ClearLightingShadowCascades();
    if (!enabled || !origin || !forward || !right || !up) {
        return;
    }

    DX12_SetLightingShadowCascade(0, qtrue, origin, forward, right, up, halfSpan, invDepth, 999999.0f, 1.0f / 2048.0f, strength, bias);
}

void DX12_ClearLightingShadowCascades()
{
    for (int i = 0; i < DX12_SUN_SHADOW_CASCADES; i++) {
        dx12_shadowCascades[i] = dx12_shadow_projection_t();
    }
}

void DX12_SetLightingShadowCascade(int cascade, qboolean enabled, const vec3_t origin, const vec3_t forward, const vec3_t right, const vec3_t up, float halfSpan, float invDepth, float viewDepthFar, float texel, float strength, float bias)
{
    if (cascade < 0 || cascade >= DX12_SUN_SHADOW_CASCADES) {
        return;
    }

    dx12_shadow_projection_t *shadow = &dx12_shadowCascades[cascade];
    shadow->enabled = enabled;
    shadow->sourceIndex = -1;
    if (!enabled || !origin || !forward || !right || !up) {
        shadow->strength = 0.0f;
        return;
    }

    VectorCopy(origin, shadow->origin);
    VectorCopy(forward, shadow->forward);
    VectorCopy(right, shadow->right);
    VectorCopy(up, shadow->up);
    shadow->halfSpan = halfSpan > 1.0f ? halfSpan : 1.0f;
    shadow->invDepth = invDepth > 0.0f ? invDepth : 1.0f;
    shadow->radius = shadow->halfSpan;
    shadow->viewDepthFar = viewDepthFar > 0.0f ? viewDepthFar : 999999.0f;
    shadow->texel = texel > 0.0f ? texel : 1.0f / 1024.0f;
    shadow->strength = DX12_ClampFloat(strength, 0.0f, 0.92f);
    shadow->bias = DX12_ClampFloat(bias, 0.0f, 0.05f);
}

void DX12_SetLightingDynamicShadowProjection(qboolean enabled, int sourceIndex, const vec3_t origin, const vec3_t forward, const vec3_t right, const vec3_t up, float halfSpan, float invDepth, float radius, float strength, float bias)
{
    dx12_dynamicShadowProjection.enabled = enabled;
    dx12_dynamicShadowProjection.sourceIndex = sourceIndex;
    if (!enabled || sourceIndex == -1 || !origin || !forward || !right || !up) {
        dx12_dynamicShadowProjection.sourceIndex = -1;
        dx12_dynamicShadowProjection.strength = 0.0f;
        return;
    }

    VectorCopy(origin, dx12_dynamicShadowProjection.origin);
    VectorCopy(forward, dx12_dynamicShadowProjection.forward);
    VectorCopy(right, dx12_dynamicShadowProjection.right);
    VectorCopy(up, dx12_dynamicShadowProjection.up);
    dx12_dynamicShadowProjection.halfSpan = halfSpan > 1.0f ? halfSpan : 1.0f;
    dx12_dynamicShadowProjection.invDepth = invDepth > 0.0f ? invDepth : 1.0f;
    dx12_dynamicShadowProjection.radius = radius > 1.0f ? radius : dx12_dynamicShadowProjection.halfSpan;
    dx12_dynamicShadowProjection.strength = DX12_ClampFloat(strength, 0.0f, 0.90f);
    dx12_dynamicShadowProjection.bias = DX12_ClampFloat(bias, 0.0f, 0.05f);
}
