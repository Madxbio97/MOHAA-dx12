#include "tr_dx12_private.h"

#include <stddef.h>

dx12_state_t dx12;
dx12_material_t dx12_materials[DX12_MAX_MATERIALS];
dx12_shader_alias_t dx12_shaderAliases[DX12_MAX_SHADER_ALIASES];
UINT dx12_numMaterials = 0;
UINT dx12_numShaderAliases = 0;
bool dx12_shaderAliasesLoaded = false;
qhandle_t dx12_whiteMaterial = 0;
qhandle_t dx12_rawMaterial = 0;
static cvar_t *r_mode;
static cvar_t *r_fullscreen;
static cvar_t *r_noborder;
static cvar_t *r_allowResize;
static cvar_t *r_centerWindow;
static cvar_t *r_swapInterval;
static cvar_t *r_customwidth;
static cvar_t *r_customheight;
static cvar_t *r_customaspect;
static cvar_t *r_dx12Debug;
static cvar_t *r_dx12Keep43;
static cvar_t *r_dx12Anisotropy;
static cvar_t *r_dx12MipBias;

struct vidmode_t {
    int width;
    int height;
    float pixelAspect;
};

static const vidmode_t dx12_vidModes[] = {
    { 320, 240, 1.0f },
    { 400, 300, 1.0f },
    { 512, 384, 1.0f },
    { 640, 480, 1.0f },
    { 800, 600, 1.0f },
    { 960, 720, 1.0f },
    { 1024, 768, 1.0f },
    { 1152, 864, 1.0f },
    { 1280, 1024, 1.0f },
    { 1600, 1200, 1.0f },
    { 2048, 1536, 1.0f },
    { 856, 480, 1.0f }
};

qboolean DX12_Check(HRESULT hr, const char *what)
{
    if (SUCCEEDED(hr)) {
        return qtrue;
    }

    ri.Printf(PRINT_ALL, "DX12: %s failed (0x%08lx)\n", what, (unsigned long)hr);
    return qfalse;
}

D3D12_HEAP_PROPERTIES DX12_HeapProperties(D3D12_HEAP_TYPE type)
{
    D3D12_HEAP_PROPERTIES props = {};
    props.Type = type;
    props.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    props.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    props.CreationNodeMask = 1;
    props.VisibleNodeMask = 1;
    return props;
}

D3D12_RESOURCE_DESC DX12_BufferDesc(UINT64 size)
{
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Alignment = 0;
    desc.Width = size;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_UNKNOWN;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = D3D12_RESOURCE_FLAG_NONE;
    return desc;
}

void DX12_SignalAndWait()
{
    if (!dx12.queue || !dx12.fence || !dx12.fenceEvent) {
        return;
    }

    const UINT64 fenceValue = dx12.fenceValues[dx12.frameIndex]++;
    if (SUCCEEDED(dx12.queue->Signal(dx12.fence.Get(), fenceValue))) {
        if (dx12.fence->GetCompletedValue() < fenceValue) {
            dx12.fence->SetEventOnCompletion(fenceValue, dx12.fenceEvent);
            WaitForSingleObject(dx12.fenceEvent, INFINITE);
        }
    }
}

static qboolean DX12_CompileShader(const char *source, const char *entry, const char *target, ComPtr<ID3DBlob> *blob)
{
    ComPtr<ID3DBlob> errors;
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
    flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#endif

    HRESULT hr = D3DCompile(source, strlen(source), "dx12_2d", NULL, NULL, entry, target, flags, 0, blob->GetAddressOf(), &errors);
    if (FAILED(hr)) {
        if (errors) {
            ri.Printf(PRINT_ALL, "DX12 shader compile failed: %s\n", (const char *)errors->GetBufferPointer());
        }
        return DX12_Check(hr, "D3DCompile");
    }

    return qtrue;
}

static int DX12_TextureAnisotropy()
{
    const int value = r_dx12Anisotropy ? r_dx12Anisotropy->integer : 4;
    if (value < 1) {
        return 1;
    }
    if (value > 16) {
        return 16;
    }
    return value;
}

static float DX12_TextureMipBias()
{
    const float value = r_dx12MipBias ? r_dx12MipBias->value : -0.10f;
    if (value < -1.0f) {
        return -1.0f;
    }
    if (value > 1.0f) {
        return 1.0f;
    }
    return value;
}

