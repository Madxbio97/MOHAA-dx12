# MOHAA DirectX 12 renderer

An experimental standalone DirectX 12 renderer DLL for Medal of Honor: Allied Assault, derived from the [OpenMoHAA](https://github.com/openmoh/openmohaa) codebase.

## Requirements

- Windows 10 or newer
- Visual Studio 2022 with the **Desktop development with C++** workload
- CMake 3.25 or newer
- A DirectX 12-capable GPU and driver

## Build

```powershell
cmake --preset windows-x64
cmake --build --preset windows-x64-release
```

The resulting DLL is written to `build/windows-x64/Release/renderer_dx12.dll`.

## Renderer diagnostics

Press `Delete` in game to toggle the DirectX 12 diagnostics overlay. In addition to draw and visibility counters, it reports presentation time, GPU fence waits, rendered versus active shadow maps, cached light queries, and collision traces.

The main frame-pacing controls are `r_dx12ShadowStagger`, `r_dx12DynamicShadowUpdateRate`, `r_dx12LightOcclusion`, and `r_dx12LightTraceBudget`. Their defaults retain shadows and occlusion while bounding expensive work; setting `r_dx12ShadowStagger 0` or `r_dx12DynamicShadowUpdateRate 1` restores per-frame shadow refreshes.

## Branches and releases

- `main` contains released code.
- `develop` is the integration branch for completed work.
- `feature/*`, `fix/*`, and `release/*` branches are created from `develop`.
- `hotfix/*` branches are created from `main` and merged back into both long-lived branches.
- Version tags use SemVer (`vMAJOR.MINOR.PATCH`). Pushing such a tag builds the x64 DLL and creates a GitHub Release automatically.

See [CONTRIBUTING.md](CONTRIBUTING.md) for the complete workflow.

## License

This project is based on OpenMoHAA and retains the licensing notices in the source files. It is distributed under the GNU General Public License, version 2 or later. See [COPYING.txt](COPYING.txt).

Medal of Honor and related names are trademarks of their respective owners. This is an independent community project.
