# VolumetricFog: ejercicio 1, generar densidad

La escena mantiene un plano 3D, dos cubos y una cámara en primera persona. Los
cubos se dibujan con color plano, sin iluminación. Sus posiciones también se
usan para generar densidad en una textura 3D, de forma separada al dibujado.

Cada celda guarda un número: su densidad. Cada caja aporta `0.5` a las celdas
de su interior.

| Posición de la celda | Densidad | Vista de diagnóstico |
|---|---:|---|
| Fuera de ambas cajas | 0 | Negro |
| Dentro de una caja | 0.5 | Gris |
| Dentro de las dos cajas | 1 | Blanco |

Por defecto se ve la escena 3D. **F1** permite inspeccionar una sola capa de la
textura, con sus valores en gris. Ese corte está a una profundidad delante de
la cámara. Pulsando F1 otra vez se vuelve al plano y los cubos.

El ejercicio conserva la rejilla alineada con la cámara de
[diharaw/volumetric-fog](https://github.com/diharaw/volumetric-fog), de Dihara
Wijetunga. La licencia MIT del proyecto de referencia está en
[LICENSE.reference](LICENSE.reference).

## Controles

- **F1:** alternar entre la escena 3D y la capa de densidad.
- **Re Pág / Av Pág:** seleccionar la capa que se muestra. Su índice y distancia
  aparecen en el título de la ventana.
- **WASD:** desplazar la cámara.
- **Botón izquierdo + arrastrar:** mirar.
- **Flechas:** mover la segunda caja.
- **R:** restablecer cámara, caja y capa inicial.
- **Esc:** cerrar.

## Recorrido del código

`main.cpp` crea el plano, la geometría compartida de los cubos y una textura
`R32_FLOAT` de **160 × 90 × 128**. Cada frame hace estos dos pasos:

1. `FogInject.hlsl` calcula la posición de cada celda, comprueba si está dentro
   de las cajas y escribe la suma de sus densidades.
2. `FogScene.hlsl` dibuja el plano y los cubos con profundidad y color plano.
   Si está activada la vista F1, lee una sola capa con `Load` y muestra el número
   como gris.

`FogCommon.hlsli` contiene los datos compartidos y las conversiones entre
posición del mundo, dirección de cámara y coordenadas de la rejilla.

El cálculo que estudiamos en este ejercicio es:

```hlsl
float density = 0.0;

for( uint boxIndex = 0; boxIndex < 2; ++boxIndex )
{
    const DensityBox box = frame.boxes[ boxIndex ];
    const bool inside =
        all( worldPosition >= box.minimumAndDensity.xyz ) &&
        all( worldPosition <= box.maximum.xyz );

    if( inside )
    {
        density += box.minimumAndDensity.w;
    }
}

densityGrid[ cell ] = density;
```

## Compilar y ejecutar

Desde la raíz del repositorio:

```powershell
cmake -S . -B build
cmake --build build --config Debug --target 22_VolumetricFog
& .\build\samples\VolumetricFog\Debug\VolumetricFog.exe
```
