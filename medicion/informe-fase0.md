# Fase 0: viabilidad (primer informe, 2026-12-23)

Mediciones hechas con los datos extraídos de la copia del usuario (`../build/recompdata/assets`) y con las 12 partidas
grabadas del port de PC. Ningún dato del juego sale de `medicion/salida/` ni de la carpeta temporal.

## 1. RAM: cabe (era el riesgo número uno)

**Cómo:** una copia de pruebas del port de PC (en la carpeta temporal, sin tocar el repo) con un gancho en el único punto
por el que pasan todas las escrituras de la CPU (`Machine::write8/16`, variable `X2_WRITEMAP`). Cada byte del mapa dice
en qué nivel (`$E04`) se escribió esa dirección. Las huellas de imagen de `level1_play` salen idénticas a las grabadas:
el gancho no cambia la partida. Script: `medicion/f0_ram.py`.

| Partida | Bytes escritos (sin pantallas) |
|---|---|
| Un jugador, cualquier nivel 1-5 | 28,5-33,8 KB |
| Dos jugadores / menú 2J | 44-45 KB |

De dónde sale:

| Bloque | Tamaño | Qué es |
|---|---|---|
| `$7D120-$7FFFF` (o `$7CFB8` en el nivel 2) | 12 000-12 360 B | **Mapa de tiles en uso.** `level_start` lo copia a lo alto de la RAM porque el juego lo modifica. 300 filas × 20 columnas × 2 B. |
| `$3BCAC-$3EB8B` | 12 000 B | Copia de reserva del mapa: `$6F94` la hace al empezar el nivel y `$6E70-$6EBE` la intercambia con el mapa en uso en los cambios de turno de dos jugadores (junto con `$A76`, 808 B, y `$A08`, 98 B, que van a `$3ECF4`/`$3F01C`). |
| `$3F2xx-$41xxx` | 1-10 KB | Registros de objetos (varía con la partida). |
| `$404-$DB5` | 2,5 KB | Variables del juego. |
| `$42D5C-$430FB` | 0,9 KB | Tabla de estrellas (`$42FDC`) y vecinos. |
| motor de sonido | 0,6 KB | Estado del reproductor (se sustituirá). |
| `$44000-$54DFF` | 64 KB | Pantallas y búfer de pista: **no existen en la Mega Drive** (dibuja el VDP). |
| `$8-$3FF` | 1 KB | Vectores del Amiga: no hacen falta (la ROM tiene los suyos). |

Conclusión: unos 30 KB con un jugador y unos 45 KB en el peor caso de dos jugadores, frente a 64 KB de la consola.
Sobra sitio para la tabla de sprites, las instantáneas de la interpolación (~2 KB) y la pila. Con un jugador la copia de
reserva del mapa (12 KB) se podría no reservar.

**Accesos con dirección fija** (`medicion/f0_accesos.py`, mismo descubrimiento de código que el recompilador): el código
residente son 32 KB (8 336 instrucciones) y cada módulo de nivel 4,6-7,2 KB. Escriben con dirección absoluta en unas
286 direcciones de la memoria del Amiga: casi todas en `$400-$E08`, unas 40 sueltas entre el código (`$1FEE`, `$208C`,
`$700E`, `$8F94`...) y pocas en los módulos. No hay código automodificable (ya lo decía `ghidra-code-map.md`).

## 2. Banco de pruebas y esqueleto: funcionan

- Herramientas (fuera del repo, en `../deps-md/`): **SGDK 2.11** (solo su gcc 13.2 para 68000 y gdb; no su librería) y
  **BlastEm 1.0.0**. El depurador de texto de BlastEm no lee órdenes por tubería en Windows, pero su modo `-D` abre un
  puerto de gdb (1234) y el gdb de SGDK se maneja por guion: `md/banco.py`.
- Esqueleto (`md/`): arranque propio, VDP en H40 (V30 en PAL), 24 sprites del VDP y el plano B con scroll vertical por
  hardware. La "lógica" de prueba va como el juego (un paso cada 60 ms, píxeles enteros) y el vblank coloca sprites y
  scroll entre el paso anterior y el actual (una imagen de retraso, triple búfer de instantáneas). Medido en BlastEm:

| Región | Imágenes | Pasos de lógica | Imágenes retenidas | Objeto a 9 px/paso |
|---|---|---|---|---|
| NTSC 60 Hz | 299 | 84 (esperado 83) | 0 | posición nueva en 295 de 299 imágenes (≈2,5 px por imagen) |
| PAL 50 Hz | 299 | 100 (uno cada 3) | 0 | 3 px por imagen, 297 de 299 |

## 3. Gráficos: caben con una caché de tiles en el nivel 4

**Cómo:** `medicion/f0_graficos.py` con un volcado de la RAM en el último fotograma de cada partida (cuando ya está en
su nivel) y el registro de dibujo por paso de la copia de pruebas (`X2_STEP_LOG`, con el nivel activo marcado). Formato
de los tiles (`$18B6`): el número del mapa es un desplazamiento/2 dentro de `[$54E08]`; positivo = tile opaco 16x16
a 4 planos (128 B), negativo = tile con máscara (cada fila: máscara + 4 planos, 160 B). La capa lejana es una imagen
**fija** de 320x192 a 2 planos en `[$54E00]` del módulo que se repite en bucle (`$436` = fila inicial), no un anillo
que se rellene.