static qboolean DX12_Create2DPipeline()
{
    const char *shaderSource = DX12_GetPipelineShaderSource();

    ComPtr<ID3DBlob> vertexShader;
    ComPtr<ID3DBlob> worldVertexShader;
    ComPtr<ID3DBlob> skinnedWorldVertexShader;
    ComPtr<ID3DBlob> skinnedShadowVertexShader;
    ComPtr<ID3DBlob> pixelShader;
    ComPtr<ID3DBlob> worldPixelShader;
    ComPtr<ID3DBlob> worldAlphaPixelShader;
    ComPtr<ID3DBlob> worldBlendPixelShader;
    ComPtr<ID3DBlob> worldBlendNoClipPixelShader;
    ComPtr<ID3DBlob> shadowVertexShader;
    ComPtr<ID3DBlob> signature;
    ComPtr<ID3DBlob> errors;

    if (!DX12_CompileShader(shaderSource, "VSMain2D", "vs_5_0", &vertexShader) ||
        !DX12_CompileShader(shaderSource, "VSMainWorld", "vs_5_0", &worldVertexShader) ||
        !DX12_CompileShader(shaderSource, "VSMainSkinnedWorld", "vs_5_0", &skinnedWorldVertexShader) ||
        !DX12_CompileShader(shaderSource, "VSMainSkinnedShadow", "vs_5_0", &skinnedShadowVertexShader) ||
        !DX12_CompileShader(shaderSource, "VSMainShadow", "vs_5_0", &shadowVertexShader) ||
        !DX12_CompileShader(shaderSource, "PSMain", "ps_5_0", &pixelShader) ||
        !DX12_CompileShader(shaderSource, "PSMainWorldOpaque", "ps_5_0", &worldPixelShader) ||
        !DX12_CompileShader(shaderSource, "PSMainWorldAlpha", "ps_5_0", &worldAlphaPixelShader) ||
        !DX12_CompileShader(shaderSource, "PSMainWorldBlend", "ps_5_0", &worldBlendPixelShader) ||
        !DX12_CompileShader(shaderSource, "PSMainWorldBlendNoClip", "ps_5_0", &worldBlendNoClipPixelShader)) {
        return qfalse;
    }

    D3D12_DESCRIPTOR_RANGE srvRange = {};
    srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvRange.NumDescriptors = 1;
    srvRange.BaseShaderRegister = 0;
    srvRange.RegisterSpace = 0;
    srvRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_DESCRIPTOR_RANGE shadowRange = {};
    shadowRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    shadowRange.NumDescriptors = 4;
    shadowRange.BaseShaderRegister = 1;
    shadowRange.RegisterSpace = 0;
    shadowRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

    D3D12_ROOT_PARAMETER rootParams[5] = {};
    rootParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rootParams[0].DescriptorTable.NumDescriptorRanges = 1;
    rootParams[0].DescriptorTable.pDescriptorRanges = &srvRange;
    rootParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    rootParams[1].Constants.ShaderRegister = 0;
    rootParams[1].Constants.RegisterSpace = 0;
    rootParams[1].Constants.Num32BitValues = DX12_ROOT_CONSTANT_DWORDS;
    rootParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    rootParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    rootParams[2].Descriptor.ShaderRegister = 1;
    rootParams[2].Descriptor.RegisterSpace = 0;
    rootParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rootParams[3].DescriptorTable.NumDescriptorRanges = 1;
    rootParams[3].DescriptorTable.pDescriptorRanges = &shadowRange;
    rootParams[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    rootParams[DX12_SKIN_ROOT_PARAMETER].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    rootParams[DX12_SKIN_ROOT_PARAMETER].Descriptor.ShaderRegister = 2;
    rootParams[DX12_SKIN_ROOT_PARAMETER].Descriptor.RegisterSpace = 0;
    rootParams[DX12_SKIN_ROOT_PARAMETER].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

    const int worldAnisotropy = DX12_TextureAnisotropy();
    const float worldMipBias = DX12_TextureMipBias();

    D3D12_STATIC_SAMPLER_DESC samplers[3] = {};
    samplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    samplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[0].MipLODBias = 0.0f;
    samplers[0].MaxAnisotropy = 1;
    samplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    samplers[0].BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
    samplers[0].MinLOD = 0.0f;
    samplers[0].MaxLOD = D3D12_FLOAT32_MAX;
    samplers[0].ShaderRegister = 0;
    samplers[0].RegisterSpace = 0;
    samplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    samplers[1] = samplers[0];
    samplers[1].Filter = worldAnisotropy > 1 ? D3D12_FILTER_ANISOTROPIC : D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    samplers[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samplers[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samplers[1].MipLODBias = worldMipBias;
    samplers[1].MaxAnisotropy = worldAnisotropy;
    samplers[1].ShaderRegister = 1;
    samplers[2] = samplers[0];
    samplers[2].Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    samplers[2].AddressU = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    samplers[2].AddressV = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    samplers[2].AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    samplers[2].ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    samplers[2].BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
    samplers[2].ShaderRegister = 2;

    D3D12_ROOT_SIGNATURE_DESC rootDesc = {};
    rootDesc.NumParameters = (UINT)(sizeof(rootParams) / sizeof(rootParams[0]));
    rootDesc.pParameters = rootParams;
    rootDesc.NumStaticSamplers = (UINT)(sizeof(samplers) / sizeof(samplers[0]));
    rootDesc.pStaticSamplers = samplers;
    rootDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    HRESULT hr = D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, &errors);
    if (FAILED(hr)) {
        if (errors) {
            ri.Printf(PRINT_ALL, "DX12 root signature failed: %s\n", (const char *)errors->GetBufferPointer());
        }
        return DX12_Check(hr, "D3D12SerializeRootSignature");
    }

    if (!DX12_Check(dx12.device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&dx12.rootSignature)), "CreateRootSignature")) {
        return qfalse;
    }

    D3D12_INPUT_ELEMENT_DESC inputLayout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, (UINT)offsetof(dx12_vertex_t, u), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (UINT)offsetof(dx12_vertex_t, r), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (UINT)offsetof(dx12_vertex_t, wx), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "NORMAL", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (UINT)offsetof(dx12_vertex_t, nx), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
    };

    D3D12_INPUT_ELEMENT_DESC skinnedInputLayout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (UINT)offsetof(dx12_skinned_vertex_t, ox0), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "POSITION", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (UINT)offsetof(dx12_skinned_vertex_t, ox1), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "POSITION", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (UINT)offsetof(dx12_skinned_vertex_t, ox2), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "POSITION", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (UINT)offsetof(dx12_skinned_vertex_t, ox3), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, (UINT)offsetof(dx12_skinned_vertex_t, u), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (UINT)offsetof(dx12_skinned_vertex_t, r), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "NORMAL", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (UINT)offsetof(dx12_skinned_vertex_t, nx), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT, 0, (UINT)offsetof(dx12_skinned_vertex_t, bone0), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
    };

    D3D12_BLEND_DESC blendDesc = {};
    blendDesc.RenderTarget[0].BlendEnable = TRUE;
    blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
    blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    blendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    D3D12_RASTERIZER_DESC rasterDesc = {};
    rasterDesc.FillMode = D3D12_FILL_MODE_SOLID;
    rasterDesc.CullMode = D3D12_CULL_MODE_FRONT;
    rasterDesc.FrontCounterClockwise = TRUE;
    rasterDesc.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
    rasterDesc.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
    rasterDesc.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
    rasterDesc.DepthClipEnable = TRUE;
    rasterDesc.MultisampleEnable = FALSE;
    rasterDesc.AntialiasedLineEnable = FALSE;
    rasterDesc.ForcedSampleCount = 0;
    rasterDesc.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

    D3D12_RASTERIZER_DESC noCullRasterDesc = rasterDesc;
    noCullRasterDesc.CullMode = D3D12_CULL_MODE_NONE;

    D3D12_RASTERIZER_DESC decalRasterDesc = rasterDesc;
    decalRasterDesc.DepthBias = 8;
    decalRasterDesc.DepthBiasClamp = 0.0f;
    decalRasterDesc.SlopeScaledDepthBias = 0.75f;

    D3D12_RASTERIZER_DESC noCullDecalRasterDesc = decalRasterDesc;
    noCullDecalRasterDesc.CullMode = D3D12_CULL_MODE_NONE;

    D3D12_DEPTH_STENCIL_DESC depthDesc = {};
    depthDesc.DepthEnable = FALSE;
    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    depthDesc.StencilEnable = FALSE;

    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
    psoDesc.InputLayout = { inputLayout, (UINT)(sizeof(inputLayout) / sizeof(inputLayout[0])) };
    psoDesc.pRootSignature = dx12.rootSignature.Get();
    psoDesc.VS = { vertexShader->GetBufferPointer(), vertexShader->GetBufferSize() };
    psoDesc.PS = { pixelShader->GetBufferPointer(), pixelShader->GetBufferSize() };
    psoDesc.BlendState = blendDesc;
    psoDesc.SampleMask = UINT_MAX;
    psoDesc.RasterizerState = noCullRasterDesc;
    psoDesc.DepthStencilState = depthDesc;
    psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    psoDesc.NumRenderTargets = 1;
    psoDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    psoDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    psoDesc.SampleDesc.Count = 1;

    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.quadPso)), "CreateGraphicsPipelineState(2D)")) {
        return qfalse;
    }

    D3D12_BLEND_DESC worldBlendDesc = blendDesc;
    worldBlendDesc.RenderTarget[0].BlendEnable = FALSE;

    psoDesc.VS = { worldVertexShader->GetBufferPointer(), worldVertexShader->GetBufferSize() };
    psoDesc.PS = { pixelShader->GetBufferPointer(), pixelShader->GetBufferSize() };
    psoDesc.BlendState = worldBlendDesc;
    psoDesc.RasterizerState = noCullRasterDesc;
    depthDesc.DepthEnable = FALSE;
    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.skyPso)), "CreateGraphicsPipelineState(sky)")) {
        return qfalse;
    }

    psoDesc.RasterizerState = rasterDesc;

    depthDesc.DepthEnable = TRUE;
    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    psoDesc.VS = { worldVertexShader->GetBufferPointer(), worldVertexShader->GetBufferSize() };
    psoDesc.PS = { worldPixelShader->GetBufferPointer(), worldPixelShader->GetBufferSize() };
    psoDesc.BlendState = worldBlendDesc;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldPso)), "CreateGraphicsPipelineState(world)")) {
        return qfalse;
    }

    psoDesc.PS = { worldAlphaPixelShader->GetBufferPointer(), worldAlphaPixelShader->GetBufferSize() };
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldAlphaPso)), "CreateGraphicsPipelineState(world alpha)")) {
        return qfalse;
    }

    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
    psoDesc.DepthStencilState = depthDesc;
    psoDesc.PS = { worldPixelShader->GetBufferPointer(), worldPixelShader->GetBufferSize() };
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldEqualPso)), "CreateGraphicsPipelineState(world equal)")) {
        return qfalse;
    }

    psoDesc.PS = { worldAlphaPixelShader->GetBufferPointer(), worldAlphaPixelShader->GetBufferSize() };
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldAlphaEqualPso)), "CreateGraphicsPipelineState(world alpha equal)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    psoDesc.DepthStencilState = depthDesc;

    psoDesc.RasterizerState = decalRasterDesc;
    psoDesc.PS = { worldPixelShader->GetBufferPointer(), worldPixelShader->GetBufferSize() };
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldOpaqueDecalPso)), "CreateGraphicsPipelineState(world opaque decal)")) {
        return qfalse;
    }

    psoDesc.PS = { worldAlphaPixelShader->GetBufferPointer(), worldAlphaPixelShader->GetBufferSize() };
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldAlphaDecalPso)), "CreateGraphicsPipelineState(world alpha decal)")) {
        return qfalse;
    }
    psoDesc.RasterizerState = rasterDesc;

    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    psoDesc.PS = { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() };
    psoDesc.BlendState = blendDesc;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldBlendPso)), "CreateGraphicsPipelineState(world blend)")) {
        return qfalse;
    }

    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldBlendDepthWritePso)), "CreateGraphicsPipelineState(world blend depth write)")) {
        return qfalse;
    }

    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldBlendEqualPso)), "CreateGraphicsPipelineState(world blend equal)")) {
        return qfalse;
    }

    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldBlendDepthWriteEqualPso)), "CreateGraphicsPipelineState(world blend depth write equal)")) {
        return qfalse;
    }

    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    psoDesc.DepthStencilState = depthDesc;

    D3D12_BLEND_DESC inverseBlendDesc = blendDesc;
    inverseBlendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_INV_SRC_ALPHA;
    inverseBlendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_SRC_ALPHA;
    inverseBlendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    inverseBlendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    psoDesc.PS = { worldBlendNoClipPixelShader->GetBufferPointer(), worldBlendNoClipPixelShader->GetBufferSize() };
    psoDesc.BlendState = inverseBlendDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldInverseBlendPso)), "CreateGraphicsPipelineState(world inverse blend)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldInverseBlendEqualPso)), "CreateGraphicsPipelineState(world inverse blend equal)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    psoDesc.DepthStencilState = depthDesc;

    psoDesc.PS = { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() };
    psoDesc.BlendState = blendDesc;
    psoDesc.RasterizerState = decalRasterDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldDecalPso)), "CreateGraphicsPipelineState(world decal)")) {
        return qfalse;
    }
    psoDesc.RasterizerState = rasterDesc;

    D3D12_BLEND_DESC additiveBlendDesc = blendDesc;
    additiveBlendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
    additiveBlendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
    additiveBlendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    additiveBlendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;
    psoDesc.BlendState = additiveBlendDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldAddPso)), "CreateGraphicsPipelineState(world add)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldAddEqualPso)), "CreateGraphicsPipelineState(world add equal)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    psoDesc.DepthStencilState = depthDesc;

    psoDesc.RasterizerState = decalRasterDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldAddDecalPso)), "CreateGraphicsPipelineState(world add decal)")) {
        return qfalse;
    }
    psoDesc.RasterizerState = rasterDesc;

    D3D12_BLEND_DESC filterBlendDesc = blendDesc;
    filterBlendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_DEST_COLOR;
    filterBlendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ZERO;
    filterBlendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    filterBlendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ZERO;
    psoDesc.BlendState = filterBlendDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldFilterPso)), "CreateGraphicsPipelineState(world filter)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldFilterEqualPso)), "CreateGraphicsPipelineState(world filter equal)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    psoDesc.DepthStencilState = depthDesc;

    psoDesc.RasterizerState = decalRasterDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldFilterDecalPso)), "CreateGraphicsPipelineState(world filter decal)")) {
        return qfalse;
    }

    D3D12_BLEND_DESC premultipliedBlendDesc = blendDesc;
    premultipliedBlendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
    premultipliedBlendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    premultipliedBlendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    premultipliedBlendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;

    D3D12_BLEND_DESC oneSrcAlphaBlendDesc = blendDesc;
    oneSrcAlphaBlendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
    oneSrcAlphaBlendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_SRC_ALPHA;
    oneSrcAlphaBlendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    oneSrcAlphaBlendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_SRC_ALPHA;

    D3D12_BLEND_DESC zeroOneBlendDesc = blendDesc;
    zeroOneBlendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ZERO;
    zeroOneBlendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
    zeroOneBlendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ZERO;
    zeroOneBlendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;

    D3D12_BLEND_DESC zeroInvSrcColorBlendDesc = blendDesc;
    zeroInvSrcColorBlendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ZERO;
    zeroInvSrcColorBlendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_COLOR;
    zeroInvSrcColorBlendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ZERO;
    zeroInvSrcColorBlendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;

    D3D12_BLEND_DESC oneInvSrcColorBlendDesc = blendDesc;
    oneInvSrcColorBlendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
    oneInvSrcColorBlendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_COLOR;
    oneInvSrcColorBlendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    oneInvSrcColorBlendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;

    D3D12_BLEND_DESC dstColorOneBlendDesc = blendDesc;
    dstColorOneBlendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_DEST_COLOR;
    dstColorOneBlendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
    dstColorOneBlendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    dstColorOneBlendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;

    D3D12_BLEND_DESC dstAlphaZeroBlendDesc = blendDesc;
    dstAlphaZeroBlendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_DEST_ALPHA;
    dstAlphaZeroBlendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ZERO;
    dstAlphaZeroBlendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_DEST_ALPHA;
    dstAlphaZeroBlendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ZERO;

    auto createWorldBlendVariant = [&](const char *name,
                                       const D3D12_BLEND_DESC &blendState,
                                       const D3D12_RASTERIZER_DESC &rasterState,
                                       ComPtr<ID3D12PipelineState> &outPso) -> qboolean {
        depthDesc.DepthEnable = TRUE;
        depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        psoDesc.DepthStencilState = depthDesc;
        psoDesc.PS = { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() };
        psoDesc.BlendState = blendState;
        psoDesc.RasterizerState = rasterState;
        return DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(outPso.ReleaseAndGetAddressOf())), name);
    };

    auto createWorldBlendEqualVariant = [&](const char *name,
                                            const D3D12_BLEND_DESC &blendState,
                                            const D3D12_RASTERIZER_DESC &rasterState,
                                            ComPtr<ID3D12PipelineState> &outPso) -> qboolean {
        depthDesc.DepthEnable = TRUE;
        depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
        psoDesc.DepthStencilState = depthDesc;
        psoDesc.PS = { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() };
        psoDesc.BlendState = blendState;
        psoDesc.RasterizerState = rasterState;
        const qboolean ok = DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(outPso.ReleaseAndGetAddressOf())), name);
        depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        psoDesc.DepthStencilState = depthDesc;
        return ok;
    };

    if (!createWorldBlendVariant("CreateGraphicsPipelineState(world premultiplied alpha)", premultipliedBlendDesc, rasterDesc, dx12.worldPremultipliedPso) ||
        !createWorldBlendVariant("CreateGraphicsPipelineState(world one src alpha)", oneSrcAlphaBlendDesc, rasterDesc, dx12.worldOneSrcAlphaPso) ||
        !createWorldBlendVariant("CreateGraphicsPipelineState(world zero one)", zeroOneBlendDesc, rasterDesc, dx12.worldZeroOnePso) ||
        !createWorldBlendVariant("CreateGraphicsPipelineState(world zero inv src color)", zeroInvSrcColorBlendDesc, rasterDesc, dx12.worldZeroInvSrcColorPso) ||
        !createWorldBlendVariant("CreateGraphicsPipelineState(world one inv src color)", oneInvSrcColorBlendDesc, rasterDesc, dx12.worldOneInvSrcColorPso) ||
        !createWorldBlendVariant("CreateGraphicsPipelineState(world dst color one)", dstColorOneBlendDesc, rasterDesc, dx12.worldDstColorOnePso) ||
        !createWorldBlendVariant("CreateGraphicsPipelineState(world dst alpha zero)", dstAlphaZeroBlendDesc, rasterDesc, dx12.worldDstAlphaZeroPso) ||
        !createWorldBlendVariant("CreateGraphicsPipelineState(world premultiplied alpha no cull)", premultipliedBlendDesc, noCullRasterDesc, dx12.worldPremultipliedNoCullPso) ||
        !createWorldBlendVariant("CreateGraphicsPipelineState(world one src alpha no cull)", oneSrcAlphaBlendDesc, noCullRasterDesc, dx12.worldOneSrcAlphaNoCullPso) ||
        !createWorldBlendVariant("CreateGraphicsPipelineState(world zero one no cull)", zeroOneBlendDesc, noCullRasterDesc, dx12.worldZeroOneNoCullPso) ||
        !createWorldBlendVariant("CreateGraphicsPipelineState(world zero inv src color no cull)", zeroInvSrcColorBlendDesc, noCullRasterDesc, dx12.worldZeroInvSrcColorNoCullPso) ||
        !createWorldBlendVariant("CreateGraphicsPipelineState(world one inv src color no cull)", oneInvSrcColorBlendDesc, noCullRasterDesc, dx12.worldOneInvSrcColorNoCullPso) ||
        !createWorldBlendVariant("CreateGraphicsPipelineState(world dst color one no cull)", dstColorOneBlendDesc, noCullRasterDesc, dx12.worldDstColorOneNoCullPso) ||
        !createWorldBlendVariant("CreateGraphicsPipelineState(world dst alpha zero no cull)", dstAlphaZeroBlendDesc, noCullRasterDesc, dx12.worldDstAlphaZeroNoCullPso)) {
        return qfalse;
    }

    if (!createWorldBlendEqualVariant("CreateGraphicsPipelineState(world premultiplied alpha equal)", premultipliedBlendDesc, rasterDesc, dx12.worldPremultipliedEqualPso) ||
        !createWorldBlendEqualVariant("CreateGraphicsPipelineState(world one src alpha equal)", oneSrcAlphaBlendDesc, rasterDesc, dx12.worldOneSrcAlphaEqualPso) ||
        !createWorldBlendEqualVariant("CreateGraphicsPipelineState(world zero one equal)", zeroOneBlendDesc, rasterDesc, dx12.worldZeroOneEqualPso) ||
        !createWorldBlendEqualVariant("CreateGraphicsPipelineState(world zero inv src color equal)", zeroInvSrcColorBlendDesc, rasterDesc, dx12.worldZeroInvSrcColorEqualPso) ||
        !createWorldBlendEqualVariant("CreateGraphicsPipelineState(world one inv src color equal)", oneInvSrcColorBlendDesc, rasterDesc, dx12.worldOneInvSrcColorEqualPso) ||
        !createWorldBlendEqualVariant("CreateGraphicsPipelineState(world dst color one equal)", dstColorOneBlendDesc, rasterDesc, dx12.worldDstColorOneEqualPso) ||
        !createWorldBlendEqualVariant("CreateGraphicsPipelineState(world dst alpha zero equal)", dstAlphaZeroBlendDesc, rasterDesc, dx12.worldDstAlphaZeroEqualPso) ||
        !createWorldBlendEqualVariant("CreateGraphicsPipelineState(world premultiplied alpha equal no cull)", premultipliedBlendDesc, noCullRasterDesc, dx12.worldPremultipliedEqualNoCullPso) ||
        !createWorldBlendEqualVariant("CreateGraphicsPipelineState(world one src alpha equal no cull)", oneSrcAlphaBlendDesc, noCullRasterDesc, dx12.worldOneSrcAlphaEqualNoCullPso) ||
        !createWorldBlendEqualVariant("CreateGraphicsPipelineState(world zero one equal no cull)", zeroOneBlendDesc, noCullRasterDesc, dx12.worldZeroOneEqualNoCullPso) ||
        !createWorldBlendEqualVariant("CreateGraphicsPipelineState(world zero inv src color equal no cull)", zeroInvSrcColorBlendDesc, noCullRasterDesc, dx12.worldZeroInvSrcColorEqualNoCullPso) ||
        !createWorldBlendEqualVariant("CreateGraphicsPipelineState(world one inv src color equal no cull)", oneInvSrcColorBlendDesc, noCullRasterDesc, dx12.worldOneInvSrcColorEqualNoCullPso) ||
        !createWorldBlendEqualVariant("CreateGraphicsPipelineState(world dst color one equal no cull)", dstColorOneBlendDesc, noCullRasterDesc, dx12.worldDstColorOneEqualNoCullPso) ||
        !createWorldBlendEqualVariant("CreateGraphicsPipelineState(world dst alpha zero equal no cull)", dstAlphaZeroBlendDesc, noCullRasterDesc, dx12.worldDstAlphaZeroEqualNoCullPso)) {
        return qfalse;
    }

    depthDesc.DepthEnable = TRUE;
    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    psoDesc.DepthStencilState = depthDesc;
    psoDesc.RasterizerState = noCullRasterDesc;
    psoDesc.PS = { worldPixelShader->GetBufferPointer(), worldPixelShader->GetBufferSize() };
    psoDesc.BlendState = worldBlendDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldNoCullPso)), "CreateGraphicsPipelineState(world no cull)")) {
        return qfalse;
    }

    psoDesc.PS = { worldAlphaPixelShader->GetBufferPointer(), worldAlphaPixelShader->GetBufferSize() };
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldAlphaNoCullPso)), "CreateGraphicsPipelineState(world alpha no cull)")) {
        return qfalse;
    }

    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
    psoDesc.DepthStencilState = depthDesc;
    psoDesc.PS = { worldPixelShader->GetBufferPointer(), worldPixelShader->GetBufferSize() };
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldEqualNoCullPso)), "CreateGraphicsPipelineState(world equal no cull)")) {
        return qfalse;
    }

    psoDesc.PS = { worldAlphaPixelShader->GetBufferPointer(), worldAlphaPixelShader->GetBufferSize() };
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldAlphaEqualNoCullPso)), "CreateGraphicsPipelineState(world alpha equal no cull)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    psoDesc.DepthStencilState = depthDesc;

    psoDesc.RasterizerState = noCullDecalRasterDesc;
    psoDesc.PS = { worldPixelShader->GetBufferPointer(), worldPixelShader->GetBufferSize() };
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldOpaqueDecalNoCullPso)), "CreateGraphicsPipelineState(world opaque decal no cull)")) {
        return qfalse;
    }

    psoDesc.PS = { worldAlphaPixelShader->GetBufferPointer(), worldAlphaPixelShader->GetBufferSize() };
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldAlphaDecalNoCullPso)), "CreateGraphicsPipelineState(world alpha decal no cull)")) {
        return qfalse;
    }
    psoDesc.RasterizerState = noCullRasterDesc;

    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    psoDesc.DepthStencilState = depthDesc;
    psoDesc.PS = { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() };
    psoDesc.BlendState = blendDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldBlendNoCullPso)), "CreateGraphicsPipelineState(world blend no cull)")) {
        return qfalse;
    }

    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldBlendDepthWriteNoCullPso)), "CreateGraphicsPipelineState(world blend depth write no cull)")) {
        return qfalse;
    }

    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldBlendEqualNoCullPso)), "CreateGraphicsPipelineState(world blend equal no cull)")) {
        return qfalse;
    }

    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldBlendDepthWriteEqualNoCullPso)), "CreateGraphicsPipelineState(world blend depth write equal no cull)")) {
        return qfalse;
    }

    depthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    psoDesc.DepthStencilState = depthDesc;

    psoDesc.PS = { worldBlendNoClipPixelShader->GetBufferPointer(), worldBlendNoClipPixelShader->GetBufferSize() };
    psoDesc.BlendState = inverseBlendDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldInverseBlendNoCullPso)), "CreateGraphicsPipelineState(world inverse blend no cull)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldInverseBlendEqualNoCullPso)), "CreateGraphicsPipelineState(world inverse blend equal no cull)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    psoDesc.DepthStencilState = depthDesc;

    psoDesc.PS = { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() };
    psoDesc.BlendState = blendDesc;
    psoDesc.RasterizerState = noCullDecalRasterDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldDecalNoCullPso)), "CreateGraphicsPipelineState(world decal no cull)")) {
        return qfalse;
    }

    psoDesc.RasterizerState = noCullRasterDesc;
    psoDesc.BlendState = additiveBlendDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldAddNoCullPso)), "CreateGraphicsPipelineState(world add no cull)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldAddEqualNoCullPso)), "CreateGraphicsPipelineState(world add equal no cull)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    psoDesc.DepthStencilState = depthDesc;

    psoDesc.RasterizerState = noCullDecalRasterDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldAddDecalNoCullPso)), "CreateGraphicsPipelineState(world add decal no cull)")) {
        return qfalse;
    }

    psoDesc.RasterizerState = noCullRasterDesc;
    psoDesc.BlendState = filterBlendDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldFilterNoCullPso)), "CreateGraphicsPipelineState(world filter no cull)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
    psoDesc.DepthStencilState = depthDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldFilterEqualNoCullPso)), "CreateGraphicsPipelineState(world filter equal no cull)")) {
        return qfalse;
    }
    depthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    psoDesc.DepthStencilState = depthDesc;

    psoDesc.RasterizerState = noCullDecalRasterDesc;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&dx12.worldFilterDecalNoCullPso)), "CreateGraphicsPipelineState(world filter decal no cull)")) {
        return qfalse;
    }

    psoDesc.RasterizerState = rasterDesc;

    D3D12_DEPTH_STENCIL_DESC skinnedOpaqueDepthDesc = {};
    skinnedOpaqueDepthDesc.DepthEnable = TRUE;
    skinnedOpaqueDepthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    skinnedOpaqueDepthDesc.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    skinnedOpaqueDepthDesc.StencilEnable = FALSE;

    D3D12_DEPTH_STENCIL_DESC skinnedBlendDepthDesc = skinnedOpaqueDepthDesc;
    skinnedBlendDepthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

    D3D12_DEPTH_STENCIL_DESC skinnedOpaqueEqualDepthDesc = skinnedOpaqueDepthDesc;
    skinnedOpaqueEqualDepthDesc.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;

    D3D12_DEPTH_STENCIL_DESC skinnedBlendEqualDepthDesc = skinnedBlendDepthDesc;
    skinnedBlendEqualDepthDesc.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;

    auto createSkinnedPso = [&](const char *name,
                                D3D12_SHADER_BYTECODE pixelShaderBytecode,
                                const D3D12_BLEND_DESC &blendState,
                                const D3D12_DEPTH_STENCIL_DESC &depthState,
                                const D3D12_RASTERIZER_DESC &rasterState,
                                ComPtr<ID3D12PipelineState> &target) -> qboolean {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC skinnedDesc = {};
        skinnedDesc.InputLayout = { skinnedInputLayout, (UINT)(sizeof(skinnedInputLayout) / sizeof(skinnedInputLayout[0])) };
        skinnedDesc.pRootSignature = dx12.rootSignature.Get();
        skinnedDesc.VS = { skinnedWorldVertexShader->GetBufferPointer(), skinnedWorldVertexShader->GetBufferSize() };
        skinnedDesc.PS = pixelShaderBytecode;
        skinnedDesc.BlendState = blendState;
        skinnedDesc.SampleMask = UINT_MAX;
        skinnedDesc.RasterizerState = rasterState;
        skinnedDesc.DepthStencilState = depthState;
        skinnedDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        skinnedDesc.NumRenderTargets = 1;
        skinnedDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        skinnedDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        skinnedDesc.SampleDesc.Count = 1;
        return DX12_Check(dx12.device->CreateGraphicsPipelineState(&skinnedDesc, IID_PPV_ARGS(target.ReleaseAndGetAddressOf())), name);
    };

    if (!createSkinnedPso("CreateGraphicsPipelineState(skinned world)",
            { worldPixelShader->GetBufferPointer(), worldPixelShader->GetBufferSize() },
            worldBlendDesc, skinnedOpaqueDepthDesc, rasterDesc, dx12.skinnedWorldPso) ||
        !createSkinnedPso("CreateGraphicsPipelineState(skinned world alpha)",
            { worldAlphaPixelShader->GetBufferPointer(), worldAlphaPixelShader->GetBufferSize() },
            worldBlendDesc, skinnedOpaqueDepthDesc, rasterDesc, dx12.skinnedWorldAlphaPso) ||
        !createSkinnedPso("CreateGraphicsPipelineState(skinned world blend)",
            { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() },
            blendDesc, skinnedBlendDepthDesc, rasterDesc, dx12.skinnedWorldBlendPso) ||
        !createSkinnedPso("CreateGraphicsPipelineState(skinned world blend depth write)",
            { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() },
            blendDesc, skinnedOpaqueDepthDesc, rasterDesc, dx12.skinnedWorldBlendDepthWritePso) ||
        !createSkinnedPso("CreateGraphicsPipelineState(skinned world no cull)",
            { worldPixelShader->GetBufferPointer(), worldPixelShader->GetBufferSize() },
            worldBlendDesc, skinnedOpaqueDepthDesc, noCullRasterDesc, dx12.skinnedWorldNoCullPso) ||
        !createSkinnedPso("CreateGraphicsPipelineState(skinned world alpha no cull)",
            { worldAlphaPixelShader->GetBufferPointer(), worldAlphaPixelShader->GetBufferSize() },
            worldBlendDesc, skinnedOpaqueDepthDesc, noCullRasterDesc, dx12.skinnedWorldAlphaNoCullPso) ||
        !createSkinnedPso("CreateGraphicsPipelineState(skinned world blend no cull)",
            { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() },
            blendDesc, skinnedBlendDepthDesc, noCullRasterDesc, dx12.skinnedWorldBlendNoCullPso)) {
        return qfalse;
    }

    if (!createSkinnedPso("CreateGraphicsPipelineState(skinned world blend depth write no cull)",
            { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() },
            blendDesc, skinnedOpaqueDepthDesc, noCullRasterDesc, dx12.skinnedWorldBlendDepthWriteNoCullPso)) {
        return qfalse;
    }

    if (!createSkinnedPso("CreateGraphicsPipelineState(skinned world equal)",
            { worldPixelShader->GetBufferPointer(), worldPixelShader->GetBufferSize() },
            worldBlendDesc, skinnedOpaqueEqualDepthDesc, rasterDesc, dx12.skinnedWorldEqualPso) ||
        !createSkinnedPso("CreateGraphicsPipelineState(skinned world alpha equal)",
            { worldAlphaPixelShader->GetBufferPointer(), worldAlphaPixelShader->GetBufferSize() },
            worldBlendDesc, skinnedOpaqueEqualDepthDesc, rasterDesc, dx12.skinnedWorldAlphaEqualPso) ||
        !createSkinnedPso("CreateGraphicsPipelineState(skinned world blend equal)",
            { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() },
            blendDesc, skinnedBlendEqualDepthDesc, rasterDesc, dx12.skinnedWorldBlendEqualPso) ||
        !createSkinnedPso("CreateGraphicsPipelineState(skinned world blend depth write equal)",
            { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() },
            blendDesc, skinnedOpaqueEqualDepthDesc, rasterDesc, dx12.skinnedWorldBlendDepthWriteEqualPso) ||
        !createSkinnedPso("CreateGraphicsPipelineState(skinned world equal no cull)",
            { worldPixelShader->GetBufferPointer(), worldPixelShader->GetBufferSize() },
            worldBlendDesc, skinnedOpaqueEqualDepthDesc, noCullRasterDesc, dx12.skinnedWorldEqualNoCullPso) ||
        !createSkinnedPso("CreateGraphicsPipelineState(skinned world alpha equal no cull)",
            { worldAlphaPixelShader->GetBufferPointer(), worldAlphaPixelShader->GetBufferSize() },
            worldBlendDesc, skinnedOpaqueEqualDepthDesc, noCullRasterDesc, dx12.skinnedWorldAlphaEqualNoCullPso) ||
        !createSkinnedPso("CreateGraphicsPipelineState(skinned world blend equal no cull)",
            { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() },
            blendDesc, skinnedBlendEqualDepthDesc, noCullRasterDesc, dx12.skinnedWorldBlendEqualNoCullPso) ||
        !createSkinnedPso("CreateGraphicsPipelineState(skinned world blend depth write equal no cull)",
            { worldBlendPixelShader->GetBufferPointer(), worldBlendPixelShader->GetBufferSize() },
            blendDesc, skinnedOpaqueEqualDepthDesc, noCullRasterDesc, dx12.skinnedWorldBlendDepthWriteEqualNoCullPso)) {
        return qfalse;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC shadowDesc = psoDesc;
    D3D12_BLEND_DESC shadowBlendDesc = {};
    shadowBlendDesc.RenderTarget[0].RenderTargetWriteMask = 0;
    D3D12_RASTERIZER_DESC shadowRasterDesc = rasterDesc;
    shadowRasterDesc.CullMode = D3D12_CULL_MODE_BACK;
    shadowRasterDesc.DepthBias = 700;
    shadowRasterDesc.DepthBiasClamp = 0.00035f;
    shadowRasterDesc.SlopeScaledDepthBias = 1.10f;
    D3D12_DEPTH_STENCIL_DESC shadowDepthDesc = {};
    shadowDepthDesc.DepthEnable = TRUE;
    shadowDepthDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    shadowDepthDesc.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    shadowDepthDesc.StencilEnable = FALSE;
    shadowDesc.VS = { shadowVertexShader->GetBufferPointer(), shadowVertexShader->GetBufferSize() };
    shadowDesc.PS = {};
    shadowDesc.BlendState = shadowBlendDesc;
    shadowDesc.RasterizerState = shadowRasterDesc;
    shadowDesc.DepthStencilState = shadowDepthDesc;
    shadowDesc.NumRenderTargets = 0;
    memset(shadowDesc.RTVFormats, 0, sizeof(shadowDesc.RTVFormats));
    shadowDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&shadowDesc, IID_PPV_ARGS(&dx12.shadowDepthPso)), "CreateGraphicsPipelineState(shadow depth)")) {
        return qfalse;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC skinnedShadowDesc = shadowDesc;
    skinnedShadowDesc.InputLayout = { skinnedInputLayout, (UINT)(sizeof(skinnedInputLayout) / sizeof(skinnedInputLayout[0])) };
    skinnedShadowDesc.VS = { skinnedShadowVertexShader->GetBufferPointer(), skinnedShadowVertexShader->GetBufferSize() };
    if (!DX12_Check(dx12.device->CreateGraphicsPipelineState(&skinnedShadowDesc, IID_PPV_ARGS(&dx12.skinnedShadowDepthPso)), "CreateGraphicsPipelineState(skinned shadow depth)")) {
        return qfalse;
    }

    return qtrue;
}

