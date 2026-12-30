# Estado de la ROM de Mega Drive (2026-12-30)

## Qué hay

La ROM arranca, carga los niveles y se juega de principio a fin con el código del juego original (68000) reubicado
en la memoria de la Mega Drive. Lo que tocaba el hardware del Amiga lo hace un controlador propio (`md/port/`):

- **Fondo**: capa lejana en el plano B y mapa de tiles en el plano A, con scroll vertical por hardware.
- **Decorado cargado por filas** (`graficos.py`, `mapa_escribir_fila`): las celdas de 8×8 de filas del mapa que nunca
  se ven juntas comparten sitio en la VRAM y se suben al entrar su fila: 147-432 sitios en vez de 345-752. Lo que se
  gana es para los patrones de los sprites: en la partida del nivel 4 se perdían 935 (faltaban trozos de la nave) y
  ahora 0. Las filas se comparan palabra a palabra y solo se escriben los tiles que cambian.
- **Dos jugadores** (`escena_cambia_mapa`): el mapa del que espera se guarda como la lista de tiles que ha cambiado, y
  el resto de esos 12 000 bytes es la zona de trabajo de las escenas. Mirado en el banco; en Genesis Plus GX, no.
- **Objetos** (nave, enemigos, disparos, jefes): sprites del VDP. Los patrones se convierten al construir la ROM
  (catálogo por nivel, con todos los gráficos de los datos del juego) y se suben a la VRAM por DMA en el vblank cuando hacen falta. Los bloques de tiles de los
  objetos grandes van al plano A.
- **Marcador**: plano window, celda a celda cuando cambia.
- **Rayos y estrellas**: el cuerpo de los rayos anchos del jugador (`$64A0`) y del rayo vertical de los enemigos del
  nivel 5 (`$56A10`) y las estrellas de un punto (`$233A`, solo donde el fondo es negro) se apuntan como objetos, así
  que se interpolan. Comparados con el Amiga (partidas `shop5`, `level5`, `level1_play`): en las imágenes que caen en
  un cambio de paso, el mismo largo y las mismas estrellas. En el modo Amiga del banco salen además líneas de puntos
  junto al rayo de los enemigos. Son restos de estrellas viejas que la copia de la pantalla que lee la CPU nunca
  borra (el mismo defecto del banco que en la tienda), no del juego.
- **Ritmo**: un paso de lógica cada 3 imágenes en PAL (16,67 por segundo, como el Amiga). En NTSC el juego recibe su
  VBL en 5 de cada 6 imágenes, así que los pasos duran 3 o 4 imágenes (16,6 por segundo).
- **Interpolación**: la posición de cada sprite y el scroll se interpolan entre dos pasos, así que la imagen se mueve
  a 50 o 60 imágenes por segundo. La escena se prepara al empezar la espera del juego y se publica en el cambio de
  pantallas, igual que el Amiga la enseña. Lo que dura el paso (3 o 4 imágenes en NTSC) se cuenta al enseñarlo, con
  las VBL que le faltan al juego (`imagenes_por_paso`). Antes se suponía y en NTSC fallaba en 1 de cada 4 pasos (los
  tirones de la partida). Medido en Genesis Plus GX: 0 fallos en NTSC y en PAL.
  Desde 038132b la fracción del paso sale del tiempo (1/300 s, del contador de VBL del juego y del ciclo de 6 imágenes
  de NTSC), no del número de imagen dentro del paso. Así los pasos de 3 y de 4 imágenes avanzan al mismo ritmo: la nave
  a 3 px por paso queda a 0,42 px de una recta (antes 0,58). El scroll ya iba lo mejor que permiten los píxeles enteros.
- **Emparejar un paso con el anterior** (2026-12-30, con las reglas del port de PC): los trozos del láser ancho llevan
  número fijo (por orden de dibujo se cruzaban al soltarse el extremo de abajo); un enemigo que se da la vuelta (cambia a
  la vez el dibujo y el anclaje) se mueve como su esquina; un salto de más de 12 puntos con otra rutina en el hueco es otro
  objeto, y por encima de 48 no se interpola; en los jefes de varias piezas, las que no tienen pareja igual siguen a la
  primera; la pareja se busca entre los 16 objetos siguientes (antes 8, y al morir un grupo los de detrás se quedaban un
  paso quietos). Medido comparando el desplazamiento de cada sprite con las reglas de PC: láser 174 → 0, jefe final 579 → 3,
  nivel 3 187 → 11, nivel 5 113 → 7; los otros siete jefes 0. Cuesta 650-2.700 ciclos por paso (~0,5 %) y en el modo fijo
  alguna partida pierde hasta 3 décimas más de pasos (nivel 4: 0,9 → 1,2 %).
