# Desktop Retro Overlay - thirdParty example

Si es tu primera vez en este código, empieza por [START_HERE.md](START_HERE.md).
Explica el recorrido de un fotograma y qué archivo tocar para cada cambio.

New example for `C:/LightDX12`, branch `version-0.3.0`, inspired by the desktop
retro-filter concept in `C:/LightWeightD3D12/samples/DesktopRetroOverlay`.
The original repository is not required to build or run this example.
The shared GPU capture implementation and CRT shaders retain their existing
behavior; the application, ownership model, effect API and preset model have
been rebuilt around independent responsibilities.

## Build and run

```powershell
cmake -S C:/LightDX12 -B C:/LightDX12/build -DLDX12_BUILD_DESKTOP_RETRO_OVERLAY=ON
cmake --build C:/LightDX12/build --config Release --target DesktopRetroOverlay
C:/LightDX12/build/samples/thirdParty/DesktopRetroOverlay/Release/DesktopRetroOverlay.exe
```

Source: `samples/thirdParty/DesktopRetroOverlay`. Visual Studio folder:
`thirdParty/DesktopRetroOverlay`. The example starts on the primary monitor with
PS2 Clean selected. Keep `DesktopRetroOverlay/shaders` beside the executable when
copying it elsewhere; paths resolve from the executable, independently of the
working directory.

Disable the example with `LDX12_BUILD_DESKTOP_RETRO_OVERLAY=OFF`. It also builds
independently with App, Utils and the regular examples disabled.

## Architecture

| Module / target | Responsibility |
| --- | --- |
| `main.cpp` | Entry point only. |
| `OverlayApp.cpp` | Entrada pequeña: argumentos, apartamento WinRT y presentación de errores. |
| `OverlayApplication.hpp/.cpp` | Ciclo legible del programa: eventos, captura, render, recuperación y apagado. |
| `OverlayControls.hpp/.cpp` | Encapsula ventanas Win32, bandeja y atajos. La aplicación solo recibe `WindowEvents` y no ve callbacks ni estado interno. |
| `EffectPresets.hpp` | Typed `RetroPreset`, logical `EffectSettings` and a single preset table. Independent of Windows and graphics APIs. |
| `RetroRenderer.hpp/.cpp` / `DesktopRetroEffects` | Owns pipelines and temporal textures behind Pimpl. Records commands into any supplied render target, with no dependency on capture, windows or presentation. NewPixie pipelines and textures are allocated only when first needed. |
| `RetroSettings.hpp` | Private CPU/HLSL layouts, separate from the settings edited by the UI. |
| `DesktopCapture.hpp/.cpp` / `DesktopRetroCapture` | Windows Graphics Capture, DX11 device, shared GPU textures and fences. Pimpl hides DX11/WinRT. |
| `Win32Support.hpp` | Monitor and HRESULT helpers. |

`DesktopRetroEffects` depends only on Ldx12. `DesktopRetroCapture` adds DX11 and
WinRT; these remain optional example dependencies. The core's DX12-only
`D3D12Native::ImportSampledTexture2D` retains a single-mip RGBA8/BGRA8 texture,
initially in COMMON, on the same device and exposes an SRV. Release that handle
with `RenderDevice::Destroy`.

### Frame contract

1. Capture selects an idle shared texture, copies a frame with DX11, and makes the
   DX12 queue wait on the capture fence.
2. The application passes a texture and its dimensions to `RetroRenderer::Record`,
   together with an output target, logical settings and elapsed time.
3. The renderer records its passes and returns the captured input to COMMON.
4. The application submits/presents, then marks the captured texture as submitted.
   Capture reuses the slot only after the render fence completes.

Preset changes, resizing, resuming and capture recreation invalidate temporal
history. Recreating capture makes the overlay transparent until a new valid frame
arrives, preventing stale texture handles or a black flash. Session generations
reject callbacks from a replaced capture session. Destruction stops capture and
releases renderer resources before shutting down the render device.

### Extending the example

- Add preset values in `EffectPresets.hpp` and wire their selection into the controls.
- Add new passes, GPU constants or intermediate textures inside the renderer; the
  capture backend and controls do not need to know about those resources.