static qboolean DX12_CreateDepthResources()
{
    D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
    dsvHeapDesc.NumDescriptors = 1;
    dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (!DX12_Check(dx12.device->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&dx12.dsvHeap)), "CreateDescriptorHeap(DSV)")) {
        return qfalse;
    }
    dx12.dsvDescriptorSize = dx12.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

    D3D12_RESOURCE_DESC depthDesc = {};
    depthDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    depthDesc.Alignment = 0;
    depthDesc.Width = dx12.width;
    depthDesc.Height = dx12.height;
    depthDesc.DepthOrArraySize = 1;
    depthDesc.MipLevels = 1;
    depthDesc.Format = DXGI_FORMAT_D32_FLOAT;
    depthDesc.SampleDesc.Count = 1;
    depthDesc.SampleDesc.Quality = 0;
    depthDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    depthDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE clearValue = {};
    clearValue.Format = DXGI_FORMAT_D32_FLOAT;
    clearValue.DepthStencil.Depth = 0.0f;
    clearValue.DepthStencil.Stencil = 0;

    D3D12_HEAP_PROPERTIES heapProps = DX12_HeapProperties(D3D12_HEAP_TYPE_DEFAULT);
    if (!DX12_Check(dx12.device->CreateCommittedResource(
            &heapProps,
            D3D12_HEAP_FLAG_NONE,
            &depthDesc,
            D3D12_RESOURCE_STATE_DEPTH_WRITE,
            &clearValue,
            IID_PPV_ARGS(&dx12.depthStencil)), "CreateCommittedResource(depth)")) {
        return qfalse;
    }

    dx12.device->CreateDepthStencilView(dx12.depthStencil.Get(), NULL, dx12.dsvHeap->GetCPUDescriptorHandleForHeapStart());
    return qtrue;
}