- **Fondo lejano sin cortes al repetirse** (`escena.c`, `lejana_presentar`): la imagen de 192 líneas va en el plano B
  de 256 con un scroll que no da la vuelta con ella, así que al moverse solo se escribe la fila que entra. Antes, al
  dar la vuelta la imagen (en el primer paso de cada nivel y cada vez que se repite) se reescribían 24 filas, que no
  cabían en el vblank: salía una imagen con malla de más arriba. Medido en el nivel 1: como mucho 38 entradas del
  plano B por imagen en partida.
- **Solo NTSC**: la ROM será NTSC (decisión del usuario, 2026-12-28). PAL sigue funcionando, pero ya no se prueba.
- **Intro del disco 1** (`intro.c`, `intro_s.s`, generador `gen/intro.py`): el código de la intro (de la copia
  descifrada del jugador, `assets/intro.bin`) corre reubicado en la ROM; sus rutinas de dibujo van al controlador. El
  texto son sprites de 16×16, el dibujo de arriba y los logotipos enteros van en los planos, y el logotipo del zoom se
  escala en marcha a tamaños fraccionarios (vecino más cercano, código 68000 generado por fila), dibujado para la imagen
  en que se ve. Así el zoom se mueve en cada imagen a 60 Hz, como las letras. El ritmo de los pasos es el del original
  (5 VBL, la 8520 lee 0 en el bit 7 de CRA) y la primera parte va a 1,185×, como el port de PC con el MP3. Cualquier
  botón la salta; el título sigue la canción sin empezarla otra vez. Comprobado en Genesis Plus GX y Picodrive:
  secuencia igual que la del port de PC; la primera parte acaba a los 21,1 s (21,0 en el PC); pasos de 5 imágenes (6
  de vez en cuando, por el 1,185×) y de 1 en las letras; tono puro en lugar de la música: sin saltos en toda la intro
  ni al pasar al título.
- **Menús en 320×224** (`gen/menus.py`): texto, logotipo, récords y tienda centrados. Las letras de 16×22 y el
  logotipo llevan 16 tonos intermedios repartidos en las líneas de paleta 1-3.
- **Sin carteles de carga**: no salen LOADING ni RELOADING.
- **Título, menús, récords y fin de partida** (`menu.c`): logotipo, letras de 16×22, zoom y estrellas con planos y
  sprites. Planos, tabla de sprites y celdas van en dos juegos de la VRAM y se cambia de juego al principio del vblank
  siguiente, con todo subido. Así no parpadean los zooms: antes el trabajo del vblank acababa dentro de la imagen,
  hasta la línea 148 en NTSC. El campo de estrellas es propio y se mueve en cada imagen, con las reglas del juego
  (`$854C`: 48 estrellas, 160 + 16x/z, color por profundidad). En los créditos, el título entero y el de zoom 15
  salían mezclados una imagen al cambiar de fase. Según el código (`$82AA`) es así en el original; aquí se enseña
  solo el reducido.
- **Zoom de los textos** (`menu.c`, `zoom_imagen`): el juego cambia el zoom de una línea una vez por paso (4-12
  imágenes en los créditos). Aquí la línea va en cada imagen del zoom de la pantalla anterior al de esta, en lo que
  duró el paso, con un paso de retraso y un filtro que nunca vuelve atrás. Las letras son las del juego en cada zoom
  entero; su sitio, el del zoom fraccionario. Las líneas se emparejan por sus letras, así que SELECT sube mientras
  crece. Medido en los créditos (Genesis Plus GX): THE BITMAP BROTHERS crece 1-6 px en cada imagen y su zoom dura
  111 imágenes (112-117 antes, a saltos); tono puro en lugar de la música: sin saltos.
  - Final del zoom: el zoom que se ve va un paso por detrás, así que cuando el juego ya pone la línea entera aún no
    ha llegado; antes saltaba al tamaño entero (unos 10 px). Ahora esa línea sigue en sprites por la misma recta
    (`continua`) hasta llegar. La duración del zoom es la media (3 a 1) de lo que duran los pasos: el último suele ser
    más corto y aceleraba. Medido en Genesis Plus GX (MP3): THE BITMAP BROTHERS crece 2-4 px por imagen hasta 296 px
    y se para, sin salto.
  - Altura: los menús bajan 31 líneas y las demás pantallas 12. El título SELECT crece hacia su sitio definitivo (la
    bajada va con el zoom, `bajar`) y las posiciones de dos pantallas seguidas se comparan en líneas reales
    (`dy_dif`). Antes SELECT y HIGH SCORE saltaban 17-19 líneas al acabar; ahora se mueven 2,2 por imagen como mucho.
  - Las filas de los planos solo se rehacen si cambia su firma, que sale de una firma por línea (antes se construían
    las 40 entradas de cada fila ocupada en cada publicación).
