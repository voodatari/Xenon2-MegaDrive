# Estado de la ROM de Mega Drive (2026-12-23)

## Qué hay

La ROM arranca, carga los niveles y se juega de principio a fin con el código del juego original (68000) reubicado
en la memoria de la Mega Drive. Lo que tocaba el hardware del Amiga lo hace un controlador propio (`md/port/`):

- **Fondo**: capa lejana en el plano B y mapa de tiles en el plano A, con scroll vertical por hardware.
- **Objetos** (nave, enemigos, disparos, jefes): sprites del VDP. Los patrones se convierten al construir la ROM
  (catálogo por nivel) y se suben a la VRAM por DMA en el vblank cuando hacen falta. Los bloques de tiles de los
  objetos grandes van al plano A.
- **Marcador**: plano window, celda a celda cuando cambia.
- **Ritmo**: un paso de lógica cada 3 imágenes en PAL (16,67 por segundo, como el Amiga). En NTSC el juego recibe su
  VBL en 5 de cada 6 imágenes, así que los pasos duran 3 o 4 imágenes (16,6 por segundo).
- **Interpolación**: la posición de cada sprite y el scroll se interpolan entre dos pasos, así que la imagen se mueve
  a 50 o 60 imágenes por segundo. La escena se prepara al empezar la espera del juego y se publica en el cambio de
  pantallas, igual que el Amiga la enseña.

## Cómo se construye y se prueba

- Construir: `python -I md/construir.py --assets ../build/recompdata/assets [--depurar] [--exacto] [--out DIR]`.
  `--depurar` añade un puerto para el banco de pruebas (cobra al juego los ciclos que costaba el código original que
  el controlador hace por él, y avisa de los patrones convertidos en marcha). `--exacto` deja todo el código del juego
  como el original (para comparar la lógica).
- Banco de pruebas: `out/banco68k/banco.exe --consola ...` (Musashi; PAL por defecto, `--ntsc` para 60 Hz).
  Con `--cobrar-drv` simula la consola real (el tiempo del controlador cuenta); sin él, el tiempo del controlador se
  devuelve y el juego sigue al ciclo la partida del Amiga.
- Comparar la lógica con el original: `herramientas/banco68k/comparar.py --consola --rom out/md_exacto/x2md.bin todas`.
- Comprobación de cada optimización: con la ROM `--depurar`, 56 capturas de 4 partidas (niveles 1, 3, 4 y 5) idénticas
  píxel a píxel a las de antes, el mismo número de pasos y la misma memoria del juego paso a paso.

## Velocidad (lo que falta para no ralentizarse nunca)

Pasos que no caben en 3 imágenes PAL, medidos con la ROM de depuración (la misma partida del Amiga para todas las
versiones, `carga2.py`: juego + controlador + VDP − lo que el controlador cobra al juego):

| Nivel | 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|
| Pasos de más de 3 imágenes | 0 % | 0,4 % | 23 % | 23 % | 7 % |

Con la consola real simulada (`--cobrar-drv`), en el nivel 3 un 20 % de los pasos dura 4 o 5 imágenes. Al empezar
el día, con la medida de entonces, eran más del doble en los niveles 3-5. El Amiga original también se ralentiza en
el nivel 4. Lo que se ha hecho nativo en el controlador: el movimiento
en curva de los enemigos (`$9740`), el punto contra las cajas de los enemigos (`$30F2`, que costaba ~90 000 ciclos por
paso en el nivel 3), la conversión de las celdas del marcador y la lista de sprites. En el nivel 3 pesado, por paso:
el juego ~210 000 ciclos y el controlador ~200 000 (lista de sprites ~69 000, cajas ~33 000, curvas ~23 000).

## Qué falta

- **Pantallas fuera del juego**: título, menús, tienda, fin de partida y final. El juego las dibuja con sus propias
  rutinas en la pantalla del Amiga, que en la consola no existe: salen en negro (la tienda sale sobre el fondo del
  nivel). Hay que traducir sus primitivas (logotipo `$C966`, letra de 16×22 `$9A36`, textos, iconos de la tienda,
  estrellas `$8552`) a tiles y sprites, como el juego.
- Estrellas de los jefes (`$22DA`): se calculan pero no se dibujan.
- Sonido: el motor del Amiga sigue corriendo (cuesta ~5 000 ciclos por imagen) pero no suena; falta un controlador
  para el YM2612/PSG/Z80 y rehacer la música.
- Rayo del nivel 5, objetos detrás del decorado (`$1438`), modo de dos jugadores (lista de sprites simple, menos sitio).
- Generador de la ROM en el PC del jugador a partir de su ADF, y pruebas en BlastEm y en consola real.