Celdas de 8x8 distintas (con volteo H/V, como permite el VDP; las vacías no cuentan):

| Nivel | Tiles 16x16 del mapa | Celdas del fondo | Celdas con color 0 opaco | Celdas capa lejana | Total |
|---|---|---|---|---|---|
| 1 | 184 | 662 | 91 | 671 | 1333 |
| 2 | 212 | 654 | 122 | 731 | 1385 |
| 3 | 182 | 572 | 76 | 531 | 1103 |
| 4 | 351 | 1028 | 222 | 639 | **1667** |
| 5 | 161 | 574 | 35 | 580 | 1154 |

La VRAM deja ~1 700 celdas para patrones (64 KB menos planos y tablas). Todo cabe salvo el nivel 4 junto con los
sprites. Solución sin dibujar por software: el fondo baja 1 línea por paso y en pantalla hay ~13 filas de tiles, así
que basta una **caché de tiles** que se carga por DMA en el vblank al entrar cada fila nueva (≤ 2,5 KB cada 16 pasos).

Objetos dibujados como bobs (`$128E/$1368/$1438`), pasados a sprites del VDP (máx. 32x32 cada uno):

| Nivel | Sprites por imagen (mediana / p99 / máx.) | Por línea (máx.) | Px de sprite por línea (máx.) | Pasos que pasan algún límite |
|---|---|---|---|---|
| 1 | 17 / 24 / 24 | 5 | 96 | 0 |
| 2 | 15 / 30 / 33 | 13 | 368 | 8 pasos > 320 px por línea (objetos de 320-336 px de ancho y 1-16 de alto) |
| 3 | 20 / 41 / 43 | 17 | 304 | 0 |
| 4 | 15 / 40 / 43 | 11 | 336 | 1 paso > 320 px |
| 5 | 2 / 21 / 23 | 9 | 272 | 0 |

Límites del VDP en H40: 80 sprites por imagen, 20 por línea, 320 px por línea. El **jefe del nivel 1** (96x128 y 96x144)
está hecho con la rutina de tiles y siempre en la rejilla de 16 px en x (0 blits fuera de ella): va al plano A como
tiles, no a sprites. En la partida `boss1` aparecen hasta 134 sprites (≈100 enemigos de 16x16, actualización `$96B6`),
pero esa partida adelanta el scroll a saltos con pokes (`-$40` cada 25 fotogramas) y junta oleadas enteras: no es juego
normal. Hay que medir los jefes 2-5 y las oleadas con partidas sin pokes.

Pendiente de diseño:
- **Color 0 opaco** en tiles con máscara (35-222 celdas por nivel): necesita una entrada de paleta aparte (otra línea de
  paleta con ese color en un índice que la celda no use).
- **Estrellas**: en el Amiga se pintan donde los 4 planos son 0, también sobre el negro de los tiles opacos. Con
  sprites de prioridad baja detrás de los planos se ven donde los dos planos son transparentes; el negro de los tiles
  opacos taparía las estrellas salvo que se trate aparte.
- Objetos de 320-336 px de ancho del nivel 2: ver qué son (¿rayos?); quizá mejor en el plano A.

## 4. Pendiente

- **Colores y fundidos por nivel** (cambios de paleta a media pantalla).
- **Reensamblado (empezado).** `md/gen/reensamblar.py` convierte la imagen residente y los 6 módulos en fuente de GNU
  as con los bytes exactos de cada instrucción y cada campo de dirección como símbolo (`A_xxxxxx` para abs.w/abs.l,
  `P_xxxxxx` para inmediatos largos que podrían ser punteros), definidos en `mapa_<módulo>.inc`. Con el mapa identidad,
  **las 7 imágenes salen idénticas byte a byte**. Campos: residente 1 060 abs.w, 827 abs.l, 332 inmediatos; cada módulo
  165-249 abs.w, 63-214 abs.l, 28-107 inmediatos; 16-133 accesos relativos al PC por imagen.
  Plan del mapa (sin cambiar el tamaño de ninguna instrucción):
  - el código residente se queda en `$400` de la ROM (sus direcciones de código no cambian);
  - las variables bajas (`$404-$E0B` y las sueltas por debajo de `$8000`) van, compactadas por bloques, a
    `$FF8000-$FF8FFF`: con abs.w (`$8xxx.w`) llegan ahí sin alargar la instrucción;
  - lo que se accede con abs.l (objetos y tablas `$3BCAC-$435FC`, mapa en uso, sonido) va al resto de la RAM;
  - las lecturas relativas al PC de variables pasan a abs.w (mismo tamaño);
  - cada módulo va a su sitio en la ROM; las referencias del residente a la cabecera (`$54E04`, `$54E08`, `jsr $54E24`...)
    van a una copia de la cabecera en RAM con saltos `jmp` al módulo activo.
- **Punteros en los datos de los módulos.** Es lo que falta para reubicarlos: contando cada posición par hay
  1 049-1 746 "largos" por módulo que caen dentro del módulo, casi todos falsos (gráficos y mapas). Hay que medirlo en
  ejecución: marcar qué palabras largas de datos lee el juego y luego usa como dirección (con el intérprete 68000 de la
  copia de pruebas), y comprobar el resultado ejecutando el juego reubicado contra el original.
