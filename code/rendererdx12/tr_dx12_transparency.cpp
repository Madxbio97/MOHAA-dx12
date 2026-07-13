#include "tr_dx12_private.h"

static cvar_t *r_dx12WorldNoCullOverride = NULL;

qboolean DX12_MaterialUsesAlphaTestPass(qhandle_t hShader)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    return (material && material->alphaTest) ? qtrue : qfalse;
}

qboolean DX12_MaterialUsesTranslucentPass(qhandle_t hShader)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    return (material && material->translucent && !material->alphaTest) ? qtrue : qfalse;
}

qboolean DX12_MaterialHasPass(qhandle_t hShader, qboolean translucentPass)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material) {
        return qfalse;
    }
    if (DX12_MaterialUsesTranslucentPass(hShader) == translucentPass) {
        return qtrue;
    }
    for (int i = 0; i < material->layerCount && i < (int)DX12_MAX_MATERIAL_LAYERS; i++) {
        const qhandle_t layer = material->layerHandles[i];
        if (layer && DX12_MaterialUsesTranslucentPass(layer) == translucentPass) {
            return qtrue;
        }
    }
    return qfalse;
}

int DX12_MaterialLayerCount(qhandle_t hShader)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material || material->layerCount <= 0) {
        return 0;
    }
    if (material->layerCount > (int)DX12_MAX_MATERIAL_LAYERS) {
        return (int)DX12_MAX_MATERIAL_LAYERS;
    }
    return material->layerCount;
}

qhandle_t DX12_MaterialLayerHandle(qhandle_t hShader, int layerIndex)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material || layerIndex < 0 || layerIndex >= material->layerCount || layerIndex >= (int)DX12_MAX_MATERIAL_LAYERS) {
        return 0;
    }
    return material->layerHandles[layerIndex];
}

dx12_blend_mode_t DX12_MaterialBlendMode(qhandle_t hShader)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    return material ? material->blendMode : DX12_BLEND_OPAQUE;
}

static bool DX12_ShouldUseNoCull(dx12_material_t *material)
{
    if (!r_dx12WorldNoCullOverride) {
        r_dx12WorldNoCullOverride = ri.Cvar_Get("r_dx12WorldNoCullOverride", "0", CVAR_ARCHIVE);
    }
    if (r_dx12WorldNoCullOverride && r_dx12WorldNoCullOverride->integer) {
        return true;
    }
    return material && material->twoSided;
}

