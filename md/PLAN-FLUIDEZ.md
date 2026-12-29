# Plan para que el juego no pierda imágenes (2026-12-29)

Objetivo: ningún paso de juego llega tarde, tampoco con el máximo de objetos. Sin quitar enemigos, sin bajar la
velocidad y sin frenar la interpolación (descartado por el usuario). No se reescribe la lógica del juego: cada cambio se
comprueba contra el original.

## Qué es una imagen perdida

Un paso dura 3 VBL del juego (`$410` = 5, la VBL suma 2 a `$41C`), que en NTSC son 3 o 4 imágenes. Cada VBL del juego
de más es una imagen perdida (el contador de `construir.py --contador` y `medicion/medir.py` cuentan así). Un paso de
4 imágenes puede o no ir tarde; por eso se cuenta en VBL y no en imágenes.

## Cuánto hay que recortar

- Un paso corto tiene 383 000 ciclos (3 imágenes NTSC), uno largo 511 000.
- El juego no pasa de unos 160 objetos: `$6C60` los reparte en `$3F07E`, 158 + 1 de 98 bytes, lista libre `$42A`; si se
  acaban, `$2418`-`$2436` recicla. Así que hay un peor caso conocido.
- Cuesta unos 100 000 ciclos fijos y 3 500-4 000 por objeto: las 3 imágenes se agotan con 70-90 objetos. Con 160 hay
  que costar la mitad.

Reparto con 130 objetos o más (ROM normal, NTSC, ciclos por paso; partidas de los niveles 3 y 5):

| Parte | Nivel 3 | Nivel 5 |
|---|---|---|
| Colisiones de punto (`$30DE`) | 60K | 153K |
| Lista de sprites (`objetos_lista`) | 85K | 102K |
| Resto del juego | 88K | 97K |
| Curvas (`$9740`-`$97DA`) | 45K | 30K |
| Motor de sonido del Amiga (mudo en partida) | 28K | 46K |
| Caja de cada objeto (`$34EA`) | 33K | 26K |
| Apuntar los objetos dibujados | 26K | 30K |
| Marcador, paleta y mando | 29K | 26K |
| Bucles de las listas | 27K | 27K |
| Interpolar, escena_imagen, mapa, caja contra lista, subir patrones | 96K | 103K |
| TOTAL | 574K | 681K |

## Punto de partida (medido con `medicion/medir.py`, 77c9ed0 + contador)

Porcentaje de imágenes perdidas. "Fija": la partida del Amiga paso a paso (ROM de depuración) con la temporización de
NTSC calculada; es la misma con cualquier ROM, así que sirve para comparar. "Real": la ROM normal a velocidad de
consola; la partida se desvía y varía (el nivel 5 da entre 20 y 29 % según la ROM).

| Partida | nivel1 | nivel2 | nivel3 | nivel4 | nivel5 | jefe1 | jefe4 | aval.1 | aval.2 | aval.4 |
|---|---|---|---|---|---|---|---|---|---|---|
| Fija | 0,0 | 1,5 | 7,0 | 10,9 | 6,6 | 8,6 | 7,6 | 45,2 (70 pasos) | 3,6 | 5,6 |
| Real | 0,0 | 1,4 | 16,3 | 6,0 | 24,8 | 8,3 | 9,7 | 8,4 | 5,1 | 12,6 |

El contador en pantalla cuesta ~500 ciclos por paso de media (hasta 9 000 cuando repinta).

## Resultados tras la fase 1

Mismas partidas y mismos dos modos que el punto de partida.

| Partida | nivel1 | nivel2 | nivel3 | nivel4 | nivel5 | jefe1 | jefe4 | aval.1 | aval.2 | aval.4 |
|---|---|---|---|---|---|---|---|---|---|---|
| Fija | 0,0 | 1,1 | 4,6 | 9,0 | 4,4 | 6,8 | 5,3 | 44,5 (70 pasos) | 2,9 | 4,0 |
| Real | 0,0 | 0,6 | 10,5 | 12,2 | 13,8 | 5,9 | 9,4 | 7,6 | 3,2 | 9,0 |