- **Coste del vblank en los menús** (NTSC, líneas): zoom por imagen ~4; tabla de estrellas ~19 (en ensamblador;
  antes ~33); movimiento de las estrellas hasta la línea ~40 de la imagen (recíproco en tabla; antes hasta la ~59).
  Al publicar una pantalla, las letras del juego de atrás (2 KB en los créditos grandes) se suben después de las
  estrellas y caen fuera del vblank: unas 120 líneas en las que el VDP admite 18 bytes por línea y la CPU espera.
  Si en esa imagen ya se subieron letras por un cambio de zoom, la pantalla nueva espera a la siguiente. Repartir
  esa subida en varios vblank no sirve: el juego publica cada 4 imágenes y tapa la que aún no se ha subido.
  Copias medidas en el vblank: CPU con `move.l (a0)+,(a1)` ~80 bytes por línea; DMA en este emulador ~1 KB en 7
  líneas, con ~2 líneas por orden.
- **Opciones** (`opciones.s`, no están en el original): cuarta línea OPTIONS en el menú principal, con inmunidad
  (los `tst.w $CA4` de la muerte `$5D00` y del daño `$5D6E` responden como con el escudo de reaparecer), dinero
  infinito (`$C9A` = 9 999 999 en cada imagen) y nave sin inercia (al soltar, `$CDE` pasa a 0 en vez de bajar de 1
  en 1). Comprobado en partida: sin daño en 3000 imágenes, y la nave se para en el paso siguiente.
  Tramo de comienzo (quinta línea, `START LVL.1.1`; izquierda y derecha, o disparo): 17 tramos, de LVL.1.1 a
  LVL.5.1.B. N.1 es el principio del nivel, N.2 lo que sigue a la tienda (nivel 1) o al jefe (niveles 2-4) de la
  mitad, y B el jefe. Cada tramo empieza en un punto de control del nivel (entradas de tipo 0 de la lista `$54E14`,
  las de `$3518`, donde se reaparece al perder una nave), con la rutina de reaparición del juego (`$6D22`, `$6D9C`).
  Los de después de la mitad hacen además lo que deja hecho lo que pasa allí: la marca de la tienda del nivel 1
  (`$D8C`) y, en los niveles 2-4, el jefe muerto (sin el límite de scroll `$CE8`; nivel 2 `$D90`; nivel 4 `$CCC` y
  sus bloques fuera del mapa). Los jefes del final de los niveles 1 y 3 salen de sucesos que están por encima del
  último punto, así que se empieza en el anterior. Comprobado en Genesis Plus GX (con inmunidad): los 17 cargan su
  nivel, el scroll sigue, y salen los jefes de mitad de los niveles 2, 3 y 4 y los del final de los niveles 1, 2 y 4.
  En dos jugadores el tramo es solo para el primero.
- **Música grabada** (`--mp3`, `musica.c`, `musica.s80`): el MP3 del jugador pasa a PCM de 8 bits a 26,4 kHz, que el
  Z80 lee de la ROM (8 MB, mapa de Sega) con los puntos del bucle de `ost.txt`. El veto del bus del 68000 se quita
  justo después de los DMA del vblank (76c6c73: antes duraba media imagen en los menús NTSC y el anillo se vaciaba en
  los zooms de texto). Un DMA fuera de la interrupción de imagen (el título al cargar, algún patrón nuevo en partida)
  quita el veto al acabar; antes duraba hasta el vblank siguiente, y al pasar de la intro al título se oía un chasquido.