static qboolean DX12_Create2DResources()
{
    D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc = {};
    srvHeapDesc.NumDescriptors = DX12_MAX_MATERIALS;
    srvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (!DX12_Check(dx12.device->CreateDescriptorHeap(&srvHeapDesc, IID_PPV_ARGS(&dx12.srvHeap)), "CreateDescriptorHeap(SRV)")) {
        return qfalse;
    }

    dx12.srvDescriptorSize = dx12.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    dx12.srvUsed = 0;

    const UINT64 vertexBufferSize = (UINT64)sizeof(dx12_vertex_t) * 4u * DX12_MAX_QUADS;
    D3D12_HEAP_PROPERTIES uploadHeap = DX12_HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
    D3D12_RESOURCE_DESC bufferDesc = DX12_BufferDesc(vertexBufferSize);

    for (UINT i = 0; i < DX12_FRAME_COUNT; i++) {
        if (!DX12_Check(dx12.device->CreateCommittedResource(
                &uploadHeap,
                D3D12_HEAP_FLAG_NONE,
                &bufferDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ,
                NULL,
                IID_PPV_ARGS(&dx12.vertexUpload[i])), "CreateCommittedResource(vertex upload)")) {
            return qfalse;
        }

        D3D12_RANGE readRange = {};
        if (!DX12_Check(dx12.vertexUpload[i]->Map(0, &readRange, (void **)&dx12.vertexMapped[i]), "Map(vertex upload)")) {
            return qfalse;
        }
    }

    if (!DX12_CreateDepthResources()) {
        return qfalse;
    }
    return DX12_Create2DPipeline();
}

