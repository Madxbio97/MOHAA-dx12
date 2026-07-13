#include "tr_dx12_private.h"

#include <vector>

static cvar_t *r_dx12TextureFormat = NULL;
static cvar_t *r_dx12LoadJpg = NULL;
static const int DX12_SHADER_TOKEN_SIZE = 256;

static qboolean DX12_LoadDDSImage(const char *name, byte **pic, int *width, int *height);

enum dx12_shader_alpha_gen_t {
    DX12_SHADER_ALPHA_NONE = 0,
    DX12_SHADER_ALPHA_DIST_FADE = 1,
    DX12_SHADER_ALPHA_ONE_MINUS_DIST_FADE = 2,
    DX12_SHADER_ALPHA_DOT = 3,
    DX12_SHADER_ALPHA_ONE_MINUS_DOT = 4,
    DX12_SHADER_ALPHA_TCOORD = 5,
    DX12_SHADER_ALPHA_SCOORD = 6
};

static char *DX12_ParseToken(char **data, char *token, size_t tokenSize)
{
    char *p;
    size_t len = 0;

    if (!data || !*data || !token || tokenSize == 0) {
        return NULL;
    }

    token[0] = '\0';
    p = *data;

    for (;;) {
        while (*p && (unsigned char)*p <= ' ') {
            p++;
        }

        if (p[0] == '/' && p[1] == '/') {
            p += 2;
            while (*p && *p != '\n') {
                p++;
            }
            continue;
        }

        if (p[0] == '/' && p[1] == '*') {
            p += 2;
            while (p[0] && !(p[0] == '*' && p[1] == '/')) {
                p++;
            }
            if (p[0]) {
                p += 2;
            }
            continue;
        }

        break;
    }

    if (!*p) {
        *data = p;
        return NULL;
    }

    if (*p == '{' || *p == '}') {
        token[0] = *p++;
        token[1] = '\0';
        *data = p;
        return token;
    }

    if (*p == '"') {
        p++;
        while (*p && *p != '"') {
            if (len + 1 < tokenSize) {
                token[len++] = *p;
            }
            p++;
        }
        if (*p == '"') {
            p++;
        }
        token[len] = '\0';
        *data = p;
        return token;
    }

    while (*p && (unsigned char)*p > ' ' && *p != '{' && *p != '}') {
        if (len + 1 < tokenSize) {
            token[len++] = *p;
        }
        p++;
    }

    token[len] = '\0';
    *data = p;
    return token;
}

static qboolean DX12_IsNumberToken(const char *token)
{
    char *end = NULL;
    double value;

    if (!token || !token[0]) {
        return qfalse;
    }

    value = strtod(token, &end);
    (void)value;
    return (end && *end == '\0') ? qtrue : qfalse;
}

static dx12_shader_alias_t *DX12_AddShaderAlias(const char *name, const char *imageName, const char *skyEnvBase, qboolean whiteImage, float alphaScale, qboolean alphaTest, qboolean translucent, dx12_blend_mode_t blendMode, qboolean depthWrite, qboolean depthEqual, qboolean depthBias, qboolean twoSided, qboolean forceOpaque, int tcGen, float tcScaleS, float tcScaleT, float tcScrollS, float tcScrollT, float tcRotate, int spriteType, float spriteScale)
{
    if (!name || !name[0] || (!whiteImage && (!imageName || !imageName[0]) && (!skyEnvBase || !skyEnvBase[0]))) {
        return NULL;
    }

    for (UINT i = 0; i < dx12_numShaderAliases; i++) {
        if (dx12_shaderAliases[i].used && _stricmp(dx12_shaderAliases[i].name, name) == 0) {
            char mergedSky[DX12_MAX_ASSET_PATH];
            DX12_CopyString(mergedSky, sizeof(mergedSky), skyEnvBase && skyEnvBase[0] ? skyEnvBase : dx12_shaderAliases[i].skyEnvBase);
            if (whiteImage || (imageName && imageName[0])) {
                dx12_shaderAliases[i].whiteImage = whiteImage ? true : false;
                dx12_shaderAliases[i].alphaScale = alphaScale;
                dx12_shaderAliases[i].alphaTest = alphaTest ? true : false;
                dx12_shaderAliases[i].translucent = translucent ? true : false;
                dx12_shaderAliases[i].blendMode = blendMode;
                dx12_shaderAliases[i].depthWrite = depthWrite ? true : false;
                dx12_shaderAliases[i].depthEqual = depthEqual ? true : false;
                dx12_shaderAliases[i].depthBias = depthBias ? true : false;
                dx12_shaderAliases[i].twoSided = twoSided ? true : false;
                dx12_shaderAliases[i].forceOpaque = forceOpaque ? true : false;
                dx12_shaderAliases[i].tcGen = tcGen;
                dx12_shaderAliases[i].tcScaleS = tcScaleS;
                dx12_shaderAliases[i].tcScaleT = tcScaleT;
                dx12_shaderAliases[i].tcScrollS = tcScrollS;
                dx12_shaderAliases[i].tcScrollT = tcScrollT;
                dx12_shaderAliases[i].tcRotate = tcRotate;
                dx12_shaderAliases[i].spriteType = spriteType;
                dx12_shaderAliases[i].spriteScale = spriteScale;
                dx12_shaderAliases[i].layerCount = 0;
                DX12_CopyString(dx12_shaderAliases[i].imageName, sizeof(dx12_shaderAliases[i].imageName), imageName);
            }
            DX12_CopyString(dx12_shaderAliases[i].skyEnvBase, sizeof(dx12_shaderAliases[i].skyEnvBase), mergedSky);
            return &dx12_shaderAliases[i];
        }
    }

    if (dx12_numShaderAliases >= DX12_MAX_SHADER_ALIASES) {
        return NULL;
    }

    dx12_shader_alias_t *alias = &dx12_shaderAliases[dx12_numShaderAliases++];
    *alias = dx12_shader_alias_t();
    alias->used = true;
    alias->whiteImage = whiteImage ? true : false;
    alias->alphaScale = alphaScale;
    alias->alphaTest = alphaTest ? true : false;
    alias->translucent = translucent ? true : false;
    alias->blendMode = blendMode;
    alias->depthWrite = depthWrite ? true : false;
    alias->depthEqual = depthEqual ? true : false;
    alias->depthBias = depthBias ? true : false;
    alias->twoSided = twoSided ? true : false;
    alias->forceOpaque = forceOpaque ? true : false;
    alias->tcGen = tcGen;
    alias->tcScaleS = tcScaleS;
    alias->tcScaleT = tcScaleT;
    alias->tcScrollS = tcScrollS;
    alias->tcScrollT = tcScrollT;
    alias->tcRotate = tcRotate;
    alias->spriteType = spriteType;
    alias->spriteScale = spriteScale;
    DX12_CopyString(alias->name, sizeof(alias->name), name);
    DX12_CopyString(alias->imageName, sizeof(alias->imageName), imageName);
    DX12_CopyString(alias->skyEnvBase, sizeof(alias->skyEnvBase), skyEnvBase);
    return alias;
}

static qboolean DX12_TokenEquals(const char *a, const char *b)
{
    return (a && b && _stricmp(a, b) == 0) ? qtrue : qfalse;
}

static int DX12_SpriteTypeForToken(const char *token)
{
    if (DX12_TokenEquals(token, "parallel_oriented")) {
        return DX12_SPRITE_PARALLEL_ORIENTED;
    }
    if (DX12_TokenEquals(token, "oriented")) {
        return DX12_SPRITE_ORIENTED;
    }
    if (DX12_TokenEquals(token, "parallel_upright")) {
        return DX12_SPRITE_PARALLEL_UPRIGHT;
    }
    return DX12_SPRITE_PARALLEL;
}

static qboolean DX12_IsAdditiveBlend(const char *src, const char *dst)
{
    if (!src || !src[0]) {
        return qfalse;
    }

    if (DX12_TokenEquals(src, "add") || DX12_TokenEquals(src, "alphaadd")) {
        return qtrue;
    }
    if (!dst || !dst[0]) {
        return qfalse;
    }

    if (DX12_TokenEquals(src, "GL_ONE") && DX12_TokenEquals(dst, "GL_ONE")) {
        return qtrue;
    }
    if (DX12_TokenEquals(src, "GL_SRC_ALPHA") && DX12_TokenEquals(dst, "GL_ONE")) {
        return qtrue;
    }

    return qfalse;
}

static qboolean DX12_IsFilterBlend(const char *src, const char *dst)
{
    if (!src || !src[0]) {
        return qfalse;
    }

    if (DX12_TokenEquals(src, "filter")) {
        return qtrue;
    }
    if (!dst || !dst[0]) {
        return qfalse;
    }

    if (DX12_TokenEquals(src, "GL_DST_COLOR") && DX12_TokenEquals(dst, "GL_ZERO")) {
        return qtrue;
    }
    if (DX12_TokenEquals(src, "GL_ZERO") && DX12_TokenEquals(dst, "GL_SRC_COLOR")) {
        return qtrue;
    }

    return qfalse;
}

static qboolean DX12_IsAlphaBlend(const char *src, const char *dst)
{
    if (!src || !src[0]) {
        return qfalse;
    }

    if (DX12_TokenEquals(src, "blend")) {
        return qtrue;
    }
    if (!dst || !dst[0]) {
        return qtrue;
    }

    if (DX12_TokenEquals(src, "GL_SRC_ALPHA") && DX12_TokenEquals(dst, "GL_ONE_MINUS_SRC_ALPHA")) {
        return qtrue;
    }
    return qfalse;
}

static qboolean DX12_IsInverseAlphaBlend(const char *src, const char *dst)
{
    return (DX12_TokenEquals(src, "GL_ONE_MINUS_SRC_ALPHA") && DX12_TokenEquals(dst, "GL_SRC_ALPHA")) ? qtrue : qfalse;
}

static dx12_blend_mode_t DX12_BlendModeForTokens(const char *src, const char *dst)
{
    if (DX12_TokenEquals(src, "GL_ONE") && DX12_TokenEquals(dst, "GL_ZERO")) {
        return DX12_BLEND_OPAQUE;
    }
    if (DX12_TokenEquals(src, "GL_ZERO") && DX12_TokenEquals(dst, "GL_ONE")) {
        return DX12_BLEND_ZERO_ONE;
    }
    if (DX12_TokenEquals(src, "GL_ZERO") && DX12_TokenEquals(dst, "GL_ONE_MINUS_SRC_COLOR")) {
        return DX12_BLEND_ZERO_INV_SRC_COLOR;
    }
    if (DX12_TokenEquals(src, "GL_ONE") && DX12_TokenEquals(dst, "GL_ONE_MINUS_SRC_ALPHA")) {
        return DX12_BLEND_PREMULTIPLIED_ALPHA;
    }
    if (DX12_TokenEquals(src, "GL_ONE") && DX12_TokenEquals(dst, "GL_SRC_ALPHA")) {
        return DX12_BLEND_ONE_SRC_ALPHA;
    }
    if (DX12_TokenEquals(src, "GL_ONE") && DX12_TokenEquals(dst, "GL_ONE_MINUS_SRC_COLOR")) {
        return DX12_BLEND_ONE_INV_SRC_COLOR;
    }
    if (DX12_TokenEquals(src, "GL_DST_COLOR") && DX12_TokenEquals(dst, "GL_ONE")) {
        return DX12_BLEND_DST_COLOR_ONE;
    }
    if (DX12_TokenEquals(src, "GL_DST_ALPHA") && DX12_TokenEquals(dst, "GL_ZERO")) {
        return DX12_BLEND_DST_ALPHA_ZERO;
    }
    if (DX12_IsAdditiveBlend(src, dst)) {
        return DX12_BLEND_ADDITIVE;
    }
    if (DX12_IsFilterBlend(src, dst)) {
        return DX12_BLEND_FILTER;
    }
    if (DX12_IsInverseAlphaBlend(src, dst)) {
        return DX12_BLEND_INVERSE_ALPHA;
    }
    if (DX12_IsAlphaBlend(src, dst)) {
        return DX12_BLEND_ALPHA;
    }
    if (src && src[0]) {
        return DX12_BLEND_ALPHA;
    }
    return DX12_BLEND_OPAQUE;
}

static qboolean DX12_PathContainsNoCase(const char *path, const char *needle)
{
    if (!path || !needle || !needle[0]) {
        return qfalse;
    }

    const size_t needleLen = strlen(needle);
    for (const char *p = path; *p; p++) {
        if (_strnicmp(p, needle, needleLen) == 0) {
            return qtrue;
        }
    }
    return qfalse;
}

static qboolean DX12_IsReflectionImage(const char *path)
{
    return (DX12_PathContainsNoCase(path, "reflection") ||
            DX12_PathContainsNoCase(path, "common/env") ||
            DX12_PathContainsNoCase(path, "environ") ||
            DX12_PathContainsNoCase(path, "envnorm") ||
            DX12_PathContainsNoCase(path, "envmap") ||
            DX12_PathContainsNoCase(path, "window_env") ||
            DX12_PathContainsNoCase(path, "_env") ||
            DX12_PathContainsNoCase(path, "env/") ||
            DX12_PathContainsNoCase(path, "env_") ||
            DX12_PathContainsNoCase(path, "chrome")) ? qtrue : qfalse;
}

static qboolean DX12_NameSuggestsWater(const char *name)
{
    static const char *const hints[] = {
        "water",
        "liquid",
        "ocean",
        "river",
        "pool",
        "pond",
        "canal",
        "fountain"
    };

    for (size_t i = 0; i < sizeof(hints) / sizeof(hints[0]); i++) {
        if (DX12_PathContainsNoCase(name, hints[i])) {
            return qtrue;
        }
    }
    return qfalse;
}

static qboolean DX12_NameSuggestsDepthBias(const char *name)
{
    static const char *const hints[] = {
        "decal",
        "poster",
        "placard",
        "plaque",
        "painting",
        "picture",
        "notice",
        "paper",
        "label",
        "clock",
        "dial",
        "face",
        "sign",
        "overlay",
        "trim",
        "plate",
        "panel"
    };
    for (size_t i = 0; i < sizeof(hints) / sizeof(hints[0]); i++) {
        if (DX12_PathContainsNoCase(name, hints[i])) {
            return qtrue;
        }
    }
    return qfalse;
}

static qboolean DX12_NameSuggestsTwoSided(const char *name)
{
    static const char *const hints[] = {
        "window",
        "glass",
        "lamp",
        "lantern",
        "light",
        "chandelier",
        "sconce",
        "wire",
        "chain",
        "grate",
        "rail",
        "fence",
        "curtain",
        "tree",
        "trees",
        "leaf",
        "leaves",
        "branch",
        "branches",
        "bush",
        "grass",
        "plant",
        "pine",
        "spruce",
        "fir",
        "foliage",
        "needle"
    };
    for (size_t i = 0; i < sizeof(hints) / sizeof(hints[0]); i++) {
        if (DX12_PathContainsNoCase(name, hints[i])) {
            return qtrue;
        }
    }
    return qfalse;
}