- Fija: en la misma partida, entre una sexta parte y un tercio menos de imágenes perdidas donde las había.
  La espera y la música ahorran 13-21K ciclos por paso; sucesos y formaciones solo 1-8K, menos de lo estimado.
- Real: el nivel 4 sale peor (6,0 → 12,2) porque la partida se desvía y llega a 160 objetos en vez de 130. Estas
  cifras no sirven para comparar una ROM con otra.
- Comprobado: con los sucesos y las formaciones nativos, la memoria del juego es la misma en 54 volcados de 6 partidas.

## Resultados tras la fase 2

| Partida | nivel1 | nivel2 | nivel3 | nivel4 | nivel5 | jefe1 | jefe4 | aval.1 | aval.2 | aval.4 |
|---|---|---|---|---|---|---|---|---|---|---|
| Fija | 0,0 | 0,9 | 3,9 | 6,0 | 2,9 | 7,2 | 3,8 | 44,5 (70 pasos) | 2,9 | 3,6 |
| Real | 0,0 | 0,4 | 10,2 | 7,6 | 9,2 | 2,9 | 8,0 | 8,5 | 3,3 | 5,9 |

- Comprobado: la memoria del juego es la misma que sin el índice en las diez partidas (volcados cada 100 imágenes).
- Frente al punto de partida (modo fijo), los niveles 3, 4 y 5 pasan de 7,0 / 10,9 / 6,6 % a 3,9 / 6,0 / 2,9 %.
- La simulación esperaba 8 / 3 / 11 % en esos niveles (prudente 13 / 5 / 17); medido en "Real": 10 / 8 / 9 %.

## Resultados tras la fase 4

| Partida | nivel1 | nivel2 | nivel3 | nivel4 | nivel5 | jefe1 | jefe4 | aval.1 | aval.2 | aval.4 |
|---|---|---|---|---|---|---|---|---|---|---|
| Fija | 0,0 | 0,7 | 2,8 | 5,1 | 2,2 | 6,1 | 3,0 | 41,4 (70 pasos) | 2,3 | 3,1 |
| Real | 0,0 | 0,0 | 5,1 | 6,9 | 1,6 | 6,6 | 8,6 | 3,8 | 2,8 | 4,4 |

- Trabajo medio por paso frente a la fase 3: 11-20K ciclos menos en los niveles 3, 4 y 5, los jefes y la avalancha 1.
  Con 130 objetos o más, 13-35K menos (nivel 4: 521K → 501K): bastante menos de lo que se esperaba de esta fase.
- Las cifras "Fija" bailan unas décimas entre ROM casi iguales (el nivel 4, de 4,8 a 5,7 en las versiones de prueba).
- Comprobado: memoria del juego idéntica en las diez partidas; `--exacto`, igual que antes; en Genesis Plus GX (3.1,
  4.1.B y 5.1, 36 capturas), 34 idénticas a las de la fase 3 y 2 con diferencias solo en algunas filas; ningún sprite
  perdido por falta de sitio en la VRAM. Sin probar: partida a dos y consola real.

## Resultados tras la fase 6

| Partida | nivel1 | nivel2 | nivel3 | nivel4 | nivel5 | jefe1 | jefe4 | aval.1 | aval.2 | aval.4 |
|---|---|---|---|---|---|---|---|---|---|---|
| Fija | 0,0 | 0,4 | 1,9 | 3,9 | 0,7 | 5,1 | 2,4 | 40,0 (70 pasos) | 1,9 | 2,6 |
| Real | 0,0 | 0,0 | 2,6 | 0,3 | 0,5 | 1,5 | 4,1 | 5,8 | 1,5 | 5,3 |

