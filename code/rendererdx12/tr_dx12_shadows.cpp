#include "tr_dx12_private.h"

#include <float.h>
#include <math.h>

static const int DX12_SUN_SHADOW_CASCADES = 3;
static const UINT DX12_DEFAULT_SHADOW_MAP_SIZE = 1536;
static const UINT DX12_DYNAMIC_SHADOW_MAP_SIZE = 1024;

struct dx12_shadow_view_t {
    vec3_t origin = {};
    vec3_t forward = {};
    vec3_t right = {};
    vec3_t up = {};
    float halfSpan = 1.0f;
    float depthSpan = 1.0f;
    float invDepth = 1.0f;
    float radius = 1.0f;
    float viewDepthNear = 0.0f;
    float viewDepthFar = 0.0f;
    int sourceIndex = -1;
};

static ComPtr<ID3D12Resource> dx12_shadowMaps[DX12_SUN_SHADOW_CASCADES];
static ComPtr<ID3D12Resource> dx12_dynamicShadowMap;
static ComPtr<ID3D12DescriptorHeap> dx12_shadowDsvHeap;
static D3D12_GPU_DESCRIPTOR_HANDLE dx12_shadowSrvGpu = {};
static D3D12_GPU_DESCRIPTOR_HANDLE dx12_dynamicShadowSrvGpu = {};
static UINT dx12_shadowSrvIndices[DX12_SUN_SHADOW_CASCADES] = { (UINT)-1, (UINT)-1, (UINT)-1 };
static UINT dx12_dynamicShadowSrvIndex = (UINT)-1;
static D3D12_RESOURCE_STATES dx12_shadowStates[DX12_SUN_SHADOW_CASCADES] = {
    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE
};
static D3D12_RESOURCE_STATES dx12_dynamicShadowState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
static qboolean dx12_shadowReady = qfalse;
static UINT dx12_shadowMapSize = DX12_DEFAULT_SHADOW_MAP_SIZE;
static cvar_t *r_dx12Shadows = NULL;
static cvar_t *r_dx12SunShadows = NULL;
static cvar_t *r_dx12ShadowDistance = NULL;
static cvar_t *r_dx12ShadowStrength = NULL;
static cvar_t *r_dx12ShadowBias = NULL;
static cvar_t *r_dx12ShadowCascades = NULL;
static cvar_t *r_dx12ShadowMapSize = NULL;
static cvar_t *r_dx12ShadowCascadeZNear = NULL;
static cvar_t *r_dx12ShadowCascadeZFar = NULL;
static cvar_t *r_dx12ShadowCascadeZBias = NULL;
static cvar_t *r_dx12DynamicShadows = NULL;
static cvar_t *r_dx12DynamicShadowStrength = NULL;
static cvar_t *r_dx12DynamicShadowBias = NULL;
static cvar_t *r_dx12ShadowStagger = NULL;
static cvar_t *r_dx12DynamicShadowUpdateRate = NULL;

struct dx12_shadow_caster_cull_t {
    qboolean enabled = qfalse;
    vec3_t origin = {};
    vec3_t forward = {};
    vec3_t right = {};
    vec3_t up = {};
    float halfSpan = 1.0f;
    float depthSpan = 1.0f;
};

static dx12_shadow_caster_cull_t dx12_shadowCasterCull;
static dx12_shadow_view_t dx12_cachedSunShadowViews[DX12_SUN_SHADOW_CASCADES];
static qboolean dx12_cachedSunShadowValid[DX12_SUN_SHADOW_CASCADES] = {};
static dx12_shadow_view_t dx12_cachedDynamicShadowView;
static qboolean dx12_cachedDynamicShadowValid = qfalse;

