#include "tr_dx12_private.h"

static float DX12_TransformX(float x)
{
    const float denom = dx12.orthoRight - dx12.orthoLeft;
    if (denom == 0.0f || dx12.viewW <= 0) {
        return x;
    }

    return (float)dx12.viewX + ((x - dx12.orthoLeft) / denom) * (float)dx12.viewW;
}

static float DX12_TransformY(float y)
{
    const float denom = dx12.orthoBottom - dx12.orthoTop;
    if (denom == 0.0f || dx12.viewH <= 0) {
        return y;
    }

    return (float)dx12.viewY + ((y - dx12.orthoTop) / denom) * (float)dx12.viewH;
}

void DX12_Set2DWindow(int x, int y, int w, int h, float left, float right, float bottom, float top)
{
    dx12.viewX = x;
    dx12.viewY = (int)dx12.height - y - h;
    dx12.viewW = w;
    dx12.viewH = h;
    dx12.orthoLeft = left;
    dx12.orthoRight = right;
    dx12.orthoBottom = bottom;
    dx12.orthoTop = top;

    if (dx12.viewW <= 0) {
        dx12.viewW = (int)dx12.width;
    }
    if (dx12.viewH <= 0) {
        dx12.viewH = (int)dx12.height;
    }
}

void DX12_SetScissor(int x, int y, int width, int height)
{
    dx12.scissorEnabled = width > 0 && height > 0;
    dx12.scissorRect.left = x;
    dx12.scissorRect.top = (LONG)dx12.height - y - height;
    dx12.scissorRect.right = x + width;
    dx12.scissorRect.bottom = dx12.scissorRect.top + height;

    if (dx12.frameOpen) {
        D3D12_RECT scissor = dx12.scissorEnabled ? dx12.scissorRect : D3D12_RECT{ 0, 0, (LONG)dx12.width, (LONG)dx12.height };
        dx12.commandList->RSSetScissorRects(1, &scissor);
    }
}

void DX12_DrawStretchPic(float x, float y, float w, float h, float s1, float t1, float s2, float t2, qhandle_t hShader, const float *color)
{
    dx12_material_t *material;
    dx12_vertex_t *verts;
    D3D12_VERTEX_BUFFER_VIEW vbv;

    if (!dx12.initialized) {
        return;
    }

    material = DX12_MaterialForHandle(hShader);
    if (!material) {
        return;
    }

    if (w <= 0.0f) {
        w = (float)material->width;
    }
    if (h <= 0.0f) {
        h = (float)material->height;
    }

    if (!dx12.frameOpen) {
        DX12_BeginFrame();
    }
    if (!dx12.frameOpen) {
        return;
    }

    const UINT bytesNeeded = (UINT)sizeof(dx12_vertex_t) * 4u;
    if (dx12.vertexOffset + bytesNeeded > (UINT)(sizeof(dx12_vertex_t) * 4u * DX12_MAX_QUADS)) {
        return;
    }

    const float r = color ? color[0] : 1.0f;
    const float g = color ? color[1] : 1.0f;
    const float b = color ? color[2] : 1.0f;
    const float a = (color ? color[3] : 1.0f) * material->alphaScale;
    const float x0 = DX12_TransformX(x);
    const float y0 = DX12_TransformY(y);
    const float x1 = DX12_TransformX(x + w);
    const float y1 = DX12_TransformY(y + h);

    verts = (dx12_vertex_t *)(dx12.vertexMapped[dx12.frameIndex] + dx12.vertexOffset);
    const float drawR = material->usesGlobalColor ? r : 1.0f;
    const float drawG = material->usesGlobalColor ? g : 1.0f;
    const float drawB = material->usesGlobalColor ? b : 1.0f;

    verts[0] = { x0, y0, 0.0f, 1.0f, s1, t1, drawR, drawG, drawB, a };
    verts[1] = { x1, y0, 0.0f, 1.0f, s2, t1, drawR, drawG, drawB, a };
    verts[2] = { x0, y1, 0.0f, 1.0f, s1, t2, drawR, drawG, drawB, a };
    verts[3] = { x1, y1, 0.0f, 1.0f, s2, t2, drawR, drawG, drawB, a };

    vbv.BufferLocation = dx12.vertexUpload[dx12.frameIndex]->GetGPUVirtualAddress() + dx12.vertexOffset;
    vbv.SizeInBytes = bytesNeeded;
    vbv.StrideInBytes = sizeof(dx12_vertex_t);

    int pickerDraw = -1;
    qboolean pickerHighlight = qfalse;
    if (DX12_SurfacePickerWantsDraws()) {
        dx12_surface_picker_desc_t pickerDesc;
        pickerDesc.category = "ui";
        pickerDesc.pass = "2d";
        pickerDesc.source = "DX12_DrawStretchPic";
        pickerDesc.hShader = hShader;
        pickerDesc.numVerts = 4;
        pickerDesc.depthTest = qfalse;
        pickerDesc.translucentPass = material->translucent ? qtrue : qfalse;
        pickerDesc.forceNoCull = qtrue;
        pickerDraw = DX12_SurfacePickerRegisterDraw(&pickerDesc);
        pickerHighlight = DX12_SurfacePickerShouldHighlight(pickerDraw);
    }

    dx12.commandList->SetPipelineState(dx12.quadPso.Get());
    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    dx12.commandList->IASetVertexBuffers(0, 1, &vbv);
    DX12_BindMaterial(hShader);
    if (pickerHighlight) {
        DX12_SurfacePickerSetOverride(qtrue);
    }
    dx12.commandList->DrawInstanced(4, 1, 0, 0);
    if (pickerHighlight) {
        DX12_SurfacePickerSetOverride(qfalse);
    }

    DX12_RecordDrawCall(qfalse, 4);
    dx12.vertexOffset += bytesNeeded;
}