- Es lo que daba la simulación de recortar los tres picos. Trabajo medio por paso frente a la fase 4: 9-25K menos.
- Lo que queda ya no son picos, es carga sostenida con 130 objetos o más (lista de sprites 110-130K, curvas 70-115K,
  resto del juego 50-65K). Las cargas de nivel (0,8-1,7M) siguen igual: la pantalla está cambiando.
- Comprobado: memoria del juego idéntica en las diez partidas; 1184 capturas del banco, 3 distintas (una cifra de la
  puntuación que cambia un paso antes); `--exacto`, igual que antes en los niveles 3 y 5 y el jefe 4; ninguna
  instrucción lee los bytes reutilizados en 19 partidas.
- **Cuelgue de la fase 4, arreglado** (c4e108c): al volver de la rutina propia de un objeto (`dib_otro`) la pila estaba
  una instrucción en la cima, encima de lo guardado; si el vblank caía ahí, error de dirección (fondo rojo). Salió en
  3.1 en Genesis Plus GX; el banco no lo ve. Con el arreglo, 18 secciones de 60 000 imágenes sin una excepción.
- Sin probar: partida a dos en Genesis Plus GX y consola real.

## Resultados tras la fase 5

| Partida | nivel1 | nivel2 | nivel3 | nivel4 | nivel5 | jefe1 | jefe4 | aval.1 | aval.2 | aval.4 |
|---|---|---|---|---|---|---|---|---|---|---|
| Fija | 0,0 | 0,4 | 0,2 | 0,9 | 0,0 | 2,0 | 0,6 | 35,5 (69 pasos) | 0,4 | 0,5 |
| Real | 0,0 | 0,0 | 0,6 | 0,1 | 0,2 | 0,6 | 1,4 | 4,6 | 0,6 | 0,9 |

- Trabajo medio por paso (fija): 138K, 174K, 243K, 233K, 213K, 226K, 236K, 476K, 144K y 207K ciclos; 3 imágenes son
  383K. Los pasos que llegan tarde tienen 120-150 objetos o más (lista de sprites 100-117K, mover los objetos
  80-125K). Seguir recortando ahí da ya muy poco.
- Las partidas `level*` y `boss*` exageran: llevan escrituras de prueba que hacen saltar el scroll cada 50 imágenes y
  sueltan enemigos de golpe. Los picos sueltos del mapa (50-260K) salen de esos saltos; avanzando normal, una fila
  nueva cuesta ~10K más.
- `level1_flood` no sirve para comparar: el propio juego entra ahí en un bucle sin fin (se corta a los 69 pasos).
- Comprobado: memoria del juego idéntica en las diez partidas, en cadena desde la fase 6; capturas idénticas en 8
  partidas entre las dos últimas versiones, y en 7 frente a la fase 6; `--exacto` (nivel 2, nivel 4 y jefe 1), la misma
  diferencia de 3 bytes de pila que la fase 6; 18 tramos de 24 000 imágenes en Genesis Plus GX sin excepciones y
  con los contadores de fallos a 0.
- Sin probar: partida a dos y consola real.

## Fases

Cada una se comprueba antes de seguir: misma memoria del juego paso a paso, capturas idénticas, imágenes perdidas
medidas.

0. **Medir** (hecho): contador de imágenes perdidas en pantalla (`--contador`), `medicion/medir.py` y las partidas de
   avalancha (`level*_flood`, que sueltan todos los sucesos de golpe y llegan a 160 objetos) como prueba con el máximo.
1. **Trabajo que sobra** (hecho):
   - espera activa de Paula (`$1B536`, ~5 000 ciclos cada vez) fuera de la ROM de consola;
   - música del Amiga, que no se oye: se salta (`$1A15C`). El motor de efectos sigue corriendo, porque
     `efectos_preparar` lee de él el canal activo y `EF_DESPACHO` para saber cuándo acaba cada efecto;
   - `$3554` (tablas de sucesos) no se recorre si el scroll no se ha movido (`eng_sucesos`);
   - formaciones `$362E`-`$3654`: una sola pasada por la lista de enemigos para todos los huecos (`eng_formaciones`);
   - sin hacer, por lo poco que dan: `$683C` calculado solo cuando haga falta (~3K), un índice de las tablas de
     sucesos (~8K cuando el scroll se mueve, 16 B de RAM) y marcador, paleta y mando (~15K en total, poco recortable).