static void DX12_RegisterCvars()
{
    r_mode = ri.Cvar_Get("r_mode", "-2", CVAR_ARCHIVE | CVAR_LATCH);
    r_fullscreen = ri.Cvar_Get("r_fullscreen", "0", CVAR_ARCHIVE | CVAR_LATCH);
    r_noborder = ri.Cvar_Get("r_noborder", "0", CVAR_ARCHIVE | CVAR_LATCH);
    r_allowResize = ri.Cvar_Get("r_allowResize", "0", CVAR_ARCHIVE);
    r_centerWindow = ri.Cvar_Get("r_centerWindow", "1", CVAR_ARCHIVE);
    r_swapInterval = ri.Cvar_Get("r_swapInterval", "1", CVAR_ARCHIVE);
    r_customwidth = ri.Cvar_Get("r_customwidth", "1600", CVAR_ARCHIVE | CVAR_LATCH);
    r_customheight = ri.Cvar_Get("r_customheight", "1024", CVAR_ARCHIVE | CVAR_LATCH);
    r_customaspect = ri.Cvar_Get("r_customaspect", "1", CVAR_ARCHIVE | CVAR_LATCH);
    r_dx12Debug = ri.Cvar_Get("r_dx12Debug", "0", CVAR_ARCHIVE | CVAR_LATCH);
    r_dx12Keep43 = ri.Cvar_Get("r_dx12Keep43", "1", CVAR_ARCHIVE | CVAR_LATCH);
    r_dx12Anisotropy = ri.Cvar_Get("r_dx12Anisotropy", "4", CVAR_ARCHIVE | CVAR_LATCH);
    r_dx12MipBias = ri.Cvar_Get("r_dx12MipBias", "-0.10", CVAR_ARCHIVE | CVAR_LATCH);
}