static void DX12_ApplyMaterialNameHints(dx12_material_t *material, const char *name)
{
    if (!material || !name) {
        return;
    }
    if (DX12_NameSuggestsDepthBias(name)) {
        material->depthBias = true;
    }
    if (DX12_NameSuggestsTwoSided(name)) {
        material->twoSided = true;
    }
}

static qboolean DX12_IsShaderImageToken(const char *token)
{
    if (!token || !token[0]) {
        return qfalse;
    }
    if (token[0] == '$') {
        return qfalse;
    }
    if (token[0] == '*') {
        return qfalse;
    }
    return qtrue;
}

struct dx12_shader_stage_candidate_t {
    char imageName[DX12_MAX_ASSET_PATH];
    qboolean whiteImage;
    qboolean alphaTest;
    qboolean translucent;
    qboolean depthWrite;
    qboolean depthEqual;
    qboolean envTexGen;
    qboolean forceOpaque;
    qboolean waterReflection;
    float alphaScale;
    dx12_blend_mode_t blendMode;
    int tcGen;
    float tcScaleS;
    float tcScaleT;
    float tcScrollS;
    float tcScrollT;
    float tcRotate;
    float tcOffsetS;
    float tcOffsetT;
    float tcTurbBase;
    float tcTurbAmp;
    float tcTurbPhase;
    float tcTurbFreq;
    float tcStretchBase;
    float tcStretchAmp;
    float tcStretchPhase;
    float tcStretchFreq;
    float colorScale[3];
    qboolean usesGlobalColor;
    float rgbWaveBase;
    float rgbWaveAmp;
    float rgbWavePhase;
    float rgbWaveFreq;
    float alphaTestThreshold;
    int alphaGenMode;
    float alphaGenParams[3];
    int spriteType;
    float spriteScale;
};

static qboolean DX12_ShaderStageHasImage(const dx12_shader_stage_candidate_t *stage)
{
    return (stage && (stage->whiteImage || stage->imageName[0] != '\0')) ? qtrue : qfalse;
}

static qboolean DX12_ShaderStageSameImage(const dx12_shader_stage_candidate_t *a, const dx12_shader_stage_candidate_t *b)
{
    if (!a || !b) {
        return qfalse;
    }
    if (a->whiteImage != b->whiteImage) {
        return qfalse;
    }
    if (a->whiteImage && b->whiteImage) {
        return qtrue;
    }
    return (a->imageName[0] && b->imageName[0] && _stricmp(a->imageName, b->imageName) == 0) ? qtrue : qfalse;
}

static qboolean DX12_ShaderStageShouldLayer(const dx12_shader_stage_candidate_t *stage, const dx12_shader_stage_candidate_t *baseStage)
{
    if (!DX12_ShaderStageHasImage(stage)) {
        return qfalse;
    }
    if (stage->envTexGen && !DX12_IsReflectionImage(stage->imageName)) {
        return qfalse;
    }
    if (baseStage && DX12_ShaderStageSameImage(stage, baseStage) &&
        stage->alphaTest == baseStage->alphaTest &&
        stage->translucent == baseStage->translucent &&
        stage->blendMode == baseStage->blendMode &&
        stage->depthWrite == baseStage->depthWrite &&
        stage->depthEqual == baseStage->depthEqual &&
        stage->alphaScale == baseStage->alphaScale &&
        stage->tcGen == baseStage->tcGen &&
        stage->tcScaleS == baseStage->tcScaleS &&
        stage->tcScaleT == baseStage->tcScaleT &&
        stage->tcScrollS == baseStage->tcScrollS &&
        stage->tcScrollT == baseStage->tcScrollT &&
        stage->tcRotate == baseStage->tcRotate &&
        stage->tcOffsetS == baseStage->tcOffsetS &&
        stage->tcOffsetT == baseStage->tcOffsetT &&
        stage->tcTurbAmp == baseStage->tcTurbAmp &&
        stage->tcStretchAmp == baseStage->tcStretchAmp &&
        stage->colorScale[0] == baseStage->colorScale[0] &&
        stage->colorScale[1] == baseStage->colorScale[1] &&
        stage->colorScale[2] == baseStage->colorScale[2] &&
        stage->usesGlobalColor == baseStage->usesGlobalColor &&
        stage->rgbWaveAmp == baseStage->rgbWaveAmp &&
        stage->alphaTestThreshold == baseStage->alphaTestThreshold &&
        stage->alphaGenMode == baseStage->alphaGenMode) {
        return qfalse;
    }
    if (stage->whiteImage && stage->blendMode == DX12_BLEND_OPAQUE && !stage->alphaTest && !stage->translucent && !stage->forceOpaque) {
        return qfalse;
    }
    return qtrue;
}

static void DX12_AddShaderAliasLayer(dx12_shader_alias_t *alias, const dx12_shader_stage_candidate_t *stage, qboolean depthBias, qboolean twoSided)
{
    if (!alias || !DX12_ShaderStageHasImage(stage) || alias->layerCount >= (int)DX12_MAX_MATERIAL_LAYERS) {
        return;
    }

    dx12_shader_alias_layer_t *layer = &alias->layers[alias->layerCount++];
    *layer = dx12_shader_alias_layer_t();
    layer->whiteImage = stage->whiteImage ? true : false;
    DX12_CopyString(layer->imageName, sizeof(layer->imageName), stage->imageName);
    layer->alphaScale = stage->alphaScale;
    layer->alphaTest = stage->alphaTest ? true : false;
    layer->translucent = (stage->translucent || stage->blendMode != DX12_BLEND_OPAQUE || stage->alphaScale < 0.999f) ? true : false;
    layer->blendMode = stage->blendMode;
    layer->depthWrite = stage->depthWrite ? true : false;
    layer->depthEqual = stage->depthEqual ? true : false;
    layer->depthBias = (depthBias || DX12_NameSuggestsDepthBias(stage->imageName)) ? true : false;
    layer->twoSided = twoSided ? true : false;
    layer->forceOpaque = stage->forceOpaque ? true : false;
    layer->waterReflection = stage->waterReflection ? true : false;
    layer->tcGen = stage->tcGen;
    layer->tcScaleS = stage->tcScaleS;
    layer->tcScaleT = stage->tcScaleT;
    layer->tcScrollS = stage->tcScrollS;
    layer->tcScrollT = stage->tcScrollT;
    layer->tcRotate = stage->tcRotate;
    layer->tcOffsetS = stage->tcOffsetS;
    layer->tcOffsetT = stage->tcOffsetT;
    layer->tcTurbBase = stage->tcTurbBase;
    layer->tcTurbAmp = stage->tcTurbAmp;
    layer->tcTurbPhase = stage->tcTurbPhase;
    layer->tcTurbFreq = stage->tcTurbFreq;
    layer->tcStretchBase = stage->tcStretchBase;
    layer->tcStretchAmp = stage->tcStretchAmp;
    layer->tcStretchPhase = stage->tcStretchPhase;
    layer->tcStretchFreq = stage->tcStretchFreq;
    layer->colorScale[0] = stage->colorScale[0];
    layer->colorScale[1] = stage->colorScale[1];
    layer->colorScale[2] = stage->colorScale[2];
    layer->usesGlobalColor = stage->usesGlobalColor ? true : false;
    layer->rgbWaveBase = stage->rgbWaveBase;
    layer->rgbWaveAmp = stage->rgbWaveAmp;
    layer->rgbWavePhase = stage->rgbWavePhase;
    layer->rgbWaveFreq = stage->rgbWaveFreq;
    layer->alphaTestThreshold = stage->alphaTestThreshold;
    layer->alphaGenMode = stage->alphaGenMode;
    layer->alphaGenParams[0] = stage->alphaGenParams[0];
    layer->alphaGenParams[1] = stage->alphaGenParams[1];
    layer->alphaGenParams[2] = stage->alphaGenParams[2];
    layer->spriteType = stage->spriteType;
    layer->spriteScale = stage->spriteScale;
}

static void DX12_ResetShaderStage(dx12_shader_stage_candidate_t *stage)
{
    if (!stage) {
        return;
    }
    memset(stage, 0, sizeof(*stage));
    stage->alphaScale = 1.0f;
    stage->blendMode = DX12_BLEND_OPAQUE;
    stage->tcGen = 0;
    stage->tcScaleS = 1.0f;
    stage->tcScaleT = 1.0f;
    stage->tcScrollS = 0.0f;
    stage->tcScrollT = 0.0f;
    stage->tcRotate = 0.0f;
    stage->tcOffsetS = 0.0f;
    stage->tcOffsetT = 0.0f;
    stage->tcTurbBase = 0.0f;
    stage->tcTurbAmp = 0.0f;
    stage->tcTurbPhase = 0.0f;
    stage->tcTurbFreq = 0.0f;
    stage->tcStretchBase = 1.0f;
    stage->tcStretchAmp = 0.0f;
    stage->tcStretchPhase = 0.0f;
    stage->tcStretchFreq = 0.0f;
    stage->colorScale[0] = 1.0f;
    stage->colorScale[1] = 1.0f;
    stage->colorScale[2] = 1.0f;
    stage->usesGlobalColor = qfalse;
    stage->rgbWaveBase = 1.0f;
    stage->rgbWaveAmp = 0.0f;
    stage->rgbWavePhase = 0.0f;
    stage->rgbWaveFreq = 0.0f;
    stage->alphaTestThreshold = 0.5f;
    stage->alphaGenMode = 0;
    stage->alphaGenParams[0] = 0.0f;
    stage->alphaGenParams[1] = 0.0f;
    stage->alphaGenParams[2] = 0.0f;
    stage->spriteType = DX12_SPRITE_PARALLEL;
    stage->spriteScale = 1.0f;
}

static void DX12_CopyStageScriptParamsToAlias(dx12_shader_alias_t *alias, const dx12_shader_stage_candidate_t *stage)
{
    if (!alias || !stage) {
        return;
    }
    alias->tcOffsetS = stage->tcOffsetS;
    alias->tcOffsetT = stage->tcOffsetT;
    alias->tcTurbBase = stage->tcTurbBase;
    alias->tcTurbAmp = stage->tcTurbAmp;
    alias->tcTurbPhase = stage->tcTurbPhase;
    alias->tcTurbFreq = stage->tcTurbFreq;
    alias->tcStretchBase = stage->tcStretchBase;
    alias->tcStretchAmp = stage->tcStretchAmp;
    alias->tcStretchPhase = stage->tcStretchPhase;
    alias->tcStretchFreq = stage->tcStretchFreq;
    alias->colorScale[0] = stage->colorScale[0];
    alias->colorScale[1] = stage->colorScale[1];
    alias->colorScale[2] = stage->colorScale[2];
    alias->usesGlobalColor = stage->usesGlobalColor ? true : false;
    alias->rgbWaveBase = stage->rgbWaveBase;
    alias->rgbWaveAmp = stage->rgbWaveAmp;
    alias->rgbWavePhase = stage->rgbWavePhase;
    alias->rgbWaveFreq = stage->rgbWaveFreq;
    alias->alphaTestThreshold = stage->alphaTestThreshold;
    alias->alphaGenMode = stage->alphaGenMode;
    alias->alphaGenParams[0] = stage->alphaGenParams[0];
    alias->alphaGenParams[1] = stage->alphaGenParams[1];
    alias->alphaGenParams[2] = stage->alphaGenParams[2];
    alias->waterReflection = stage->waterReflection ? true : false;
}

static void DX12_ApplyAliasScriptParamsToMaterial(dx12_material_t *material, const dx12_shader_alias_t *alias)
{
    if (!material || !alias) {
        return;
    }
    material->tcOffsetS = alias->tcOffsetS;
    material->tcOffsetT = alias->tcOffsetT;
    material->tcTurbBase = alias->tcTurbBase;
    material->tcTurbAmp = alias->tcTurbAmp;
    material->tcTurbPhase = alias->tcTurbPhase;
    material->tcTurbFreq = alias->tcTurbFreq;
    material->tcStretchBase = alias->tcStretchBase;
    material->tcStretchAmp = alias->tcStretchAmp;
    material->tcStretchPhase = alias->tcStretchPhase;
    material->tcStretchFreq = alias->tcStretchFreq;
    material->colorScale[0] = alias->colorScale[0];
    material->colorScale[1] = alias->colorScale[1];
    material->colorScale[2] = alias->colorScale[2];
    material->usesGlobalColor = alias->usesGlobalColor;
    material->rgbWaveBase = alias->rgbWaveBase;
    material->rgbWaveAmp = alias->rgbWaveAmp;
    material->rgbWavePhase = alias->rgbWavePhase;
    material->rgbWaveFreq = alias->rgbWaveFreq;
    material->alphaTestThreshold = alias->alphaTestThreshold;
    material->alphaGenMode = alias->alphaGenMode;
    material->alphaGenParams[0] = alias->alphaGenParams[0];
    material->alphaGenParams[1] = alias->alphaGenParams[1];
    material->alphaGenParams[2] = alias->alphaGenParams[2];
    material->waterReflection = alias->waterReflection;
}

static void DX12_ApplyLayerScriptParamsToMaterial(dx12_material_t *material, const dx12_shader_alias_layer_t *layer)
{
    if (!material || !layer) {
        return;
    }
    material->tcOffsetS = layer->tcOffsetS;
    material->tcOffsetT = layer->tcOffsetT;
    material->tcTurbBase = layer->tcTurbBase;
    material->tcTurbAmp = layer->tcTurbAmp;
    material->tcTurbPhase = layer->tcTurbPhase;
    material->tcTurbFreq = layer->tcTurbFreq;
    material->tcStretchBase = layer->tcStretchBase;
    material->tcStretchAmp = layer->tcStretchAmp;
    material->tcStretchPhase = layer->tcStretchPhase;
    material->tcStretchFreq = layer->tcStretchFreq;
    material->colorScale[0] = layer->colorScale[0];
    material->colorScale[1] = layer->colorScale[1];
    material->colorScale[2] = layer->colorScale[2];
    material->usesGlobalColor = layer->usesGlobalColor;
    material->rgbWaveBase = layer->rgbWaveBase;
    material->rgbWaveAmp = layer->rgbWaveAmp;
    material->rgbWavePhase = layer->rgbWavePhase;
    material->rgbWaveFreq = layer->rgbWaveFreq;
    material->alphaTestThreshold = layer->alphaTestThreshold;
    material->alphaGenMode = layer->alphaGenMode;
    material->alphaGenParams[0] = layer->alphaGenParams[0];
    material->alphaGenParams[1] = layer->alphaGenParams[1];
    material->alphaGenParams[2] = layer->alphaGenParams[2];
    material->waterReflection = layer->waterReflection;
}

