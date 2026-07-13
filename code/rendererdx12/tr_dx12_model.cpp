#include "tr_dx12_private.h"

static const int DX12_MAX_MODELS = 2048;

static dx12_model_t dx12_models[DX12_MAX_MODELS];
static int dx12_numModels = 1;

static qboolean DX12_IsSpriteModelName(const char *name)
{
    const char *ext = name ? strrchr(name, '.') : NULL;
    return (ext && !_stricmp(ext, ".spr")) ? qtrue : qfalse;
}

static qboolean DX12_ParseInlineBrushModel(const char *name, int *modelIndex)
{
    char *end = NULL;
    long value;

    if (modelIndex) {
        *modelIndex = -1;
    }
    if (!name || name[0] != '*' || !name[1]) {
        return qfalse;
    }

    value = strtol(name + 1, &end, 10);
    if (!end || *end != '\0' || value < 0 || value > 32767) {
        return qfalse;
    }

    if (modelIndex) {
        *modelIndex = (int)value;
    }
    return qtrue;
}

static void DX12_StripExtension(const char *in, char *out, size_t outSize)
{
    if (!out || outSize == 0) {
        return;
    }

    DX12_CopyString(out, outSize, in ? in : "");
    char *dot = strrchr(out, '.');
    if (dot) {
        *dot = '\0';
    }
}

static dtiki_t *DX12_TryRegisterTikiPath(const char *path, qboolean use)
{
    char tikiName[DX12_MAX_ASSET_PATH];

    if (!path || !path[0] || !ri.TIKI_RegisterTikiFlags) {
        return NULL;
    }

    DX12_CopyString(tikiName, sizeof(tikiName), path);
    if (ri.FS_CanonicalFilename) {
        ri.FS_CanonicalFilename(tikiName);
    }

    return ri.TIKI_RegisterTikiFlags(tikiName, use);
}

qhandle_t DX12_RegisterModel(const char *name)
{
    if (!name || !name[0]) {
        return 0;
    }

    for (int i = 1; i < dx12_numModels; i++) {
        if (dx12_models[i].used && !_stricmp(dx12_models[i].name, name)) {
            return (qhandle_t)i;
        }
    }

    if (dx12_numModels >= DX12_MAX_MODELS) {
        ri.Printf(PRINT_WARNING, "DX12: too many models, could not register %s\n", name);
        return 0;
    }

    qhandle_t handle = (qhandle_t)dx12_numModels++;
    dx12_model_t *model = &dx12_models[handle];
    *model = dx12_model_t();
    model->used = true;
    DX12_CopyString(model->name, sizeof(model->name), name);

    int inlineBrushIndex = -1;
    if (DX12_ParseInlineBrushModel(name, &inlineBrushIndex)) {
        model->isInlineBrush = true;
        model->inlineBrushIndex = inlineBrushIndex;
    } else if (DX12_IsSpriteModelName(name)) {
        char shaderName[DX12_MAX_ASSET_PATH];
        DX12_StripExtension(name, shaderName, sizeof(shaderName));
        model->isSprite = true;
        model->spriteShader = DX12_RegisterShaderNoMip(shaderName);
        model->width = DX12_GetShaderWidth(model->spriteShader);
        model->height = DX12_GetShaderHeight(model->spriteShader);
        model->spriteScale = 1.0f;
        if (dx12_material_t *material = DX12_MaterialForHandle(model->spriteShader)) {
            model->spriteScale = material->spriteScale;
            model->spriteType = material->spriteType;
        }
    } else if (ri.TIKI_RegisterTikiFlags) {
        model->tiki = DX12_TryRegisterTikiPath(name, qtrue);
        if (!model->tiki && _strnicmp(name, "models", 6) != 0) {
            char tikiName[DX12_MAX_ASSET_PATH];
            Com_sprintf(tikiName, sizeof(tikiName), "models/%s", name);
            model->tiki = DX12_TryRegisterTikiPath(tikiName, qtrue);
        }
        if (model->tiki) {
            DX12_RegisterTikiShaders(model->tiki);
            if (ri.CG_ProcessInitCommands) {
                ri.CG_ProcessInitCommands(model->tiki, NULL);
            }
        }
    }

    return handle;
}

void DX12_ResetModels()
{
    memset(dx12_models, 0, sizeof(dx12_models));
    dx12_numModels = 1;
}

const dx12_model_t *DX12_ModelForHandle(qhandle_t handle)
{
    if (handle <= 0 || handle >= dx12_numModels || !dx12_models[handle].used) {
        return NULL;
    }

    return &dx12_models[handle];
}

const char *DX12_GetModelName(qhandle_t handle)
{
    const dx12_model_t *model = DX12_ModelForHandle(handle);
    return model ? model->name : "";
}

dtiki_t *DX12_ModelTikiForHandle(qhandle_t handle)
{
    const dx12_model_t *model = DX12_ModelForHandle(handle);
    return model ? model->tiki : NULL;
}

float DX12_ModelRadiusForHandle(qhandle_t handle)
{
    const dx12_model_t *model = DX12_ModelForHandle(handle);
    if (model && model->tiki) {
        return model->tiki->radius * model->tiki->load_scale;
    }
    if (model && model->isInlineBrush) {
        return DX12_WorldBrushModelRadius(model->inlineBrushIndex);
    }
    if (model && model->isSprite) {
        const int width = model->width > 0 ? model->width : 32;
        const int height = model->height > 0 ? model->height : 32;
        return (float)(width > height ? width : height) * model->spriteScale * 0.5f;
    }
    return 0.0f;
}

void DX12_ModelBoundsForHandle(qhandle_t handle, vec3_t mins, vec3_t maxs)
{
    const dx12_model_t *model = DX12_ModelForHandle(handle);
    if (!mins || !maxs) {
        return;
    }

    VectorClear(mins);
    VectorClear(maxs);

    if (!model) {
        return;
    }

    if (model->isInlineBrush) {
        DX12_WorldBrushModelBounds(model->inlineBrushIndex, mins, maxs);
    } else if (model->tiki && ri.TIKI_CalculateBounds) {
        ri.TIKI_CalculateBounds(model->tiki, 1.0f, mins, maxs);
    } else if (model->isSprite) {
        const float halfW = (float)(model->width > 0 ? model->width : 32) * model->spriteScale * 0.5f;
        const float halfH = (float)(model->height > 0 ? model->height : 32) * model->spriteScale * 0.5f;
        mins[0] = -halfW;
        mins[1] = -halfH;
        mins[2] = 0.0f;
        maxs[0] = halfW;
        maxs[1] = halfH;
        maxs[2] = 0.0f;
    }
}