void DX12_DrawTilePic(float x, float y, float w, float h, qhandle_t hShader, int offsetX, int offsetY, const float *color)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material) {
        return;
    }

    const float invW = material->width > 0 ? 1.0f / (float)material->width : 1.0f;
    const float invH = material->height > 0 ? 1.0f / (float)material->height : 1.0f;

    DX12_DrawStretchPic(
        x + (float)offsetX,
        y + (float)offsetY,
        w,
        h,
        x * invW,
        y * invH,
        (x + w) * invW,
        (y + h) * invH,
        hShader,
        color);
}

void DX12_DrawBox(float x, float y, float w, float h, const float *color)
{
    DX12_DrawStretchPic(x, y, w, h, 0.0f, 0.0f, 1.0f, 1.0f, dx12_whiteMaterial, color);
}

void DX12_DrawStretchRaw(int x, int y, int w, int h, int cols, int rows, int components, const byte *data, const float *color)
{
    byte *converted = NULL;
    const byte *rgba = data;
    dx12_material_t *material;

    if (!dx12.initialized || !data || cols <= 0 || rows <= 0) {
        return;
    }

    if (components != 4) {
        converted = (byte *)ri.Malloc(cols * rows * 4);
        if (!converted) {
            return;
        }

        for (int i = 0; i < cols * rows; i++) {
            if (components >= 3) {
                converted[i * 4 + 0] = data[i * components + 0];
                converted[i * 4 + 1] = data[i * components + 1];
                converted[i * 4 + 2] = data[i * components + 2];
                converted[i * 4 + 3] = 255;
            } else {
                converted[i * 4 + 0] = data[i];
                converted[i * 4 + 1] = data[i];
                converted[i * 4 + 2] = data[i];
                converted[i * 4 + 3] = 255;
            }
        }
        rgba = converted;
    }

    if (!dx12_rawMaterial) {
        if (dx12_numMaterials + 1 >= DX12_MAX_MATERIALS) {
            if (converted) {
                ri.Free(converted);
            }
            return;
        }
        dx12_rawMaterial = (qhandle_t)(++dx12_numMaterials);
        material = &dx12_materials[dx12_rawMaterial];
        *material = dx12_material_t();
        material->used = true;
        DX12_CopyString(material->name, sizeof(material->name), "*raw");
    } else {
        material = &dx12_materials[dx12_rawMaterial];
    }

    if (DX12_CreateTexture(material, rgba, cols, rows)) {
        DX12_DrawStretchPic((float)x, (float)y, (float)w, (float)h, 0.0f, 0.0f, 1.0f, 1.0f, dx12_rawMaterial, color);
    }

    if (converted) {
        ri.Free(converted);
    }
}