- Reuse `DesktopRetroEffects` for ordinary textures: record into your own command
  buffer and target, then submit with your own presentation policy.
- Replace desktop capture behind `DesktopCapture` while preserving its synchronization
  contract; the renderer has no knowledge of Windows Graphics Capture.

## Controls

| Shortcut | Action |
| --- | --- |
| Tray icon click | Enable / disable overlay |
| Tray icon right-click | Presets, controls and quit |
| Ctrl + Alt + R | Enable / disable overlay |
| Ctrl + Alt + 1 | Simple CRTV |
| Ctrl + Alt + 2 | Amber |
| Ctrl + Alt + 3 | Green phosphor |
| Ctrl + Alt + 4 | PS2 Clean |
| Ctrl + Alt + 5 | NewPixie CRT |
| Ctrl + Alt + Up / Down | Adjust intensity |
| Ctrl + Alt + P | Show controls |
| Ctrl + Alt + Q | Quit |

Global shortcuts are available when not already claimed by another application.
`--preset=0` through `--preset=4` select CRTV, amber, green, PS2 Clean and NewPixie.

## Validation

```powershell
cmake --build C:/LightDX12/build --config Debug --target DesktopRetroOverlay
C:/LightDX12/build/samples/thirdParty/DesktopRetroOverlay/Debug/DesktopRetroOverlay.exe --smoke-sequence
```

For real desktop capture, `--smoke-test` renders eight frames with the selected
preset; `--smoke-sequence` renders 28 frames, visits all presets, recreates capture
and resets history. Both keep the overlay hidden, omit tray controls/hotkeys and
have a 15-second loop deadline. They exit with 0 on success and report counts in
`DesktopRetroOverlay-status.txt`; failures return 1 and write
`DesktopRetroOverlay-error.txt`. Files are in the current working directory.
Debug builds check GPU validation errors. These capture checks require an active
Windows desktop and are intentionally not automatic CTest entries.

## Requirements and limitations

- Windows 10 version 2004 or later is required. The app uses
  `WDA_EXCLUDEFROMCAPTURE` so the overlay is absent from its own capture; without
  that exclusion it would recursively capture itself.
- It targets the primary monitor and the GPU that drives it. It does not inject
  into applications or alter the physical monitor, so disabling it immediately
  restores the normal desktop.
- It performs one GPU copy per captured frame and one full-screen post-process
  per presented frame (four passes for NewPixie). Windowed and borderless-fullscreen games normally work, but
  expect a small GPU cost and at least one compositor/capture frame of latency;
  it is not suited to latency-critical competitive play.
- Protected video, the secure/UAC desktop, HDR/10-bit output, and exclusive
  fullscreen applications can be unavailable or fall outside what Desktop
  Graphics Capture can capture. In a hybrid-GPU laptop, run it on the GPU assigned to
  the primary monitor.

## Simple CRTV preset

The colour CRT preset is a clean-room HLSL treatment inspired by
[Simple CRT Shader](https://github.com/yunoda-3DCG/Simple-CRT-Shader): animated
scanlines, mild flicker, small tracking disturbances, RGB phosphor stripes and
subtle chromatic convergence. It intentionally does not use frame history or a
ghost pass, so text and window edges remain readable. Attribution and licensing
are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## PS2 Clean preset

`PS2 Clean (480i)` is a clean-room consumer-CRT treatment tuned for the look of
late PS2-era games: a 512×384 low-bandwidth signal reconstruction, gentle
component colour spread, broad 480-line beams, RGB phosphors and a convex face.
It is intentionally much stronger than the desktop-oriented Simple CRTV preset;
use `Ctrl + Alt + 1` to return to the sharper preset.

## PS2 NewPixie CRT preset

`PS2 NewPixie CRT` preserves the Clean preset and adds a separate multi-pass
path: phosphor persistence, separable horizontal/vertical bloom, channel beam
convergence and rolling scanlines. It is based on the NewPixie CRT pass layout
by Mattias Gustavsson, whose MIT/public-domain terms are recorded in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