- **Efectos de sonido con la música grabada** (`efectos.c`, generador `gen/efectos.py`): en lugar de las muestras de
  Paula, el FM del YM2612 (AUD1 al canal 1, AUD2 al 2) y el ruido del PSG (el YM2612 no tiene ruido), con un guion
  por efecto que imita imagen a imagen lo que haría el controlador del juego. El 68000 deja las escrituras al FM en
  una cola de la RAM del Z80 (`FMCOLA`) dentro de la misma petición del bus de `musica_imagen`, y el Z80 las hace
  entre muestra y muestra. Medido:
  - con la ROM de prueba (`--efectos-prueba`, los 41 efectos uno tras otro) contra el original: envolvente con
    correlación 0,85-0,99 en casi todos (0,57-0,74 en `$0A`, `$8D`, `$8F`), brillo (cruces por cero) 0,7-1,2× salvo
    `$14` (1,75×) y `$8D` (1,6×), tono exacto en los tonos. Nivel parejo entre efectos (±2 dB) salvo `$11`, 4-5 dB
    más fuerte. Frente a la música, como en el port de PC (el MP3 a 0,75; un canal de Paula a tope, a media escala);
  - en partida (Genesis Plus GX, 2300 imágenes disparando): 0 escrituras perdidas, sin saturar (pico 9579 de 32767);
  - la música con la cola: el banco del Z80 (`z80_musica.py --fm N`) da 0,44 % de muestras desplazadas con 6
    escrituras por imagen y 0,62 % con 12 (0,02 % sin efectos). Latencia de una escritura: mediana 5,6 ms, p90 15 ms.
  - En la tienda, las voces y la puerta salen por el DAC y los demás efectos por el FM.
- **Emuladores**: arranca y suena en BlastEm, Genesis Plus GX y Picodrive. Antes los dos últimos se quedaban en
  negro: el programa del Z80 se copiaba con el Z80 en reset y esas escrituras se pierden (en la consola real también).
  Ahora se suelta el reset, se pide el bus, se copia y se vuelve a reiniciar.
- **Tienda** (`tienda.c`, generador `gen/tienda.py`): el módulo de la tienda corre sin cambios; unos enganches miran
  lo que dibuja. El fondo fijo va al plano B y las bocas son parches de su mapa. Las casillas, el ruido, las
  persianas, el cursor y los objetos son sprites (los tapados por algo opaco se quitan). El texto y el dinero van en
  celdas propias. Con pocos artículos va a 3,6 imágenes por paso (el Amiga, 3,0) y las persianas se mueven en cada imagen. Comparada con el Amiga en la partida `shop`, sale igual. Hay dos diferencias que no son del port:
  - La consola llega a la tienda 2 pasos antes (tiempo de carga). Por eso la cara coincide con 6 imágenes de
    desfase; el interior de las casillas coincide imagen a imagen.
  - En el modo Amiga del banco, los costados de la rejilla salen negros y las dos pantallas parpadean al abrirse.
    Es un defecto de la captura del banco, no del juego: la copia que lee la CPU no recibe lo que dibuja el blitter.
  - La puerta se esconde por encima del marco con máscaras de sprites (x = 1 y x = 0); el banco ya las dibuja.
  - La caché de celdas va en grupos de 4 (190 unidades): una mesa con 20 objetos distintos pide unas 80 y la
    siguiente otras 80. Si un dibujo no cabe, la casilla repite el que se ve.
  - **Con muchos artículos va más lenta**: en la tienda del nivel 5 llena (partida `shop5`), el peor tramo está en 4,4-4,8
    imágenes por paso (antes 5,3-6,0). El 80 % del tiempo es nuestro dibujo, no el juego. Lo que más pesa: cargar
    patrones en la caché, quitar sellos tapados, montar la tabla de sprites (unos 70) y apuntar lo que dibuja. Se
    mide con `--traza-ram "8406:4:F" --traza-cuando 8408` en una ROM sin MP3 de menos de 4 MB (`--sin-sonido`): el
    banco no carga la de 8 MB.
- **Punteros en los datos** (`gen/reubicar.py`, `complete_tables`): el reubicador solo cambiaba los punteros que alguna
  partida grabada había leído. Los demás seguían con la dirección del Amiga: comprar en la tienda colgaba la consola
  (salto por la tabla `$5573A`) y en los niveles había animaciones y cajas de choque leídas de otro sitio. Ahora se
  siguen las tablas enteras desde cada puntero confirmado (unos 400 más). Lo que una partida ha leído y nunca como
  puntero no se toca: son números (en el nivel 4, las coordenadas 7, -17 = `$0007FFEF`).