static void DX12_DrawTriangleListOne(qhandle_t hShader, const dx12_vertex_t *srcVerts, int numVerts, qboolean useDepth, qboolean translucent, qboolean forceNoCull)
{
    if (!dx12.initialized || !srcVerts || numVerts < 3) {
        return;
    }

    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material) {
        return;
    }

    if (!dx12.frameOpen) {
        DX12_BeginFrame();
    }
    if (!dx12.frameOpen) {
        return;
    }

    const UINT bytesNeeded = (UINT)sizeof(dx12_vertex_t) * (UINT)numVerts;
    if (dx12.vertexOffset + bytesNeeded > (UINT)(sizeof(dx12_vertex_t) * 4u * DX12_MAX_QUADS)) {
        return;
    }

    dx12_vertex_t *dstVerts = (dx12_vertex_t *)(dx12.vertexMapped[dx12.frameIndex] + dx12.vertexOffset);
    for (int i = 0; i < numVerts; i++) {
        dstVerts[i] = srcVerts[i];
        dstVerts[i].a *= material->alphaScale;
    }

    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    vbv.BufferLocation = dx12.vertexUpload[dx12.frameIndex]->GetGPUVirtualAddress() + dx12.vertexOffset;
    vbv.SizeInBytes = bytesNeeded;
    vbv.StrideInBytes = sizeof(dx12_vertex_t);

    if (useDepth) {
        dx12.commandList->SetPipelineState(DX12_WorldPsoForMaterialEx(hShader, translucent, forceNoCull));
    } else {
        dx12.commandList->SetPipelineState(dx12.quadPso.Get());
    }
    if (useDepth) {
        DX12_SetProjectedWorldConstants();
        DX12_BindLightingResources();
    }

    int pickerDraw = -1;
    qboolean pickerHighlight = qfalse;
    if (DX12_SurfacePickerWantsDraws()) {
        dx12_surface_picker_desc_t pickerDesc;
        pickerDesc.category = useDepth ? "world" : "ui";
        pickerDesc.pass = useDepth ? (translucent ? "translucent" : "opaque") : "2d-triangle";
        pickerDesc.source = "DX12_DrawTriangleListOne";
        pickerDesc.hShader = hShader;
        pickerDesc.numVerts = numVerts;
        pickerDesc.depthTest = useDepth;
        pickerDesc.translucentPass = translucent;
        pickerDesc.forceNoCull = forceNoCull;
        pickerDraw = DX12_SurfacePickerRegisterDraw(&pickerDesc);
        pickerHighlight = DX12_SurfacePickerShouldHighlight(pickerDraw);
    }

    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dx12.commandList->IASetVertexBuffers(0, 1, &vbv);
    DX12_BindMaterial(hShader);
    if (pickerHighlight) {
        DX12_SurfacePickerSetOverride(qtrue);
    }
    dx12.commandList->DrawInstanced((UINT)numVerts, 1, 0, 0);
    if (pickerHighlight) {
        DX12_SurfacePickerSetOverride(qfalse);
    }

    DX12_RecordDrawCall(useDepth, numVerts);
    dx12.vertexOffset += bytesNeeded;
}

static void DX12_DrawTriangleListInternal(qhandle_t hShader, const dx12_vertex_t *srcVerts, int numVerts, qboolean useDepth, qboolean translucent, qboolean forceNoCull)
{
    if (!useDepth) {
        DX12_DrawTriangleListOne(hShader, srcVerts, numVerts, useDepth, translucent, forceNoCull);
        return;
    }

    if (DX12_MaterialUsesTranslucentPass(hShader) == translucent) {
        DX12_DrawTriangleListOne(hShader, srcVerts, numVerts, useDepth, translucent, forceNoCull);
    }

    const int layerCount = DX12_MaterialLayerCount(hShader);
    for (int i = 0; i < layerCount; i++) {
        const qhandle_t layer = DX12_MaterialLayerHandle(hShader, i);
        if (layer && DX12_MaterialUsesTranslucentPass(layer) == translucent) {
            DX12_DrawTriangleListOne(layer, srcVerts, numVerts, useDepth, translucent, forceNoCull);
        }
    }
}