2. **Colisiones por zonas** (hecho). `$30DE` recorre la lista `$B4C` entera por cada punto (misiles `$3A9A`, disparos
   `$58AA`, nube `$6218`/`$61E6`). Desde la segunda consulta de cada paso se hace un índice de 6 franjas de 32 líneas y
   solo se miran los enemigos de la franja del punto, en el orden de la lista (el golpe es el mismo que daba el
   recorrido). Detalles y casos raros (grupos con cabecera `$B8`, altas, bajas), en `md/port/enganches.s`. Usa
   `$4FA`-`$9F9` del juego (1280 B de una copia de píxeles del marcador que la consola no usa). Una consulta cuesta
   ~1 000 ciclos; hacer el índice, ~25-30K. Con 130 objetos o más en el nivel 4 las colisiones pasan de 155K a 48K por
   paso; con pocas consultas (jefe 1) salen ~6K más caras.
3. **Curvas** (hecha la versión sin tablas). En las rectas, una multiplicación; en las curvas, dos pasos pequeños por
   vuelta. Memoria del juego idéntica en las diez partidas. Gana poco: la zona de curvas baja un 32 % en el nivel 5
   (casi todo rectas) y solo un 2-4 % en el 3, el 4 y el jefe 1, donde los enemigos aceleran. De media, 0,5-4K ciclos
   por paso. Sin hacer: **trayectorias en ROM** (idea del usuario). `$988E` fija un estado absoluto (ángulo, fracción 0,
   velocidad<<8, aceleración, cuenta), así que cada tramo es una polilínea fija y el movimiento es P[k+D] − P[k].
   Ahorraría la mayor parte de los ~1 100 ciclos por llamada, pero son tablas de ~0,5 MB (solo los tramos vistos) y en
   la zona fija del cartucho quedan ~88 KB y ~60 KB al final. Salidas: meterlas en huecos de gráficos en formato Amiga
   que el catálogo ya no usa (el banco puede demostrar que nadie los lee) o ponerlas en un banco del mapa de Sega.
4. **Del objeto al sprite en una pasada** (hecho). El bucle de dibujo (`$3606`) lo hace el controlador (`objetos.s`,
   `eng_dibujo_c`): recorre las cinco listas y hace el sprite en el momento, sin apuntar el objeto ni llamar a su rutina
   (el 95 % usa `$128E`, `$E12`, que salta ahí, o `$3130`/`$E48`, que no dibujan nada). La lista del VDP se enlaza al
   revés para conservar el orden y, si se llena, da la vuelta y quedan los de encima. Unos 430 ciclos si el objeto sigue
   con el mismo dibujo; el doble si cambia (un 38 % en el nivel 3), que es donde se queda ahora el tiempo.
   De paso, la interpolación falla menos: antes, si desaparecían más de 8 objetos seguidos, los demás no encontraban su
   pareja y se quedaban quietos un paso; ahora el cursor se recoloca al empezar cada lista.
   Probado y descartado: buscar en los huecos los patrones que pierden su sitio en el índice (tres claves en dos
   posiciones); cuesta lo mismo que ahorra.