static qboolean DX12_GetModeInfo(UINT *width, UINT *height, float *aspect)
{
    const int mode = r_mode ? r_mode->integer : -2;
    SDL_DisplayMode desktopMode;

    if (r_fullscreen && r_fullscreen->integer) {
        if (SDL_GetDesktopDisplayMode(0, &desktopMode) == 0 && desktopMode.w > 0 && desktopMode.h > 0) {
            *width = (UINT)desktopMode.w;
            *height = (UINT)desktopMode.h;
        } else {
            *width = 1280;
            *height = 720;
        }
        *aspect = (float)*width / (float)*height;
        return qtrue;
    }

    if (mode == -2) {
        if (SDL_GetDesktopDisplayMode(0, &desktopMode) == 0 && desktopMode.w > 0 && desktopMode.h > 0) {
            *width = (UINT)desktopMode.w;
            *height = (UINT)desktopMode.h;
        } else {
            *width = 1280;
            *height = 720;
        }

        if (r_dx12Keep43 && r_dx12Keep43->integer) {
            const float targetAspect = 4.0f / 3.0f;
            const float desktopAspect = (float)*width / (float)*height;
            if (desktopAspect > targetAspect) {
                *width = (UINT)((float)*height * targetAspect + 0.5f);
            } else if (desktopAspect < targetAspect) {
                *height = (UINT)((float)*width / targetAspect + 0.5f);
            }
        }

        *aspect = (float)*width / (float)*height;
        return qtrue;
    }

    if (mode == -1) {
        *width = (UINT)((r_customwidth && r_customwidth->integer > 0) ? r_customwidth->integer : 1600);
        *height = (UINT)((r_customheight && r_customheight->integer > 0) ? r_customheight->integer : 1024);
        *aspect = (r_customaspect && r_customaspect->value > 0.0f) ? r_customaspect->value : ((float)*width / (float)*height);
        return qtrue;
    }

    if (mode < 0 || mode >= (int)(sizeof(dx12_vidModes) / sizeof(dx12_vidModes[0]))) {
        return qfalse;
    }

    const vidmode_t *vm = &dx12_vidModes[mode];
    *width = (UINT)vm->width;
    *height = (UINT)vm->height;
    *aspect = (float)vm->width / ((float)vm->height * vm->pixelAspect);
    return qtrue;
}

static void DX12_WaitForGpu()
{
    if (!dx12.queue || !dx12.fence || !dx12.fenceEvent) {
        return;
    }

    const UINT64 fenceValue = dx12.fenceValues[dx12.frameIndex];
    if (SUCCEEDED(dx12.queue->Signal(dx12.fence.Get(), fenceValue))) {
        dx12.fenceValues[dx12.frameIndex]++;

        if (dx12.fence->GetCompletedValue() < fenceValue) {
            dx12.fence->SetEventOnCompletion(fenceValue, dx12.fenceEvent);
            WaitForSingleObject(dx12.fenceEvent, INFINITE);
        }
    }
}

