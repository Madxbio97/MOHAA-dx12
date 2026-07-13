#include "../tr_dx12_private.h"

#include <limits.h>

#ifdef main
#undef main
#endif

dx12_state_t dx12;

static int TestCopyString()
{
    char buffer[5] = {};

    DX12_CopyString(buffer, sizeof(buffer), "renderer");
    if (strcmp(buffer, "rend") != 0) {
        return 1;
    }

    DX12_CopyString(buffer, sizeof(buffer), NULL);
    return buffer[0] == '\0' ? 0 : 2;
}

static int TestUploadSize()
{
    UINT bytes = 0;
    if (!DX12_ComputeUploadSize(4, sizeof(dx12_vertex_t), &bytes) || bytes != 4 * sizeof(dx12_vertex_t)) {
        return 3;
    }
    if (DX12_ComputeUploadSize((size_t)UINT_MAX + 1u, 2, &bytes)) {
        return 4;
    }
    if (DX12_ComputeUploadSize(0, sizeof(dx12_vertex_t), &bytes)) {
        return 5;
    }
    return 0;
}

static int TestFrameUpload()
{
    byte storage[1024] = {};
    UINT offset = 0;
    byte *mapped = NULL;

    dx12.frameIndex = 0;
    dx12.vertexMapped[0] = storage;
    dx12.vertexOffset = 3;

    if (!DX12_AllocateFrameUpload(16, 16, &offset, &mapped)) {
        return 6;
    }
    if (offset != 16 || mapped != storage + 16 || dx12.vertexOffset != 32) {
        return 7;
    }
    if (DX12_AllocateFrameUpload(16, 3, &offset, &mapped)) {
        return 8;
    }

    const UINT capacity = (UINT)((UINT64)sizeof(dx12_vertex_t) * 4u * DX12_MAX_QUADS);
    dx12.vertexOffset = capacity - 4;
    return DX12_FrameUploadFits(8) ? 9 : 0;
}

static int TestLightQueryCache()
{
    dx12_light_query_cache_t cache;
    const float position[3] = { 4.0f, 8.0f, 12.0f };
    const float positions[2][3] = {
        { 32.0f, 48.0f, 64.0f },
        { -16.0f, 24.0f, 80.0f }
    };
    const float intensities[2][3] = {
        { 1.0f, 0.5f, 0.25f },
        { 0.2f, 0.4f, 0.8f }
    };
    DX12_StoreLightQuery(&cache, position, 8, positions, intensities, 2);

    float cachedPositions[8][3] = {};
    float cachedIntensities[8][3] = {};
    int count = 0;
    const float nearby[3] = { 8.0f, 10.0f, 12.0f };
    if (!DX12_FindCachedLightQuery(&cache, nearby, 8, cachedPositions, cachedIntensities, &count) || count != 2) {
        return 10;
    }
    if (cachedPositions[1][2] != positions[1][2] || cachedIntensities[0][1] != intensities[0][1]) {
        return 11;
    }

    const float distant[3] = { 30.0f, 30.0f, 12.0f };
    if (DX12_FindCachedLightQuery(&cache, distant, 8, cachedPositions, cachedIntensities, &count)) {
        return 12;
    }

    DX12_ResetLightQueryCache(&cache);
    return DX12_FindCachedLightQuery(&cache, nearby, 8, cachedPositions, cachedIntensities, &count) ? 13 : 0;
}

static int TestPipelineShaders()
{
    struct shader_test_t {
        const char *entry;
        const char *target;
    };
    static const shader_test_t shaders[] = {
        { "VSMain2D", "vs_5_0" },
        { "VSMainWorld", "vs_5_0" },
        { "VSMainSkinnedWorld", "vs_5_0" },
        { "VSMainSkinnedShadow", "vs_5_0" },
        { "VSMainShadow", "vs_5_0" },
        { "PSMain", "ps_5_0" },
        { "PSMainWorldOpaque", "ps_5_0" },
        { "PSMainWorldAlpha", "ps_5_0" },
        { "PSMainWorldBlend", "ps_5_0" },
        { "PSMainWorldBlendNoClip", "ps_5_0" }
    };

    const char *source = DX12_GetPipelineShaderSource();
    for (int i = 0; i < (int)(sizeof(shaders) / sizeof(shaders[0])); i++) {
        ComPtr<ID3DBlob> bytecode;
        ComPtr<ID3DBlob> errors;
        const HRESULT hr = D3DCompile(
            source,
            strlen(source),
            "dx12_pipeline_test",
            NULL,
            NULL,
            shaders[i].entry,
            shaders[i].target,
            D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS,
            0,
            &bytecode,
            &errors);
        if (FAILED(hr)) {
            if (errors) {
                fprintf(stderr, "%s", (const char *)errors->GetBufferPointer());
            }
            return 20 + i;
        }
    }
    return 0;
}

int main()
{
    int result = TestCopyString();
    if (result != 0) {
        return result;
    }

    result = TestUploadSize();
    if (result != 0) {
        return result;
    }
    result = TestFrameUpload();
    if (result != 0) {
        return result;
    }
    result = TestLightQueryCache();
    return result != 0 ? result : TestPipelineShaders();
}