ID3D12PipelineState *DX12_WorldPsoForMaterialEx(qhandle_t hShader, qboolean translucent, qboolean forceNoCull)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    const bool twoSided = forceNoCull || DX12_ShouldUseNoCull(material);
    auto selectPso = [twoSided](ComPtr<ID3D12PipelineState> &normalPso, ComPtr<ID3D12PipelineState> &noCullPso) -> ID3D12PipelineState * {
        if (twoSided && noCullPso) {
            return noCullPso.Get();
        }
        return normalPso ? normalPso.Get() : NULL;
    };

    if (translucent && material) {
        if (material->depthEqual) {
            if (material->blendMode == DX12_BLEND_INVERSE_ALPHA && dx12.worldInverseBlendEqualPso) {
                return selectPso(dx12.worldInverseBlendEqualPso, dx12.worldInverseBlendEqualNoCullPso);
            }
            if (material->blendMode == DX12_BLEND_ADDITIVE && dx12.worldAddEqualPso) {
                return selectPso(dx12.worldAddEqualPso, dx12.worldAddEqualNoCullPso);
            }
            if (material->blendMode == DX12_BLEND_FILTER && dx12.worldFilterEqualPso) {
                return selectPso(dx12.worldFilterEqualPso, dx12.worldFilterEqualNoCullPso);
            }
            if (material->blendMode == DX12_BLEND_PREMULTIPLIED_ALPHA && dx12.worldPremultipliedEqualPso) {
                return selectPso(dx12.worldPremultipliedEqualPso, dx12.worldPremultipliedEqualNoCullPso);
            }
            if (material->blendMode == DX12_BLEND_ONE_SRC_ALPHA && dx12.worldOneSrcAlphaEqualPso) {
                return selectPso(dx12.worldOneSrcAlphaEqualPso, dx12.worldOneSrcAlphaEqualNoCullPso);
            }
            if (material->blendMode == DX12_BLEND_ZERO_ONE && dx12.worldZeroOneEqualPso) {
                return selectPso(dx12.worldZeroOneEqualPso, dx12.worldZeroOneEqualNoCullPso);
            }
            if (material->blendMode == DX12_BLEND_ZERO_INV_SRC_COLOR && dx12.worldZeroInvSrcColorEqualPso) {
                return selectPso(dx12.worldZeroInvSrcColorEqualPso, dx12.worldZeroInvSrcColorEqualNoCullPso);
            }
            if (material->blendMode == DX12_BLEND_ONE_INV_SRC_COLOR && dx12.worldOneInvSrcColorEqualPso) {
                return selectPso(dx12.worldOneInvSrcColorEqualPso, dx12.worldOneInvSrcColorEqualNoCullPso);
            }
            if (material->blendMode == DX12_BLEND_DST_COLOR_ONE && dx12.worldDstColorOneEqualPso) {
                return selectPso(dx12.worldDstColorOneEqualPso, dx12.worldDstColorOneEqualNoCullPso);
            }
            if (material->blendMode == DX12_BLEND_DST_ALPHA_ZERO && dx12.worldDstAlphaZeroEqualPso) {
                return selectPso(dx12.worldDstAlphaZeroEqualPso, dx12.worldDstAlphaZeroEqualNoCullPso);
            }
            if (material->depthWrite && material->blendMode == DX12_BLEND_ALPHA && dx12.worldBlendDepthWriteEqualPso) {
                return selectPso(dx12.worldBlendDepthWriteEqualPso, dx12.worldBlendDepthWriteEqualNoCullPso);
            }
            if (dx12.worldBlendEqualPso) {
                return selectPso(dx12.worldBlendEqualPso, dx12.worldBlendEqualNoCullPso);
            }
        }

        if (material->blendMode == DX12_BLEND_INVERSE_ALPHA && dx12.worldInverseBlendPso) {
            if (twoSided && dx12.worldInverseBlendNoCullPso) {
                return dx12.worldInverseBlendNoCullPso.Get();
            }
            return dx12.worldInverseBlendPso.Get();
        }
        if (material->blendMode == DX12_BLEND_ADDITIVE && dx12.worldAddPso) {
            if (material->depthBias && dx12.worldAddDecalPso) {
                if (twoSided && dx12.worldAddDecalNoCullPso) {
                    return dx12.worldAddDecalNoCullPso.Get();
                }
                return dx12.worldAddDecalPso.Get();
            }
            if (twoSided && dx12.worldAddNoCullPso) {
                return dx12.worldAddNoCullPso.Get();
            }
            return dx12.worldAddPso.Get();
        }
        if (material->blendMode == DX12_BLEND_FILTER && dx12.worldFilterPso) {
            if (material->depthBias && dx12.worldFilterDecalPso) {
                if (twoSided && dx12.worldFilterDecalNoCullPso) {
                    return dx12.worldFilterDecalNoCullPso.Get();
                }
                return dx12.worldFilterDecalPso.Get();
            }
            if (twoSided && dx12.worldFilterNoCullPso) {
                return dx12.worldFilterNoCullPso.Get();
            }
            return dx12.worldFilterPso.Get();
        }
        if (material->blendMode == DX12_BLEND_PREMULTIPLIED_ALPHA && dx12.worldPremultipliedPso) {
            return selectPso(dx12.worldPremultipliedPso, dx12.worldPremultipliedNoCullPso);
        }
        if (material->blendMode == DX12_BLEND_ONE_SRC_ALPHA && dx12.worldOneSrcAlphaPso) {
            return selectPso(dx12.worldOneSrcAlphaPso, dx12.worldOneSrcAlphaNoCullPso);
        }
        if (material->blendMode == DX12_BLEND_ZERO_ONE && dx12.worldZeroOnePso) {
            return selectPso(dx12.worldZeroOnePso, dx12.worldZeroOneNoCullPso);
        }
        if (material->blendMode == DX12_BLEND_ZERO_INV_SRC_COLOR && dx12.worldZeroInvSrcColorPso) {
            return selectPso(dx12.worldZeroInvSrcColorPso, dx12.worldZeroInvSrcColorNoCullPso);
        }
        if (material->blendMode == DX12_BLEND_ONE_INV_SRC_COLOR && dx12.worldOneInvSrcColorPso) {
            return selectPso(dx12.worldOneInvSrcColorPso, dx12.worldOneInvSrcColorNoCullPso);
        }
        if (material->blendMode == DX12_BLEND_DST_COLOR_ONE && dx12.worldDstColorOnePso) {
            return selectPso(dx12.worldDstColorOnePso, dx12.worldDstColorOneNoCullPso);
        }
        if (material->blendMode == DX12_BLEND_DST_ALPHA_ZERO && dx12.worldDstAlphaZeroPso) {
            return selectPso(dx12.worldDstAlphaZeroPso, dx12.worldDstAlphaZeroNoCullPso);
        }
        if (material->depthBias && dx12.worldDecalPso) {
            if (twoSided && dx12.worldDecalNoCullPso) {
                return dx12.worldDecalNoCullPso.Get();
            }
            return dx12.worldDecalPso.Get();
        }
        if (material->depthWrite && material->blendMode == DX12_BLEND_ALPHA && dx12.worldBlendDepthWritePso) {
            if (twoSided && dx12.worldBlendDepthWriteNoCullPso) {
                return dx12.worldBlendDepthWriteNoCullPso.Get();
            }
            return dx12.worldBlendDepthWritePso.Get();
        }
        if (dx12.worldBlendPso) {
            if (twoSided && dx12.worldBlendNoCullPso) {
                return dx12.worldBlendNoCullPso.Get();
            }
            return dx12.worldBlendPso.Get();
        }
    }

    if (!translucent && material && material->depthEqual) {
        if (material->alphaTest && dx12.worldAlphaEqualPso) {
            return selectPso(dx12.worldAlphaEqualPso, dx12.worldAlphaEqualNoCullPso);
        }
        if (dx12.worldEqualPso) {
            return selectPso(dx12.worldEqualPso, dx12.worldEqualNoCullPso);
        }
    }

    if (!translucent && material && material->depthBias) {
        if (material->alphaTest && dx12.worldAlphaDecalPso) {
            if (twoSided && dx12.worldAlphaDecalNoCullPso) {
                return dx12.worldAlphaDecalNoCullPso.Get();
            }
            return dx12.worldAlphaDecalPso.Get();
        }
        if (dx12.worldOpaqueDecalPso) {
            if (twoSided && dx12.worldOpaqueDecalNoCullPso) {
                return dx12.worldOpaqueDecalNoCullPso.Get();
            }
            return dx12.worldOpaqueDecalPso.Get();
        }
    }

    if (material && material->alphaTest && dx12.worldAlphaPso) {
        if (twoSided && dx12.worldAlphaNoCullPso) {
            return dx12.worldAlphaNoCullPso.Get();
        }
        return dx12.worldAlphaPso.Get();
    }

    if (twoSided && dx12.worldNoCullPso) {
        return dx12.worldNoCullPso.Get();
    }
    return dx12.worldPso.Get();
}