static void DX12_SetShaderStageImage(dx12_shader_stage_candidate_t *stage, const char *imageName)
{
    if (!stage || !imageName || !imageName[0]) {
        return;
    }
    if (_stricmp(imageName, "$whiteimage") == 0 || _stricmp(imageName, "*white") == 0) {
        stage->whiteImage = qtrue;
        return;
    }
    if (!DX12_IsShaderImageToken(imageName)) {
        return;
    }

    if (stage->imageName[0] == '\0' ||
        (DX12_IsReflectionImage(stage->imageName) && !DX12_IsReflectionImage(imageName))) {
        DX12_CopyString(stage->imageName, sizeof(stage->imageName), imageName);
    }
}

static int DX12_ShaderStageScore(const dx12_shader_stage_candidate_t *stage, const char *editorImage)
{
    if (!stage || (!stage->whiteImage && stage->imageName[0] == '\0')) {
        return -1000000;
    }

    int score = 0;
    if (stage->envTexGen) {
        score -= 8;
    } else {
        score += 4;
    }
    if (stage->depthWrite) {
        score += 6;
    }
    if (stage->alphaTest) {
        score += 4;
    }
    if (stage->blendMode == DX12_BLEND_OPAQUE) {
        score += 3;
    } else if (stage->alphaTest) {
        score += 1;
    } else if (stage->blendMode == DX12_BLEND_ADDITIVE || stage->blendMode == DX12_BLEND_FILTER) {
        score -= 3;
    } else {
        score -= 1;
    }
    if (DX12_IsReflectionImage(stage->imageName)) {
        score -= 6;
    }
    if (editorImage && editorImage[0] && stage->imageName[0] && _stricmp(stage->imageName, editorImage) == 0) {
        score += 2;
    }
    if (stage->whiteImage) {
        score -= 4;
    }
    return score;
}

static void DX12_ChooseShaderStage(dx12_shader_stage_candidate_t *bestStage, int *bestScore, const dx12_shader_stage_candidate_t *stage, const char *editorImage)
{
    const int score = DX12_ShaderStageScore(stage, editorImage);
    if (!bestStage || !bestScore || score <= *bestScore) {
        return;
    }

    *bestStage = *stage;
    *bestScore = score;
}

static void DX12_ParseShaderBlock(const char *shaderName, char **data)
{
    char token[DX12_SHADER_TOKEN_SIZE];
    char value[DX12_SHADER_TOKEN_SIZE];
    char editorImage[DX12_MAX_ASSET_PATH] = "";
    char skyEnvBase[DX12_MAX_ASSET_PATH] = "";
    qboolean depthBias = qfalse;
    qboolean twoSided = qfalse;
    static dx12_shader_stage_candidate_t currentStage;
    static dx12_shader_stage_candidate_t bestStage;
    static dx12_shader_stage_candidate_t stages[16];
    int stageCount = 0;
    int bestStageIndex = -1;
    int bestScore = -1000000;
    int depth = 1;
    qboolean inStage = qfalse;
    qboolean waterSurface = DX12_NameSuggestsWater(shaderName);
    int shaderSpriteType = DX12_SPRITE_PARALLEL;
    float shaderSpriteScale = 1.0f;

    DX12_ResetShaderStage(&currentStage);
    DX12_ResetShaderStage(&bestStage);

    while (depth > 0 && DX12_ParseToken(data, token, sizeof(token))) {
        if (strcmp(token, "{") == 0) {
            if (depth == 1) {
                DX12_ResetShaderStage(&currentStage);
                currentStage.spriteType = shaderSpriteType;
                currentStage.spriteScale = shaderSpriteScale;
                inStage = qtrue;
            }
            depth++;
            continue;
        }
        if (strcmp(token, "}") == 0) {
            if (depth == 2 && inStage) {
                const int stageScore = DX12_ShaderStageScore(&currentStage, editorImage);
                if (DX12_ShaderStageHasImage(&currentStage) && stageCount < (int)(sizeof(stages) / sizeof(stages[0]))) {
                    stages[stageCount] = currentStage;
                    if (stageScore > bestScore) {
                        bestStage = currentStage;
                        bestScore = stageScore;
                        bestStageIndex = stageCount;
                    }
                    stageCount++;
                } else {
                    DX12_ChooseShaderStage(&bestStage, &bestScore, &currentStage, editorImage);
                }
                DX12_ResetShaderStage(&currentStage);
                inStage = qfalse;
            }
            depth--;
            continue;
        }

        if (_stricmp(token, "map") == 0 || _strnicmp(token, "clampmap", 8) == 0) {
            if (DX12_ParseToken(data, value, sizeof(value))) {
                if (inStage) {
                    DX12_SetShaderStageImage(&currentStage, value);
                }
            }
        } else if (_stricmp(token, "qer_editorimage") == 0) {
            if (DX12_ParseToken(data, value, sizeof(value)) && DX12_IsShaderImageToken(value) && editorImage[0] == '\0') {
                DX12_CopyString(editorImage, sizeof(editorImage), value);
            }
        } else if (_stricmp(token, "animmap") == 0 || _stricmp(token, "animmaponce") == 0 || _stricmp(token, "animmapphase") == 0) {
            if (DX12_ParseToken(data, value, sizeof(value))) {
                if (DX12_IsNumberToken(value)) {
                    if (_stricmp(token, "animmapphase") == 0) {
                        DX12_ParseToken(data, value, sizeof(value));
                    }
                    DX12_ParseToken(data, value, sizeof(value));
                }
                if (inStage) {
                    DX12_SetShaderStageImage(&currentStage, value);
                }
            }
        } else if (_stricmp(token, "nextbundle") == 0) {
            continue;
        } else if (_stricmp(token, "rgbgen") == 0) {
            if (DX12_ParseToken(data, value, sizeof(value)) && inStage) {
                if (_stricmp(value, "constant") == 0 || _stricmp(value, "const") == 0) {
                    char value2[DX12_SHADER_TOKEN_SIZE] = "";
                    char value3[DX12_SHADER_TOKEN_SIZE] = "";
                    if (DX12_ParseToken(data, value, sizeof(value)) &&
                        DX12_ParseToken(data, value2, sizeof(value2)) &&
                        DX12_ParseToken(data, value3, sizeof(value3))) {
                        currentStage.colorScale[0] = (float)atof(value);
                        currentStage.colorScale[1] = (float)atof(value2);
                        currentStage.colorScale[2] = (float)atof(value3);
                    }
                } else if (_stricmp(value, "wave") == 0) {
                    char waveFunc[DX12_SHADER_TOKEN_SIZE] = "";
                    char base[DX12_SHADER_TOKEN_SIZE] = "";
                    char amp[DX12_SHADER_TOKEN_SIZE] = "";
                    char phase[DX12_SHADER_TOKEN_SIZE] = "";
                    char freq[DX12_SHADER_TOKEN_SIZE] = "";
                    if (DX12_ParseToken(data, waveFunc, sizeof(waveFunc)) &&
                        DX12_ParseToken(data, base, sizeof(base)) &&
                        DX12_ParseToken(data, amp, sizeof(amp)) &&
                        DX12_ParseToken(data, phase, sizeof(phase)) &&
                        DX12_ParseToken(data, freq, sizeof(freq))) {
                        currentStage.rgbWaveBase = (float)atof(base);
                        currentStage.rgbWaveAmp = (float)atof(amp);
                        currentStage.rgbWavePhase = (float)atof(phase);
                        currentStage.rgbWaveFreq = (float)atof(freq);
                    }
                } else if (_stricmp(value, "global") == 0) {
                    currentStage.usesGlobalColor = qtrue;
                }
            }
        } else if (_stricmp(token, "alphagen") == 0) {
            if (DX12_ParseToken(data, value, sizeof(value))) {
                if (_stricmp(value, "constant") == 0 || _stricmp(value, "const") == 0) {
                    if (DX12_ParseToken(data, value, sizeof(value))) {
                        float alphaScale = (float)atof(value);
                        if (alphaScale < 0.0f) {
                            alphaScale = 0.0f;
                        } else if (alphaScale > 1.0f) {
                            alphaScale = 1.0f;
                        }
                        if (inStage) {
                            currentStage.alphaScale = alphaScale;
                            if (alphaScale < 0.999f) {
                                currentStage.translucent = qtrue;
                                if (currentStage.blendMode == DX12_BLEND_OPAQUE) {
                                    currentStage.blendMode = DX12_BLEND_ALPHA;
                                }
                            }
                        }
                    }
                } else if (_stricmp(value, "distfade") == 0 || _stricmp(value, "oneminusdistfade") == 0) {
                    const qboolean oneMinusDist = (_stricmp(value, "oneminusdistfade") == 0) ? qtrue : qfalse;
                    char value2[DX12_SHADER_TOKEN_SIZE] = "";
                    if (DX12_ParseToken(data, value, sizeof(value)) && DX12_ParseToken(data, value2, sizeof(value2)) && inStage) {
                        currentStage.alphaGenMode = oneMinusDist ? DX12_SHADER_ALPHA_ONE_MINUS_DIST_FADE : DX12_SHADER_ALPHA_DIST_FADE;
                        currentStage.alphaGenParams[0] = (float)atof(value);
                        currentStage.alphaGenParams[1] = (float)atof(value2);
                        if (currentStage.blendMode != DX12_BLEND_OPAQUE) {
                            currentStage.translucent = qtrue;
                        }
                    }
                } else if (_stricmp(value, "dot") == 0 || _stricmp(value, "oneminusdot") == 0) {
                    const qboolean oneMinusDot = (_stricmp(value, "oneminusdot") == 0) ? qtrue : qfalse;
                    char value2[DX12_SHADER_TOKEN_SIZE] = "";
                    if (DX12_ParseToken(data, value, sizeof(value)) && DX12_ParseToken(data, value2, sizeof(value2)) && inStage) {
                        currentStage.alphaGenMode = oneMinusDot ? DX12_SHADER_ALPHA_ONE_MINUS_DOT : DX12_SHADER_ALPHA_DOT;
                        currentStage.alphaGenParams[0] = (float)atof(value);
                        currentStage.alphaGenParams[1] = (float)atof(value2);
                        if (currentStage.blendMode != DX12_BLEND_OPAQUE) {
                            currentStage.translucent = qtrue;
                        }
                    }
                } else if (_stricmp(value, "tcoord") == 0 || _stricmp(value, "scoord") == 0) {
                    const qboolean sCoord = (_stricmp(value, "scoord") == 0) ? qtrue : qfalse;
                    char value2[DX12_SHADER_TOKEN_SIZE] = "";
                    if (DX12_ParseToken(data, value, sizeof(value)) && DX12_ParseToken(data, value2, sizeof(value2)) && inStage) {
                        currentStage.alphaGenMode = sCoord ? DX12_SHADER_ALPHA_SCOORD : DX12_SHADER_ALPHA_TCOORD;
                        currentStage.alphaGenParams[0] = (float)atof(value);
                        currentStage.alphaGenParams[1] = (float)atof(value2);
                        if (currentStage.blendMode != DX12_BLEND_OPAQUE) {
                            currentStage.translucent = qtrue;
                        }
                    }
                } else if (inStage && currentStage.blendMode != DX12_BLEND_OPAQUE) {
                    currentStage.translucent = qtrue;
                }
            }
        } else if (_stricmp(token, "alphafunc") == 0 || _stricmp(token, "alpahfunc") == 0) {
            if (DX12_ParseToken(data, value, sizeof(value))) {
                if (inStage) {
                    currentStage.alphaTest = qtrue;
                    currentStage.alphaTestThreshold = (_stricmp(value, "gt0") == 0) ? 0.001f : 0.5f;
                }
            }
        } else if (_stricmp(token, "blendfunc") == 0) {
            char dstBlend[DX12_SHADER_TOKEN_SIZE] = "";
            if (DX12_ParseToken(data, value, sizeof(value))) {
                if (!DX12_TokenEquals(value, "blend") &&
                    !DX12_TokenEquals(value, "add") &&
                    !DX12_TokenEquals(value, "filter") &&
                    !DX12_TokenEquals(value, "alphaadd")) {
                    DX12_ParseToken(data, dstBlend, sizeof(dstBlend));
                }

                if (inStage) {
                    dx12_blend_mode_t parsedBlend = DX12_BlendModeForTokens(value, dstBlend);
                    if (parsedBlend != DX12_BLEND_OPAQUE) {
                        currentStage.blendMode = parsedBlend;
                        currentStage.translucent = qtrue;
                    }
                }
            }
        } else if (_stricmp(token, "depthWrite") == 0) {
            if (inStage) {
                currentStage.depthWrite = qtrue;
            }
        } else if (_stricmp(token, "depthmask") == 0) {
            if (inStage) {
                currentStage.depthWrite = qtrue;
            }
        } else if (_stricmp(token, "nodepthwrite") == 0 || _stricmp(token, "nodepthmask") == 0) {
            if (inStage) {
                currentStage.depthWrite = qfalse;
            }
        } else if (_stricmp(token, "depthfunc") == 0) {
            if (DX12_ParseToken(data, value, sizeof(value)) && inStage) {
                currentStage.depthEqual = (_stricmp(value, "equal") == 0) ? qtrue : qfalse;
            }
        } else if (_stricmp(token, "tcgen") == 0 || _stricmp(token, "texgen") == 0) {
            if (DX12_ParseToken(data, value, sizeof(value)) && inStage) {
                if (_stricmp(value, "environment") == 0 ||
                    _stricmp(value, "environmentmodel") == 0 ||
                    _stricmp(value, "sunreflection") == 0) {
                    currentStage.envTexGen = qtrue;
                    currentStage.tcGen = 1;
                }
            }
        } else if (_stricmp(token, "tcmod") == 0) {
            if (DX12_ParseToken(data, value, sizeof(value)) && inStage) {
                if (_stricmp(value, "scale") == 0) {
                    char value2[DX12_SHADER_TOKEN_SIZE] = "";
                    if (DX12_ParseToken(data, value, sizeof(value)) && DX12_ParseToken(data, value2, sizeof(value2))) {
                        currentStage.tcScaleS *= (float)atof(value);
                        currentStage.tcScaleT *= (float)atof(value2);
                    }
                } else if (_stricmp(value, "scroll") == 0) {
                    char value2[DX12_SHADER_TOKEN_SIZE] = "";
                    if (DX12_ParseToken(data, value, sizeof(value)) && DX12_ParseToken(data, value2, sizeof(value2))) {
                        currentStage.tcScrollS += (float)atof(value);
                        currentStage.tcScrollT += (float)atof(value2);
                    }
                } else if (_stricmp(value, "rotate") == 0) {
                    if (DX12_ParseToken(data, value, sizeof(value))) {
                        currentStage.tcRotate = (float)atof(value);
                    }
                } else if (_stricmp(value, "offset") == 0) {
                    char value2[DX12_SHADER_TOKEN_SIZE] = "";
                    if (DX12_ParseToken(data, value, sizeof(value)) && DX12_ParseToken(data, value2, sizeof(value2))) {
                        currentStage.tcOffsetS += (float)atof(value);
                        currentStage.tcOffsetT += (float)atof(value2);
                    }
                } else if (_stricmp(value, "turb") == 0) {
                    char amp[DX12_SHADER_TOKEN_SIZE] = "";
                    char phase[DX12_SHADER_TOKEN_SIZE] = "";
                    char freq[DX12_SHADER_TOKEN_SIZE] = "";
                    if (DX12_ParseToken(data, value, sizeof(value)) &&
                        DX12_ParseToken(data, amp, sizeof(amp)) &&
                        DX12_ParseToken(data, phase, sizeof(phase)) &&
                        DX12_ParseToken(data, freq, sizeof(freq))) {
                        currentStage.tcTurbBase = (float)atof(value);
                        currentStage.tcTurbAmp = (float)atof(amp);
                        currentStage.tcTurbPhase = (float)atof(phase);
                        currentStage.tcTurbFreq = (float)atof(freq);
                    }
                } else if (_stricmp(value, "wavetrant") == 0) {
                    char waveFunc[DX12_SHADER_TOKEN_SIZE] = "";
                    char base[DX12_SHADER_TOKEN_SIZE] = "";
                    char amp[DX12_SHADER_TOKEN_SIZE] = "";
                    char phase[DX12_SHADER_TOKEN_SIZE] = "";
                    char freq[DX12_SHADER_TOKEN_SIZE] = "";
                    if (DX12_ParseToken(data, waveFunc, sizeof(waveFunc)) &&
                        DX12_ParseToken(data, base, sizeof(base)) &&
                        DX12_ParseToken(data, amp, sizeof(amp)) &&
                        DX12_ParseToken(data, phase, sizeof(phase)) &&
                        DX12_ParseToken(data, freq, sizeof(freq))) {
                        currentStage.tcTurbBase = (float)atof(base);
                        currentStage.tcTurbAmp = (float)atof(amp);
                        currentStage.tcTurbPhase = (float)atof(phase);
                        currentStage.tcTurbFreq = (float)atof(freq);
                    }
                } else if (_stricmp(value, "bulge") == 0) {
                    char width[DX12_SHADER_TOKEN_SIZE] = "";
                    char height[DX12_SHADER_TOKEN_SIZE] = "";
                    char speed[DX12_SHADER_TOKEN_SIZE] = "";
                    char phase[DX12_SHADER_TOKEN_SIZE] = "";
                    if (DX12_ParseToken(data, width, sizeof(width)) &&
                        DX12_ParseToken(data, height, sizeof(height)) &&
                        DX12_ParseToken(data, speed, sizeof(speed)) &&
                        DX12_ParseToken(data, phase, sizeof(phase))) {
                        currentStage.tcTurbBase = 0.0f;
                        currentStage.tcTurbAmp = (float)atof(height);
                        currentStage.tcTurbPhase = (float)atof(phase);
                        currentStage.tcTurbFreq = (float)atof(speed);
                    }
                } else if (_stricmp(value, "stretch") == 0) {
                    char waveFunc[DX12_SHADER_TOKEN_SIZE] = "";
                    char base[DX12_SHADER_TOKEN_SIZE] = "";
                    char amp[DX12_SHADER_TOKEN_SIZE] = "";
                    char phase[DX12_SHADER_TOKEN_SIZE] = "";
                    char freq[DX12_SHADER_TOKEN_SIZE] = "";
                    if (DX12_ParseToken(data, waveFunc, sizeof(waveFunc)) &&
                        DX12_ParseToken(data, base, sizeof(base)) &&
                        DX12_ParseToken(data, amp, sizeof(amp)) &&
                        DX12_ParseToken(data, phase, sizeof(phase)) &&
                        DX12_ParseToken(data, freq, sizeof(freq))) {
                        currentStage.tcStretchBase = (float)atof(base);
                        currentStage.tcStretchAmp = (float)atof(amp);
                        currentStage.tcStretchPhase = (float)atof(phase);
                        currentStage.tcStretchFreq = (float)atof(freq);
                    }
                } else if (_stricmp(value, "parallax") == 0) {
                    char value2[DX12_SHADER_TOKEN_SIZE] = "";
                    DX12_ParseToken(data, value, sizeof(value));
                    DX12_ParseToken(data, value2, sizeof(value2));
                }
            }
        } else if (_stricmp(token, "surfaceparm") == 0) {
            if (DX12_ParseToken(data, value, sizeof(value))) {
                if (_stricmp(value, "water") == 0 || _stricmp(value, "liquid") == 0) {
                    waterSurface = qtrue;
                }
            }
        } else if (_stricmp(token, "spritegen") == 0) {
            if (DX12_ParseToken(data, value, sizeof(value))) {
                shaderSpriteType = DX12_SpriteTypeForToken(value);
                if (inStage) {
                    currentStage.spriteType = shaderSpriteType;
                }
            }
        } else if (_stricmp(token, "spritescale") == 0) {
            if (DX12_ParseToken(data, value, sizeof(value))) {
                shaderSpriteScale = (float)atof(value);
                if (shaderSpriteScale <= 0.0f) {
                    shaderSpriteScale = 1.0f;
                }
                if (inStage) {
                    currentStage.spriteScale = shaderSpriteScale;
                }
            }
        } else if (_stricmp(token, "cull") == 0) {
            if (DX12_ParseToken(data, value, sizeof(value))) {
                if (_stricmp(value, "none") == 0 || _stricmp(value, "twosided") == 0 || _stricmp(value, "twoSided") == 0 ||
                    _stricmp(value, "disable") == 0 || _stricmp(value, "disabled") == 0) {
                    twoSided = qtrue;
                }
            }
        } else if (_stricmp(token, "polygonOffset") == 0 || _stricmp(token, "polyoffset") == 0) {
            depthBias = qtrue;
        } else if (_stricmp(token, "skyParms") == 0 || _stricmp(token, "skyparms") == 0) {
            if (DX12_ParseToken(data, value, sizeof(value)) && value[0] && strcmp(value, "-") != 0) {
                DX12_CopyString(skyEnvBase, sizeof(skyEnvBase), value);
            }
        }
    }

    if (bestScore <= -1000000 && editorImage[0] != '\0') {
        DX12_CopyString(bestStage.imageName, sizeof(bestStage.imageName), editorImage);
        bestStage.alphaScale = 1.0f;
        bestStage.blendMode = DX12_BLEND_OPAQUE;
        bestScore = 0;
    }

    for (int i = 0; i < stageCount; i++) {
        stages[i].waterReflection =
            (waterSurface && (stages[i].envTexGen || DX12_IsReflectionImage(stages[i].imageName))) ? qtrue : qfalse;
        stages[i].spriteType = shaderSpriteType;
        stages[i].spriteScale = shaderSpriteScale;
    }

    if (bestStageIndex >= 0 && bestStageIndex < stageCount) {
        bestStage = stages[bestStageIndex];
    } else {
        bestStage.waterReflection =
            (waterSurface && (bestStage.envTexGen || DX12_IsReflectionImage(bestStage.imageName))) ? qtrue : qfalse;
        bestStage.spriteType = shaderSpriteType;
        bestStage.spriteScale = shaderSpriteScale;
    }

    // A water reflection must remain an overlay. If an unusual script scores it as
    // the base stage, prefer any regular water stage so the reflection can draw last.
    if (bestStage.waterReflection) {
        int nonReflectionScore = -1000000;
        for (int i = 0; i < stageCount; i++) {
            if (stages[i].waterReflection) {
                continue;
            }
            const int stageScore = DX12_ShaderStageScore(&stages[i], editorImage);
            if (stageScore > nonReflectionScore) {
                bestStage = stages[i];
                bestStageIndex = i;
                nonReflectionScore = stageScore;
            }
        }
    }

    if (bestStage.whiteImage && bestStage.imageName[0] == '\0' && editorImage[0] != '\0') {
        bestStage.whiteImage = qfalse;
        DX12_CopyString(bestStage.imageName, sizeof(bestStage.imageName), editorImage);
    }

    const qboolean baseStageForceOpaque =
        (!bestStage.forceOpaque &&
         !bestStage.alphaTest &&
         !bestStage.translucent &&
         bestStage.blendMode == DX12_BLEND_OPAQUE &&
         (bestStage.whiteImage || bestStage.imageName[0] != '\0')) ? qtrue : qfalse;

    dx12_shader_alias_t *alias = DX12_AddShaderAlias(
        shaderName,
        bestStage.imageName,
        skyEnvBase,
        bestStage.whiteImage && bestStage.imageName[0] == '\0',
        bestStage.alphaScale,
        bestStage.alphaTest,
        bestStage.translucent,
        bestStage.blendMode,
        bestStage.depthWrite,
        bestStage.depthEqual,
        depthBias,
        twoSided,
        (bestStage.forceOpaque || baseStageForceOpaque) ? qtrue : qfalse,
        bestStage.tcGen,
        bestStage.tcScaleS,
        bestStage.tcScaleT,
        bestStage.tcScrollS,
        bestStage.tcScrollT,
        bestStage.tcRotate,
        bestStage.spriteType,
        bestStage.spriteScale);

    if (alias) {
        DX12_CopyStageScriptParamsToAlias(alias, &bestStage);
        for (int i = 0; i < stageCount; i++) {
            if (i == bestStageIndex) {
                continue;
            }
            if (DX12_ShaderStageShouldLayer(&stages[i], &bestStage)) {
                DX12_AddShaderAliasLayer(alias, &stages[i], depthBias, twoSided);
            }
        }
    }
}