void DX12_DrawTrianglePic(const vec2_t vPoints[3], const vec2_t vTexCoords[3], qhandle_t hShader, const float *color)
{
    if (!vPoints || !vTexCoords) {
        return;
    }

    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material) {
        return;
    }

    const float r = color ? color[0] : 1.0f;
    const float g = color ? color[1] : 1.0f;
    const float b = color ? color[2] : 1.0f;
    const float a = color ? color[3] : 1.0f;
    const float drawR = material->usesGlobalColor ? r : 1.0f;
    const float drawG = material->usesGlobalColor ? g : 1.0f;
    const float drawB = material->usesGlobalColor ? b : 1.0f;

    dx12_vertex_t verts[3] = {};
    for (int i = 0; i < 3; i++) {
        verts[i].x = DX12_TransformX(vPoints[i][0]);
        verts[i].y = DX12_TransformY(vPoints[i][1]);
        verts[i].z = 0.0f;
        verts[i].w = 1.0f;
        verts[i].u = vTexCoords[i][0];
        verts[i].v = vTexCoords[i][1];
        verts[i].r = drawR;
        verts[i].g = drawG;
        verts[i].b = drawB;
        verts[i].a = a;
        verts[i].worldValid = 0.0f;
        verts[i].normalValid = 0.0f;
    }

    DX12_DrawTriangleListOne(hShader, verts, 3, qfalse, material->translucent ? qtrue : qfalse, qtrue);
}

void DX12_DrawSkyTriangleList(qhandle_t hShader, const dx12_vertex_t *srcVerts, int numVerts)
{
    if (!dx12.initialized || !dx12.skyPso || !srcVerts || numVerts < 3) {
        return;
    }
    if (!DX12_MaterialForHandle(hShader)) {
        return;
    }

    if (!dx12.frameOpen) {
        DX12_BeginFrame();
    }
    if (!dx12.frameOpen) {
        return;
    }

    const UINT bytesNeeded = (UINT)sizeof(dx12_vertex_t) * (UINT)numVerts;
    if (dx12.vertexOffset + bytesNeeded > (UINT)(sizeof(dx12_vertex_t) * 4u * DX12_MAX_QUADS)) {
        return;
    }

    dx12_vertex_t *dstVerts = (dx12_vertex_t *)(dx12.vertexMapped[dx12.frameIndex] + dx12.vertexOffset);
    memcpy(dstVerts, srcVerts, bytesNeeded);

    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    vbv.BufferLocation = dx12.vertexUpload[dx12.frameIndex]->GetGPUVirtualAddress() + dx12.vertexOffset;
    vbv.SizeInBytes = bytesNeeded;
    vbv.StrideInBytes = sizeof(dx12_vertex_t);

    dx12.commandList->SetPipelineState(dx12.skyPso.Get());
    DX12_SetProjectedWorldConstants();

    int pickerDraw = -1;
    qboolean pickerHighlight = qfalse;
    if (DX12_SurfacePickerWantsDraws()) {
        dx12_surface_picker_desc_t pickerDesc;
        pickerDesc.category = "sky";
        pickerDesc.pass = "skybox";
        pickerDesc.source = "DX12_DrawSkyTriangleList";
        pickerDesc.hShader = hShader;
        pickerDesc.numVerts = numVerts;
        pickerDesc.depthTest = qfalse;
        pickerDesc.translucentPass = qfalse;
        pickerDesc.forceNoCull = qtrue;
        pickerDraw = DX12_SurfacePickerRegisterDraw(&pickerDesc);
        pickerHighlight = DX12_SurfacePickerShouldHighlight(pickerDraw);
    }

    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dx12.commandList->IASetVertexBuffers(0, 1, &vbv);
    DX12_BindMaterial(hShader);
    if (pickerHighlight) {
        DX12_SurfacePickerSetOverride(qtrue);
    }
    dx12.commandList->DrawInstanced((UINT)numVerts, 1, 0, 0);
    if (pickerHighlight) {
        DX12_SurfacePickerSetOverride(qfalse);
    }

    DX12_RecordDrawCall(qfalse, numVerts);
    dx12.vertexOffset += bytesNeeded;
}

void DX12_DrawWorldTriangleListEx(qhandle_t hShader, const dx12_vertex_t *srcVerts, int numVerts, qboolean translucent, qboolean forceNoCull)
{
    DX12_DrawTriangleListInternal(hShader, srcVerts, numVerts, qtrue, translucent, forceNoCull);
}