ID3D12PipelineState *DX12_WorldPsoForMaterial(qhandle_t hShader, qboolean translucent)
{
    return DX12_WorldPsoForMaterialEx(hShader, translucent, qfalse);
}

qboolean DX12_MaterialSupportsGpuSkinning(qhandle_t hShader)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material || material->depthBias) {
        return qfalse;
    }
    if (material->translucent && material->blendMode != DX12_BLEND_ALPHA) {
        return qfalse;
    }
    return qtrue;
}

ID3D12PipelineState *DX12_SkinnedWorldPsoForMaterialEx(qhandle_t hShader, qboolean translucent, qboolean forceNoCull)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material || !DX12_MaterialSupportsGpuSkinning(hShader)) {
        return NULL;
    }

    const bool twoSided = forceNoCull || DX12_ShouldUseNoCull(material);
    auto selectSkinnedPso = [twoSided](ComPtr<ID3D12PipelineState> &normalPso, ComPtr<ID3D12PipelineState> &noCullPso) -> ID3D12PipelineState * {
        if (twoSided && noCullPso) {
            return noCullPso.Get();
        }
        return normalPso ? normalPso.Get() : NULL;
    };

    if (material->depthEqual) {
        if (translucent) {
            if (material->depthWrite && dx12.skinnedWorldBlendDepthWriteEqualPso) {
                return selectSkinnedPso(dx12.skinnedWorldBlendDepthWriteEqualPso, dx12.skinnedWorldBlendDepthWriteEqualNoCullPso);
            }
            return selectSkinnedPso(dx12.skinnedWorldBlendEqualPso, dx12.skinnedWorldBlendEqualNoCullPso);
        }
        if (material->alphaTest) {
            return selectSkinnedPso(dx12.skinnedWorldAlphaEqualPso, dx12.skinnedWorldAlphaEqualNoCullPso);
        }
        return selectSkinnedPso(dx12.skinnedWorldEqualPso, dx12.skinnedWorldEqualNoCullPso);
    }

    if (translucent) {
        if (material->depthWrite && dx12.skinnedWorldBlendDepthWritePso) {
            return twoSided && dx12.skinnedWorldBlendDepthWriteNoCullPso ? dx12.skinnedWorldBlendDepthWriteNoCullPso.Get() : dx12.skinnedWorldBlendDepthWritePso.Get();
        }
        return twoSided && dx12.skinnedWorldBlendNoCullPso ? dx12.skinnedWorldBlendNoCullPso.Get() : dx12.skinnedWorldBlendPso.Get();
    }
    if (material->alphaTest) {
        return twoSided && dx12.skinnedWorldAlphaNoCullPso ? dx12.skinnedWorldAlphaNoCullPso.Get() : dx12.skinnedWorldAlphaPso.Get();
    }
    return twoSided && dx12.skinnedWorldNoCullPso ? dx12.skinnedWorldNoCullPso.Get() : dx12.skinnedWorldPso.Get();
}

ID3D12PipelineState *DX12_SkinnedWorldPsoForMaterial(qhandle_t hShader, qboolean translucent)
{
    return DX12_SkinnedWorldPsoForMaterialEx(hShader, translucent, qfalse);
}