static void DX12_ParseShaderText(char *text)
{
    char *parse = text;
    char token[DX12_SHADER_TOKEN_SIZE];
    char next[DX12_SHADER_TOKEN_SIZE];

    while (DX12_ParseToken(&parse, token, sizeof(token))) {
        if (strcmp(token, "{") == 0 || strcmp(token, "}") == 0) {
            continue;
        }

        if (!DX12_ParseToken(&parse, next, sizeof(next))) {
            break;
        }

        if (strcmp(next, "{") != 0) {
            continue;
        }

        DX12_ParseShaderBlock(token, &parse);
    }
}

static void DX12_LoadShaderAliases()
{
    if (dx12_shaderAliasesLoaded) {
        return;
    }
    dx12_shaderAliasesLoaded = true;

    static const char *shaderRoots[] = { "scripts", "textures" };
    for (size_t root = 0; root < sizeof(shaderRoots) / sizeof(shaderRoots[0]); root++) {
        int numShaderFiles = 0;
        char **shaderFiles = ri.FS_ListFiles(shaderRoots[root], ".shader", &numShaderFiles);
        if (!shaderFiles || numShaderFiles <= 0) {
            if (shaderFiles) {
                ri.FS_FreeFileList(shaderFiles);
            }
            continue;
        }

        for (int i = 0; i < numShaderFiles; i++) {
            char filename[DX12_MAX_ASSET_PATH];
            void *fileBuffer = NULL;
            long fileLength;

            snprintf(filename, sizeof(filename), "%s/%s", shaderRoots[root], shaderFiles[i]);
            fileLength = ri.FS_ReadFile(filename, &fileBuffer);
            if (fileLength > 0 && fileBuffer) {
                char *text = (char *)ri.Malloc((int)fileLength + 1);
                if (text) {
                    memcpy(text, fileBuffer, (size_t)fileLength);
                    text[fileLength] = '\0';
                    DX12_ParseShaderText(text);
                    ri.Free(text);
                }
            }
            if (fileBuffer) {
                ri.FS_FreeFile(fileBuffer);
            }
        }

        ri.FS_FreeFileList(shaderFiles);
    }
    ri.Printf(PRINT_DEVELOPER, "DX12: loaded %u lightweight shader aliases\n", dx12_numShaderAliases);
}

static const dx12_shader_alias_t *DX12_FindShaderAlias(const char *name)
{
    DX12_LoadShaderAliases();

    for (UINT i = 0; i < dx12_numShaderAliases; i++) {
        if (dx12_shaderAliases[i].used && _stricmp(dx12_shaderAliases[i].name, name) == 0) {
            return &dx12_shaderAliases[i];
        }
    }

    return NULL;
}

const char *DX12_SkyEnvBaseForShader(const char *shaderName)
{
    const dx12_shader_alias_t *alias = DX12_FindShaderAlias(shaderName);
    return alias ? alias->skyEnvBase : "";
}

void DX12_ResetShaderAliases()
{
    for (UINT i = 0; i < dx12_numShaderAliases && i < DX12_MAX_SHADER_ALIASES; i++) {
        dx12_shaderAliases[i] = dx12_shader_alias_t();
    }
    dx12_numShaderAliases = 0;
    dx12_shaderAliasesLoaded = false;
}

static qboolean DX12_LoadImageExact(const char *name, byte **pic, int *width, int *height, qboolean *loadedFromDDS)
{
    const char *ext;
    qboolean ok = qfalse;

    *pic = NULL;
    *width = 0;
    *height = 0;
    if (loadedFromDDS) {
        *loadedFromDDS = qfalse;
    }

    if (!name || !name[0]) {
        return qfalse;
    }

    ext = strrchr(name, '.');
    if (!ext) {
        return qfalse;
    }

    if (_stricmp(ext, ".dds") == 0) {
        ok = DX12_LoadDDSImage(name, pic, width, height);
        if (ok && loadedFromDDS) {
            *loadedFromDDS = qtrue;
        }
        return ok;
    } else if (_stricmp(ext, ".tga") == 0) {
        R_LoadTGA(name, pic, width, height);
    } else if (_stricmp(ext, ".png") == 0) {
        R_LoadPNG(name, pic, width, height);
    } else if (_stricmp(ext, ".jpg") == 0 || _stricmp(ext, ".jpeg") == 0) {
        R_LoadJPG(name, pic, width, height);
    } else if (_stricmp(ext, ".pcx") == 0) {
        R_LoadPCX(name, pic, width, height);
    } else if (_stricmp(ext, ".bmp") == 0) {
        R_LoadBMP(name, pic, width, height);
    }

    ok = (*pic && *width > 0 && *height > 0) ? qtrue : qfalse;
    return ok;
}