static void DX12_MoveToNextFrame()
{
    const UINT64 currentFenceValue = dx12.fenceValues[dx12.frameIndex];

    if (SUCCEEDED(dx12.queue->Signal(dx12.fence.Get(), currentFenceValue))) {
        dx12.frameIndex = dx12.swapChain->GetCurrentBackBufferIndex();

        if (dx12.fence->GetCompletedValue() < dx12.fenceValues[dx12.frameIndex]) {
            const Uint64 waitStart = SDL_GetPerformanceCounter();
            dx12.fence->SetEventOnCompletion(dx12.fenceValues[dx12.frameIndex], dx12.fenceEvent);
            WaitForSingleObject(dx12.fenceEvent, INFINITE);
            const Uint64 frequency = SDL_GetPerformanceFrequency();
            if (frequency > 0) {
                dx12_stats.gpuWaitMs += (float)((double)(SDL_GetPerformanceCounter() - waitStart) * 1000.0 / (double)frequency);
            }
        }

        dx12.fenceValues[dx12.frameIndex] = currentFenceValue + 1;
    }
}

static qboolean DX12_CreateWindow()
{
    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        if (SDL_Init(SDL_INIT_VIDEO) != 0) {
            ri.Printf(PRINT_ALL, "DX12: SDL_Init(SDL_INIT_VIDEO) failed: %s\n", SDL_GetError());
            return qfalse;
        }
    }

    float aspect = 4.0f / 3.0f;
    if (!DX12_GetModeInfo(&dx12.width, &dx12.height, &aspect)) {
        ri.Printf(PRINT_ALL, "DX12: invalid r_mode %d\n", r_mode ? r_mode->integer : 0);
        return qfalse;
    }

    int x = SDL_WINDOWPOS_UNDEFINED;
    int y = SDL_WINDOWPOS_UNDEFINED;
    SDL_DisplayMode desktopMode;
    if (!(r_fullscreen && r_fullscreen->integer) && r_centerWindow && r_centerWindow->integer && SDL_GetDesktopDisplayMode(0, &desktopMode) == 0) {
        x = (desktopMode.w / 2) - ((int)dx12.width / 2);
        y = (desktopMode.h / 2) - ((int)dx12.height / 2);
    }

    Uint32 flags = SDL_WINDOW_HIDDEN;
    if (r_allowResize && r_allowResize->integer) {
        flags |= SDL_WINDOW_RESIZABLE;
    }
    if (r_fullscreen && r_fullscreen->integer) {
        flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    } else if (r_noborder && r_noborder->integer) {
        flags |= SDL_WINDOW_BORDERLESS;
    }

    dx12.window = SDL_CreateWindow(CLIENT_WINDOW_TITLE " DX12", x, y, (int)dx12.width, (int)dx12.height, flags);
    if (!dx12.window) {
        ri.Printf(PRINT_ALL, "DX12: SDL_CreateWindow failed: %s\n", SDL_GetError());
        return qfalse;
    }

    int actualWidth = 0;
    int actualHeight = 0;
    SDL_GetWindowSize(dx12.window, &actualWidth, &actualHeight);
    if (actualWidth > 0 && actualHeight > 0) {
        dx12.width = (UINT)actualWidth;
        dx12.height = (UINT)actualHeight;
    }

    SDL_SysWMinfo wmInfo;
    SDL_VERSION(&wmInfo.version);
    if (!SDL_GetWindowWMInfo(dx12.window, &wmInfo) || wmInfo.subsystem != SDL_SYSWM_WINDOWS) {
        ri.Printf(PRINT_ALL, "DX12: SDL_GetWindowWMInfo failed: %s\n", SDL_GetError());
        return qfalse;
    }

    dx12.hwnd = wmInfo.info.win.window;
    return dx12.hwnd != NULL ? qtrue : qfalse;
}

static const char *DX12_RaytracingTierName(int tier)
{
    if (tier >= (int)D3D12_RAYTRACING_TIER_1_1) {
        return "1.1";
    }
    if (tier >= (int)D3D12_RAYTRACING_TIER_1_0) {
        return "1.0";
    }
    return "off";
}

static void DX12_QueryDeviceFeatures()
{
    dx12.raytracingTier = (int)D3D12_RAYTRACING_TIER_NOT_SUPPORTED;
    if (!dx12.device) {
        return;
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5 = {};
    if (SUCCEEDED(dx12.device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options5, sizeof(options5)))) {
        dx12.raytracingTier = (int)options5.RaytracingTier;
    }
}

static qboolean DX12_CreateDevice()
{
    UINT factoryFlags = 0;

    if (r_dx12Debug && r_dx12Debug->integer) {
        ComPtr<ID3D12Debug> debugController;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugController)))) {
            debugController->EnableDebugLayer();
            factoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
        }
    }

    if (!DX12_Check(CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&dx12.factory)), "CreateDXGIFactory2")) {
        return qfalse;
    }

    ComPtr<IDXGIAdapter1> adapter;
    for (UINT adapterIndex = 0; dx12.factory->EnumAdapters1(adapterIndex, &adapter) != DXGI_ERROR_NOT_FOUND; adapterIndex++) {
        DXGI_ADAPTER_DESC1 desc;
        adapter->GetDesc1(&desc);

        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
            adapter.Reset();
            continue;
        }

        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dx12.device)))) {
            WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, dx12.adapterName, sizeof(dx12.adapterName), NULL, NULL);
            break;
        }

        adapter.Reset();
    }

    if (!dx12.device) {
        ComPtr<IDXGIAdapter> warpAdapter;
        if (!DX12_Check(dx12.factory->EnumWarpAdapter(IID_PPV_ARGS(&warpAdapter)), "EnumWarpAdapter")) {
            return qfalse;
        }
        if (!DX12_Check(D3D12CreateDevice(warpAdapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dx12.device)), "D3D12CreateDevice(WARP)")) {
            return qfalse;
        }
        snprintf(dx12.adapterName, sizeof(dx12.adapterName), "%s", "WARP");
    }
    DX12_QueryDeviceFeatures();

    D3D12_COMMAND_QUEUE_DESC queueDesc = {};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queueDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    if (!DX12_Check(dx12.device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&dx12.queue)), "CreateCommandQueue")) {
        return qfalse;
    }

    DXGI_SWAP_CHAIN_DESC1 swapDesc = {};
    swapDesc.BufferCount = DX12_FRAME_COUNT;
    swapDesc.Width = dx12.width;
    swapDesc.Height = dx12.height;
    swapDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swapDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    swapDesc.SampleDesc.Count = 1;

    ComPtr<IDXGISwapChain1> swapChain1;
    if (!DX12_Check(dx12.factory->CreateSwapChainForHwnd(dx12.queue.Get(), dx12.hwnd, &swapDesc, NULL, NULL, &swapChain1), "CreateSwapChainForHwnd")) {
        return qfalse;
    }

    dx12.factory->MakeWindowAssociation(dx12.hwnd, DXGI_MWA_NO_ALT_ENTER);

    if (!DX12_Check(swapChain1.As(&dx12.swapChain), "IDXGISwapChain3")) {
        return qfalse;
    }
    dx12.frameIndex = dx12.swapChain->GetCurrentBackBufferIndex();

    D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
    rtvHeapDesc.NumDescriptors = DX12_FRAME_COUNT;
    rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (!DX12_Check(dx12.device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&dx12.rtvHeap)), "CreateDescriptorHeap(RTV)")) {
        return qfalse;
    }
    dx12.rtvDescriptorSize = dx12.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = dx12.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (UINT i = 0; i < DX12_FRAME_COUNT; i++) {
        if (!DX12_Check(dx12.swapChain->GetBuffer(i, IID_PPV_ARGS(&dx12.renderTargets[i])), "GetBuffer")) {
            return qfalse;
        }
        dx12.device->CreateRenderTargetView(dx12.renderTargets[i].Get(), NULL, rtvHandle);
        rtvHandle.ptr += dx12.rtvDescriptorSize;

        if (!DX12_Check(dx12.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&dx12.allocators[i])), "CreateCommandAllocator")) {
            return qfalse;
        }
    }

    if (!DX12_Check(dx12.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, dx12.allocators[dx12.frameIndex].Get(), NULL, IID_PPV_ARGS(&dx12.commandList)), "CreateCommandList")) {
        return qfalse;
    }
    dx12.commandList->Close();

    if (!DX12_Check(dx12.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&dx12.fence)), "CreateFence")) {
        return qfalse;
    }
    dx12.fenceValues[dx12.frameIndex] = 1;
    dx12.fenceEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (!dx12.fenceEvent) {
        ri.Printf(PRINT_ALL, "DX12: CreateEvent failed\n");
        return qfalse;
    }

    DX12_ResetMaterials();
    if (!DX12_Create2DResources()) {
        return qfalse;
    }
    if (!DX12_CreateWhiteMaterial()) {
        return qfalse;
    }
    DX12_InitRenderModules();

    return qtrue;
}