- **Final del juego** (módulo de la tienda: despedida, pantalla vacía con el punto, vuelta al nivel 1): comparado con
  el Amiga en las partidas `ending` y `ending_natural`, igual salvo la profundidad de color.
- **Sin la música del Amiga** (decisión del usuario, 2026-12-30): la música es siempre el MP3 y `--mp3` es obligatorio.
  Se han quitado la Paula imitada del 68000 y su mezclador (`sonido.c`, `sonido_mezcla.s`, `dac.s80`), y las partituras
  no van en la ROM (`MUSICA_AMIGA_DATOS`). De `music_init` del juego solo queda parar su motor. `musica_imagen`
  (efectos y páginas de la música), que llamaba el mezclador, se llama ahora desde la interrupción de imagen. Comprobado
  en Genesis Plus GX: 17 tramos sin excepciones y el mismo sonido que antes, nivel a nivel por segundos.

## Cómo se construye y se prueba

- Construir: `python -I md/construir.py --assets ../build/recompdata/assets --mp3 ../build/music/01-Megablast.mp3
  [--depurar] [--exacto] [--sin-sonido] [--contador] [--out DIR]`. La intro entra si está `assets/intro.bin` (no con
  `--exacto`). `--sin-sonido` hace una ROM de pruebas muda de menos de 4 MB, la que carga el banco (no pide el MP3).
  `--depurar` añade un puerto para el banco de pruebas (cobra al juego los ciclos que costaba el código original que
  el controlador hace por él, y avisa de los patrones convertidos en marcha). `--exacto` deja todo el código del juego
  como el original (para comparar la lógica) y va sin sonido.
- Banco de pruebas: `out/banco68k/banco.exe --consola ...` (Musashi; PAL por defecto, `--ntsc` para 60 Hz).
  Con `--cobrar-drv` simula la consola real (el tiempo del controlador cuenta); sin él, el tiempo del controlador se
  devuelve y el juego sigue al ciclo la partida del Amiga.
- Regenerar el código reubicado (`out/md/consola`): `python -I md/gen/reubicar.py --assets ../build/recompdata/assets
  --accesos medicion/salida/accesos --consola --out out/md/consola`. Los mapas de accesos salen de las partidas
  (`banco.exe --accesos`) y están en `medicion/salida/accesos` (fuera de git).
- La tienda se prueba siempre con `--ntsc`: en PAL el banco deja su imagen parada. `--traza-ram DESDE:LARGO:FICHERO`
  guarda un trozo de la RAM de la consola en cada imagen (con él se midieron los zooms).
- Comparar la lógica con el original: `herramientas/banco68k/comparar.py --consola --rom out/md_exacto/x2md.bin todas`.
  Hoy marca una diferencia de 3 bytes en `$433FD` (restos de pila, justo por debajo de la zona que excluye): vista en
  `level2`, `level3`, `level4`, `boss1` y `level4_boss`. No es de las optimizaciones: la fase 6 da la misma.
- Imágenes perdidas: `python -I medicion/medir.py --nombre X [--comparar Y] [--memoria] [--modo real]` (ver
  [PLAN-FLUIDEZ.md](PLAN-FLUIDEZ.md)). Con `construir.py --contador` la ROM las cuenta en pantalla, bajo el marcador
  (total y peor paso).
- Comparar imágenes con el Amiga: con la ROM `--exacto` (la normal y la de depuración se separan del Amiga en
  algunas partidas). La consola enseña cada paso un paso más tarde, moviéndose entre los dos: se compara la imagen
  de la consola de cada cambio de paso con la del Amiga 3 imágenes antes.
- Comprobación de cada optimización: con la ROM `--depurar`, 56 capturas de 4 partidas (niveles 1, 3, 4 y 5) idénticas
  píxel a píxel a las de antes, el mismo número de pasos y la misma memoria del juego paso a paso.

## Constructor de la ROM (`herramientas/constructor/`, versión preliminar 0.1)

`x2md-builder.exe`: ventana en inglés con el aspecto del port de PC, dibujada por la CPU (`ui2d/`, copiado del port) y
puesta con SDL3 en la superficie de la ventana, sin tarjeta 3D. Importa los discos con el importador del port
(`herramientas/import/`), y con el Python incrustado y el gcc de 68000 de SGDK que van en el paquete hace
`reubicar.py` y `construir.py` (con `accesos.zip`, los mapas de accesos fundidos: `empaquetar_accesos.py`).
`empaquetar.py` arma `out/constructor/x2md-builder-0.1-windows.zip` y se niega si entra un fichero de datos del juego.
Comprobado desempaquetado en una carpeta con espacios y eñe, con el PATH solo de Windows y desde el LHA: la ROM sale
idéntica byte a byte a la del repositorio; sin MP3 o con un fichero que no es un disco, error claro.