static unsigned int DX12_FourCC(const char *fourcc)
{
    return ((unsigned int)(byte)fourcc[0]) |
           ((unsigned int)(byte)fourcc[1] << 8) |
           ((unsigned int)(byte)fourcc[2] << 16) |
           ((unsigned int)(byte)fourcc[3] << 24);
}

static byte DX12_Expand5To8(unsigned int v)
{
    return (byte)((v << 3) | (v >> 2));
}

static byte DX12_Expand6To8(unsigned int v)
{
    return (byte)((v << 2) | (v >> 4));
}

static void DX12_DecodeDxtColor(unsigned short c, byte out[4])
{
    out[0] = DX12_Expand5To8((c >> 11) & 31);
    out[1] = DX12_Expand6To8((c >> 5) & 63);
    out[2] = DX12_Expand5To8(c & 31);
    out[3] = 255;
}

static unsigned short DX12_ReadLE16(const byte *p)
{
    return (unsigned short)(p[0] | (p[1] << 8));
}

static unsigned int DX12_ReadLE32(const byte *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) | ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static void DX12_WriteBlockPixel(byte *rgba, int width, int height, int x, int y, const byte color[4])
{
    if (x < 0 || y < 0 || x >= width || y >= height) {
        return;
    }
    byte *dst = rgba + ((size_t)y * (size_t)width + (size_t)x) * 4u;
    dst[0] = color[0];
    dst[1] = color[1];
    dst[2] = color[2];
    dst[3] = color[3];
}

static void DX12_DecodeDxtColorBlock(const byte *block, byte *rgba, int width, int height, int bx, int by, const byte *explicitAlpha)
{
    byte colors[4][4];
    const unsigned short c0 = DX12_ReadLE16(block + 0);
    const unsigned short c1 = DX12_ReadLE16(block + 2);
    const unsigned int bits = DX12_ReadLE32(block + 4);

    DX12_DecodeDxtColor(c0, colors[0]);
    DX12_DecodeDxtColor(c1, colors[1]);
    if (c0 > c1 || explicitAlpha) {
        for (int i = 0; i < 3; i++) {
            colors[2][i] = (byte)((2 * colors[0][i] + colors[1][i] + 1) / 3);
            colors[3][i] = (byte)((colors[0][i] + 2 * colors[1][i] + 1) / 3);
        }
        colors[2][3] = colors[3][3] = 255;
    } else {
        for (int i = 0; i < 3; i++) {
            colors[2][i] = (byte)((colors[0][i] + colors[1][i] + 1) >> 1);
        }
        colors[2][3] = 255;
        colors[3][0] = colors[3][1] = colors[3][2] = 0;
        colors[3][3] = 0;
    }

    for (int py = 0; py < 4; py++) {
        for (int px = 0; px < 4; px++) {
            byte color[4];
            const unsigned int index = (bits >> (2 * (py * 4 + px))) & 3u;
            memcpy(color, colors[index], sizeof(color));
            if (explicitAlpha) {
                color[3] = explicitAlpha[py * 4 + px];
            }
            DX12_WriteBlockPixel(rgba, width, height, bx + px, by + py, color);
        }
    }
}

static qboolean DX12_DecodeDxt1(const byte *src, size_t srcSize, byte *rgba, int width, int height)
{
    const int blocksX = (width + 3) / 4;
    const int blocksY = (height + 3) / 4;
    const size_t needed = (size_t)blocksX * (size_t)blocksY * 8u;
    if (srcSize < needed) {
        return qfalse;
    }
    for (int y = 0; y < blocksY; y++) {
        for (int x = 0; x < blocksX; x++) {
            const byte *block = src + ((size_t)y * (size_t)blocksX + (size_t)x) * 8u;
            DX12_DecodeDxtColorBlock(block, rgba, width, height, x * 4, y * 4, NULL);
        }
    }
    return qtrue;
}

static qboolean DX12_DecodeDxt3(const byte *src, size_t srcSize, byte *rgba, int width, int height)
{
    const int blocksX = (width + 3) / 4;
    const int blocksY = (height + 3) / 4;
    const size_t needed = (size_t)blocksX * (size_t)blocksY * 16u;
    if (srcSize < needed) {
        return qfalse;
    }
    for (int y = 0; y < blocksY; y++) {
        for (int x = 0; x < blocksX; x++) {
            byte alpha[16];
            const byte *block = src + ((size_t)y * (size_t)blocksX + (size_t)x) * 16u;
            for (int i = 0; i < 16; i++) {
                const byte nibble = (i & 1) ? (block[i >> 1] >> 4) : (block[i >> 1] & 15);
                alpha[i] = (byte)(nibble * 17);
            }
            DX12_DecodeDxtColorBlock(block + 8, rgba, width, height, x * 4, y * 4, alpha);
        }
    }
    return qtrue;
}

static qboolean DX12_DecodeDxt5(const byte *src, size_t srcSize, byte *rgba, int width, int height)
{
    const int blocksX = (width + 3) / 4;
    const int blocksY = (height + 3) / 4;
    const size_t needed = (size_t)blocksX * (size_t)blocksY * 16u;
    if (srcSize < needed) {
        return qfalse;
    }
    for (int y = 0; y < blocksY; y++) {
        for (int x = 0; x < blocksX; x++) {
            byte alphaValues[8];
            byte alpha[16];
            const byte *block = src + ((size_t)y * (size_t)blocksX + (size_t)x) * 16u;
            alphaValues[0] = block[0];
            alphaValues[1] = block[1];
            if (alphaValues[0] > alphaValues[1]) {
                alphaValues[2] = (byte)((6 * alphaValues[0] + 1 * alphaValues[1] + 3) / 7);
                alphaValues[3] = (byte)((5 * alphaValues[0] + 2 * alphaValues[1] + 3) / 7);
                alphaValues[4] = (byte)((4 * alphaValues[0] + 3 * alphaValues[1] + 3) / 7);
                alphaValues[5] = (byte)((3 * alphaValues[0] + 4 * alphaValues[1] + 3) / 7);
                alphaValues[6] = (byte)((2 * alphaValues[0] + 5 * alphaValues[1] + 3) / 7);
                alphaValues[7] = (byte)((1 * alphaValues[0] + 6 * alphaValues[1] + 3) / 7);
            } else {
                alphaValues[2] = (byte)((4 * alphaValues[0] + 1 * alphaValues[1] + 2) / 5);
                alphaValues[3] = (byte)((3 * alphaValues[0] + 2 * alphaValues[1] + 2) / 5);
                alphaValues[4] = (byte)((2 * alphaValues[0] + 3 * alphaValues[1] + 2) / 5);
                alphaValues[5] = (byte)((1 * alphaValues[0] + 4 * alphaValues[1] + 2) / 5);
                alphaValues[6] = 0;
                alphaValues[7] = 255;
            }

            unsigned long long bits = 0;
            for (int i = 0; i < 6; i++) {
                bits |= (unsigned long long)block[2 + i] << (8 * i);
            }
            for (int i = 0; i < 16; i++) {
                alpha[i] = alphaValues[(bits >> (3 * i)) & 7u];
            }
            DX12_DecodeDxtColorBlock(block + 8, rgba, width, height, x * 4, y * 4, alpha);
        }
    }
    return qtrue;
}

static qboolean DX12_LoadDDSImage(const char *name, byte **pic, int *width, int *height)
{
    void *fileBuffer = NULL;
    const long fileLength = ri.FS_ReadFile(name, &fileBuffer);
    if (fileLength < 128 || !fileBuffer) {
        if (fileBuffer) {
            ri.FS_FreeFile(fileBuffer);
        }
        return qfalse;
    }

    const byte *bytes = (const byte *)fileBuffer;
    if (memcmp(bytes, "DDS ", 4) != 0 || DX12_ReadLE32(bytes + 4) != 124 || DX12_ReadLE32(bytes + 76) != 32) {
        ri.FS_FreeFile(fileBuffer);
        return qfalse;
    }

    const int ddsHeight = (int)DX12_ReadLE32(bytes + 12);
    const int ddsWidth = (int)DX12_ReadLE32(bytes + 16);
    const unsigned int fourCC = DX12_ReadLE32(bytes + 84);
    const byte *payload = bytes + 128;
    const size_t payloadSize = (size_t)fileLength - 128u;

    if (ddsWidth <= 0 || ddsHeight <= 0 || ddsWidth > 16384 || ddsHeight > 16384) {
        ri.FS_FreeFile(fileBuffer);
        return qfalse;
    }

    byte *rgba = (byte *)ri.Malloc(ddsWidth * ddsHeight * 4);
    if (!rgba) {
        ri.FS_FreeFile(fileBuffer);
        return qfalse;
    }
    memset(rgba, 0, (size_t)ddsWidth * (size_t)ddsHeight * 4u);

    qboolean ok = qfalse;
    if (fourCC == DX12_FourCC("DXT1")) {
        ok = DX12_DecodeDxt1(payload, payloadSize, rgba, ddsWidth, ddsHeight);
    } else if (fourCC == DX12_FourCC("DXT2") || fourCC == DX12_FourCC("DXT3")) {
        ok = DX12_DecodeDxt3(payload, payloadSize, rgba, ddsWidth, ddsHeight);
    } else if (fourCC == DX12_FourCC("DXT4") || fourCC == DX12_FourCC("DXT5")) {
        ok = DX12_DecodeDxt5(payload, payloadSize, rgba, ddsWidth, ddsHeight);
    }

    ri.FS_FreeFile(fileBuffer);
    if (!ok) {
        ri.Free(rgba);
        return qfalse;
    }

    *pic = rgba;
    *width = ddsWidth;
    *height = ddsHeight;
    return qtrue;
}

static void DX12_BasenameNoExtension(const char *name, char *base, size_t baseSize)
{
    DX12_CopyString(base, baseSize, name);
    char *slash = strrchr(base, '/');
    char *backslash = strrchr(base, '\\');
    char *pathStart = slash > backslash ? slash : backslash;
    char *dot = strrchr(pathStart ? pathStart + 1 : base, '.');
    if (dot) {
        *dot = '\0';
    }
}

static qboolean DX12_TextureFormatIs(const char *value)
{
    return (r_dx12TextureFormat && r_dx12TextureFormat->string && _stricmp(r_dx12TextureFormat->string, value) == 0) ? qtrue : qfalse;
}

static qboolean DX12_TryLoadWithExtension(const char *base, const char *extension, byte **pic, int *width, int *height, qboolean *loadedFromDDS)
{
    char candidate[DX12_MAX_ASSET_PATH];
    snprintf(candidate, sizeof(candidate), "%s%s", base, extension);
    return DX12_LoadImageExact(candidate, pic, width, height, loadedFromDDS);
}

static qboolean DX12_LoadRawImageByPreference(const char *base, byte **pic, int *width, int *height, qboolean *loadedFromDDS)
{
    if (!r_dx12TextureFormat) {
        r_dx12TextureFormat = ri.Cvar_Get("r_dx12TextureFormat", "auto", CVAR_ARCHIVE);
    }
    if (!r_dx12LoadJpg) {
        r_dx12LoadJpg = ri.Cvar_Get("r_loadjpg", "1", CVAR_LATCH);
    }

    const qboolean preferJpg = r_dx12LoadJpg && r_dx12LoadJpg->integer;
    if (!DX12_TextureFormatIs("jpg") && !DX12_TextureFormatIs("tga")) {
        if (DX12_TryLoadWithExtension(base, ".dds", pic, width, height, loadedFromDDS)) {
            return qtrue;
        }
    }

    if (DX12_TextureFormatIs("dds")) {
        if (preferJpg) {
            if (DX12_TryLoadWithExtension(base, ".jpg", pic, width, height, loadedFromDDS) || DX12_TryLoadWithExtension(base, ".jpeg", pic, width, height, loadedFromDDS)) {
                return qtrue;
            }
            return DX12_TryLoadWithExtension(base, ".tga", pic, width, height, loadedFromDDS);
        }
        if (DX12_TryLoadWithExtension(base, ".tga", pic, width, height, loadedFromDDS)) {
            return qtrue;
        }
        return DX12_TryLoadWithExtension(base, ".jpg", pic, width, height, loadedFromDDS) || DX12_TryLoadWithExtension(base, ".jpeg", pic, width, height, loadedFromDDS);
    }

    if (DX12_TextureFormatIs("jpg")) {
        if (DX12_TryLoadWithExtension(base, ".jpg", pic, width, height, loadedFromDDS) || DX12_TryLoadWithExtension(base, ".jpeg", pic, width, height, loadedFromDDS)) {
            return qtrue;
        }
        return DX12_TryLoadWithExtension(base, ".tga", pic, width, height, loadedFromDDS);
    }

    if (DX12_TextureFormatIs("tga")) {
        if (DX12_TryLoadWithExtension(base, ".tga", pic, width, height, loadedFromDDS)) {
            return qtrue;
        }
        return DX12_TryLoadWithExtension(base, ".jpg", pic, width, height, loadedFromDDS) || DX12_TryLoadWithExtension(base, ".jpeg", pic, width, height, loadedFromDDS);
    }

    if (preferJpg) {
        if (DX12_TryLoadWithExtension(base, ".jpg", pic, width, height, loadedFromDDS) || DX12_TryLoadWithExtension(base, ".jpeg", pic, width, height, loadedFromDDS)) {
            return qtrue;
        }
        return DX12_TryLoadWithExtension(base, ".tga", pic, width, height, loadedFromDDS);
    }

    if (DX12_TryLoadWithExtension(base, ".tga", pic, width, height, loadedFromDDS)) {
        return qtrue;
    }
    return DX12_TryLoadWithExtension(base, ".jpg", pic, width, height, loadedFromDDS) || DX12_TryLoadWithExtension(base, ".jpeg", pic, width, height, loadedFromDDS);
}

static qboolean DX12_ImageNeedsAuthorAlphaSource(const char *materialName, const char *imageName)
{
    const char *name = materialName && materialName[0] ? materialName : "";
    const char *image = imageName && imageName[0] ? imageName : "";
    static const char *authorAlphaHints[] = {
        "gasmask",
        "static_gasmask",
        "cathwin",
        "cathedralwindow",
        "stained",
        "window",
        "glass",
        "grate",
        "fence",
        "rail",
        "wire",
        "chain",
        "net"
    };

    for (size_t i = 0; i < sizeof(authorAlphaHints) / sizeof(authorAlphaHints[0]); i++) {
        if (DX12_PathContainsNoCase(name, authorAlphaHints[i]) || DX12_PathContainsNoCase(image, authorAlphaHints[i])) {
            return qtrue;
        }
    }

    return qfalse;
}

