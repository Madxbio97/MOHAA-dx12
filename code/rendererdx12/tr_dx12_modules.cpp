#include "tr_dx12_private.h"

void DX12_InitRenderModules()
{
    DX12_InitLightingModule();
    DX12_InitShadowModule();
    DX12_InitSurfacePickerModule();
}

void DX12_ShutdownRenderModules()
{
    DX12_ShutdownSurfacePickerModule();
    DX12_ShutdownShadowModule();
    DX12_ShutdownLightingModule();
}

void DX12_BeginRenderModulesFrame()
{
    DX12_BeginLightingFrame();
    DX12_BeginShadowFrame();
    DX12_BeginSurfacePickerFrame();
}

void DX12_EndRenderModulesFrame()
{
}