5. **Pulir** (hecho):
   - los objetos se mueven en una sola pasada (`mover.s`): listas, caja, tablas de sucesos, cuenta de enemigos y choque
     con la nave;
   - la tabla de sprites sale de un bucle desenrollado de 8 en 8, y no se vuelve a escribir si nada se ha movido;
   - cada gráfico de una sola banda lleva una nota en la ROM (tamaño, patrones, sitio en el catálogo) encima de sus
     píxeles originales, que no lee nadie: 847 gráficos que ya no hay que buscar al cambiar de dibujo;
   - los patrones los sube `hueco_subir_s` (ensamblador), y del mapa solo se copian las filas distintas de las que ya
     tiene el plano A;
   - jefe final: su cuerpo son 128 tiles que el juego escribe en el mapa (`$55C4A`) y no cabían en la caché. Ahora
     tienen sitio fijo en la VRAM. Antes salía con agujeros negros;
   - probado y descartado: preparar la fila siguiente del mapa un paso antes; sale más caro.
6. **Repartir los picos** (hecho, antes que la 5):
   - marcador: el repaso de cada segundo volvía a convertir lo que ya estaba bien (hasta 109K). Ahora la barra de
     energía solo rehace las celdas que cambian, las cifras van convertidas en la ROM y se repasa un grupo cada 5
     imágenes: 13K de media y 19K en casi todos los pasos;
   - patrones: los picos (hasta 307K) no eran buscar VRAM, eran gráficos que no estaban en el catálogo y se convertían
     jugando. Ahora se catalogan todos los que hay en los datos del juego (`catalogo.py`, `enumerar`), en normal y en
     destello: 1334 en vez de los 838 de las partidas grabadas. Para que quepan, los patrones van en el sitio de los
     píxeles originales, de la capa lejana y (con `--mp3`) de las muestras de Paula, que ya no lee nadie;
   - mapa: cada fila la monta `mapa_fila_s` (ensamblador) con una tabla por tile, y los tiles de la caché se marcan con
     una máscara por fila. Hasta 15K menos por paso y los picos de 130-150K quedan en unos 45K;
   - queda: 24 patrones nuevos en un mismo paso (nivel 3, ~90K) y la llegada del jefe 1 (~0,8M, cambia la pantalla).
7. **Empezar el paso hasta 1 imagen antes** (solo si hace falta): absorbe picos a cambio de hasta 17 ms más de retraso
   del mando, una tercera lista de sprites (800 B) y guardar los patrones un paso más.

## Lo que se espera (simulación, no medida)

Porcentaje de imágenes perdidas en los niveles 3 / 4 / 5 (NTSC). "Prudente" = solo se consigue el 65 % de cada rebaja.

| Tras la fase | Esperado | Prudente |
|---|---|---|
| Hoy | 18 / 8 / 26 | |
| 1 | 13 / 4 / 19 | 15 / 6 / 21 |
| 2 | 8 / 3 / 11 | 13 / 5 / 17 |
| 3 | 5 / 2 / 8 | 9 / 3 / 13 |
| 4 | 1 / 0 / 2 | 6 / 2 / 10 |
| 5 | 0 / 0 / 1 | 3 / 1 / 7 |
| 6 | 0 / 0 / 0 | 3 / 1 / 5 |
| 7 | 0 / 0 / 0 | 0 / 0 / 0,4 |

Ya incluye ~4 % de CPU por la música (el Z80 leyendo la ROM, 9-11 ciclos por acceso según el foro de SpritesMind,
estimación) y 2 000 ciclos por imagen para los efectos.

## Riesgos y pendientes

- La RAM del controlador está casi llena (con `--contador`, 6 bytes libres). Quedan ~35 KB antes de la música en la ROM.
  La fase 7 pide 800 B para la tercera lista de sprites: hay que sacarlos de otro sitio.
- Las partidas están grabadas a 50 Hz: a velocidad de consola el juego se separa de la grabación (lo que se mide es la
  carga, no la misma partida).
- El banco no emula el coste del Z80 leyendo la música; la medida real es en consola, que sigue pendiente.
- Con los ciclos del Amiga (banco, PAL) la partida del nivel 4 ya tiene 36 pasos de 4 imágenes y 18 de 5 de 1414: el
  original también se ralentiza en esos sitios.