static qboolean DX12_LoadRawImageAuthorAlphaSource(const char *base, byte **pic, int *width, int *height, qboolean *loadedFromDDS)
{
    static const char *authorExtensions[] = {
        ".tga",
        ".png",
        ".pcx",
        ".jpg",
        ".jpeg",
        ".bmp"
    };

    if (loadedFromDDS) {
        *loadedFromDDS = qfalse;
    }

    for (size_t i = 0; i < sizeof(authorExtensions) / sizeof(authorExtensions[0]); i++) {
        if (DX12_TryLoadWithExtension(base, authorExtensions[i], pic, width, height, loadedFromDDS)) {
            return qtrue;
        }
    }

    return qfalse;
}

static qboolean DX12_LoadRawImageInternal(const char *name, byte **pic, int *width, int *height, qboolean *loadedFromDDS)
{
    char base[DX12_MAX_ASSET_PATH];
    static const char *fallbackExtensions[] = { ".png", ".pcx", ".bmp" };

    if (!pic || !width || !height) {
        return qfalse;
    }

    *pic = NULL;
    *width = 0;
    *height = 0;
    if (loadedFromDDS) {
        *loadedFromDDS = qfalse;
    }

    if (!name || !name[0]) {
        return qfalse;
    }

    DX12_BasenameNoExtension(name, base, sizeof(base));

    if (DX12_LoadRawImageByPreference(base, pic, width, height, loadedFromDDS)) {
        return qtrue;
    }

    if (strrchr(name, '.') && DX12_LoadImageExact(name, pic, width, height, loadedFromDDS)) {
        return qtrue;
    }

    for (size_t i = 0; i < sizeof(fallbackExtensions) / sizeof(fallbackExtensions[0]); i++) {
        if (DX12_TryLoadWithExtension(base, fallbackExtensions[i], pic, width, height, loadedFromDDS)) {
            return qtrue;
        }
    }

    return qfalse;
}

qboolean DX12_LoadRawImage(const char *name, byte **pic, int *width, int *height)
{
    return DX12_LoadRawImageInternal(name, pic, width, height, NULL);
}

void DX12_FreeRawImage(byte *pic)
{
    if (pic) {
        ri.Free(pic);
    }
}

static float DX12_MipAlphaCoverage(const std::vector<byte> &mip, byte threshold, float alphaScale)
{
    if (mip.empty()) {
        return 0.0f;
    }

    int covered = 0;
    const int pixels = (int)(mip.size() / 4u);
    for (int i = 0; i < pixels; i++) {
        int alpha = (int)((float)mip[(size_t)i * 4u + 3u] * alphaScale + 0.5f);
        if (alpha > 255) {
            alpha = 255;
        }
        if (alpha >= threshold) {
            covered++;
        }
    }

    return pixels > 0 ? (float)covered / (float)pixels : 0.0f;
}

static void DX12_PreserveMipAlphaCoverage(std::vector<std::vector<byte>> &mips, byte threshold)
{
    if (mips.size() <= 1 || mips[0].empty()) {
        return;
    }

    const float targetCoverage = DX12_MipAlphaCoverage(mips[0], threshold, 1.0f);
    if (targetCoverage <= 0.0f || targetCoverage >= 0.995f) {
        return;
    }

    for (size_t mip = 1; mip < mips.size(); mip++) {
        std::vector<byte> &level = mips[mip];
        if (level.empty()) {
            continue;
        }

        float low = 1.0f;
        float high = 8.0f;
        for (int iter = 0; iter < 12; iter++) {
            const float mid = (low + high) * 0.5f;
            if (DX12_MipAlphaCoverage(level, threshold, mid) < targetCoverage) {
                low = mid;
            } else {
                high = mid;
            }
        }

        if (high <= 1.001f) {
            continue;
        }

        for (size_t i = 0; i + 3u < level.size(); i += 4u) {
            int alpha = (int)((float)level[i + 3u] * high + 0.5f);
            if (alpha > 255) {
                alpha = 255;
            }
            level[i + 3u] = (byte)alpha;
        }
    }
}

qboolean DX12_CreateTexture(dx12_material_t *material, const byte *rgba, int width, int height)
{
    if (!material || !rgba || width <= 0 || height <= 0) {
        return qfalse;
    }

    int mipCount = 1;
    int mipWidth = width;
    int mipHeight = height;
    while ((mipWidth > 1 || mipHeight > 1) && mipCount < 16) {
        mipWidth = mipWidth > 1 ? mipWidth >> 1 : 1;
        mipHeight = mipHeight > 1 ? mipHeight >> 1 : 1;
        mipCount++;
    }

    std::vector<std::vector<byte>> mips;
    mips.resize((size_t)mipCount);
    mips[0].assign(rgba, rgba + (size_t)width * (size_t)height * 4u);
    const qboolean alphaWeightedMips = (material->hasCutoutAlpha || material->hasBlendedAlpha || material->alphaTest) ? qtrue : qfalse;
    int prevWidth = width;
    int prevHeight = height;
    for (int mip = 1; mip < mipCount; mip++) {
        const int curWidth = prevWidth > 1 ? prevWidth >> 1 : 1;
        const int curHeight = prevHeight > 1 ? prevHeight >> 1 : 1;
        mips[mip].resize((size_t)curWidth * (size_t)curHeight * 4u);
        const std::vector<byte> &prev = mips[(size_t)mip - 1u];
        std::vector<byte> &cur = mips[(size_t)mip];

        for (int y = 0; y < curHeight; y++) {
            for (int x = 0; x < curWidth; x++) {
                int accum[4] = {};
                int alphaWeightedRgb[3] = {};
                int alphaAccum = 0;
                int samples = 0;
                for (int oy = 0; oy < 2; oy++) {
                    const int sy = y * 2 + oy;
                    if (sy >= prevHeight) {
                        continue;
                    }
                    for (int ox = 0; ox < 2; ox++) {
                        const int sx = x * 2 + ox;
                        if (sx >= prevWidth) {
                            continue;
                        }
                        const byte *src = &prev[((size_t)sy * (size_t)prevWidth + (size_t)sx) * 4u];
                        for (int c = 0; c < 4; c++) {
                            accum[c] += src[c];
                        }
                        if (alphaWeightedMips) {
                            const int alpha = src[3];
                            alphaAccum += alpha;
                            for (int c = 0; c < 3; c++) {
                                alphaWeightedRgb[c] += (int)src[c] * alpha;
                            }
                        }
                        samples++;
                    }
                }

                byte *dst = &cur[((size_t)y * (size_t)curWidth + (size_t)x) * 4u];
                if (alphaWeightedMips && alphaAccum > 0) {
                    for (int c = 0; c < 3; c++) {
                        dst[c] = (byte)((alphaWeightedRgb[c] + alphaAccum / 2) / alphaAccum);
                    }
                    dst[3] = (byte)((accum[3] + samples / 2) / samples);
                } else {
                    for (int c = 0; c < 4; c++) {
                        dst[c] = (byte)((accum[c] + samples / 2) / samples);
                    }
                }
            }
        }

        prevWidth = curWidth;
        prevHeight = curHeight;
    }

    if (material->hasCutoutAlpha || material->alphaTest) {
        DX12_PreserveMipAlphaCoverage(mips, 128);
    }

    D3D12_RESOURCE_DESC textureDesc = {};
    textureDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    textureDesc.Alignment = 0;
    textureDesc.Width = (UINT64)width;
    textureDesc.Height = (UINT)height;
    textureDesc.DepthOrArraySize = 1;
    textureDesc.MipLevels = (UINT16)mipCount;
    textureDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    textureDesc.SampleDesc.Count = 1;
    textureDesc.SampleDesc.Quality = 0;
    textureDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    textureDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

    D3D12_HEAP_PROPERTIES defaultHeap = DX12_HeapProperties(D3D12_HEAP_TYPE_DEFAULT);
    if (!DX12_Check(dx12.device->CreateCommittedResource(
            &defaultHeap,
            D3D12_HEAP_FLAG_NONE,
            &textureDesc,
            D3D12_RESOURCE_STATE_COPY_DEST,
            NULL,
            IID_PPV_ARGS(&material->texture)), "CreateCommittedResource(texture)")) {
        return qfalse;
    }

    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints((size_t)mipCount);
    std::vector<UINT> numRows((size_t)mipCount);
    std::vector<UINT64> rowSizeInBytes((size_t)mipCount);
    UINT64 uploadBufferSize = 0;
    dx12.device->GetCopyableFootprints(&textureDesc, 0, (UINT)mipCount, 0, footprints.data(), numRows.data(), rowSizeInBytes.data(), &uploadBufferSize);

    ComPtr<ID3D12Resource> upload;
    D3D12_HEAP_PROPERTIES uploadHeap = DX12_HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
    D3D12_RESOURCE_DESC uploadDesc = DX12_BufferDesc(uploadBufferSize);
    if (!DX12_Check(dx12.device->CreateCommittedResource(
            &uploadHeap,
            D3D12_HEAP_FLAG_NONE,
            &uploadDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ,
            NULL,
            IID_PPV_ARGS(&upload)), "CreateCommittedResource(texture upload)")) {
        return qfalse;
    }

    byte *mapped = NULL;
    D3D12_RANGE readRange = {};
    if (!DX12_Check(upload->Map(0, &readRange, (void **)&mapped), "Map(texture upload)")) {
        return qfalse;
    }

    mipWidth = width;
    mipHeight = height;
    for (int mip = 0; mip < mipCount; mip++) {
        const UINT srcPitch = (UINT)mipWidth * 4u;
        byte *dst = mapped + footprints[(size_t)mip].Offset;
        const byte *srcMip = mips[(size_t)mip].data();
        for (UINT row = 0; row < (UINT)mipHeight; row++) {
            memcpy(dst + row * footprints[(size_t)mip].Footprint.RowPitch, srcMip + row * srcPitch, srcPitch);
        }
        mipWidth = mipWidth > 1 ? mipWidth >> 1 : 1;
        mipHeight = mipHeight > 1 ? mipHeight >> 1 : 1;
    }
    upload->Unmap(0, NULL);

    ComPtr<ID3D12CommandAllocator> uploadAllocator;
    ComPtr<ID3D12GraphicsCommandList> uploadList;
    if (!DX12_Check(dx12.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&uploadAllocator)), "CreateCommandAllocator(upload)")) {
        return qfalse;
    }
    if (!DX12_Check(dx12.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, uploadAllocator.Get(), NULL, IID_PPV_ARGS(&uploadList)), "CreateCommandList(upload)")) {
        return qfalse;
    }

    D3D12_TEXTURE_COPY_LOCATION dstLocation = {};
    dstLocation.pResource = material->texture.Get();
    dstLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dstLocation.SubresourceIndex = 0;

    D3D12_TEXTURE_COPY_LOCATION srcLocation = {};
    srcLocation.pResource = upload.Get();
    srcLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;

    for (int mip = 0; mip < mipCount; mip++) {
        dstLocation.SubresourceIndex = (UINT)mip;
        srcLocation.PlacedFootprint = footprints[(size_t)mip];
        uploadList->CopyTextureRegion(&dstLocation, 0, 0, 0, &srcLocation, NULL);
    }

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = material->texture.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    uploadList->ResourceBarrier(1, &barrier);

    uploadList->Close();
    ID3D12CommandList *lists[] = { uploadList.Get() };
    dx12.queue->ExecuteCommandLists(1, lists);
    DX12_SignalAndWait();

    if (!material->hasSrv) {
        if (dx12.srvUsed >= DX12_MAX_MATERIALS) {
            return qfalse;
        }
        material->srvIndex = dx12.srvUsed++;
        material->hasSrv = true;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle = dx12.srvHeap->GetCPUDescriptorHandleForHeapStart();
    cpuHandle.ptr += (SIZE_T)material->srvIndex * dx12.srvDescriptorSize;
    material->gpuHandle = dx12.srvHeap->GetGPUDescriptorHandleForHeapStart();
    material->gpuHandle.ptr += (UINT64)material->srvIndex * dx12.srvDescriptorSize;

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = (UINT)mipCount;
    dx12.device->CreateShaderResourceView(material->texture.Get(), &srvDesc, cpuHandle);

    material->width = width;
    material->height = height;
    return qtrue;
}

static qboolean DX12_ImageAllowsImplicitAlpha(const char *materialName, const char *imageName, qboolean loadedFromDDS)
{
    if (!loadedFromDDS) {
        return qtrue;
    }

    const char *name = materialName && materialName[0] ? materialName : imageName;
    const char *image = imageName && imageName[0] ? imageName : materialName;
    if (!name) {
        name = "";
    }
    if (!image) {
        image = "";
    }

    static const char *alphaHints[] = {
        "alpha", "trans", "decal", "poster", "sign", "banner", "flag",
        "fence", "grate", "rail", "wire", "chain", "barb", "net",
        "glass", "halo", "sprite", "fx/",
        "tree", "leaf", "leaves", "bush", "shrub", "grass", "hedge",
        "plant", "plants", "palm", "vine", "ivy", "fern", "weed",
        "textures/models/natural"
    };

    for (size_t i = 0; i < sizeof(alphaHints) / sizeof(alphaHints[0]); i++) {
        if (DX12_PathContainsNoCase(name, alphaHints[i]) || DX12_PathContainsNoCase(image, alphaHints[i])) {
            return qtrue;
        }
    }

    return qfalse;
}

static void DX12_SetMaterialAlphaInfo(dx12_material_t *material, const byte *rgba, int width, int height, qboolean applyImplicitAlpha)
{
    if (!material || !rgba || width <= 0 || height <= 0) {
        return;
    }

    material->hasCutoutAlpha = false;
    material->hasBlendedAlpha = false;

    const int pixels = width * height;
    int cutoutPixels = 0;
    int blendedPixels = 0;
    for (int i = 0; i < pixels; i++) {
        const byte alpha = rgba[i * 4 + 3];
        if (alpha <= 8) {
            cutoutPixels++;
        } else if (alpha < 248) {
            blendedPixels++;
        }
    }

    const int cutoutThreshold = pixels > 256 ? pixels / 256 : 1;
    material->hasCutoutAlpha = cutoutPixels >= cutoutThreshold;
    material->hasBlendedAlpha = blendedPixels > 0;
    if (!applyImplicitAlpha) {
        return;
    }

    if (material->hasCutoutAlpha || material->hasBlendedAlpha) {
        material->twoSided = true;
    }

    if (material->hasBlendedAlpha && cutoutPixels > pixels / 3) {
        material->translucent = true;
        material->blendMode = DX12_BLEND_ALPHA;
    } else if (material->hasCutoutAlpha) {
        material->alphaTest = true;
    } else if (material->hasBlendedAlpha) {
        material->translucent = true;
        material->blendMode = DX12_BLEND_ALPHA;
    }
}

