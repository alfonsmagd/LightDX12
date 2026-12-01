# Empieza aquí

Este ejemplo conecta tres sistemas distintos:

1. Windows captura el escritorio mediante DX11.
2. Ldx12 aplica el filtro mediante DX12.
3. Win32 crea el overlay, los botones y los atajos.

No necesitas entender los tres a la vez. Sigue este orden.

## 1. El recorrido de un fotograma

Abre `OverlayApplication.cpp` y lee únicamente estos métodos:

```text
Run
 └─ RunOneIteration
     ├─ ApplyWindowEvents
     └─ AcquireAndRenderFrame
         └─ RenderFrame
```

`RunOneIteration` es el centro del ejemplo. Recoge eventos de la ventana,
obtiene una imagen capturada y la manda al renderer.

La línea importante de `RenderFrame` es:

```cpp
renderer->Record(commands, backbuffer, frame, controls.Settings(), elapsedSeconds);
```

Todo lo anterior prepara la entrada. Todo lo posterior envía los comandos a la
GPU y avisa a la captura de que puede reutilizar la textura.

## 2. Cambiar un preset

Abre `EffectPresets.hpp`. Cada fila de `kPresets` contiene el nombre, intensidad,
curvatura, scanlines, aberración cromática y ruido. Puedes ajustar esos números
sin tocar captura, ventanas ni sincronización GPU.

## 3. Cambiar el aspecto visual

Los shaders están en `shaders/`:

- `DesktopRetroOverlayPS.hlsl`: filtro final y todos los presets.
- `NewPixieAccumulatePS.hlsl`: persistencia entre fotogramas.
- `NewPixieBlurPS.hlsl`: bloom en dos direcciones.
- `DesktopRetroOverlayVS.hlsl`: triángulo de pantalla completa; normalmente no
  necesitas modificarlo.

`RetroRenderer.cpp` traduce `EffectSettings` a constantes HLSL y graba los
passes. Lee primero `RetroRenderer::Record`; las funciones auxiliares anteriores
son detalles de NewPixie.

## 4. Cambiar controles o atajos

Abre `OverlayControls.cpp`. Este archivo es el único que conoce mensajes Win32,
el icono de bandeja y los botones. La clase pública en `OverlayControls.hpp`
oculta todos esos detalles. La aplicación recibe un `WindowEvents` y no necesita
entender `WM_SIZE`, `WM_HOTKEY` ni IDs de menús.

## 5. Cambiar la captura

Deja `DesktopCapture.cpp` para el final. Allí viven Windows Graphics Capture,
DX11, las texturas compartidas y los fences DX11/DX12.

La interfaz pequeña está en `DesktopCapture.hpp`:

- `Update`: intenta obtener el fotograma más reciente.
- `GetTexture`: devuelve la textura que leerá DX12.
- `MarkCurrentTextureSubmitted`: evita que DX11 sobrescriba una textura todavía
  usada por DX12.
- `Recreate`: reconstruye la sesión cuando cambia la pantalla.

Si solo quieres crear filtros nuevos, no necesitas abrir este archivo.

## Mapa rápido

| Quiero cambiar… | Archivo principal |
| --- | --- |
| Valores de un preset | `EffectPresets.hpp` |
| Fórmulas del CRT | `shaders/DesktopRetroOverlayPS.hlsl` |
| Persistencia o bloom | `RetroRenderer.cpp` y shaders NewPixie |
| Teclas, bandeja o botones | `OverlayControls.cpp` |
| Orden del programa | `OverlayApplication.cpp` |
| Argumentos de consola | `AppOptions.cpp` |
| Captura DX11 | `DesktopCapture.cpp` |
| Mensajes de error | `Diagnostics.cpp` |

## Comprobar un cambio

Comprueba la integración completa:

```powershell
cmake --build C:/LightDX12/build --config Debug --target DesktopRetroOverlay
C:/LightDX12/build/samples/thirdParty/DesktopRetroOverlay/Debug/DesktopRetroOverlay.exe --smoke-sequence
```

Si ambos comandos terminan correctamente, los shaders, el renderer, la captura,
el cambio de preset y la recreación de la sesión han funcionado juntos.