static void DX12_DrawWorldSpaceTriangleListOne(const refdef_t *fd, qhandle_t hShader, const dx12_vertex_t *srcVerts, int numVerts, qboolean translucent, qboolean forceNoCull)
{
    if (!fd || !dx12.initialized || !srcVerts || numVerts < 3) {
        return;
    }

    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material) {
        return;
    }

    if (!dx12.frameOpen) {
        DX12_BeginFrame();
    }
    if (!dx12.frameOpen) {
        return;
    }

    const UINT bytesNeeded = (UINT)sizeof(dx12_vertex_t) * (UINT)numVerts;
    if (dx12.vertexOffset + bytesNeeded > (UINT)(sizeof(dx12_vertex_t) * 4u * DX12_MAX_QUADS)) {
        return;
    }

    dx12_vertex_t *dstVerts = (dx12_vertex_t *)(dx12.vertexMapped[dx12.frameIndex] + dx12.vertexOffset);
    for (int i = 0; i < numVerts; i++) {
        dstVerts[i] = srcVerts[i];
        dstVerts[i].a *= material->alphaScale;
        if (dstVerts[i].worldValid == 0.0f) {
            dstVerts[i].wx = dstVerts[i].x;
            dstVerts[i].wy = dstVerts[i].y;
            dstVerts[i].wz = dstVerts[i].z;
            dstVerts[i].worldValid = 1.0f;
        }
    }

    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    vbv.BufferLocation = dx12.vertexUpload[dx12.frameIndex]->GetGPUVirtualAddress() + dx12.vertexOffset;
    vbv.SizeInBytes = bytesNeeded;
    vbv.StrideInBytes = sizeof(dx12_vertex_t);

    dx12.commandList->SetPipelineState(DX12_WorldPsoForMaterialEx(hShader, translucent, forceNoCull));

    DX12_SetWorldViewConstants(fd);
    DX12_BindLightingResources();

    int pickerDraw = -1;
    qboolean pickerHighlight = qfalse;
    if (DX12_SurfacePickerWantsDraws()) {
        dx12_surface_picker_desc_t pickerDesc;
        pickerDesc.category = "scene";
        pickerDesc.pass = translucent ? "translucent" : "opaque";
        pickerDesc.source = "DX12_DrawWorldSpaceTriangleListOne";
        pickerDesc.hShader = hShader;
        pickerDesc.numVerts = numVerts;
        pickerDesc.depthTest = qtrue;
        pickerDesc.translucentPass = translucent;
        pickerDesc.forceNoCull = forceNoCull;
        pickerDraw = DX12_SurfacePickerRegisterDraw(&pickerDesc);
        pickerHighlight = DX12_SurfacePickerShouldHighlight(pickerDraw);
    }

    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dx12.commandList->IASetVertexBuffers(0, 1, &vbv);
    DX12_BindMaterial(hShader);
    if (pickerHighlight) {
        DX12_SurfacePickerSetOverride(qtrue);
    }
    dx12.commandList->DrawInstanced((UINT)numVerts, 1, 0, 0);
    if (pickerHighlight) {
        DX12_SurfacePickerSetOverride(qfalse);
    }

    dx12_stats.worldInputTris += numVerts / 3;
    dx12_stats.worldDrawnTris += numVerts / 3;
    DX12_RecordDrawCall(qtrue, numVerts);
    dx12.vertexOffset += bytesNeeded;
}

static void DX12_DrawWorldSpaceTriangleListInternal(const refdef_t *fd, qhandle_t hShader, const dx12_vertex_t *srcVerts, int numVerts, qboolean translucent, qboolean forceNoCull)
{
    if (DX12_MaterialUsesTranslucentPass(hShader) == translucent) {
        DX12_DrawWorldSpaceTriangleListOne(fd, hShader, srcVerts, numVerts, translucent, forceNoCull);
    }

    const int layerCount = DX12_MaterialLayerCount(hShader);
    for (int i = 0; i < layerCount; i++) {
        const qhandle_t layer = DX12_MaterialLayerHandle(hShader, i);
        if (layer && DX12_MaterialUsesTranslucentPass(layer) == translucent) {
            DX12_DrawWorldSpaceTriangleListOne(fd, layer, srcVerts, numVerts, translucent, forceNoCull);
        }
    }
}

void DX12_DrawWorldSpaceTriangleList(const refdef_t *fd, qhandle_t hShader, const dx12_vertex_t *srcVerts, int numVerts, qboolean translucent)
{
    DX12_DrawWorldSpaceTriangleListInternal(fd, hShader, srcVerts, numVerts, translucent, qfalse);
}

void DX12_DrawWorldSpaceTriangleListEx(const refdef_t *fd, qhandle_t hShader, const dx12_vertex_t *srcVerts, int numVerts, qboolean translucent, qboolean forceNoCull)
{
    DX12_DrawWorldSpaceTriangleListInternal(fd, hShader, srcVerts, numVerts, translucent, forceNoCull);
}