static qhandle_t DX12_CreateMaterialFromRgba(const char *name, const byte *rgba, int width, int height, qboolean applyImplicitAlpha)
{
    if (!rgba || dx12_numMaterials + 1 >= DX12_MAX_MATERIALS) {
        return dx12_whiteMaterial;
    }

    qhandle_t handle = (qhandle_t)(++dx12_numMaterials);
    dx12_material_t *material = &dx12_materials[handle];
    *material = dx12_material_t();
    material->used = true;
    DX12_CopyString(material->name, sizeof(material->name), name);
    DX12_SetMaterialAlphaInfo(material, rgba, width, height, applyImplicitAlpha);
    DX12_ApplyMaterialNameHints(material, name);

    if (!DX12_CreateTexture(material, rgba, width, height)) {
        *material = dx12_material_t();
        dx12_numMaterials--;
        return dx12_whiteMaterial;
    }

    return handle;
}

static qhandle_t DX12_CreateMaterialFromImage(const char *materialName, const char *imageName)
{
    byte *pic = NULL;
    int width = 0;
    int height = 0;
    qboolean loadedFromDDS = qfalse;
    qhandle_t handle;

    if (!DX12_LoadRawImageInternal(imageName, &pic, &width, &height, &loadedFromDDS)) {
        return 0;
    }

    if (loadedFromDDS && DX12_ImageNeedsAuthorAlphaSource(materialName, imageName)) {
        char base[DX12_MAX_ASSET_PATH];
        byte *authorPic = NULL;
        int authorWidth = 0;
        int authorHeight = 0;
        qboolean authorLoadedFromDDS = qfalse;

        DX12_BasenameNoExtension(imageName, base, sizeof(base));
        if (DX12_LoadRawImageAuthorAlphaSource(base, &authorPic, &authorWidth, &authorHeight, &authorLoadedFromDDS)) {
            DX12_FreeRawImage(pic);
            pic = authorPic;
            width = authorWidth;
            height = authorHeight;
            loadedFromDDS = authorLoadedFromDDS;
        }
    }

    handle = DX12_CreateMaterialFromRgba(materialName, pic, width, height, DX12_ImageAllowsImplicitAlpha(materialName, imageName, loadedFromDDS));
    if (handle) {
        dx12_material_t *material = DX12_MaterialForHandle(handle);
        if (material) {
            DX12_ApplyMaterialNameHints(material, imageName);
        }
    }
    DX12_FreeRawImage(pic);
    return handle;
}

static qboolean DX12_HasPathSeparator(const char *name)
{
    return (name && (strchr(name, '/') || strchr(name, '\\'))) ? qtrue : qfalse;
}

static qhandle_t DX12_TryModelTextureRoots(const char *materialName, const char *baseName)
{
    char candidate[DX12_MAX_ASSET_PATH];
    static const char *modelTextureRoots[] = {
        "textures/models/natural",
        "textures/models/items",
        "textures/models/furniture",
        "textures/models/vehicles",
        "textures/models/weapons",
        "textures/models/human",
        "textures/models/lights",
        "textures/models/static"
    };

    if (!materialName || !materialName[0] || !baseName || !baseName[0]) {
        return 0;
    }

    for (size_t i = 0; i < sizeof(modelTextureRoots) / sizeof(modelTextureRoots[0]); i++) {
        snprintf(candidate, sizeof(candidate), "%s/%s", modelTextureRoots[i], baseName);
        qhandle_t handle = DX12_CreateMaterialFromImage(materialName, candidate);
        if (handle) {
            return handle;
        }
    }

    return 0;
}

static qhandle_t DX12_TryRegisterModelTextureFallback(const char *name)
{
    if (!name || !name[0] || DX12_HasPathSeparator(name)) {
        return 0;
    }

    if (_strnicmp(name, "static_", 7) == 0) {
        qhandle_t handle = DX12_TryModelTextureRoots(name, name + 7);
        if (handle) {
            return handle;
        }
    }

    return DX12_TryModelTextureRoots(name, name);
}

static qboolean DX12_ModelTextureFallbackExists(const char *name)
{
    byte *pic = NULL;
    int width = 0;
    int height = 0;
    char candidate[DX12_MAX_ASSET_PATH];
    static const char *modelTextureRoots[] = {
        "textures/models/natural",
        "textures/models/items",
        "textures/models/furniture",
        "textures/models/vehicles",
        "textures/models/weapons",
        "textures/models/human",
        "textures/models/lights",
        "textures/models/static"
    };

    if (!name || !name[0] || DX12_HasPathSeparator(name)) {
        return qfalse;
    }

    const char *baseNames[2] = { name, NULL };
    int baseCount = 1;
    if (_strnicmp(name, "static_", 7) == 0) {
        baseNames[0] = name + 7;
        baseNames[1] = name;
        baseCount = 2;
    }

    for (int b = 0; b < baseCount; b++) {
        for (size_t i = 0; i < sizeof(modelTextureRoots) / sizeof(modelTextureRoots[0]); i++) {
            snprintf(candidate, sizeof(candidate), "%s/%s", modelTextureRoots[i], baseNames[b]);
            if (DX12_LoadRawImage(candidate, &pic, &width, &height)) {
                DX12_FreeRawImage(pic);
                return qtrue;
            }
        }
    }

    return qfalse;
}

dx12_material_t *DX12_MaterialForHandle(qhandle_t handle)
{
    if (handle <= 0 || handle > (qhandle_t)dx12_numMaterials || !dx12_materials[handle].used) {
        handle = dx12_whiteMaterial;
    }

    if (handle <= 0 || handle > (qhandle_t)dx12_numMaterials || !dx12_materials[handle].used) {
        return NULL;
    }

    return &dx12_materials[handle];
}

void DX12_BindMaterial(qhandle_t hShader)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material || !dx12.commandList) {
        return;
    }

    const float wavePhase = (material->rgbWaveAmp != 0.0f) ? material->rgbWavePhase : material->tcStretchPhase;
    const float waveFreq = (material->rgbWaveAmp != 0.0f) ? material->rgbWaveFreq : material->tcStretchFreq;
    const float materialParams[28] = {
        (float)material->tcGen,
        material->tcScrollS,
        material->tcScrollT,
        material->tcRotate,
        material->tcScaleS,
        material->tcScaleT,
        (float)ri.Milliseconds() * 0.001f,
        material->unlit ? 1.0f : 0.0f,
        material->colorScale[0],
        material->colorScale[1],
        material->colorScale[2],
        material->alphaTestThreshold,
        (float)material->alphaGenMode,
        material->alphaGenParams[0],
        material->alphaGenParams[1],
        material->waterReflection ? 1.0f : 0.0f, // materialParams4.w: stable water-reflection flag
        material->tcOffsetS,
        material->tcOffsetT,
        material->tcTurbBase,
        material->tcTurbAmp,
        material->tcTurbPhase,
        material->tcTurbFreq,
        material->tcStretchBase,
        material->tcStretchAmp,
        wavePhase,
        waveFreq,
        material->rgbWaveBase,
        material->rgbWaveAmp,
    };
    dx12.commandList->SetGraphicsRoot32BitConstants(1, 28, materialParams, 28);
    dx12.commandList->SetGraphicsRootDescriptorTable(0, material->gpuHandle);
}

static qhandle_t DX12_FindMaterial(const char *name)
{
    if (!name || !name[0]) {
        return 0;
    }

    for (UINT i = 1; i <= dx12_numMaterials; i++) {
        if (dx12_materials[i].used && _stricmp(dx12_materials[i].name, name) == 0) {
            return (qhandle_t)i;
        }
    }

    return 0;
}

static void DX12_ApplyMaterialBlend(dx12_material_t *material, float alphaScale, qboolean alphaTest, qboolean translucent, dx12_blend_mode_t blendMode, qboolean depthWrite, qboolean depthEqual, qboolean depthBias, qboolean twoSided, qboolean forceOpaque, int tcGen, float tcScaleS, float tcScaleT, float tcScrollS, float tcScrollT, float tcRotate)
{
    if (!material) {
        return;
    }

    material->alphaScale = alphaScale;
    if (twoSided) {
        material->twoSided = true;
    }
    if (tcGen) {
        material->tcGen = tcGen;
    }
    material->tcScaleS *= tcScaleS;
    material->tcScaleT *= tcScaleT;
    material->tcScrollS += tcScrollS;
    material->tcScrollT += tcScrollT;
    if (tcRotate != 0.0f) {
        material->tcRotate = tcRotate;
    }
    if (depthWrite) {
        material->depthWrite = true;
    }
    if (depthEqual) {
        material->depthEqual = true;
    }
    if (forceOpaque) {
        material->alphaTest = false;
        material->translucent = false;
        material->blendMode = DX12_BLEND_OPAQUE;
        material->depthWrite = depthWrite ? true : material->depthWrite;
        material->depthEqual = depthEqual ? true : material->depthEqual;
        material->depthBias = depthBias ? true : material->depthBias;
        return;
    }

    if (depthBias) {
        material->depthBias = true;
    }

    if (blendMode != DX12_BLEND_OPAQUE) {
        material->blendMode = blendMode;
        material->translucent = true;
        if (!alphaTest) {
            material->alphaTest = false;
        }
    } else if (translucent || alphaScale < 0.999f) {
        material->translucent = true;
        if (material->blendMode == DX12_BLEND_OPAQUE) {
            material->blendMode = DX12_BLEND_ALPHA;
        }
    }

    if (alphaTest) {
        material->alphaTest = true;
    }
}

static qhandle_t DX12_CreateAliasMaterial(const char *aliasName, qhandle_t sourceHandle, float alphaScale, qboolean alphaTest, qboolean translucent, dx12_blend_mode_t blendMode, qboolean depthWrite, qboolean depthEqual, qboolean depthBias, qboolean twoSided, qboolean forceOpaque, int tcGen, float tcScaleS, float tcScaleT, float tcScrollS, float tcScrollT, float tcRotate, int spriteType, float spriteScale)
{
    qhandle_t existing;
    qhandle_t handle;
    dx12_material_t *source;
    dx12_material_t *material;

    if (!aliasName || !aliasName[0]) {
        return sourceHandle ? sourceHandle : dx12_whiteMaterial;
    }

    existing = DX12_FindMaterial(aliasName);
    if (existing) {
        return existing;
    }

    source = DX12_MaterialForHandle(sourceHandle);
    if (!source) {
        return dx12_whiteMaterial;
    }

    if (dx12_numMaterials + 1 >= DX12_MAX_MATERIALS) {
        return sourceHandle ? sourceHandle : dx12_whiteMaterial;
    }

    handle = (qhandle_t)(++dx12_numMaterials);
    material = &dx12_materials[handle];
    *material = *source;
    material->used = true;
    DX12_ApplyMaterialBlend(material, alphaScale, alphaTest, translucent, blendMode, depthWrite, depthEqual, depthBias, twoSided, forceOpaque, tcGen, tcScaleS, tcScaleT, tcScrollS, tcScrollT, tcRotate);
    material->spriteType = spriteType;
    material->spriteScale = spriteScale;
    DX12_CopyString(material->name, sizeof(material->name), aliasName);
    return handle;
}

static qhandle_t DX12_CreateShaderLayerMaterial(const char *shaderName, int layerIndex, const dx12_shader_alias_layer_t *layer)
{
    if (!shaderName || !shaderName[0] || !layer) {
        return 0;
    }

    char layerName[DX12_MAX_ASSET_PATH];
    Com_sprintf(layerName, sizeof(layerName), "$dx12layer/%s/%d", shaderName, layerIndex);

    qhandle_t handle = 0;
    if (layer->whiteImage) {
        handle = DX12_CreateAliasMaterial(layerName, dx12_whiteMaterial, layer->alphaScale, layer->alphaTest ? qtrue : qfalse, layer->translucent ? qtrue : qfalse, layer->blendMode, layer->depthWrite ? qtrue : qfalse, layer->depthEqual ? qtrue : qfalse, layer->depthBias ? qtrue : qfalse, layer->twoSided ? qtrue : qfalse, layer->forceOpaque ? qtrue : qfalse, layer->tcGen, layer->tcScaleS, layer->tcScaleT, layer->tcScrollS, layer->tcScrollT, layer->tcRotate, layer->spriteType, layer->spriteScale);
        if (handle && handle != dx12_whiteMaterial) {
            DX12_ApplyLayerScriptParamsToMaterial(DX12_MaterialForHandle(handle), layer);
        }
    } else if (layer->imageName[0]) {
        handle = DX12_CreateMaterialFromImage(layerName, layer->imageName);
        if (handle) {
            dx12_material_t *material = DX12_MaterialForHandle(handle);
            if (material && handle != dx12_whiteMaterial) {
                DX12_ApplyMaterialBlend(material, layer->alphaScale, layer->alphaTest ? qtrue : qfalse, layer->translucent ? qtrue : qfalse, layer->blendMode, layer->depthWrite ? qtrue : qfalse, layer->depthEqual ? qtrue : qfalse, layer->depthBias ? qtrue : qfalse, layer->twoSided ? qtrue : qfalse, layer->forceOpaque ? qtrue : qfalse, layer->tcGen, layer->tcScaleS, layer->tcScaleT, layer->tcScrollS, layer->tcScrollT, layer->tcRotate);
                DX12_ApplyLayerScriptParamsToMaterial(material, layer);
                material->spriteType = layer->spriteType;
                material->spriteScale = layer->spriteScale;
                DX12_ApplyMaterialNameHints(material, layer->imageName);
            }
        }
    }
    return handle;
}

static void DX12_AttachShaderAliasLayers(qhandle_t baseHandle, const char *shaderName, const dx12_shader_alias_t *alias)
{
    if (!baseHandle || !alias || alias->layerCount <= 0) {
        return;
    }

    dx12_material_t *base = DX12_MaterialForHandle(baseHandle);
    if (!base || baseHandle == dx12_whiteMaterial) {
        return;
    }

    base->layerCount = 0;
    for (int pass = 0; pass < 2; pass++) {
        const bool reflectionPass = (pass == 1);
        for (int i = 0; i < alias->layerCount && base->layerCount < (int)DX12_MAX_MATERIAL_LAYERS; i++) {
            if (alias->layers[i].waterReflection != reflectionPass) {
                continue;
            }

            const qhandle_t layerHandle = DX12_CreateShaderLayerMaterial(shaderName, i, &alias->layers[i]);
            if (!layerHandle || layerHandle == baseHandle) {
                continue;
            }
            base = DX12_MaterialForHandle(baseHandle);
            if (!base) {
                return;
            }
            base->layerHandles[base->layerCount++] = layerHandle;
        }
    }
}