static void DX12_FillGlConfig()
{
    memset(&glConfig, 0, sizeof(glConfig));

    snprintf(glConfig.renderer_string, sizeof(glConfig.renderer_string), "OpenMOHAA DirectX 12");
    snprintf(glConfig.vendor_string, sizeof(glConfig.vendor_string), "%s", dx12.adapterName);
    snprintf(glConfig.version_string, sizeof(glConfig.version_string), "D3D12 feature level 11_0 DXR %s", DX12_RaytracingTierName(dx12.raytracingTier));
    snprintf(glConfig.extensions_string, sizeof(glConfig.extensions_string), "dxgi flip-discard rtv-clear dxr-tier-%s", DX12_RaytracingTierName(dx12.raytracingTier));

    glConfig.maxTextureSize = 16384;
    glConfig.numTextureUnits = 16;
    glConfig.colorBits = 32;
    glConfig.depthBits = 24;
    glConfig.stencilBits = 8;
    glConfig.driverType = GLDRV_ICD;
    glConfig.hardwareType = GLHW_GENERIC;
    glConfig.deviceSupportsGamma = qfalse;
    glConfig.textureCompression = TC_NONE;
    glConfig.textureEnvAddAvailable = qfalse;
    glConfig.vidWidth = (int)dx12.width;
    glConfig.vidHeight = (int)dx12.height;
    glConfig.windowAspect = (float)dx12.width / (float)dx12.height;
    glConfig.displayFrequency = 0;
    glConfig.isFullscreen = (r_fullscreen && r_fullscreen->integer) ? qtrue : qfalse;
    glConfig.stereoEnabled = qfalse;
    DX12_Set2DWindow(0, 0, glConfig.vidWidth, glConfig.vidHeight, 0.0f, (float)glConfig.vidWidth, (float)glConfig.vidHeight, 0.0f);

    snprintf(dx12.info, sizeof(dx12.info),
        "DIRECTX 12\n"
        "DX12_RENDERER: %s\n"
        "DX12_ADAPTER: %s\n"
        "DX12_DXR_TIER: %s\n"
        "MODE: %d x %d%s\n",
        glConfig.renderer_string,
        glConfig.vendor_string,
        DX12_RaytracingTierName(dx12.raytracingTier),
        glConfig.vidWidth,
        glConfig.vidHeight,
        glConfig.isFullscreen ? " fullscreen" : "");
}

qboolean DX12_Init()
{
    if (dx12.initialized) {
        return qtrue;
    }

    ri.Printf(PRINT_ALL, "Initializing DirectX 12 renderer\n");

    DX12_RegisterCvars();

    if (!DX12_CreateWindow()) {
        DX12_Shutdown(qtrue);
        return qfalse;
    }

    if (!DX12_CreateDevice()) {
        DX12_Shutdown(qtrue);
        return qfalse;
    }

    DX12_FillGlConfig();

    SDL_ShowWindow(dx12.window);
    ri.IN_Init(dx12.window);

    dx12.initialized = true;
    ri.Printf(PRINT_ALL, "DX12_RENDERER: %s\n", glConfig.renderer_string);
    ri.Printf(PRINT_ALL, "DX12_ADAPTER: %s\n", glConfig.vendor_string);
    ri.FS_WriteFile("dx12_backend_used.txt", "renderer_dx12 loaded\n", 21);

    return qtrue;
}

void DX12_Shutdown(qboolean destroyWindow)
{
    SDL_Window *window = dx12.window;

    if (dx12.initialized) {
        ri.IN_Shutdown();
    }

    if (dx12.frameOpen && dx12.commandList) {
        dx12.commandList->Close();
        dx12.frameOpen = false;
    }

    DX12_WaitForGpu();

    if (dx12.fenceEvent) {
        CloseHandle(dx12.fenceEvent);
    }

    for (UINT i = 0; i < DX12_FRAME_COUNT; i++) {
        if (dx12.vertexUpload[i] && dx12.vertexMapped[i]) {
            dx12.vertexUpload[i]->Unmap(0, NULL);
            dx12.vertexMapped[i] = NULL;
        }
    }

    DX12_ShutdownRenderModules();
    DX12_ResetMaterials();
    DX12_ResetShaderAliases();

    if (window) {
        SDL_DestroyWindow(window);
    }

    if (destroyWindow) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }

    dx12 = dx12_state_t();
}

void DX12_BeginFrame()
{
    if (!dx12.initialized || dx12.frameOpen) {
        return;
    }

    dx12.allocators[dx12.frameIndex]->Reset();
    dx12.commandList->Reset(dx12.allocators[dx12.frameIndex].Get(), NULL);
    dx12.vertexOffset = 0;
    DX12_SetWorldDepthRange(0.0f, 1.0f);
    DX12_BeginFrameStats();

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource = dx12.renderTargets[dx12.frameIndex].Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    dx12.commandList->ResourceBarrier(1, &barrier);

    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = dx12.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtvHandle.ptr += (SIZE_T)dx12.frameIndex * dx12.rtvDescriptorSize;
    D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = {};
    D3D12_CPU_DESCRIPTOR_HANDLE *dsvPtr = NULL;
    if (dx12.dsvHeap && dx12.depthStencil) {
        dsvHandle = dx12.dsvHeap->GetCPUDescriptorHandleForHeapStart();
        dsvPtr = &dsvHandle;
    }

    dx12.commandList->OMSetRenderTargets(1, &rtvHandle, FALSE, dsvPtr);
    dx12.commandList->ClearRenderTargetView(rtvHandle, dx12.clearColor, 0, NULL);
    if (dsvPtr) {
        dx12.commandList->ClearDepthStencilView(dsvHandle, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, NULL);
    }

    D3D12_VIEWPORT viewport = {};
    viewport.TopLeftX = 0.0f;
    viewport.TopLeftY = 0.0f;
    viewport.Width = (float)dx12.width;
    viewport.Height = (float)dx12.height;
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;

    D3D12_RECT scissor = dx12.scissorEnabled ? dx12.scissorRect : D3D12_RECT{ 0, 0, (LONG)dx12.width, (LONG)dx12.height };

    ID3D12DescriptorHeap *heaps[] = { dx12.srvHeap.Get() };
    dx12.commandList->SetDescriptorHeaps(1, heaps);
    dx12.commandList->SetGraphicsRootSignature(dx12.rootSignature.Get());
    dx12.commandList->SetPipelineState(dx12.quadPso.Get());
    dx12.commandList->RSSetViewports(1, &viewport);
    dx12.commandList->RSSetScissorRects(1, &scissor);
    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

    DX12_SetScreenConstants();

    dx12.frameOpen = true;
    DX12_BeginRenderModulesFrame();
}

void DX12_ClearSceneDepth()
{
    if (!dx12.frameOpen || !dx12.commandList || !dx12.dsvHeap) {
        return;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = dx12.dsvHeap->GetCPUDescriptorHandleForHeapStart();
    dx12.commandList->ClearDepthStencilView(dsvHandle, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, NULL);
}

void DX12_EndFrame()
{
    if (!dx12.initialized) {
        return;
    }

    if (!dx12.frameOpen) {
        DX12_BeginFrame();
    }

    DX12_EndRenderModulesFrame();
    DX12_DrawDiagnosticsOverlay();

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource = dx12.renderTargets[dx12.frameIndex].Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    dx12.commandList->ResourceBarrier(1, &barrier);

    dx12.commandList->Close();
    ID3D12CommandList *lists[] = { dx12.commandList.Get() };
    dx12.queue->ExecuteCommandLists(1, lists);

    const UINT syncInterval = (r_swapInterval && r_swapInterval->integer > 0) ? 1u : 0u;
    const Uint64 presentStart = SDL_GetPerformanceCounter();
    dx12.swapChain->Present(syncInterval, 0);
    const Uint64 performanceFrequency = SDL_GetPerformanceFrequency();
    dx12_stats.presentMs = performanceFrequency > 0
        ? (float)((double)(SDL_GetPerformanceCounter() - presentStart) * 1000.0 / (double)performanceFrequency)
        : 0.0f;

    dx12.frameOpen = false;
    dx12_stats.gpuWaitMs = 0.0f;
    DX12_MoveToNextFrame();
    DX12_EndFrameStats();
}

const char *DX12_GraphicsInfo()
{
    return dx12.info;
}