## Velocidad (lo que falta para no ralentizarse nunca)

Lo vigente está en [PLAN-FLUIDEZ.md](PLAN-FLUIDEZ.md): hechas las fases 0-6. Imágenes perdidas en los niveles 1-5, entre
0 y 0,9 %; en los jefes medidos y las avalanchas (salvo la del nivel 1), entre 0,4 y 2 %. Lo que sigue es el método y
las medidas anteriores a ese plan.

Cómo se mide: ROM de depuración sin intro (`construir.py --depurar --sin-intro`), la misma partida del Amiga en el
banco en modo PAL sin `--cobrar-drv` (el juego sigue al Amiga al ciclo y el tiempo del controlador se mide aparte),
`--pasos` y `carga3.py` sobre todos los pasos: juego + controlador + VDP − lo que el controlador cobra al juego. El
controlador empieza donde dice `ganchos.txt` y su espera (`eng_ocio_c`) no cuenta como trabajo. `--perfil-drv` da los
ciclos por instrucción del controlador, y con `--perfil-juego` también los del juego. Un paso cabe en 3 imágenes si
no pasa de 3 × 488 × 313 = 458 000 ciclos (en NTSC sale lo mismo por paso).

Pasos que no caben en 3 imágenes (niveles 3-5, imágenes 1200-5500):

| Nivel | 3 | 4 | 5 |
|---|---|---|---|
| 56144cd | 70,5 % | 56,4 % | 63,9 % |
| Estrellas en ensamblador | 51,3 % | 39,8 % | 24,4 % |
| 83dc1a8 (decorado por filas) | 20,0 % | 27,6 % | 14,0 % |
| 77c9ed0 (objetos que heredan su sprite) | 13,7 % | 24,1 % | 12,2 % |
| De ellos, más de 4 imágenes | 0,0 % | 4,8 % | 0,9 % |

La media queda en 344 000-357 000 ciclos por paso; fallan los pasos con más enemigos. En los 310 más cargados del nivel
4: lista de objetos 78 000 (antes 103 000), cajas 80 000 y curvas 44 000 (lógica del juego hecha nativa; unos 15 000 de
las dos son la cuenta de la ROM de depuración, que en la normal no está), lista `$3600` del juego 30 000, interpolar
20 000, mapa 16 000, subir patrones 15 000.

Alternativa descartada por el usuario: frenar la interpolación cuando un paso llega tarde.

- **Pila de las escenas**: tenía 512 bytes y se usan hasta 636, así que pisaba la cola de DMA de debajo (en
  `level4_flood` destrozaba el decorado). Ahora 768. La ROM de depuración la rellena con `$5AA5` para medir lo usado.
- **Tiles animados del plano A** (`mapa_marcar_dinamicas`): si un tile de la caché se volvía a subir desde otra fila
  o desde un objeto, la fila que seguía apuntando al hueco viejo dejaba de protegerlo y el hueco pasaba a un sprite:
  bloques de 16×16 con patrones de otro gráfico (torretas del nivel 5). Ahora cada presentación lee la entrada del
  plano A en la VRAM y reescribe la fila si no coincide. Medido en el banco, nivel 5: las 15 imágenes con bloques
  rotos de 423 salen bien; nivel 3 idéntico.

## Qué falta

- Pasos que llegan tarde, con 120-150 objetos o más: queda la fase 7 de [PLAN-FLUIDEZ.md](PLAN-FLUIDEZ.md) (empezar el
  paso antes, a cambio de hasta 1 imagen más de retraso del mando). Pendiente de que lo decida el usuario.
- Pantalla de juego de 224 líneas: evaluada, sin hacer. El controlador pide poco; lo largo es revisar las 100-150
  constantes del juego que dependen de la línea 191.
- Zoom de los textos: compartir las celdas de las letras entre los dos juegos de planos (la pantalla nueva empieza
  en el zoom que ya tiene subido la que se ve), para quitar la subida de 2 KB fuera del vblank al publicar.
- Objetos detrás del decorado (`$1438`).
- Pruebas en consola real (con flashcart que admita el mapa de Sega).