static qboolean DX12_WindowBackingForShader(const char *name, const char **backingImage, const char **overlayImage)
{
    if (!name || !backingImage || !overlayImage) {
        return qfalse;
    }

    if (_stricmp(name, "textures/interior/cathedralwindow_centerlower") == 0 ||
        _stricmp(name, "textures/general_structure/church_wingothpj") == 0) {
        *backingImage = "textures/interior/cathwincenterlow.tga";
        *overlayImage = "textures/general_structure/church_wingothpj.tga";
        return qtrue;
    }

    return qfalse;
}

static qhandle_t DX12_RegisterWindowBackingComposite(const char *name)
{
    const char *backingImage = NULL;
    const char *overlayImage = NULL;
    if (!DX12_WindowBackingForShader(name, &backingImage, &overlayImage)) {
        return 0;
    }

    qhandle_t baseHandle = DX12_CreateMaterialFromImage(name, backingImage);
    if (!baseHandle || baseHandle == dx12_whiteMaterial) {
        return 0;
    }

    dx12_material_t *base = DX12_MaterialForHandle(baseHandle);
    if (!base) {
        return 0;
    }
    DX12_ApplyMaterialBlend(base, 1.0f, qfalse, qfalse, DX12_BLEND_OPAQUE, qtrue, qfalse, qfalse, qtrue, qtrue, 0, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    base->unlit = true;

    if (base->layerCount >= (int)DX12_MAX_MATERIAL_LAYERS) {
        return baseHandle;
    }

    char layerName[DX12_MAX_ASSET_PATH];
    Com_sprintf(layerName, sizeof(layerName), "$dx12layer/%s/window_overlay", name);
    qhandle_t overlayHandle = DX12_CreateMaterialFromImage(layerName, overlayImage);
    dx12_material_t *overlay = DX12_MaterialForHandle(overlayHandle);
    if (overlay && overlayHandle != dx12_whiteMaterial) {
        DX12_ApplyMaterialBlend(overlay, 1.0f, qtrue, qfalse, DX12_BLEND_OPAQUE, qtrue, qfalse, qfalse, qtrue, qfalse, 0, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f);
        overlay->alphaTestThreshold = 0.5f;
        overlay->unlit = true;
        base = DX12_MaterialForHandle(baseHandle);
        if (base && base->layerCount < (int)DX12_MAX_MATERIAL_LAYERS) {
            base->layerHandles[base->layerCount++] = overlayHandle;
        }
    }

    return baseHandle;
}

static qboolean DX12_ShaderNameSuggestsWindowBacking(const char *name)
{
    static const char *hints[] = {
        "window",
        "glass",
        "cathwin",
        "cathedral",
        "church",
        "wingoth",
        "vitra",
        "stained",
        "grate",
        "fence",
        "rail"
    };

    for (size_t i = 0; i < sizeof(hints) / sizeof(hints[0]); i++) {
        if (DX12_PathContainsNoCase(name, hints[i])) {
            return qtrue;
        }
    }
    return qfalse;
}

static qhandle_t DX12_CreateFallbackBackingComposite(const char *name, const char *fallbackImage, qhandle_t overlayHandle)
{
    dx12_material_t *overlay = DX12_MaterialForHandle(overlayHandle);
    if (!name || !fallbackImage || !fallbackImage[0] || !overlay ||
        !DX12_ShaderNameSuggestsWindowBacking(name) ||
        (!overlay->alphaTest && !overlay->hasCutoutAlpha && !overlay->translucent)) {
        return 0;
    }

    char compositeName[DX12_MAX_ASSET_PATH];
    Com_sprintf(compositeName, sizeof(compositeName), "$dx12backing/%s", name);
    qhandle_t existing = DX12_FindMaterial(compositeName);
    if (existing) {
        return existing;
    }

    qhandle_t baseHandle = DX12_CreateMaterialFromImage(compositeName, fallbackImage);
    dx12_material_t *base = DX12_MaterialForHandle(baseHandle);
    if (!base || baseHandle == dx12_whiteMaterial) {
        return 0;
    }

    DX12_ApplyMaterialBlend(base, 1.0f, qfalse, qfalse, DX12_BLEND_OPAQUE, qtrue, qfalse, qfalse, overlay->twoSided ? qtrue : qfalse, qtrue, 0, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    base->unlit = true;
    if (base->layerCount < (int)DX12_MAX_MATERIAL_LAYERS) {
        base->layerHandles[base->layerCount++] = overlayHandle;
    }
    return baseHandle;
}

qboolean DX12_CreateWhiteMaterial()
{
    byte white[8 * 8 * 4];
    memset(white, 255, sizeof(white));
    dx12_whiteMaterial = DX12_CreateMaterialFromRgba("*white", white, 8, 8, qfalse);
    if (dx12_whiteMaterial) {
        dx12_materials[dx12_whiteMaterial].usesGlobalColor = true;
    }
    return dx12_whiteMaterial ? qtrue : qfalse;
}

void DX12_ResetMaterials()
{
    for (UINT i = 0; i <= dx12_numMaterials && i < DX12_MAX_MATERIALS; i++) {
        dx12_materials[i] = dx12_material_t();
    }
    dx12_numMaterials = 0;
    dx12_whiteMaterial = 0;
    dx12_rawMaterial = 0;
}

qhandle_t DX12_RegisterShader(const char *name)
{
    char candidate[DX12_MAX_ASSET_PATH];
    qhandle_t existing;
    qhandle_t handle;
    const dx12_shader_alias_t *scriptAlias;
    static const struct {
        const char *name;
        float alphaScale;
    } whiteAliases[] = {
        { "0", 0.0f },
        { "menu_button_trans", 0.0f },
        { "menu_button_glow", 0.2f },
        { "menu_button_glow_lite", 0.1f },
    };

    if (!name || !name[0] || strcmp(name, "*white") == 0 || _stricmp(name, "white") == 0) {
        return dx12_whiteMaterial;
    }

    existing = DX12_FindMaterial(name);
    if (existing) {
        return existing;
    }

    for (size_t i = 0; i < sizeof(whiteAliases) / sizeof(whiteAliases[0]); i++) {
        if (_stricmp(name, whiteAliases[i].name) == 0) {
            return DX12_CreateAliasMaterial(name, dx12_whiteMaterial, whiteAliases[i].alphaScale, qfalse, whiteAliases[i].alphaScale < 0.999f ? qtrue : qfalse, DX12_BLEND_ALPHA, qfalse, qfalse, qfalse, qtrue, qfalse, 0, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, DX12_SPRITE_PARALLEL, 1.0f);
        }
    }

    handle = DX12_RegisterWindowBackingComposite(name);
    if (handle) {
        return handle;
    }

    scriptAlias = DX12_FindShaderAlias(name);
    if (scriptAlias) {
        if (scriptAlias->whiteImage) {
            handle = DX12_CreateAliasMaterial(name, dx12_whiteMaterial, scriptAlias->alphaScale, scriptAlias->alphaTest ? qtrue : qfalse, scriptAlias->translucent ? qtrue : qfalse, scriptAlias->blendMode, scriptAlias->depthWrite ? qtrue : qfalse, scriptAlias->depthEqual ? qtrue : qfalse, scriptAlias->depthBias ? qtrue : qfalse, scriptAlias->twoSided ? qtrue : qfalse, scriptAlias->forceOpaque ? qtrue : qfalse, scriptAlias->tcGen, scriptAlias->tcScaleS, scriptAlias->tcScaleT, scriptAlias->tcScrollS, scriptAlias->tcScrollT, scriptAlias->tcRotate, scriptAlias->spriteType, scriptAlias->spriteScale);
            if (handle && handle != dx12_whiteMaterial) {
                DX12_ApplyAliasScriptParamsToMaterial(DX12_MaterialForHandle(handle), scriptAlias);
            }
            DX12_AttachShaderAliasLayers(handle, name, scriptAlias);
            return handle;
        }

        if (scriptAlias->imageName[0]) {
            handle = DX12_CreateMaterialFromImage(name, scriptAlias->imageName);
            if (handle) {
                dx12_material_t *material = DX12_MaterialForHandle(handle);
                if (material && handle != dx12_whiteMaterial) {
                    DX12_ApplyMaterialBlend(material, scriptAlias->alphaScale, scriptAlias->alphaTest ? qtrue : qfalse, scriptAlias->translucent ? qtrue : qfalse, scriptAlias->blendMode, scriptAlias->depthWrite ? qtrue : qfalse, scriptAlias->depthEqual ? qtrue : qfalse, scriptAlias->depthBias ? qtrue : qfalse, scriptAlias->twoSided ? qtrue : qfalse, scriptAlias->forceOpaque ? qtrue : qfalse, scriptAlias->tcGen, scriptAlias->tcScaleS, scriptAlias->tcScaleT, scriptAlias->tcScrollS, scriptAlias->tcScrollT, scriptAlias->tcRotate);
                    DX12_ApplyAliasScriptParamsToMaterial(material, scriptAlias);
                    material->spriteType = scriptAlias->spriteType;
                    material->spriteScale = scriptAlias->spriteScale;
                }
                DX12_AttachShaderAliasLayers(handle, name, scriptAlias);
                return handle;
            }
        }
    }

    handle = DX12_CreateMaterialFromImage(name, name);
    if (handle) {
        return handle;
    }

    handle = DX12_TryRegisterModelTextureFallback(name);
    if (handle) {
        return handle;
    }

    if (_strnicmp(name, "textures/menu/", 14) == 0) {
        snprintf(candidate, sizeof(candidate), "textures/mohmenu/%s", name + 14);
        handle = DX12_CreateMaterialFromImage(name, candidate);
        if (handle) {
            dx12_material_t *material = DX12_MaterialForHandle(handle);
            if (material && _strnicmp(name, "gfx/fonts/", 10) == 0) {
                material->usesGlobalColor = true;
            }
            return handle;
        }
    }

    if (!strchr(name, '/') && !strchr(name, '\\')) {
        snprintf(candidate, sizeof(candidate), "textures/mohmenu/%s", name);
        handle = DX12_CreateMaterialFromImage(name, candidate);
        if (handle) {
            return handle;
        }
    }

    ri.Printf(PRINT_DEVELOPER, "DX12: material fallback white: %s\n", name);
    return dx12_whiteMaterial;
}

qhandle_t DX12_RegisterShaderWithFallbackImage(const char *name, const char *fallbackImage)
{
    qhandle_t handle = DX12_RegisterShader(name);
    if (handle && handle != dx12_whiteMaterial) {
        qhandle_t composite = DX12_CreateFallbackBackingComposite(name, fallbackImage, handle);
        if (composite) {
            return composite;
        }
        return handle;
    }

    if (fallbackImage && fallbackImage[0]) {
        qhandle_t fallback = DX12_CreateMaterialFromImage(name && name[0] ? name : fallbackImage, fallbackImage);
        if (fallback) {
            return fallback;
        }
    }

    return handle ? handle : dx12_whiteMaterial;
}

qhandle_t DX12_RegisterShaderNoMip(const char *name)
{
    return DX12_RegisterShader(name);
}

void DX12_RemapShader(const char *oldShader, const char *newShader)
{
    if (!oldShader || !oldShader[0] || !newShader || !newShader[0]) {
        return;
    }

    const qhandle_t oldHandle = DX12_RegisterShader(oldShader);
    const qhandle_t newHandle = DX12_RegisterShader(newShader);
    if (oldHandle <= 0 || newHandle <= 0 ||
        oldHandle > (qhandle_t)dx12_numMaterials || newHandle > (qhandle_t)dx12_numMaterials ||
        !dx12_materials[oldHandle].used || !dx12_materials[newHandle].used || oldHandle == newHandle) {
        return;
    }

    char oldName[DX12_MAX_ASSET_PATH];
    DX12_CopyString(oldName, sizeof(oldName), dx12_materials[oldHandle].name);

    dx12_material_t remapped = dx12_materials[newHandle];
    DX12_CopyString(remapped.name, sizeof(remapped.name), oldName);
    remapped.used = true;
    dx12_materials[oldHandle] = remapped;
}

qboolean DX12_ImageExists(const char *name)
{
    byte *pic = NULL;
    int width = 0;
    int height = 0;
    char candidate[DX12_MAX_ASSET_PATH];
    const dx12_shader_alias_t *scriptAlias;

    if (!name || !name[0]) {
        return qfalse;
    }

    if (DX12_FindMaterial(name)) {
        return qtrue;
    }

    scriptAlias = DX12_FindShaderAlias(name);
    if (scriptAlias) {
        if (scriptAlias->whiteImage) {
            return qtrue;
        }
        if (scriptAlias->imageName[0] && DX12_LoadRawImage(scriptAlias->imageName, &pic, &width, &height)) {
            DX12_FreeRawImage(pic);
            return qtrue;
        }
    }

    if (DX12_LoadRawImage(name, &pic, &width, &height)) {
        DX12_FreeRawImage(pic);
        return qtrue;
    }

    if (DX12_ModelTextureFallbackExists(name)) {
        return qtrue;
    }

    if (_strnicmp(name, "textures/menu/", 14) == 0) {
        snprintf(candidate, sizeof(candidate), "textures/mohmenu/%s", name + 14);
        if (DX12_LoadRawImage(candidate, &pic, &width, &height)) {
            DX12_FreeRawImage(pic);
            return qtrue;
        }
    }

    if (!strchr(name, '/') && !strchr(name, '\\')) {
        snprintf(candidate, sizeof(candidate), "textures/mohmenu/%s", name);
        if (DX12_LoadRawImage(candidate, &pic, &width, &height)) {
            DX12_FreeRawImage(pic);
            return qtrue;
        }
    }

    return qfalse;
}

void DX12_SetShaderUsesGlobalColor(qhandle_t hShader, qboolean usesGlobalColor)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (material) {
        material->usesGlobalColor = usesGlobalColor ? true : false;
    }
}

int DX12_GetShaderWidth(qhandle_t hShader)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    return material ? material->width : 0;
}

int DX12_GetShaderHeight(qhandle_t hShader)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    return material ? material->height : 0;
}

int DX12_CountTextureMemory()
{
    unsigned long long totalBytes = 0;

    for (UINT i = 1; i <= dx12_numMaterials && i < DX12_MAX_MATERIALS; i++) {
        const dx12_material_t *material = &dx12_materials[i];
        if (!material->used || !material->hasSrv || material->width <= 0 || material->height <= 0) {
            continue;
        }

        const unsigned long long baseBytes = (unsigned long long)material->width * (unsigned long long)material->height * 4ull;
        totalBytes += baseBytes + baseBytes / 3ull;
        if (totalBytes > 0x7fffffffull) {
            return 0x7fffffff;
        }
    }

    return (int)totalBytes;
}

const char *DX12_GetShaderName(qhandle_t hShader)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    return material ? material->name : "";
}