static float DX12_ShadowClamp(float value, float low, float high)
{
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

void DX12_SetShadowCasterCull(qboolean enabled, const vec3_t origin, const vec3_t forward, const vec3_t right, const vec3_t up, float halfSpan, float depthSpan)
{
    dx12_shadowCasterCull = dx12_shadow_caster_cull_t();
    dx12_shadowCasterCull.enabled = enabled;
    if (!enabled || !origin || !forward || !right || !up) {
        return;
    }

    VectorCopy(origin, dx12_shadowCasterCull.origin);
    VectorCopy(forward, dx12_shadowCasterCull.forward);
    VectorCopy(right, dx12_shadowCasterCull.right);
    VectorCopy(up, dx12_shadowCasterCull.up);
    dx12_shadowCasterCull.halfSpan = DX12_ShadowClamp(halfSpan, 1.0f, 20000.0f);
    dx12_shadowCasterCull.depthSpan = DX12_ShadowClamp(depthSpan, 1.0f, 40000.0f);
}

qboolean DX12_ShadowCasterSphereCulled(const vec3_t center, float radius)
{
    if (!dx12_shadowCasterCull.enabled || !center) {
        return qfalse;
    }

    if (radius < 0.0f) {
        radius = 0.0f;
    }

    vec3_t delta;
    VectorSubtract(center, dx12_shadowCasterCull.origin, delta);
    const float f = DotProduct(delta, dx12_shadowCasterCull.forward);
    if (f + radius < 0.0f || f - radius > dx12_shadowCasterCull.depthSpan) {
        return qtrue;
    }

    const float r = DotProduct(delta, dx12_shadowCasterCull.right);
    if (fabsf(r) - radius > dx12_shadowCasterCull.halfSpan) {
        return qtrue;
    }

    const float u = DotProduct(delta, dx12_shadowCasterCull.up);
    if (fabsf(u) - radius > dx12_shadowCasterCull.halfSpan) {
        return qtrue;
    }

    return qfalse;
}

static int DX12_ShadowClampInt(int value, int low, int high)
{
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

static qboolean DX12_ShadowNormalize(vec3_t v)
{
    const float lenSq = DotProduct(v, v);
    if (lenSq <= 0.000001f) {
        return qfalse;
    }
    const float invLen = 1.0f / sqrtf(lenSq);
    VectorScale(v, invLen, v);
    return qtrue;
}

static qboolean DX12_BuildSunShadowAxes(vec3_t lightForward, vec3_t right, vec3_t lightUp)
{
    if (!lightForward || !right || !lightUp) {
        return qfalse;
    }

    DX12_GetActiveSunDirection(lightForward);
    if (!DX12_ShadowNormalize(lightForward)) {
        VectorSet(lightForward, 0.35f, -0.45f, -0.82f);
        DX12_ShadowNormalize(lightForward);
    }

    vec3_t upHint = { 0.0f, 0.0f, 1.0f };
    if (fabsf(DotProduct(upHint, lightForward)) > 0.88f) {
        VectorSet(upHint, 0.0f, 1.0f, 0.0f);
    }

    CrossProduct(upHint, lightForward, right);
    if (!DX12_ShadowNormalize(right)) {
        VectorSet(right, 0.0f, 1.0f, 0.0f);
    }

    CrossProduct(lightForward, right, lightUp);
    if (!DX12_ShadowNormalize(lightUp)) {
        VectorSet(lightUp, 0.0f, 0.0f, 1.0f);
    }
    return qtrue;
}

static qboolean DX12_ShadowViewNeedsImmediateRefresh(const dx12_shadow_view_t *cached, const dx12_shadow_view_t *desired)
{
    if (!cached || !desired) {
        return qtrue;
    }
    if (fabsf(cached->viewDepthFar - desired->viewDepthFar) > 1.0f ||
        DotProduct(cached->forward, desired->forward) < 0.9995f ||
        DotProduct(cached->right, desired->right) < 0.9995f ||
        DotProduct(cached->up, desired->up) < 0.9995f) {
        return qtrue;
    }

    vec3_t delta;
    VectorSubtract(desired->origin, cached->origin, delta);
    const float refreshDistance = Q_max(cached->halfSpan * 0.28f, 96.0f);
    return DotProduct(delta, delta) > refreshDistance * refreshDistance ? qtrue : qfalse;
}

static qboolean DX12_ShouldRefreshSunCascade(int cascade, const dx12_shadow_view_t *desired)
{
    if (cascade < 0 || cascade >= DX12_SUN_SHADOW_CASCADES || !desired || !dx12_cachedSunShadowValid[cascade]) {
        return qtrue;
    }
    if (DX12_ShadowViewNeedsImmediateRefresh(&dx12_cachedSunShadowViews[cascade], desired)) {
        return qtrue;
    }
    if (!r_dx12ShadowStagger || !r_dx12ShadowStagger->integer || cascade == 0) {
        return qtrue;
    }

    const UINT64 frame = dx12_stats.frameNumber;
    if (cascade == 1) {
        return (frame & 1u) == 0u ? qtrue : qfalse;
    }
    return (frame & 3u) == 1u ? qtrue : qfalse;
}

static qboolean DX12_ShouldRefreshDynamicShadow(const dx12_shadow_view_t *desired)
{
    if (!desired || !dx12_cachedDynamicShadowValid ||
        desired->sourceIndex != dx12_cachedDynamicShadowView.sourceIndex) {
        return qtrue;
    }

    vec3_t delta;
    VectorSubtract(desired->origin, dx12_cachedDynamicShadowView.origin, delta);
    const float immediateDistance = Q_max(desired->radius * 0.35f, 128.0f);
    if (DotProduct(delta, delta) > immediateDistance * immediateDistance ||
        DotProduct(desired->forward, dx12_cachedDynamicShadowView.forward) < 0.96f) {
        return qtrue;
    }

    const int updateRate = DX12_ShadowClampInt(
        r_dx12DynamicShadowUpdateRate ? r_dx12DynamicShadowUpdateRate->integer : 2,
        1,
        4);
    return updateRate <= 1 || (dx12_stats.frameNumber % (UINT64)updateRate) == 0 ? qtrue : qfalse;
}

static void DX12_FrustumCornerForDepth(const refdef_t *fd, float depth, float rightSign, float upSign, vec3_t out)
{
    const float tanX = tanf(DEG2RAD(fd->fov_x * 0.5f));
    const float tanY = tanf(DEG2RAD(fd->fov_y * 0.5f));
    VectorCopy(fd->vieworg, out);
    VectorMA(out, depth, fd->viewaxis[0], out);
    VectorMA(out, rightSign * depth * tanX, fd->viewaxis[1], out);
    VectorMA(out, upSign * depth * tanY, fd->viewaxis[2], out);
}

static qboolean DX12_BuildSunShadowCascadeView(
    const refdef_t *fd,
    float viewDepthNear,
    float viewDepthFar,
    const vec3_t lightForward,
    const vec3_t right,
    const vec3_t lightUp,
    dx12_shadow_view_t *view)
{
    if (!fd || !view || viewDepthFar <= viewDepthNear || dx12_shadowMapSize == 0) {
        return qfalse;
    }

    float minR = FLT_MAX;
    float maxR = -FLT_MAX;
    float minU = FLT_MAX;
    float maxU = -FLT_MAX;
    float minF = FLT_MAX;
    float maxF = -FLT_MAX;

    const float depths[2] = { viewDepthNear, viewDepthFar };
    for (int depthIndex = 0; depthIndex < 2; depthIndex++) {
        for (int side = 0; side < 4; side++) {
            vec3_t corner;
            const float rightSign = (side & 1) ? 1.0f : -1.0f;
            const float upSign = (side & 2) ? 1.0f : -1.0f;
            DX12_FrustumCornerForDepth(fd, depths[depthIndex], rightSign, upSign, corner);

            const float r = DotProduct(corner, right);
            const float u = DotProduct(corner, lightUp);
            const float f = DotProduct(corner, lightForward);
            minR = r < minR ? r : minR;
            maxR = r > maxR ? r : maxR;
            minU = u < minU ? u : minU;
            maxU = u > maxU ? u : maxU;
            minF = f < minF ? f : minF;
            maxF = f > maxF ? f : maxF;
        }
    }

    const float cascadeRange = viewDepthFar - viewDepthNear;
    const float margin = DX12_ShadowClamp(cascadeRange * 0.04f, 24.0f, 220.0f);
    float centerR = (minR + maxR) * 0.5f;
    float centerU = (minU + maxU) * 0.5f;
    const float spanR = maxR - minR;
    const float spanU = maxU - minU;
    float halfSpan = (spanR > spanU ? spanR : spanU) * 0.5f + margin;
    halfSpan = DX12_ShadowClamp(halfSpan, 96.0f, 7200.0f);

    const float texel = (halfSpan * 2.0f) / (float)dx12_shadowMapSize;
    if (texel > 0.001f) {
        centerR = floorf(centerR / texel + 0.5f) * texel;
        centerU = floorf(centerU / texel + 0.5f) * texel;
    }

    const float zBias = DX12_ShadowClamp(r_dx12ShadowCascadeZBias ? r_dx12ShadowCascadeZBias->value : -256.0f, -4096.0f, 4096.0f);
    const float casterDepth = DX12_ShadowClamp(viewDepthFar * 0.82f + fabsf(zBias), 850.0f, 7200.0f);
    const float originF = minF - casterDepth + zBias;
    const float depthSpan = DX12_ShadowClamp(maxF - originF + margin, 512.0f, 14000.0f);

    vec3_t origin = {};
    VectorMA(origin, centerR, right, origin);
    VectorMA(origin, centerU, lightUp, origin);
    VectorMA(origin, originF, lightForward, origin);

    VectorCopy(origin, view->origin);
    VectorCopy(lightForward, view->forward);
    VectorCopy(right, view->right);
    VectorCopy(lightUp, view->up);
    view->halfSpan = halfSpan;
    view->depthSpan = depthSpan;
    view->invDepth = depthSpan > 1.0f ? 1.0f / depthSpan : 1.0f;
    view->radius = halfSpan;
    view->viewDepthNear = viewDepthNear;
    view->viewDepthFar = viewDepthFar;
    view->sourceIndex = -1;
    return qtrue;
}

static int DX12_BuildSunShadowCascadeViews(const refdef_t *fd, dx12_shadow_view_t views[DX12_SUN_SHADOW_CASCADES])
{
    if (!fd || !views || fd->fov_x <= 1.0f || fd->fov_y <= 1.0f) {
        return 0;
    }

    vec3_t lightForward;
    vec3_t right;
    vec3_t lightUp;
    if (!DX12_BuildSunShadowAxes(lightForward, right, lightUp)) {
        return 0;
    }

    const int requestedCascades = DX12_ShadowClampInt(r_dx12ShadowCascades ? r_dx12ShadowCascades->integer : 3, 1, DX12_SUN_SHADOW_CASCADES);
    const float fallbackFar = r_dx12ShadowDistance ? r_dx12ShadowDistance->value : 5200.0f;
    const float nearDepth = DX12_ShadowClamp(r_dx12ShadowCascadeZNear ? r_dx12ShadowCascadeZNear->value : 4.0f, 1.0f, 256.0f);
    const float farDepth = DX12_ShadowClamp(r_dx12ShadowCascadeZFar ? r_dx12ShadowCascadeZFar->value : fallbackFar, nearDepth + 256.0f, 16000.0f);
    const float lambda = 0.62f;

    float previousSplit = nearDepth;
    int built = 0;
    for (int i = 0; i < requestedCascades; i++) {
        const float p = (float)(i + 1) / (float)requestedCascades;
        const float logSplit = nearDepth * powf(farDepth / nearDepth, p);
        const float uniformSplit = nearDepth + (farDepth - nearDepth) * p;
        float split = logSplit * lambda + uniformSplit * (1.0f - lambda);
        if (i == requestedCascades - 1) {
            split = farDepth;
        }

        if (DX12_BuildSunShadowCascadeView(fd, previousSplit, split, lightForward, right, lightUp, &views[built])) {
            built++;
        }
        previousSplit = split;
    }

    return built;
}

static qboolean DX12_BuildDynamicShadowView(const refdef_t *fd, dx12_shadow_view_t *view)
{
    if (!fd || !view || fd->fov_x <= 1.0f || fd->fov_y <= 1.0f) {
        return qfalse;
    }

    vec3_t lightOrigin = {};
    vec3_t lightColor = {};
    float radius = 0.0f;
    int sourceIndex = -1;
    if (!DX12_SelectDynamicShadowLight(fd, lightOrigin, &radius, lightColor, &sourceIndex)) {
        return qfalse;
    }

    radius = DX12_ShadowClamp(radius, 96.0f, 1600.0f);

    vec3_t focus;
    const float focusDistance = DX12_ShadowClamp(radius * 0.45f, 128.0f, 700.0f);
    VectorMA(fd->vieworg, focusDistance, fd->viewaxis[0], focus);
    focus[2] += 16.0f;

    vec3_t forward;
    VectorSubtract(focus, lightOrigin, forward);
    if (!DX12_ShadowNormalize(forward)) {
        VectorCopy(fd->viewaxis[0], forward);
        if (!DX12_ShadowNormalize(forward)) {
            VectorSet(forward, 1.0f, 0.0f, 0.0f);
        }
    }

    vec3_t upHint = { 0.0f, 0.0f, 1.0f };
    if (fabsf(DotProduct(upHint, forward)) > 0.86f) {
        VectorSet(upHint, 0.0f, 1.0f, 0.0f);
    }

    vec3_t right;
    CrossProduct(upHint, forward, right);
    if (!DX12_ShadowNormalize(right)) {
        VectorSet(right, 0.0f, 1.0f, 0.0f);
    }

    vec3_t lightUp;
    CrossProduct(forward, right, lightUp);
    if (!DX12_ShadowNormalize(lightUp)) {
        VectorSet(lightUp, 0.0f, 0.0f, 1.0f);
    }

    const float halfSpan = DX12_ShadowClamp(radius * 0.62f, 128.0f, 960.0f);
    const float depthSpan = DX12_ShadowClamp(radius * 1.55f, 256.0f, 2400.0f);
    VectorMA(lightOrigin, -DX12_ShadowClamp(radius * 0.05f, 8.0f, 48.0f), forward, view->origin);
    VectorCopy(forward, view->forward);
    VectorCopy(right, view->right);
    VectorCopy(lightUp, view->up);
    view->halfSpan = halfSpan;
    view->depthSpan = depthSpan;
    view->invDepth = depthSpan > 1.0f ? 1.0f / depthSpan : 1.0f;
    view->radius = radius;
    view->sourceIndex = sourceIndex;
    return qtrue;
}

static void DX12_SetShadowConstants(const dx12_shadow_view_t *view)
{
    if (!dx12.commandList || !view) {
        return;
    }

    float constants[DX12_ROOT_CONSTANT_DWORDS] = {};
    const float invHalfSpan = view->halfSpan > 1.0f ? 1.0f / view->halfSpan : 1.0f;
    constants[2] = 2.0f;
    constants[3] = invHalfSpan;
    constants[4] = view->forward[0];
    constants[5] = view->forward[1];
    constants[6] = view->forward[2];
    constants[7] = 0.0f;
    constants[8] = view->right[0];
    constants[9] = view->right[1];
    constants[10] = view->right[2];
    constants[12] = view->up[0];
    constants[13] = view->up[1];
    constants[14] = view->up[2];
    constants[15] = invHalfSpan;
    constants[16] = view->origin[0];
    constants[17] = view->origin[1];
    constants[18] = view->origin[2];
    constants[19] = view->invDepth;
    dx12.commandList->SetGraphicsRoot32BitConstants(1, DX12_ROOT_CONSTANT_DWORDS, constants, 0);
}

static void DX12_RestoreSceneTargets()
{
    if (!dx12.frameOpen || !dx12.commandList || !dx12.rtvHeap) {
        return;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = dx12.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtvHandle.ptr += (SIZE_T)dx12.frameIndex * dx12.rtvDescriptorSize;

    D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = {};
    D3D12_CPU_DESCRIPTOR_HANDLE *dsvPtr = NULL;
    if (dx12.dsvHeap && dx12.depthStencil) {
        dsvHandle = dx12.dsvHeap->GetCPUDescriptorHandleForHeapStart();
        dsvPtr = &dsvHandle;
    }

    dx12.commandList->OMSetRenderTargets(1, &rtvHandle, FALSE, dsvPtr);

    D3D12_VIEWPORT viewport = {};
    viewport.TopLeftX = 0.0f;
    viewport.TopLeftY = 0.0f;
    viewport.Width = (float)dx12.width;
    viewport.Height = (float)dx12.height;
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;
    D3D12_RECT scissor = dx12.scissorEnabled ? dx12.scissorRect : D3D12_RECT{ 0, 0, (LONG)dx12.width, (LONG)dx12.height };
    dx12.commandList->RSSetViewports(1, &viewport);
    dx12.commandList->RSSetScissorRects(1, &scissor);
}

static void DX12_TransitionShadowResource(ID3D12Resource *resource, D3D12_RESOURCE_STATES *state, D3D12_RESOURCE_STATES nextState)
{
    if (!dx12.commandList || !resource || !state || *state == nextState) {
        return;
    }

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = *state;
    barrier.Transition.StateAfter = nextState;
    dx12.commandList->ResourceBarrier(1, &barrier);
    *state = nextState;
}

static void DX12_TransitionShadow(int cascade, D3D12_RESOURCE_STATES nextState)
{
    if (cascade < 0 || cascade >= DX12_SUN_SHADOW_CASCADES) {
        return;
    }
    DX12_TransitionShadowResource(dx12_shadowMaps[cascade].Get(), &dx12_shadowStates[cascade], nextState);
}

static void DX12_TransitionDynamicShadow(D3D12_RESOURCE_STATES nextState)
{
    DX12_TransitionShadowResource(dx12_dynamicShadowMap.Get(), &dx12_dynamicShadowState, nextState);
}

static qboolean DX12_CreateShadowDepthMap(UINT size, const char *label, ComPtr<ID3D12Resource> *target, D3D12_CPU_DESCRIPTOR_HANDLE dsvCpu, UINT *srvIndex, D3D12_GPU_DESCRIPTOR_HANDLE *srvGpu)
{
    if (!target || !srvIndex || !srvGpu || !dx12.device || !dx12.srvHeap || dx12.srvDescriptorSize == 0) {
        return qfalse;
    }

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = size;
    desc.Height = size;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R32_TYPELESS;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE clearValue = {};
    clearValue.Format = DXGI_FORMAT_D32_FLOAT;
    clearValue.DepthStencil.Depth = 1.0f;
    clearValue.DepthStencil.Stencil = 0;

    D3D12_HEAP_PROPERTIES heapProps = DX12_HeapProperties(D3D12_HEAP_TYPE_DEFAULT);
    char createName[128];
    snprintf(createName, sizeof(createName), "CreateCommittedResource(%s)", label ? label : "shadow map");
    if (!DX12_Check(dx12.device->CreateCommittedResource(
            &heapProps,
            D3D12_HEAP_FLAG_NONE,
            &desc,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            &clearValue,
            IID_PPV_ARGS(target->ReleaseAndGetAddressOf())), createName)) {
        return qfalse;
    }

    D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
    dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
    dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    dx12.device->CreateDepthStencilView(target->Get(), &dsvDesc, dsvCpu);

    *srvIndex = dx12.srvUsed++;
    D3D12_CPU_DESCRIPTOR_HANDLE srvCpu = dx12.srvHeap->GetCPUDescriptorHandleForHeapStart();
    srvCpu.ptr += (SIZE_T)(*srvIndex) * dx12.srvDescriptorSize;
    *srvGpu = dx12.srvHeap->GetGPUDescriptorHandleForHeapStart();
    srvGpu->ptr += (UINT64)(*srvIndex) * dx12.srvDescriptorSize;

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;
    dx12.device->CreateShaderResourceView(target->Get(), &srvDesc, srvCpu);
    return qtrue;
}

void DX12_InitShadowModule()
{
    r_dx12Shadows = ri.Cvar_Get("r_dx12Shadows", "1", CVAR_ARCHIVE);
    r_dx12SunShadows = ri.Cvar_Get("r_dx12SunShadows", "1", CVAR_ARCHIVE);
    r_dx12ShadowDistance = ri.Cvar_Get("r_dx12ShadowDistance", "5200", CVAR_ARCHIVE);
    r_dx12ShadowStrength = ri.Cvar_Get("r_dx12ShadowStrength", "0.78", CVAR_ARCHIVE);
    r_dx12ShadowBias = ri.Cvar_Get("r_dx12ShadowBias", "0.00055", CVAR_ARCHIVE);
    r_dx12ShadowCascades = ri.Cvar_Get("r_dx12ShadowCascades", "3", CVAR_ARCHIVE);
    r_dx12ShadowMapSize = ri.Cvar_Get("r_dx12ShadowMapSize", "1536", CVAR_ARCHIVE);
    r_dx12ShadowCascadeZNear = ri.Cvar_Get("r_dx12ShadowCascadeZNear", "4", CVAR_ARCHIVE);
    r_dx12ShadowCascadeZFar = ri.Cvar_Get("r_dx12ShadowCascadeZFar", "5200", CVAR_ARCHIVE);
    r_dx12ShadowCascadeZBias = ri.Cvar_Get("r_dx12ShadowCascadeZBias", "-256", CVAR_ARCHIVE);
    r_dx12DynamicShadows = ri.Cvar_Get("r_dx12DynamicShadows", "1", CVAR_ARCHIVE);
    r_dx12DynamicShadowStrength = ri.Cvar_Get("r_dx12DynamicShadowStrength", "0.78", CVAR_ARCHIVE);
    r_dx12DynamicShadowBias = ri.Cvar_Get("r_dx12DynamicShadowBias", "0.00090", CVAR_ARCHIVE);
    r_dx12ShadowStagger = ri.Cvar_Get("r_dx12ShadowStagger", "1", CVAR_ARCHIVE);
    r_dx12DynamicShadowUpdateRate = ri.Cvar_Get("r_dx12DynamicShadowUpdateRate", "2", CVAR_ARCHIVE);
    if (r_dx12ShadowBias && r_dx12ShadowBias->value >= 0.0027f && r_dx12ShadowBias->value <= 0.0029f) {
        ri.Cvar_Set("r_dx12ShadowBias", "0.00055");
    }
    if (r_dx12DynamicShadowBias && r_dx12DynamicShadowBias->value >= 0.0039f && r_dx12DynamicShadowBias->value <= 0.0041f) {
        ri.Cvar_Set("r_dx12DynamicShadowBias", "0.00090");
    }
    dx12_shadowReady = qfalse;
    memset(dx12_cachedSunShadowValid, 0, sizeof(dx12_cachedSunShadowValid));
    dx12_cachedDynamicShadowValid = qfalse;
    if (!r_dx12Shadows || !r_dx12Shadows->integer) {
        return;
    }
    if (!dx12.device || !dx12.srvHeap || dx12.srvDescriptorSize == 0) {
        return;
    }
    dx12_shadowMapSize = (UINT)DX12_ShadowClampInt(r_dx12ShadowMapSize ? r_dx12ShadowMapSize->integer : (int)DX12_DEFAULT_SHADOW_MAP_SIZE, 512, 4096);
    if (dx12.srvUsed + (UINT)DX12_SUN_SHADOW_CASCADES + 1u > DX12_MAX_MATERIALS) {
        ri.Printf(PRINT_WARNING, "DX12: no SRV slot for shadow map\n");
        return;
    }

    D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
    dsvHeapDesc.NumDescriptors = DX12_SUN_SHADOW_CASCADES + 1;
    dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (!DX12_Check(dx12.device->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&dx12_shadowDsvHeap)), "CreateDescriptorHeap(shadow DSV)")) {
        return;
    }

    const UINT dsvStep = dx12.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = dx12_shadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
    qboolean created = qtrue;
    D3D12_GPU_DESCRIPTOR_HANDLE unusedCascadeSrv = {};
    for (int i = 0; i < DX12_SUN_SHADOW_CASCADES; i++) {
        D3D12_CPU_DESCRIPTOR_HANDLE cascadeDsv = dsv;
        cascadeDsv.ptr += (SIZE_T)i * dsvStep;
        created = DX12_CreateShadowDepthMap(dx12_shadowMapSize, "sun shadow cascade", &dx12_shadowMaps[i], cascadeDsv, &dx12_shadowSrvIndices[i], i == 0 ? &dx12_shadowSrvGpu : &unusedCascadeSrv);
        if (!created) {
            break;
        }
    }

    D3D12_CPU_DESCRIPTOR_HANDLE dynamicDsv = dsv;
    dynamicDsv.ptr += (SIZE_T)DX12_SUN_SHADOW_CASCADES * dsvStep;
    if (!created || !DX12_CreateShadowDepthMap(DX12_DYNAMIC_SHADOW_MAP_SIZE, "dynamic shadow map", &dx12_dynamicShadowMap, dynamicDsv, &dx12_dynamicShadowSrvIndex, &dx12_dynamicShadowSrvGpu)) {
        for (int i = 0; i < DX12_SUN_SHADOW_CASCADES; i++) {
            dx12_shadowMaps[i].Reset();
            dx12_shadowSrvIndices[i] = (UINT)-1;
        }
        dx12_dynamicShadowMap.Reset();
        dx12_shadowDsvHeap.Reset();
        dx12_shadowSrvGpu = D3D12_GPU_DESCRIPTOR_HANDLE();
        dx12_dynamicShadowSrvGpu = D3D12_GPU_DESCRIPTOR_HANDLE();
        dx12_dynamicShadowSrvIndex = (UINT)-1;
        return;
    }

    for (int i = 0; i < DX12_SUN_SHADOW_CASCADES; i++) {
        dx12_shadowStates[i] = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        dx12_cachedSunShadowValid[i] = qfalse;
    }
    dx12_dynamicShadowState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    dx12_cachedDynamicShadowValid = qfalse;
    dx12_shadowReady = qtrue;
    dx12_stats.shadowMaps = DX12_SUN_SHADOW_CASCADES + 1;
}

void DX12_ShutdownShadowModule()
{
    for (int i = 0; i < DX12_SUN_SHADOW_CASCADES; i++) {
        dx12_shadowMaps[i].Reset();
        dx12_shadowSrvIndices[i] = (UINT)-1;
        dx12_shadowStates[i] = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        dx12_cachedSunShadowValid[i] = qfalse;
    }
    dx12_dynamicShadowMap.Reset();
    dx12_shadowDsvHeap.Reset();
    dx12_shadowSrvGpu = D3D12_GPU_DESCRIPTOR_HANDLE();
    dx12_dynamicShadowSrvGpu = D3D12_GPU_DESCRIPTOR_HANDLE();
    dx12_dynamicShadowSrvIndex = (UINT)-1;
    dx12_dynamicShadowState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    dx12_cachedDynamicShadowValid = qfalse;
    dx12_shadowReady = qfalse;
    dx12_stats.shadowMaps = 0;
}

void DX12_BeginShadowFrame()
{
    dx12_stats.shadowMaps = 0;
}

D3D12_GPU_DESCRIPTOR_HANDLE DX12_ShadowSrvHandle()
{
    return dx12_shadowSrvGpu;
}

qboolean DX12_ShadowResourcesReady()
{
    return dx12_shadowReady;
}

static void DX12_DisableShadowProjections(const refdef_t *fd)
{
    dx12_stats.shadowMaps = 0;
    DX12_SetShadowCasterCull(qfalse, NULL, NULL, NULL, NULL, 1.0f, 1.0f);
    DX12_ClearLightingShadowCascades();
    DX12_SetLightingDynamicShadowProjection(qfalse, -1, NULL, NULL, NULL, NULL, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f);
    DX12_ApplyLighting(fd);
}

static void DX12_SetShadowRenderTarget(D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle, UINT size)
{
    dx12.commandList->OMSetRenderTargets(0, NULL, FALSE, &dsvHandle);
    dx12.commandList->ClearDepthStencilView(dsvHandle, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, NULL);

    D3D12_VIEWPORT viewport = {};
    viewport.TopLeftX = 0.0f;
    viewport.TopLeftY = 0.0f;
    viewport.Width = (float)size;
    viewport.Height = (float)size;
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;
    D3D12_RECT scissor = { 0, 0, (LONG)size, (LONG)size };
    dx12.commandList->RSSetViewports(1, &viewport);
    dx12.commandList->RSSetScissorRects(1, &scissor);
}

static void DX12_RenderShadowCastersForView(const refdef_t *fd)
{
    DX12_RenderWorldShadowCasters(fd);
    DX12_RenderBrushModelShadowCasters();
    DX12_RenderModelShadowCasters(fd);
}

void DX12_RenderShadows(const refdef_t *fd)
{
    if (!fd || !dx12_shadowReady || !dx12.frameOpen || !dx12.commandList || !dx12.shadowDepthPso) {
        DX12_DisableShadowProjections(fd);
        return;
    }
    if (!r_dx12Shadows || !r_dx12Shadows->integer || (fd->rdflags & (RDF_NOWORLDMODEL | RDF_HUD | RDF_HYPERSPACE))) {
        DX12_DisableShadowProjections(fd);
        return;
    }

    dx12_shadow_view_t desiredShadowViews[DX12_SUN_SHADOW_CASCADES] = {};
    const int sunCascadeCount =
        (r_dx12SunShadows && r_dx12SunShadows->integer) ? DX12_BuildSunShadowCascadeViews(fd, desiredShadowViews) : 0;
    dx12_shadow_view_t shadowViews[DX12_SUN_SHADOW_CASCADES] = {};

    const UINT dsvStep = dx12.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    D3D12_CPU_DESCRIPTOR_HANDLE firstDsvHandle = dx12_shadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
    if (sunCascadeCount > 0) {
        dx12.commandList->SetPipelineState(dx12.shadowDepthPso.Get());
        for (int cascade = 0; cascade < sunCascadeCount; cascade++) {
            const qboolean refresh = DX12_ShouldRefreshSunCascade(cascade, &desiredShadowViews[cascade]);
            if (!refresh) {
                shadowViews[cascade] = dx12_cachedSunShadowViews[cascade];
                continue;
            }
            shadowViews[cascade] = desiredShadowViews[cascade];
            DX12_TransitionShadow(cascade, D3D12_RESOURCE_STATE_DEPTH_WRITE);

            D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = firstDsvHandle;
            dsvHandle.ptr += (SIZE_T)cascade * dsvStep;
            DX12_SetShadowRenderTarget(dsvHandle, dx12_shadowMapSize);
            DX12_SetShadowConstants(&shadowViews[cascade]);
            DX12_SetShadowCasterCull(qtrue, shadowViews[cascade].origin, shadowViews[cascade].forward, shadowViews[cascade].right, shadowViews[cascade].up, shadowViews[cascade].halfSpan, shadowViews[cascade].depthSpan);
            DX12_RenderShadowCastersForView(fd);
            dx12_stats.shadowPasses++;
            DX12_SetShadowCasterCull(qfalse, NULL, NULL, NULL, NULL, 1.0f, 1.0f);

            DX12_TransitionShadow(cascade, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            dx12_cachedSunShadowViews[cascade] = shadowViews[cascade];
            dx12_cachedSunShadowValid[cascade] = qtrue;
        }
    }
    for (int cascade = sunCascadeCount; cascade < DX12_SUN_SHADOW_CASCADES; cascade++) {
        dx12_cachedSunShadowValid[cascade] = qfalse;
    }

    dx12_shadow_view_t desiredDynamicShadowView;
    dx12_shadow_view_t dynamicShadowView;
    const qboolean dynamicShadowEnabled =
        (r_dx12DynamicShadows && r_dx12DynamicShadows->integer && DX12_BuildDynamicShadowView(fd, &desiredDynamicShadowView)) ? qtrue : qfalse;
    if (dynamicShadowEnabled) {
        const qboolean refreshDynamic = DX12_ShouldRefreshDynamicShadow(&desiredDynamicShadowView);
        dynamicShadowView = refreshDynamic ? desiredDynamicShadowView : dx12_cachedDynamicShadowView;
        if (refreshDynamic) {
            DX12_TransitionDynamicShadow(D3D12_RESOURCE_STATE_DEPTH_WRITE);

            D3D12_CPU_DESCRIPTOR_HANDLE dynamicDsvHandle = firstDsvHandle;
            dynamicDsvHandle.ptr += (SIZE_T)DX12_SUN_SHADOW_CASCADES * dsvStep;
            DX12_SetShadowRenderTarget(dynamicDsvHandle, DX12_DYNAMIC_SHADOW_MAP_SIZE);
            dx12.commandList->SetPipelineState(dx12.shadowDepthPso.Get());
            DX12_SetShadowConstants(&dynamicShadowView);
            DX12_SetShadowCasterCull(qtrue, dynamicShadowView.origin, dynamicShadowView.forward, dynamicShadowView.right, dynamicShadowView.up, dynamicShadowView.halfSpan, dynamicShadowView.depthSpan);
            DX12_RenderShadowCastersForView(fd);
            dx12_stats.shadowPasses++;
            DX12_SetShadowCasterCull(qfalse, NULL, NULL, NULL, NULL, 1.0f, 1.0f);

            DX12_TransitionDynamicShadow(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            dx12_cachedDynamicShadowView = dynamicShadowView;
            dx12_cachedDynamicShadowValid = qtrue;
        }
    } else {
        dx12_cachedDynamicShadowValid = qfalse;
    }

    DX12_SetShadowCasterCull(qfalse, NULL, NULL, NULL, NULL, 1.0f, 1.0f);
    DX12_RestoreSceneTargets();
    dx12_stats.shadowMaps = sunCascadeCount + (dynamicShadowEnabled ? 1 : 0);

    const float strength = DX12_ShadowClamp(r_dx12ShadowStrength ? r_dx12ShadowStrength->value : 0.78f, 0.0f, 0.92f);
    const float bias = DX12_ShadowClamp(r_dx12ShadowBias ? r_dx12ShadowBias->value : 0.00055f, 0.0f, 0.01f);
    DX12_ClearLightingShadowCascades();
    const float sunTexel = dx12_shadowMapSize > 0 ? 1.0f / (float)dx12_shadowMapSize : 1.0f / (float)DX12_DEFAULT_SHADOW_MAP_SIZE;
    for (int cascade = 0; cascade < sunCascadeCount; cascade++) {
        DX12_SetLightingShadowCascade(cascade, qtrue, shadowViews[cascade].origin, shadowViews[cascade].forward, shadowViews[cascade].right, shadowViews[cascade].up, shadowViews[cascade].halfSpan, shadowViews[cascade].invDepth, shadowViews[cascade].viewDepthFar, sunTexel, strength, bias);
    }
    if (dynamicShadowEnabled) {
        const float dynamicStrength = DX12_ShadowClamp(r_dx12DynamicShadowStrength ? r_dx12DynamicShadowStrength->value : 0.78f, 0.0f, 0.90f);
        const float dynamicBias = DX12_ShadowClamp(r_dx12DynamicShadowBias ? r_dx12DynamicShadowBias->value : 0.00090f, 0.0f, 0.01f);
        DX12_SetLightingDynamicShadowProjection(qtrue, dynamicShadowView.sourceIndex, dynamicShadowView.origin, dynamicShadowView.forward, dynamicShadowView.right, dynamicShadowView.up, dynamicShadowView.halfSpan, dynamicShadowView.invDepth, dynamicShadowView.radius, dynamicStrength, dynamicBias);
    } else {
        DX12_SetLightingDynamicShadowProjection(qfalse, -1, NULL, NULL, NULL, NULL, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f);
    }
    DX12_ApplyLighting(fd);
    DX12_BindLightingResources();
}
