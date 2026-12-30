// SPDX-License-Identifier: GPL-3.0-or-later
// Escena: lo que el juego dibuja en cada paso de lógica, recogido por los enganches de sus rutinas de dibujo
// (enganches.s), y su presentación con el hardware del VDP, interpolada en cada imagen.
//
// En el Amiga cada paso redibuja la pantalla oculta entera (capa lejana, tiles del mapa, objetos) y la cambia por la
// visible en $202E (un paso cada 3 VBL: 16,67 por segundo). Aquí cada paso llena una "escena" (escena_empezar en
// $17D6 ... escena_lista en el cambio): la capa lejana es el plano B, los tiles del mapa el plano A y los objetos
// sprites. Al cambiar de pantalla (escena_lista, en el hilo del juego) se prepara la escena: filas nuevas de los
// planos, patrones de los sprites en la VRAM (o en la cola de DMA del vblank) y su lista de sprites. En cada imagen
// (escena_imagen, en el vblank) se escriben la tabla de sprites y el scroll de los planos entre la escena anterior y
// la nueva: con una escena de retraso, como el port de PC, el movimiento va a 50 o 60 imágenes por segundo.

#include <stdint.h>
#include "juego.h"
#include "vdp.h"
#include "escena.h"

#define VAR16(a) (*(volatile uint16_t*)(SOMBRA + (a)))
#define VAR32(a) (*(volatile uint32_t*)(SOMBRA + (a)))
#define CAB32(o) (*(volatile uint32_t*)(CABECERA_RAM + (o)))

// Gráficos de cada nivel convertidos por construir.py (tablas.s), terminados en lejana = 0.
typedef struct {
    uint32_t lejana;           // dirección de la capa lejana en la ROM (lo que el juego tiene en su cabecera +0)
    const uint16_t* lej_celdas;    // celdas del VDP (16 palabras cada una), sin la vacía
    uint16_t lej_n;
    const uint16_t* lej_tabla;     // 40x24 entradas (celda desde 1, con volteos; 0 = vacía)
    const uint16_t* til_celdas;    // celdas de los tiles del mapa
    uint16_t til_n;                // sitios que ocupan en la VRAM (los comparten las que salen en filas alejadas)
    const uint16_t* til_directa;   // 4096: número de tile / 2 (con máscara: 2048 más allá) -> 20 * (orden + 1); 0 = no
    const uint16_t* til_junto;     // 10 palabras por tile: primera y última fila del mapa en las que puede usar sus
                                   // sitios de la VRAM, sus 4 entradas del plano A y de dónde sale cada una (variante
                                   // de su sitio << 10 | celda en til_celdas; el byte alto distingue las de un sitio)
    uint8_t trio[4];               // índice que cada línea de paleta 1-3 cambia por COLOR00 (negro opaco)
    const uint32_t* cat_claves;    // catálogo de patrones de los objetos (catalogo.py): claves ordenadas
    const uint32_t* cat_datos;     // dirección de sus patrones | línea de paleta << 24
    uint16_t cat_n;
    const uint16_t* mapa;          // el mapa original (300 filas de 20 tiles)
    const uint32_t (*cifras)[9];   // las 10 cifras del marcador: su celda y su línea de paleta << 13
    uint16_t cat_destello;         // 4 * lo que hay entre un gráfico y su destello en el catálogo
    uint16_t til_base;             // de los til_n sitios, los que no son solo del jefe que el juego pone en el mapa
    int16_t til_umbral;            // y la fila de más abajo de ese jefe (-1 = no hay)
} __attribute__((packed, aligned(2))) Nivel;
extern const Nivel niveles[];

#define MAXD 64 // un objeto que salta más que esto entre dos pasos no se interpola
// Interpolación (construir.py): fila r = round(d * r / 18) para d = -MAXD..MAXD: lo que falta del paso.
extern const int16_t interp_tablas[19][2 * MAXD + 1];

// ---- objetos de cada paso --------------------------------------------------------------------------------------
// Objeto dibujado: gráfico | tipo << 24 y punto de anclaje. Tipo: bits 0-1 modo (0 normal, 1 destello, 2 detrás);
// bit 2 bloque de tiles (gráfico = sus números de tile; filas - 1 en los bits 3-7 del tipo y columnas - 1 en los 4
// bits bajos de x, que va en la rejilla de 16; el anclaje es la esquina de arriba a la izquierda). obj = objeto del
// juego que lo dibuja (registro de la lista de objetos) y ord = cuántos ha dibujado antes ese objeto en el paso: con
// eso se busca el mismo dibujo en el paso anterior, y d = (anclaje de entonces) - (anclaje de ahora).
typedef struct __attribute__((packed, aligned(2))) {
    uint16_t obj;              // palabra baja de la dirección del registro del objeto
    uint32_t gfx;
    int16_t x, y;
    uint16_t hueco;            // si ha salido como un sprite: su hueco ($FFFF = no), tamaño << 8 y atributos, que hereda en
    uint16_t tam, attr;        // el paso siguiente si no cambia de gráfico (objetos.s)
    uint8_t ord;
    uint8_t libre;
} Bob;

// Sprite preparado (valores de la tabla de sprites del VDP con el enlace ya puesto) y su d por 2 (el desplazamiento en la
// tabla de interpolación), en el orden en que lo lee sat_interpolar.
typedef struct {
    int16_t dy2, y;
    uint16_t tam;              // tamaño << 8 | enlace
    uint16_t attr;
    int16_t dx2, x;
} Spr;

typedef struct {
    uint16_t vram, palabras;
    const void* src;
} Copia;

#define FOTO_FILAS 13
#define SPR_MAX 80
#define ESTRELLAS 48
#define COLA_MAX 48
#define TIL_SITIOS 584         // celdas del mapa en la VRAM (gen/graficos.py: 147-583)
#define PILA_PALABRAS 384      // (debajo está la cola: si se sale, la pisa)

// Zona de RAM de las escenas (no la hay en la RAM fija del controlador): la copia del mapa del segundo jugador
// ($3BCAC), que se guarda de otra forma (escena_copia_mapa); hasta que empieza el primer nivel, lo que dejan libre las
// islas de los módulos de los niveles 1-5 (construir.py; solo vale con un nivel cargado: la tienda la ocupa).
//  - foto del mapa: el juego cambia el mapa de trabajo (tiles animados) después de dibujarlo en $17D6 y antes del
//    cambio de pantalla; para no ir un paso por delante, en $17D6 se copian las filas visibles (13) que no son iguales
//    a las que ya tiene el plano A (puesto); foto_cambia dice cuáles (bit 0 = la de arriba);
//  - lista de sprites, cola de DMA del próximo vblank y pila del hilo del juego para preparar;
//  - si cabe, una segunda lista de sprites al principio de bobs (se llena una mientras la interrupción usa la otra);
//  - objetos de las dos escenas (la que se llena y la anterior).
typedef struct {
    uint16_t foto[FOTO_FILAS * 20];
    Spr spr[SPR_MAX];
    Copia cola[COLA_MAX];
    uint16_t pila[PILA_PALABRAS];
    struct { int32_t vel, y; } estrella[ESTRELLAS];   // 16.16: líneas por imagen; y del sprite (128-319)
    int16_t estrella_v, estrella_desde;
    uint16_t foto_cambia;
    uint16_t til_cola;                                 // palabras del mapa que aún caben en este vblank
    uint16_t puesto[16][20];                           // los tiles que tiene cada par de filas del plano A
    uint32_t dinamicos[16];                            // y cuáles son de la caché de patrones (bit 19 = el primero)
    uint8_t til_variante[TIL_SITIOS];                  // la que tiene cada sitio de las celdas del mapa ($FF = nada)
    Bob bobs[];
} Zona;
#define ZONA_1P_TAM (GUARDA_MAPA - ZONA_1P)
#define SPR2_BOBS ((SPR_MAX * sizeof(Spr) + sizeof(Bob) - 1) / sizeof(Bob))   // la segunda lista, en Bobs

// Los objetos los usa el ensamblador (enganches.s y objetos.s): no cambiar el orden de los primeros campos.
typedef struct Escena {
    Bob* bobs;                 // sus objetos en la zona (bobs_cap)
    struct Escena* otra;
    Bob* libre;                // donde va el siguiente (la lista da la vuelta si se llena: quedan los de encima);
                               // mientras se llena está en bob_libre
    Bob* tope;                 // bobs + bobs_cap - 1 (objetos.s usa el sitio de detrás del último)
    uint16_t gen;              // generación de la zona con que se apuntaron sus objetos y su foto
    uint16_t nbobs;            // objetos guardados (al acabar de llenarse; si ha dado la vuelta, los últimos)
    uint8_t foto;              // 1 = foto del mapa tomada
    uint32_t lejana_img;       // 0 = sin capa lejana en este paso
    uint16_t lejana_fila;      // [$436]: fila de la imagen que va arriba de la pantalla (0-191)
    uint32_t mapa;             // dirección del mapa de trabajo (cabecera +4); 0 = este paso no dibuja el mapa
    uint16_t mapa_desp;        // [$CCE]: bytes desde el principio del mapa hasta la fila de arriba (40 por fila)
    uint16_t mapa_fino;        // [$CD6]: píxeles que la fila de arriba sube por encima de la pantalla (0-15)
} Escena;

_Static_assert(__builtin_offsetof(Escena, otra) == 4 && __builtin_offsetof(Escena, libre) == 8 &&
                   __builtin_offsetof(Escena, tope) == 12 && __builtin_offsetof(Escena, gen) == 16 &&
                   __builtin_offsetof(Escena, nbobs) == 18 && sizeof(Bob) == 18,
               "enganches.s y objetos.s usan estos desplazamientos");
_Static_assert(__builtin_offsetof(Bob, gfx) == 2 && __builtin_offsetof(Bob, x) == 6 && __builtin_offsetof(Bob, y) == 8 &&
                   __builtin_offsetof(Bob, hueco) == 10 && __builtin_offsetof(Bob, tam) == 12 &&
                   __builtin_offsetof(Bob, attr) == 14 && __builtin_offsetof(Bob, ord) == 16,
               "enganches.s y objetos.s usan estos desplazamientos");

// La lista de sprites que se está haciendo (objetos.s): se empieza en el bucle de dibujo del juego (lista_empezar) o,
// si allí no se puede, al preparar la escena.
typedef struct {
    const Bob* cursor;         // siguiente objeto de la escena anterior que se mira
    Spr* spr;                  // sitio del siguiente sprite
    Bob* sitio;                // sitio del siguiente objeto (los de antes ya tienen su sprite)
    const Bob* fin;            // detrás del último objeto de la escena anterior
    uint16_t ultimo;           // número del último sprite puesto (1 = ninguno: los dos primeros tapan el marcador)
    uint8_t llena;             // se ha usado el último sitio (desde ahí se pisan los de debajo del todo)
    uint8_t activa;            // empezada en el bucle de dibujo
    int16_t nave_x, nave_y;    // la nave y su movimiento (dy << 8 | dx; 0 = no se sabe)
    uint16_t naved;
    int16_t d0x, d0y;          // lo que se mueve la primera pieza del objeto que se empareja (objetos.s)
} Lista;
Lista L;
_Static_assert(__builtin_offsetof(Lista, spr) == 4 && __builtin_offsetof(Lista, sitio) == 8 &&
                   __builtin_offsetof(Lista, fin) == 12 && __builtin_offsetof(Lista, ultimo) == 16 &&
                   __builtin_offsetof(Lista, llena) == 18 && __builtin_offsetof(Lista, activa) == 19 &&
                   __builtin_offsetof(Lista, nave_x) == 20 && __builtin_offsetof(Lista, naved) == 24 && __builtin_offsetof(Lista, d0x) == 26,
               "objetos.s usa estos desplazamientos");
// No es igual a ninguno ni pareja de ninguno: va detrás del último objeto y delante del primero (ahí, objetos.s apunta de
// x a attr dónde empieza cada una de las cinco listas del juego; < 0 = no se sabe).
static const Bob bob_final = {0, 0xFFFFFFFF, -1, -1, 0xFFFF, 0xFFFF, 0xFFFF, 0xFF, 0};

Escena escenas[2] = {{.otra = &escenas[1]}, {.otra = &escenas[0]}};
Escena* construyendo = &escenas[0];
uint16_t gen = 1;
static uint8_t zona_libre_ok;
uint8_t zona_1p_ok;                             // lo pone el enganche de $6F9A (partida de un jugador)
Zona* zona;
uint16_t bobs_cap;
uint16_t* pila_escena_fin;
Bob* bob_libre;                                 // la escena que se llena (bob_registrar); 0 y 0 = no se apunta
Bob* bob_fin;                      // pila del hilo del juego para escena_lista (0 = la suya)
uint32_t objeto_actual;                         // registro del objeto que dibuja (enganche de $3672)

uint16_t dbg_escenas, dbg_tiles_desconocidos, dbg_bobs_perdidos, dbg_sprites_perdidos,
    dbg_conversiones, dbg_bobs_max,
    dbg_sin_hueco, dbg_sin_vram, dbg_cola_llena, dbg_spr_ocupada;

static void zona_elegir(void);
static uint8_t juego_dibujado;                  // escena_empezar desde el último cambio de pantallas
static void escena_reiniciar(Escena* e);
static inline uint16_t vdp_tomar(void);
static inline void vdp_soltar(uint16_t sr);

void escena_carga(uint32_t sector) {
    sonido_carga(sector);
    if (!++gen) gen = 1;
    zona_libre_ok = (sector == 11 || sector == 250 || sector == 514 || sector == 799 || sector == 1154);
    if (zona_libre_ok) tienda_salir();
    zona_elegir();
    escena_reiniciar(construyendo);
}

// El mapa del segundo jugador. El juego guarda en $3BCAC una copia entera (12000 bytes) al empezar un nivel ($6F9A) y la
// cambia por el mapa de trabajo al cambiar de jugador ($6EA4). Aquí ese sitio es la zona de las escenas: el mapa
// original está en la ROM y se guardan solo los tiles que ha cambiado el jugador que espera (menos de 100 en las
// partidas grabadas), al final de la zona (la tienda tampoco lo pisa).
#define GUARDA_MAX 230
typedef struct { uint16_t n, marca; struct { uint16_t i, tid; } t[GUARDA_MAX]; } Guarda;
#define GUARDA ((Guarda*)GUARDA_MAPA)
#define GUARDA_MARCA 0x4D32    // hay lista: al empezar la partida el juego cambia dos veces antes de guardar la copia
_Static_assert(GUARDA_MAPA + sizeof(Guarda) == ZONA_1P + 12000, "GUARDA_MAPA (construir.py)");

static void escena_parar(void) {                // sin escenas: su zona se puede usar para otra cosa
    uint16_t sr = vdp_tomar();
    zona = 0;                                   // (zona_elegir la vuelve a poner, con otra generación)
    if (!++gen) gen = 1;
    zona_elegir();
    escena_reiniciar(construyendo);
    vdp_soltar(sr);
}
void escena_copia_mapa(void) {
    GUARDA->n = 0;
    GUARDA->marca = GUARDA_MARCA;
    zona_1p_ok = 1;
    escena_parar();
}
void escena_cambia_mapa(void) {
    const Nivel* n = niveles;
    uint32_t lejana = CAB32(0) & 0xFFFFFF;
    while (n->lejana && n->lejana != lejana) ++n;
    if (!n->lejana) return;
    zona_1p_ok = 0;                             // sin zona mientras se usa para la lista nueva
    uint8_t libre = zona_libre_ok;
    zona_libre_ok = 0;
    escena_parar();
    Guarda* g = (Guarda*)ZONA_1P;
    uint16_t* w = (uint16_t*)(CAB32(4) & 0xFFFFFF);
    const uint16_t* r = n->mapa;
    uint16_t k = 0;
    for (uint16_t i = 0; i < 6000; ++i, ++w, ++r) {
        if (*w == *r) continue;
        if (k < GUARDA_MAX) { g->t[k].i = i; g->t[k].tid = *w; ++k; }
        *w = *r;
    }
    g->n = k;
    g->marca = GUARDA_MARCA;
    w -= 6000;
    k = GUARDA->marca == GUARDA_MARCA && GUARDA->n <= GUARDA_MAX ? GUARDA->n : 0;
    for (uint16_t i = 0; i < k; ++i)
        if (GUARDA->t[i].i < 6000) w[GUARDA->t[i].i] = GUARDA->t[i].tid;
    for (uint16_t i = 0; i < sizeof(Guarda) / 4; ++i) ((volatile uint32_t*)GUARDA)[i] = ((const uint32_t*)g)[i];
    zona_libre_ok = libre;
    zona_1p_ok = 1;
    escena_parar();
}

static inline int vale(const Escena* e) { return zona && e->gen == gen; }

// Escena vacía de esta generación (la que se llena: bob_registrar apunta en ella).
static void escena_reiniciar(Escena* e) {
    e->gen = gen;
    e->nbobs = 0;
    e->libre = e->bobs;
    e->foto = 0;
    if (e == construyendo) {
        L.activa = 0;
        bob_libre = zona ? e->bobs : 0;
        bob_fin = zona ? e->tope : 0;
    }
}

static const uint16_t* mapa_fila(const Escena* e, uint16_t m);
static uint16_t mapa_fila_en[16];               // fila del mapa que tiene cada par de filas del plano A (+1; 0 = nada)
// Compara filas (0-13) del mapa con las que ya tiene el plano A desde su sitio (quedan hasta_vuelta sitios hasta el
// primero) y copia en foto las distintas. Devuelve cuáles (objetos.s).
uint16_t mapa_foto_s(const uint16_t* w, const uint16_t* puesto, uint16_t* foto, const uint16_t* fila_en, uint32_t m1,
                     uint32_t hasta_vuelta, int32_t filas);
void bob_apuntar(uint32_t gfx, int32_t x, int32_t y);
uint8_t estrellas_hay;                          // $233A pintó estrellas en el paso (enganche de $2346)

void escena_empezar(void) {
    Escena* e = construyendo;
    menu_juego();
    juego_dibujado = 1;
    e->lejana_img = CAB32(0) & 0xFFFFFF;
    e->lejana_fila = VAR16(0x436);
    e->mapa = (*(volatile uint8_t*)(SOMBRA + 0xD85)) ? 0 : (CAB32(4) & 0xFFFFFF);
    e->mapa_desp = VAR16(0xCCE);
    e->mapa_fino = VAR16(0xCD6);
    e->foto = 0;
    objeto_actual = 0;
    if (!zona) return;
    if (e->gen != gen) escena_reiniciar(e);
    if (e->mapa) {
        uint16_t m0 = (uint16_t)(e->mapa_desp / 40);
        int16_t filas = m0 >= 300 ? 0 : (300 - m0 < FOTO_FILAS ? (int16_t)(300 - m0) : FOTO_FILAS);
        int slot = m0 & 15;
        zona->foto_cambia = mapa_foto_s((const uint16_t*)(e->mapa + (uint32_t)(uint16_t)(m0 * 40)), zona->puesto[slot],
                                        zona->foto, mapa_fila_en + slot, (uint16_t)(m0 + 1), 16 - slot, filas);
        e->foto = 1;
    }
}

// Las 20 palabras de la fila m del mapa tal como estaban al dibujar el paso (0 = fuera de la foto). Las que no han
// cambiado son las de puesto (que solo se escribe al presentar el mapa, y cada fila en su sitio).
static const uint16_t* mapa_fila(const Escena* e, uint16_t m) {
    if (!e->foto || !vale(e)) return (const uint16_t*)(e->mapa + (uint32_t)(uint16_t)(m * 40));
    uint16_t r = (uint16_t)(m - e->mapa_desp / 40);
    if (r >= FOTO_FILAS) return 0;
    return zona->foto_cambia & 1u << r ? zona->foto + r * 20 : zona->puesto[m & 15];
}

static void preparar(Escena* e);
static uint8_t lista_hecha;                     // escena_lista ya ha preparado la escena de este cambio

// Celdas del marcador que escriben sus rutinas (bits 0-31 y 32-39; los ponen los enganches) y las de los pasos ya
// acabados, que convierte el vblank.
volatile uint32_t marcador_celdas;
volatile uint8_t marcador_celdas_b;
static volatile uint32_t marcador_listas;
static volatile uint8_t marcador_listas_b;

void escena_lista(void) {
    if (tienda_activa) return;
    Escena* e = construyendo;
    ++dbg_escenas;
    // celdas del marcador escritas en este paso (las rutinas ya han acabado): el vblank las convierte una vez
    marcador_listas |= marcador_celdas;
    marcador_listas_b |= marcador_celdas_b;
    marcador_celdas = marcador_celdas_b = 0;
    preparar(e);                                // (sus objetos se emparejan con la anterior: aún no se ha vaciado)
    if (bob_fin) *e->libre = bob_final;         // (el tope deja sitio para él)
    construyendo = e->otra;
    escena_reiniciar(construyendo);
    lista_hecha = 1;
}


static inline int8_t delta(int a, int b) {
    int d = a - b;
    return (int8_t)(d > MAXD || d < -MAXD ? 0 : d);
}

// Apunta un objeto (bob_registrar en enganches.s; objetos.s quita los repetidos y lo empareja con la escena anterior).
void bob_apuntar(uint32_t gfx, int32_t x, int32_t y);

// Gancho de los bloques de tiles de los objetos ($E8A/$E96): a1 tiles, d0 + 1 columnas, d1 + 1 filas, d2 y, d3 x / 2.
void escena_tiles(uint32_t tiles, int32_t d0, int32_t d1, int32_t d2, int32_t d3, uint32_t modo) {
    int cols = (int16_t)d0 + 1, filas = (int16_t)d1 + 1, x = 2 * (uint16_t)d3;
    if (cols < 1 || filas < 1) return;
    if (cols > 16 || filas > 32 || (x & 15)) return;
    bob_apuntar((tiles & 0xFFFFFF) | (uint32_t)(modo | 4 | (filas - 1) << 3) << 24, x | (cols - 1), d2);
}

// Gancho de $129A/$137C (el bsr $107E de las rutinas de bobs): gráfico en a0, punto de anclaje en (d0, d1).
// Gráfico: +0 punto de anclaje x, +2 y, +4 ancho visible (1-32), +6 alto - 1, +8 filas de 4 planos y la máscara.
void escena_grafico(uint32_t grafico, int32_t x, int32_t y, uint32_t modo) {
    uint32_t g = grafico & 0xFFFFFF;
    if (g & 1) return;
    bob_apuntar(g | modo << 24, x, y);
}

// Gancho de $1438 (objeto detrás del decorado; a0 = registro del objeto: +$16 gráfico, +$20 x, +$24 y).
void escena_bob(uint32_t objeto, uint32_t modo) {
    const volatile uint8_t* o = (const volatile uint8_t*)(objeto & 0xFFFFFF);
    escena_grafico(*(const volatile uint32_t*)(o + 0x16), *(const volatile int16_t*)(o + 0x20),
                   *(const volatile int16_t*)(o + 0x24), modo);
}

// Cuerpo de un rayo (gráficos de construir.py, juego w): la misma línea opaca en todas sus filas, así que se apunta en
// trozos que pueden pisarse: de 32 líneas, de 8 si es más corto, o uno de 1-7. Líneas arriba-abajo sin recortar por
// arriba. Cada trozo lleva su propio número de objeto (el del rayo + impar): los de arriba a abajo se emparejan entre sí
// (se mueven con la punta) y el que cierra por abajo con el que cerraba (con la base); por orden de dibujo se cruzaban.
extern const uint32_t rayo_graficos[4 * 9];
static void rayo_trozos(int w, int x, int arriba, int abajo) {
    int n = abajo - arriba + 1;
    if (n <= 0) return;
    int paso = n >= 32 ? 32 : n >= 8 ? 8 : n;
    uint32_t gfx = rayo_graficos[w * 9 + (paso == 32 ? 8 : paso - 1)];
    uint32_t objeto = objeto_actual;
    int y = arriba, k = 1;
    for (; y + paso <= abajo + 1; y += paso, k += 2)
        if (y + paso > -48) { objeto_actual = objeto + k; bob_apuntar(gfx, (int16_t)x, y); }
    if (y <= abajo) { objeto_actual = objeto + 0x31; bob_apuntar(gfx, (int16_t)x, abajo - paso + 1); }
    objeto_actual = objeto;
}

// Rayo ancho del jugador ($64A0, enganche de $6522): x = su columna izquierda, abajo = su última línea; el registro
// del objeto da el largo (+$28: tantas líneas hacia arriba desde abajo, hasta la línea 0) y el ancho (+$42: 0-2). Sus
// extremos ya están apuntados (el de abajo, si lo hay, y el de arriba): se numeran aparte, o al soltarse el de abajo
// todos cambiarían de número.
void rayo_cuerpo(uint32_t objeto, int32_t x, int32_t abajo) {
    const volatile uint8_t* o = (const volatile uint8_t*)(objeto & 0xFFFFFF);
    int w = *(const volatile int16_t*)(o + 0x42), largo = *(const volatile int16_t*)(o + 0x28);
    int y1 = (int16_t)abajo;
    if (w < 0 || w > 2 || largo <= 0 || y1 < 0) return;
    Bob* q = bob_libre;
    for (int k = 0x41; k <= 0x43 && zona && q > construyendo->bobs && (q - 1)->obj == (uint16_t)objeto_actual; k += 2)
        (--q)->obj = (uint16_t)(objeto_actual + k);
    rayo_trozos(w, (int16_t)x, y1 - largo + 1, y1);
}

// Rayo vertical de los enemigos del nivel 5 ($56A10, enganche de $56A5E): +$20 x, +$24 línea de arriba, +$28 largo
// (hacia abajo, hasta la línea 191).
void rayo_bajo(uint32_t objeto) {
    const volatile uint8_t* o = (const volatile uint8_t*)(objeto & 0xFFFFFF);
    int x = *(const volatile int16_t*)(o + 0x20), y0 = *(const volatile int16_t*)(o + 0x24);
    int y1 = y0 + *(const volatile int16_t*)(o + 0x28) - 1;
    rayo_trozos(3, x, y0, y1 > 191 ? 191 : y1);       // (LINEA_FIN - 1)
}

// ---- VDP desde el hilo del juego ------------------------------------------------------------------------------
// La interrupción de imagen también usa el VDP: el hilo del juego lo usa con las interrupciones enmascaradas (el
// juego corre en modo supervisor; la VBL espera en el VDP hasta que se desenmascara).
static inline uint16_t vdp_tomar(void) {
    uint16_t sr;
    __asm__ volatile("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr) : : "memory");
    return sr;
}
static inline void vdp_soltar(uint16_t sr) { __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "memory"); }

// ---- nivel: patrones en la VRAM --------------------------------------------------------------------------------

#define LEJANA_CELDA 1                          // primera celda de la VRAM de la capa lejana
const Nivel* nivel;
static uint16_t tiles_celda;                    // primera celda de los tiles del mapa
static uint8_t lejana_fila_en[32];              // fila de celdas de la imagen que tiene cada fila del plano B
static uint16_t lejana_vs = 0xFFFF;             // línea de la imagen arriba (byte bajo, $FF = ninguna) y scroll del plano B

// DMA de la ROM a la VRAM partiendo en los límites de 128 KB de la fuente.
static void dma_vram(uint16_t vram, const void* src, uint32_t palabras) {
    uint32_t s = (uint32_t)src;
    while (palabras) {
        uint32_t hasta = ((s | 0x1FFFF) + 1 - s) >> 1;   // palabras hasta el límite
        uint32_t n = palabras < hasta ? palabras : hasta;
        if (n > 0x7FFF) n = 0x7FFF;
        vdp_dma(CMD_VRAM_DMA(vram), (const void*)s, (uint16_t)n);
        vram += (uint16_t)(n * 2);
        s += n * 2;
        palabras -= n;
    }
}

static void marcador_nivel(void);
static void estrellas_nivel(void);
static void estrellas_zona(void);
static void objetos_nivel(uint16_t libre);
static int tile_hueco(int16_t tid, uint16_t* e);
static uint8_t plano_a_vacio;

// Lo que ve la interrupción de imagen: la escena preparada (pub) pasa a la que se ve (vis) en el vblank siguiente.
typedef struct {
    const Spr* spr;
    uint16_t sello;            // hora del cambio de pantalla del juego que la enseña (3 * $41C, en 1/300 s)
    int16_t lej_v, map_s;      // scroll de la escena nueva
    uint8_t n;                 // sprites
    uint8_t hay_lej, hay_map;
    int8_t lej_d, map_d;       // el de la anterior, menos este
    uint8_t ncola : 7;
    uint8_t estrellas : 1;     // las lleva (el juego las ha pintado en el paso)
} Vista;
static Vista pub, vis;
// 0: nada; 1: el hilo del juego llena una lista (escena_lista, al empezar la espera de $202E); 3: lista nueva en pub,
// esperando al cambio de pantalla del juego ($205E); 2: cambio hecho, la interrupción la recoge en el vblank
static volatile uint8_t estado_spr;
static uint8_t fase, vis_on;
static uint8_t spr_buf;                          // bit 7: hay dos listas; bit 0: la que se llena
static inline Spr* lista_llenar(void) { return (spr_buf & 1) ? (Spr*)zona->bobs : zona->spr; }

static void tiles_soltar(void) {
    if (!zona) return;
    uint32_t* v = (uint32_t*)zona->til_variante;
    for (int16_t i = 0; i < TIL_SITIOS / 4; ++i) v[i] = 0xFFFFFFFF;
}

static uint8_t sitios_jefe;                     // la VRAM de los sitios del jefe es del mapa (si no, de los objetos)

static void nivel_cargar(const Nivel* n) {
    uint16_t sr = vdp_tomar();
    menu_salir();
    nivel = n;
    vis_on = 0;
    estado_spr = 0;
    for (int i = 0; i < 32; ++i) lejana_fila_en[i] = 0xFF;
    for (int i = 0; i < 16; ++i) mapa_fila_en[i] = 0;
    lejana_vs = 0xFFFF;
    VDP_CTRL32 = CMD_VRAM_W(VRAM_SPRITES);      // sin sprites
    VDP_DATA32 = 0;
    VDP_DATA32 = 0;
    marcador_nivel();
    estrellas_nivel();
    if (n) {
        dma_vram(LEJANA_CELDA * 32, n->lej_celdas, (uint32_t)n->lej_n * 16);
        tiles_celda = (uint16_t)(LEJANA_CELDA + n->lej_n);
        tiles_soltar();                         // (las sube mapa_escribir_fila, al entrar cada fila)
        VDP_CTRL32 = CMD_VRAM_W(VRAM_PLANE_A);  // plano A vacío
        for (int i = 0; i < 64 * 32 / 2; ++i) VDP_DATA32 = 0;
        plano_a_vacio = 1;
        objetos_nivel((uint16_t)(tiles_celda + n->til_base));
        sitios_jefe = 0;
    }
    vdp_soltar(sr);
}

static void nivel_elegir(uint32_t lejana) {
    if (nivel && nivel->lejana == lejana) return;
    const Nivel* n = niveles;
    while (n->lejana && n->lejana != lejana) ++n;
    nivel_cargar(n->lejana ? n : 0);
}

static void zona_elegir(void) {
    Zona* z = 0;
    uint32_t tam = 0;
    if (zona_1p_ok) { z = (Zona*)ZONA_1P; tam = ZONA_1P_TAM; }
    else if (zona_libre_ok) { z = (Zona*)ZONA_LIBRE; tam = ZONA_LIBRE_FIN - ZONA_LIBRE; }
    if (z && tam < sizeof(Zona) + 2 * 16 * sizeof(Bob)) z = 0;
    if (z == zona) return;
    uint16_t sr = vdp_tomar();
    zona = z;
    vis_on = 0;
    estado_spr = 0;
    bobs_cap = 0;
    spr_buf = 0;
    if (z) {
        Bob* b = z->bobs;
        uint32_t resto = tam - sizeof(Zona);
        if (resto >= (SPR2_BOBS + 2 * 16) * sizeof(Bob)) {   // sitio para la segunda lista de sprites
            spr_buf = 0x80;
            b += SPR2_BOBS;
            resto -= SPR2_BOBS * sizeof(Bob);
        }
        bobs_cap = (uint16_t)(resto / (2 * sizeof(Bob)) - 1);
        escenas[0].bobs = b + 1;                // (delante de cada una, uno que no es igual a ninguno: lista_iniciar)
        escenas[1].bobs = b + 1 + bobs_cap + 1;
        for (int i = 0; i < 2; ++i) {
            escenas[i].tope = escenas[i].bobs + bobs_cap - 1;
            escenas[i].libre = escenas[i].bobs;
            escenas[i].nbobs = 0;
            escenas[i].gen = 0;
        }
    }
#ifdef DEPURAR
    if (z) for (int i = 0; i < PILA_PALABRAS; ++i) z->pila[i] = 0x5AA5;    // para medir lo que se usa
#endif
    pila_escena_fin = z ? z->pila + PILA_PALABRAS : 0;
    if (z) estrellas_zona();
    tiles_soltar();
    for (int i = 0; i < 16; ++i) mapa_fila_en[i] = 0;
    vdp_soltar(sr);
}

// ---- capa lejana: plano B -------------------------------------------------------------------------------------

static void lejana_escribir_fila(int q, int c) {
    const uint16_t* t = nivel->lej_tabla + c * 40;
    VDP_CTRL32 = CMD_VRAM_W(VRAM_PLANE_B + q * 128);
    for (int x = 0; x < 40; ++x) {
        uint16_t e = t[x];
        VDP_DATA = e ? (uint16_t)(e + (0x8000 + LEJANA_CELDA - 1)) : 0;
    }
    lejana_fila_en[q] = (uint8_t)c;
}

// La pantalla (192 líneas de juego) muestra las filas de la imagen v..v+191 (con vuelta en 192). El plano B tiene 256
// líneas y su scroll vertical s sigue a v sin vueltas (cambia lo mismo que v; s y v coinciden módulo 8): la línea y de
// la pantalla es la fila (s + y) mod 256 del plano, y la fila de celdas q del plano, que empieza en la línea
// (8q - s) mod 256 de la pantalla, lleva la fila de la imagen que cae ahí. Al moverse solo cambia la fila que entra;
// como solo se ven 192 de las 256 líneas, se reescribe mientras está oculta. Antes el scroll era v (0-191) y al dar la
// vuelta la imagen cambiaban de sitio casi todas las filas: 24 filas en un vblank, que no caben y salía una imagen
// mezclada (al empezar a jugar y cada vez que se repite el fondo). (En la interrupción de imagen, con el v
// interpolado.)
static void lejana_presentar(int v) {
    uint8_t lejana_s = (uint8_t)(lejana_vs >> 8);
    int v0 = lejana_vs & 0xFF;
    if (v0 == 0xFF) lejana_s = (uint8_t)v;
    else {
        int d = v - v0;
        if (d >= 96) d -= 192;
        else if (d < -96) d += 192;
        lejana_s = (uint8_t)(lejana_s + d);
    }
    lejana_vs = (uint16_t)(lejana_s << 8 | v);
    for (int q = 0; q < 32; ++q) {
        int y = (uint8_t)(q * 8 - lejana_s);    // línea de la pantalla en la que empieza la fila q
        if (y > 248) y -= 256;                  // (asoma por arriba)
        else if (y > 191) continue;             // no se ve: se queda como esté
        int r = v + y;                          // línea de la imagen (múltiplo de 8)
        if (r < 0) r += 192;
        else if (r >= 192) r -= 192;
        int c = r >> 3;
        if (lejana_fila_en[q] != c) lejana_escribir_fila(q, c);
    }
    VDP_CTRL32 = CMD_VSRAM_W(2);
    VDP_DATA = lejana_s;
}

// ---- mapa: plano A --------------------------------------------------------------------------------------------
// La fila m del mapa (16 píxeles) va siempre a las filas de celdas 2m y 2m+1 (mod 32) del plano A, y el scroll
// vertical del plano es 16 * (fila de arriba) + [$CD6]: al avanzar solo se escribe la fila que entra. (En el hilo del
// juego al preparar: la fila nueva no se ve todavía con el scroll de la escena anterior.)

uint8_t ncola;                                  // copias en la cola del próximo vblank (zona->cola)
#define TIL_COLA (40 * 16)                      // palabras del mapa que se dejan para el vblank en cada paso

// Una celda que no está en su sitio s de la VRAM: en el vblank que enseña su fila o, si ya se ve o son muchas, ahora.
// Nadie que se vea usa ese sitio (gen/graficos.py).
void tile_subir(uint16_t s, uint16_t celda, int cola) {
    uint16_t vram = (uint16_t)(s * 32);
    const uint8_t* src = (const uint8_t*)nivel->til_celdas + (uint16_t)(celda * 32);
    if (cola && zona->til_cola) {
        Copia* q = &zona->cola[ncola];
        if (ncola && (uint16_t)(q[-1].vram + q[-1].palabras * 2) == vram &&
            (const uint8_t*)q[-1].src + q[-1].palabras * 2 == src) {
            q[-1].palabras += 16;
            zona->til_cola -= 16;
            return;
        }
        if (ncola < COLA_MAX / 2) {
            q->vram = vram;
            q->palabras = 16;
            q->src = src;
            ++ncola;
            zona->til_cola -= 16;
            return;
        }
    }
    dma_vram(vram, src, 16);
}

// Un tile que no está en el mapa inicial, o lejos de donde estaba (el juego lo escribe al animar): de la caché de
// patrones. dir = orden de escritura de su sitio en el plano A. Devuelve si hay que marcarlo en cada presentación.
int tile_dinamico(int16_t tid, uint32_t dir) {
    uint16_t e[4];                              // arriba y abajo a la izquierda, arriba y abajo a la derecha
    int ok = tile_hueco(tid, e);
    if (!ok) {
        ++dbg_tiles_desconocidos;
        e[0] = e[1] = e[2] = e[3] = 0;
    }
    VDP_CTRL32 = dir;
    VDP_DATA = e[0];
    VDP_DATA = e[2];
    VDP_CTRL32 = dir + (128ul << 16);
    VDP_DATA = e[1];
    VDP_DATA = e[3];
    return ok;
}

// La fila m del mapa en su sitio del plano A: solo los tiles que han cambiado si ya estaba (objetos.s). variante: la de
// la celda 0 de la VRAM; junto: 20 bytes antes de la tabla. Devuelve los tiles de la caché (bit 19 = el primero).
uint32_t mapa_fila_s(const uint16_t* w, uint16_t* puesto, uint32_t m, uint32_t dir, uint32_t entera, uint32_t cola,
                     uint8_t* variante, const uint16_t* directa, const uint16_t* junto, uint32_t dinamicos);
static void mapa_escribir_fila(int slot, const uint16_t* w, uint16_t m) {
    uint16_t antes = mapa_fila_en[slot];
    uint8_t entera = antes != m + 1;            // (la que entra no se ve hasta el vblank: sus patrones, a la cola)
    zona->dinamicos[slot] = mapa_fila_s(w, zona->puesto[slot], m,
                                        CMD_VRAM_W(VRAM_PLANE_A) + ((uint32_t)(uint16_t)(slot * 256) << 16), entera,
                                        antes && entera, zona->til_variante - tiles_celda, nivel->til_directa,
                                        nivel->til_junto - 10, entera ? 0 : zona->dinamicos[slot]);
    mapa_fila_en[slot] = (uint16_t)(m + 1);
}

// Los tiles de la caché que están en el plano A se marcan en cada presentación (así su hueco no se reutiliza); si
// alguno ya no estaba (el índice lo perdió y se ha vuelto a subir en otro hueco), su fila se reescribe. También si
// el plano A apunta a otro hueco que el de ahora: el tile se volvió a subir desde otra fila o desde un objeto, y el
// hueco viejo, que ya nadie marca, se daría a otro gráfico con la fila enseñándolo (se lee la entrada de la VRAM).
static void mapa_marcar_dinamicas(const Escena* e) {
    uint32_t dir = CMD_VRAM_R(VRAM_PLANE_A);
    const uint16_t* puesto = zona->puesto[0];
    for (int16_t slot = 0; slot < 16; ++slot, puesto += 20, dir += 256ul << 16) {
        uint32_t b = zona->dinamicos[slot];
        if (!b || !mapa_fila_en[slot]) continue;
        b <<= 12;
        const uint16_t* w = mapa_fila(e, (uint16_t)(mapa_fila_en[slot] - 1));
        if (!w) { mapa_fila_en[slot] = 0; continue; }     // fila que ya no se ve: se reescribirá si vuelve
        const uint16_t* p = puesto;
        for (uint32_t d = dir; b; b <<= 1, ++p, ++w, d += 4ul << 16) {
            if ((int32_t)b >= 0 || *w != *p) continue;    // (los que ha cambiado el juego se escriben después)
            uint16_t ent[4];
            uint16_t antes = dbg_conversiones;
            int ok = tile_hueco((int16_t)*p, ent);
            if (dbg_conversiones != antes) { mapa_fila_en[slot] = 0; break; }
            if (!ok) continue;
            VDP_CTRL32 = d;
            if (VDP_DATA != ent[0]) { mapa_fila_en[slot] = 0; break; }
        }
    }
}

// Filas del plano A de la escena (con el VDP tomado).
// (aparte: así su pila ya está libre cuando se preparan los objetos)
__attribute__((noinline)) static void mapa_presentar(const Escena* e) {
    if (!e->mapa) {                             // sin mapa en este paso ([$D85], jefes): el plano A, vacío
        if (!plano_a_vacio) {
            VDP_CTRL32 = CMD_VRAM_W(VRAM_PLANE_A);
            for (int i = 0; i < 64 * 32 / 2; ++i) VDP_DATA32 = 0;
            for (int i = 0; i < 16; ++i) mapa_fila_en[i] = 0;
            plano_a_vacio = 1;
        }
        return;
    }
    if (!zona || !nivel) return;
    plano_a_vacio = 0;
    mapa_marcar_dinamicas(e);
    uint16_t m0 = (uint16_t)(e->mapa_desp / 40);
    uint16_t cambia = e->foto && vale(e) ? zona->foto_cambia : 0xFFFF, m = m0;
    for (int16_t r = 0; r < FOTO_FILAS && m < 300; ++r, ++m, cambia >>= 1) {
        int16_t slot = m & 15;
        if (cambia & 1 || mapa_fila_en[slot] != (uint16_t)(m + 1)) mapa_escribir_fila(slot, mapa_fila(e, m), m);
    }
}

// ---- marcador: plano window -----------------------------------------------------------------------------------
// La reubicación lleva las líneas 192-199 de las dos pantallas del Amiga a un búfer de la RAM (MARCADOR_RAM: 8 líneas
// de 4 planos de 40 bytes). Se convierte a 40 celdas del VDP en la fila 24 de la ventana (prioridad alta), solo los
// grupos de 4 celdas cuya suma ha cambiado. El color 0 del marcador es opaco: cada celda usa la línea de paleta 1-3
// cuyo índice cambiado por COLOR00 no aparece en ella. Filas 25-29 (borde de abajo): una celda opaca de COLOR00.

#define MARCADOR_CELDA 1460                     // 40 celdas + 1 de borde, debajo de VRAM_PATRONES_FIN
#define BORDE_CELDA (MARCADOR_CELDA + 40)
#define FILA_MARCADOR 24

// Byte del plano k del Amiga (bit 7 = píxel de la izquierda) -> bit k de cada nibble de una fila de celda del VDP.
#define PN(b, i, k) ((uint32_t)(((b) >> (i)) & 1) << ((i) * 4 + (k)))
#define PT(b, k) (PN(b, 0, k) | PN(b, 1, k) | PN(b, 2, k) | PN(b, 3, k) | PN(b, 4, k) | PN(b, 5, k) | PN(b, 6, k) | \
                  PN(b, 7, k))
#define PT4(b, k) PT(b, k), PT(b + 1, k), PT(b + 2, k), PT(b + 3, k)
#define PT16(b, k) PT4(b, k), PT4(b + 4, k), PT4(b + 8, k), PT4(b + 12, k)
#define PT64(b, k) PT16(b, k), PT16(b + 16, k), PT16(b + 32, k), PT16(b + 48, k)
#define PT256(k) {PT64(0, k), PT64(64, k), PT64(128, k), PT64(192, k)}
static const uint32_t plano_a_nibbles[4][256] = {PT256(0), PT256(1), PT256(2), PT256(3)};

static uint16_t marcador_suma[10];
static uint8_t marcador_valido;
static uint16_t marcador_vieja;                 // grupos con celdas puestas después de tomar su suma
static uint8_t marcador_linea[40];              // línea de paleta de cada celda
#ifdef CONTADOR
static uint32_t cont_visto = 0xFFFFFFFF;        // lo que hay pintado del contador (total y peor)
#endif
volatile uint8_t marcador_sucio;                // lo ponen los enganches de las rutinas del marcador
uint8_t marcador_barra = 0;                     // píxeles de la barra de energía que hay dibujados (enganches.s)
volatile uint16_t marcador_grupos;              // y los grupos de 4 celdas que tocan (se miran sus sumas)

// t (0-15) en los 8 nibbles.
static const uint32_t nibble_x8[16] = {0x00000000, 0x11111111, 0x22222222, 0x33333333, 0x44444444, 0x55555555,
                                       0x66666666, 0x77777777, 0x88888888, 0x99999999, 0xAAAAAAAA, 0xBBBBBBBB,
                                       0xCCCCCCCC, 0xDDDDDDDD, 0xEEEEEEEE, 0xFFFFFFFF};

// Nibbles que valen t (0-15): bit 0 de cada uno puesto.
static inline uint32_t nibbles_iguales(uint32_t fila, uint32_t t) {
    uint32_t x = fila ^ nibble_x8[t];
    return ~(x | x >> 1 | x >> 2 | x >> 3) & 0x11111111u;
}

// m con el bit 0 de algunos nibbles puesto -> esos nibbles valen t (sin multiplicar: el 68000 no tiene mul de 32).
static inline uint32_t nibbles_a(uint32_t m, uint32_t t) {
    return ((m << 4) - m) & nibble_x8[t];
}

// Una celda: los 4 planos de sus 8 filas. La línea de paleta es la primera (1-3) cuyo índice cambiado no sale en la
// celda (un píxel vale t si cada plano coincide con su bit de t); sus píxeles de color 0 pasan a ese índice. En
// objetos.s (marcador_celda_s).
void marcador_celda_s(const volatile uint8_t* m, int c, const uint8_t* trio, uint8_t* linea, const uint32_t* tabla,
                      int valido);
_Static_assert(MARCADOR_CELDA == 1460 && VRAM_WINDOW + FILA_MARCADOR * 128 == 0xBC00, "objetos.s, marcador_celda_s");
static void marcador_celda(int c) {
    marcador_celda_s((const volatile uint8_t*)MARCADOR_RAM + c, c, nivel ? nivel->trio : 0, marcador_linea + c,
                     plano_a_nibbles[0], marcador_valido);
}

// Una cifra de la puntuación (columnas 3-8, o 30-35 con el jugador 2: ocupa la celda entera): ya convertida en la ROM.
static void marcador_cifra(int16_t c) {
    uint8_t v = *(volatile uint8_t*)(SOMBRA + 0xD7C + (c < 16 ? c - 3 : c - 30));
    if (v > 9) v = 0;                           // el juego la suma y luego la vuelve a 0
    const uint32_t* p = nivel->cifras[v];
    VDP_CTRL32 = CMD_VRAM_W((MARCADOR_CELDA + c) * 32);
    for (int16_t l = 7; l >= 0; --l) VDP_DATA32 = *p++;
    uint16_t linea = (uint16_t)*p;
    marcador_linea[c] = (uint8_t)(linea >> 13);
    VDP_CTRL32 = CMD_VRAM_W(VRAM_WINDOW + FILA_MARCADOR * 128 + c * 2);
    VDP_DATA = (uint16_t)(0x8000 + MARCADOR_CELDA + c + linea);
}

static void marcador_presentar(uint16_t grupos) {
    for (int16_t g = 0; g < 10; ++g) {
        if (marcador_valido && !(grupos & (1u << g))) continue;
        const volatile uint32_t* p = (const volatile uint32_t*)(MARCADOR_RAM + g * 4);
        uint32_t s = 0;
        for (int16_t r = 0; r < 32; ++r, p += 10) s = (s << 1 | s >> 31) ^ *p;
        uint16_t s16 = (uint16_t)(s ^ s >> 16);
        uint8_t vieja = (marcador_vieja & (1u << g)) != 0;
        marcador_vieja &= (uint16_t)~(1u << g);
        if (marcador_valido && (vieja || s16 == marcador_suma[g])) {
            marcador_suma[g] = s16;
            continue;
        }
        marcador_suma[g] = s16;
        for (int16_t c = (int16_t)(g * 4); c < g * 4 + 4; ++c) marcador_celda(c);
    }
    marcador_valido = 1;
}

// Al cambiar de nivel (cambia el trío de la paleta): celda de borde y filas 25-29 de la ventana, y el marcador entero.
static void marcador_nivel(void) {
    uint16_t e = 0;
    if (nivel) {
        uint32_t t = nibble_x8[nivel->trio[0]];
        VDP_CTRL32 = CMD_VRAM_W(BORDE_CELDA * 32);
        for (int l = 0; l < 8; ++l) VDP_DATA32 = t;
        e = 0x8000 | 1 << 13 | BORDE_CELDA;
    }
    for (int q = FILA_MARCADOR + 1; q < 30; ++q) {
        VDP_CTRL32 = CMD_VRAM_W(VRAM_WINDOW + q * 128);
        for (int c = 0; c < 40; ++c) VDP_DATA = e;
    }
    marcador_valido = 0;
    marcador_sucio = 2;
#ifdef CONTADOR
    cont_visto = 0xFFFFFFFF;                    // las filas del borde se han borrado: el contador se vuelve a pintar
#endif
}

// ---- objetos: patrones en la VRAM -----------------------------------------------------------------------------
// Cada objeto es una o varias bandas de hasta 32 líneas; cada banda, un sprite del VDP (hasta 4x4 celdas) con
// prioridad alta: encima de los dos planos (el marcador, ver las estrellas). Los bloques de tiles de los objetos dan un sprite de
// 2x2 celdas por tile. Los patrones se copian del catálogo de la ROM (o se convierten, si no están) la primera vez
// que hacen falta a una caché en la VRAM libre, que se reparte en unidades de 4 celdas: cada sprite toma las unidades
// seguidas que necesita. Un índice por dispersión da el hueco de cada (gráfico, banda, modo). Las unidades usadas en
// esta preparación o en la anterior no se reutilizan (la anterior sigue en pantalla hasta el vblank que pone la
// nueva). Modo 1 (destello): la silueta en el color 7 ($1370 y $1BD0 ponen a 1 los planos 0-2 y a 0 el 3 donde hay
// máscara; un tile opaco, entero). Todo esto, en el hilo del juego.

#define HUECOS 115                              // (el jefe del nivel 5 usa más de 96: tiles que el juego pone en el mapa)
#define UNIDADES_MAX 216                        // (el nivel 1 tiene 215)
#define LINEA_FIN 192                           // el juego no dibuja de aquí abajo (y el marcador lo taparía)
// Tablas de los huecos juntas (objetos.s las alcanza con un registro base; no cambiar el orden).
typedef struct {
    uint32_t clave[HUECOS];
    uint16_t celda[HUECOS];                     // atributos del sprite: prioridad, línea de paleta << 13 y celda
    uint8_t paso[HUECOS];
    uint8_t u0[HUECOS], nu[HUECOS];             // primera unidad y cuántas
    uint8_t indice[256];                        // dispersión de la clave -> hueco + 1 (dos posiciones: h y h ^ 128)
    uint8_t unidad_paso[UNIDADES_MAX];          // última preparación que usó cada unidad
    uint8_t unidad_dueno[UNIDADES_MAX];         // hueco + 1 que la tiene (0 = ninguno)
    uint8_t menu[5];                            // sin usar aquí: menu.c usa H entera (1728 bytes)
} Huecos;
Huecos H;
_Static_assert(__builtin_offsetof(Huecos, celda) == 4 * HUECOS && __builtin_offsetof(Huecos, paso) == 6 * HUECOS &&
                   __builtin_offsetof(Huecos, u0) == 7 * HUECOS && __builtin_offsetof(Huecos, nu) == 8 * HUECOS &&
                   __builtin_offsetof(Huecos, indice) == 9 * HUECOS && sizeof(Huecos) == 1728 &&
                   __builtin_offsetof(Huecos, unidad_paso) == 9 * HUECOS + 256 &&
                   __builtin_offsetof(Huecos, unidad_dueno) == 9 * HUECOS + 256 + UNIDADES_MAX && HUECOS == 115 &&
                   UNIDADES_MAX == 216 &&
                   COLA_MAX == 48 && sizeof(Copia) == 8 && __builtin_offsetof(Zona, cola) == 1480 &&
                   __builtin_offsetof(Nivel, cat_claves) == 32 && __builtin_offsetof(Nivel, cat_datos) == 36 &&
                   __builtin_offsetof(Nivel, cat_destello) == 50,
               "objetos.s usa estos desplazamientos");
#define hueco_clave H.clave
#define hueco_celda H.celda
#define hueco_paso H.paso
#define hueco_u0 H.u0
#define hueco_nu H.nu
#define indice H.indice
#define unidad_paso H.unidad_paso
#define unidad_dueno H.unidad_dueno
struct { uint16_t celda[3], u0[4]; } zonas_vram;   // zona z: unidades u0[z]..u0[z+1]-1 desde la celda celda[z]
#define zona_celda zonas_vram.celda
#define zona_u0 zonas_vram.u0
#define n_unidades zona_u0[3]
uint16_t rover;
uint8_t turno;
uint8_t paso;

static void objetos_nivel(uint16_t libre) {
    // Zonas libres de la VRAM: $F000-$FFFF, $D420-$DFFF y tras los patrones del nivel hasta el marcador.
    static const uint16_t fijas_ini[2] = {0xF000 / 32, 0xD420 / 32}, fijas_fin[2] = {0x10000 / 32, 0xE000 / 32};
    uint16_t u = 0;
    for (int z = 0; z < 3; ++z) {
        uint16_t ini = z < 2 ? fijas_ini[z] : libre, fin = z < 2 ? fijas_fin[z] : MARCADOR_CELDA;
        uint16_t n = fin > ini ? (uint16_t)((fin - ini) / 4) : 0;
        if (u + n > UNIDADES_MAX) n = (uint16_t)(UNIDADES_MAX - u);
        zona_celda[z] = ini;
        zona_u0[z] = u;
        u = (uint16_t)(u + n);
    }
    n_unidades = u;
    for (int i = 0; i < UNIDADES_MAX; ++i) { unidad_paso[i] = (uint8_t)(paso - 100); unidad_dueno[i] = 0; }
    for (int i = 0; i < HUECOS; ++i) { hueco_clave[i] = 0; hueco_nu[i] = 0; hueco_paso[i] = (uint8_t)(paso - 100); }
    for (int i = 0; i < 256; ++i) indice[i] = 0;
    rover = 0;
    turno = 0;
}

// nu unidades seguidas libres de una misma zona (buscando desde la última que se dio); -1 si no hay.
static int unidades_libres(int nu) {
    uint16_t u = rover;
    for (uint16_t k = 0; k < n_unidades;) {
        if (u >= n_unidades) u = 0;
        int z = 0;
        while (u >= zona_u0[z + 1]) ++z;
        uint16_t fin = zona_u0[z + 1];
        if (u + nu > fin) { k = (uint16_t)(k + fin - u); u = fin; continue; }
        int i = 0;
        while (i < nu && (uint8_t)(paso - unidad_paso[u + i]) >= 2) ++i;
        if (i == nu) { rover = (uint16_t)(u + nu); return u; }
        k = (uint16_t)(k + i + 1);
        u = (uint16_t)(u + i + 1);
    }
    return -1;
}

static int hueco_libre(void) {
    for (int k = 0; k < HUECOS; ++k) {
        int j = turno;
        if (++turno >= HUECOS) turno = 0;
        if ((uint8_t)(paso - hueco_paso[j]) >= 2) return j;
    }
    return -1;
}

static inline void hueco_usar(uint8_t j) {
    uint8_t p = paso;
    hueco_paso[j] = p;
    uint8_t* u = &unidad_paso[hueco_u0[j]];
    switch (hueco_nu[j]) {
        case 4: u[3] = p; /* fallthrough */
        case 3: u[2] = p; /* fallthrough */
        case 2: u[1] = p; /* fallthrough */
        default: u[0] = p;
    }
}

// Dónde están los píxeles: fila y en d + y * fila; plano p en + po + p * ps; máscara en + mo (mo < 0: opaco).
typedef struct {
    const volatile uint8_t* d;
    int16_t fila, po, ps, mo;
} Fuente;

// 8 píxeles (columna de bytes c, fila y): color de 4 bits por píxel con la máscara aplicada, y la máscara (bit 0 de
// cada nibble).
static inline uint32_t fuente_fila(const Fuente* f, int y, int c, uint32_t* mascara) {
    const volatile uint8_t* r = f->d + (int16_t)y * f->fila + c;
    uint32_t m = f->mo < 0 ? 0x11111111u : plano_a_nibbles[0][r[f->mo]];
    const volatile uint8_t* q = r + f->po;
    *mascara = m;
    return (plano_a_nibbles[0][q[0]] | plano_a_nibbles[1][q[f->ps]] | plano_a_nibbles[2][q[2 * f->ps]] |
            plano_a_nibbles[3][q[3 * f->ps]]) & ((m << 4) - m);
}

// Convierte los patrones de una banda (columna a columna, como los lee el VDP) y devuelve su línea de paleta. Solo
// para lo que no está en el catálogo.
static uint8_t banda_subir(const Fuente* f, int modo, int y0, int y1, int ancho_c, int alto_c, uint16_t celda) {
    uint8_t linea = 0;
    uint32_t t = 0;
    if (modo != 1 && nivel) {
        uint32_t ceros = 0, hay[3] = {0, 0, 0};
        for (int y = y0; y < y1; ++y)
            for (int c = 0; c < ancho_c; ++c) {
                uint32_t m, v = fuente_fila(f, y, c, &m);
                ceros |= nibbles_iguales(v, 0) & m;
                for (int k = 0; k < 3; ++k) hay[k] |= nibbles_iguales(v, nivel->trio[k]) & m;
            }
        if (ceros) {
            for (int k = 3; k >= 1; --k)
                if (!hay[k - 1]) linea = (uint8_t)k;
            if (linea) t = nivel->trio[linea - 1];
        }
    }
    uint16_t sr = vdp_tomar();
    VDP_CTRL32 = CMD_VRAM_W((uint16_t)(celda * 32));
    for (int c = 0; c < ancho_c; ++c)
        for (int r = 0; r < alto_c; ++r)
            for (int i = 0; i < 8; ++i) {
                int y = y0 + r * 8 + i;
                uint32_t v = 0;
                if (y < y1) {
                    uint32_t m;
                    v = fuente_fila(f, y, c, &m);
                    if (modo == 1) v = nibbles_a(m, 7);
                    else if (t) v |= nibbles_a(nibbles_iguales(v, 0) & m, t);
                }
                VDP_DATA32 = v;
            }
    vdp_soltar(sr);
    return linea;
}

// Patrones de la clave en el catálogo del nivel (búsqueda binaria), o 0.
static const uint32_t* catalogo_buscar(uint32_t k) {
    if (!nivel) return 0;
    k &= ~(1ul << 28);                          // detrás: los mismos patrones que en normal
    const uint32_t* c = nivel->cat_claves;
    uint16_t lo = 0, hi = nivel->cat_n;
    while (lo < hi) {
        uint16_t m = (uint16_t)((lo + hi) >> 1);
        if (c[m] < k) lo = (uint16_t)(m + 1);
        else hi = m;
    }
    return lo < nivel->cat_n && c[lo] == k ? nivel->cat_datos + lo : 0;
}

static inline uint8_t clave_dispersion(uint32_t k) {
    uint16_t a = (uint16_t)k, b = (uint16_t)(k >> 16);
    return (uint8_t)((a >> 1) ^ (a >> 8) ^ b ^ (b >> 5));
}

static int hueco_subir(uint32_t k, uint8_t h, const Fuente* f, int modo, int y0, int y1, int ancho_c, int alto_c,
                       int cola);

// Hueco con los patrones de la clave (los sube si no están); -1 si no queda sitio. Con cola, la copia del catálogo
// espera al vblank (lo nuevo de un sprite se ve a la vez que su sitio en la tabla); sin cola, se hace ya (tiles del
// plano A, que se escriben enseguida).
static inline int hueco_de(uint32_t k, const Fuente* f, int modo, int y0, int y1, int ancho_c, int alto_c, int cola) {
    uint8_t h = clave_dispersion(k);
    uint8_t s = indice[h];
    if (s && hueco_clave[s - 1] == k) { hueco_usar((uint8_t)(s - 1)); return s - 1; }
    s = indice[h ^ 128];
    if (s && hueco_clave[s - 1] == k) { hueco_usar((uint8_t)(s - 1)); return s - 1; }
    return hueco_subir(k, h, f, modo, y0, y1, ancho_c, alto_c, cola);
}

static int hueco_subir(uint32_t k, uint8_t h, const Fuente* f, int modo, int y0, int y1, int ancho_c, int alto_c,
                       int cola) {
    int j = hueco_libre();
    if (j < 0) { ++dbg_sin_hueco; return -1; }
    uint16_t celdas = (uint16_t)((uint8_t)ancho_c * (uint8_t)alto_c);
    int nu = (celdas + 3) >> 2;
    int u = unidades_libres(nu);
    if (u < 0) { ++dbg_sin_vram; return -1; }
    // lo que ocupaba esas unidades ya no está; las que tenía el hueco j quedan sin dueño
    if (hueco_clave[j] || hueco_nu[j])
        for (int i = hueco_u0[j]; i < hueco_u0[j] + hueco_nu[j]; ++i)
            if (unidad_dueno[i] == j + 1) unidad_dueno[i] = 0;
    for (int i = u; i < u + nu; ++i) {
        uint8_t d = unidad_dueno[i];
        if (d) hueco_clave[d - 1] = 0;
        unidad_dueno[i] = (uint8_t)(j + 1);
    }
    int z = 0;
    while (u >= zona_u0[z + 1]) ++z;
    int s = indice[h];                          // h = la primera posición otra vez
    if (s && hueco_clave[s - 1] != 0 && (uint8_t)(paso - hueco_paso[s - 1]) < 2) h ^= 128;
    indice[h] = (uint8_t)(j + 1);
    hueco_clave[j] = k;
    hueco_u0[j] = (uint8_t)u;
    hueco_nu[j] = (uint8_t)nu;
    hueco_celda[j] = (uint16_t)(0x8000 | (zona_celda[z] + 4 * (u - zona_u0[z])));   // (con la prioridad alta)
    hueco_usar((uint8_t)j);
    ++dbg_conversiones;                         // (mapa_marcar_dinamicas mira si cambia)
    const uint32_t* c = catalogo_buscar(k);
    if (c) {
        const void* src = (const void*)(*c & 0xFFFFFF);
        uint16_t palabras = (uint16_t)(celdas << 4);
        hueco_celda[j] |= (uint16_t)(*c >> 24 << 13);
        if (cola && zona && ncola < COLA_MAX) {
            Copia* q = &zona->cola[ncola++];
            q->vram = (uint16_t)(hueco_celda[j] * 32);
            q->palabras = palabras;
            q->src = src;
        } else {
            if (cola) ++dbg_cola_llena;
            uint16_t sr = vdp_tomar();
            dma_vram((uint16_t)(hueco_celda[j] * 32), src, palabras);
            vdp_soltar(sr);
        }
        return j;
    }
    hueco_celda[j] |= (uint16_t)(banda_subir(f, modo, y0, y1, ancho_c, alto_c, hueco_celda[j]) << 13);
#ifdef DEPURAR
    *(volatile uint32_t*)0xA1FF00 = nivel ? nivel->lejana : 0;   // puerto del banco: patrones convertidos aquí
    *(volatile uint32_t*)0xA1FF04 = k;
#endif
    return j;
}

// Hueco de un tile de 16x16 del banco del nivel (cabecera +8): entradas del plano A (arriba izquierda, abajo
// izquierda, arriba derecha, abajo derecha) en e; 0 si no queda sitio. La misma clave que en los bloques de los objetos.
static int tile_fuente(int16_t tid, Fuente* f) {
    uint32_t ta = (CAB32(8) & 0xFFFFFF) + 16 * (uint32_t)(tid & 0x7FFF);
    *f = tid < 0 ? (Fuente){(const volatile uint8_t*)ta, 10, 2, 2, 0} : (Fuente){(const volatile uint8_t*)ta, 8, 0, 2, -1};
    return (int)ta;
}

static int tile_hueco(int16_t tid, uint16_t* e) {
    Fuente f;
    uint32_t ta = (uint32_t)tile_fuente(tid, &f);
    int j = hueco_de(ta | 1u << 29 | (tid < 0 ? 1u << 30 : 0), &f, 0, 0, 16, 2, 2, 0);
    if (j < 0) return 0;
    uint16_t a = hueco_celda[j];
    e[0] = a; e[1] = (uint16_t)(a + 1); e[2] = (uint16_t)(a + 2); e[3] = (uint16_t)(a + 3);
    return 1;
}

// ---- estrellas de un punto ($233A) -------------------------------------------------------------------------------
// El juego mueve 48 estrellas ($22DA): solo bajan o suben, la i a [$CD8] * (1 + i / 48) líneas por paso, con vuelta en
// 192; y las pinta donde el fondo es negro, las 12 primeras en el color 4, luego 5, 6 y 7. Aquí eso lo hace el VDP:
// los dos planos y los objetos van con prioridad alta y las estrellas, sprites de un punto con prioridad baja, solo se
// ven donde los planos son transparentes. Ocupan los sprites 32-79, los que dejen libres los objetos (los de la tabla
// que pisan se vuelven a escribir); avanzan en cada imagen, así que solo se escribe su y, y el juego no las toca
// ($233A vuelve sin hacer nada). Con los objetos en prioridad alta, dos sprites al principio de la lista tapan los
// demás en las líneas del marcador (uno en x = 0 detrás de otro con x distinta de 0).
#define ESTRELLA_CELDA (0xD280 / 32)            // 4 celdas detrás de la tabla de sprites
#define ESTRELLA_SPR (SPR_MAX - ESTRELLAS)      // la k está en el sprite 79 - k
uint8_t estrellas_hay;                          // $233A en este paso (enganches.s)
#define estrellas_v zona->estrella_v            // [$CD8] con el que se calcularon las velocidades
#define estrellas_desde zona->estrella_desde    // primer sprite de la tabla que sigue siendo una estrella
void estrellas_avanzar(void* p, int n);

// Orden: 4 tandas de 12 con todas las velocidades, para que falten repartidas si los objetos piden su sitio.
static inline int estrella_i(int s) {
    int k = SPR_MAX - 1 - s, g = 0;
    while (k >= 12) { k -= 12; ++g; }
    return g + 4 * k;
}
static void estrellas_nivel(void) {
    static const uint32_t punto[4] = {0x40000000, 0x50000000, 0x60000000, 0x70000000};
    VDP_CTRL32 = CMD_VRAM_W(ESTRELLA_CELDA * 32);
    for (int c = 0; c < 4; ++c)
        for (int l = 0; l < 8; ++l) VDP_DATA32 = l ? 0 : punto[c];
    if (zona) estrellas_desde = SPR_MAX;
}
// Sitios al azar, siempre los mismos (16 bits, periodo máximo).
static inline uint16_t azar(uint16_t r) { return (uint16_t)(r & 1 ? (r >> 1) ^ 0xB400 : r >> 1); }
static void estrellas_zona(void) {
    uint16_t r = 0xACE1;
    for (int k = 0; k < ESTRELLAS; ++k) {
        for (int i = 0; i < 5; ++i) r = azar(r);
        uint16_t y = r & 0xFF;
        zona->estrella[k].y = (int32_t)(128 + (y < 192 ? y : y - 96)) << 16;
        zona->estrella[k].vel = 0;
    }
    estrellas_v = 0;
    estrellas_desde = SPR_MAX;
}
// Velocidades del paso (hilo del juego): 5/18 de paso por imagen (6/18 en PAL).
static void estrellas_velocidad(int16_t v) {
    if (v == estrellas_v) return;
    estrellas_v = v;
    int pal = *(volatile uint8_t*)0xA10001 & 0x40;
    int32_t b = (int32_t)v * (int16_t)(pal ? 21845 : 18204), u = (int32_t)v * (int16_t)(pal ? 455 : 379);
    int32_t w[ESTRELLAS];
    for (int i = 0; i < ESTRELLAS; ++i, b += u) w[i] = b;
    for (int s = ESTRELLA_SPR; s < SPR_MAX; ++s) zona->estrella[s - ESTRELLA_SPR].vel = w[estrella_i(s)];
}
// Primer sprite de las estrellas con n de los objetos.
static inline int estrellas_primera(int n) { return n > ESTRELLA_SPR ? n : ESTRELLA_SPR; }
// Al enseñar una escena: vuelven a su sitio las que pisaron los objetos de antes.
static void estrellas_reponer(int n) {
    int s0 = estrellas_primera(n), s1 = estrellas_desde;
    estrellas_desde = (int16_t)s0;
    if (s0 >= s1) return;
    VDP_CTRL32 = CMD_VRAM_W(VRAM_SPRITES + s0 * 8);
    for (int s = s0; s < s1; ++s) {
        uint16_t x = (uint16_t)((uint32_t)(uint16_t)(s * 0x9E37u) * 320 >> 16);   // (repartidas a lo ancho)
        VDP_DATA = (uint16_t)(zona->estrella[s - ESTRELLA_SPR].y >> 16);
        VDP_DATA = (uint16_t)(s + 1 < SPR_MAX ? s + 1 : 0);
        VDP_DATA = (uint16_t)(ESTRELLA_CELDA + (estrella_i(s) >= 24 ? estrella_i(s) >= 36 ? 3 : 2 : estrella_i(s) >= 12));
        VDP_DATA = (uint16_t)(x + 128);
    }
}
static void estrellas_imagen(int n) {
    int s0 = estrellas_primera(n);
    if (s0 >= SPR_MAX || !zona->estrella[0].vel) return;
    vdp_reg(0x0F, 8);
    VDP_CTRL32 = CMD_VRAM_W(VRAM_SPRITES + s0 * 8);
    estrellas_avanzar(&zona->estrella[s0 - ESTRELLA_SPR], SPR_MAX - s0);
    vdp_reg(0x0F, 2);
}

// ---- objetos: lista de sprites --------------------------------------------------------------------------------

_Static_assert(sizeof(Spr) == 12 && __builtin_offsetof(Spr, y) == 2 && __builtin_offsetof(Spr, dx2) == 8,
               "objetos.s escribe los sprites así");

static inline void spr_poner(int sy, int sx, int ancho_c, int alto_c, int j, int8_t dx, int8_t dy) {
    Spr* s = L.spr;
    s->y = (int16_t)(128 + sy);
    s->tam = (uint16_t)(((ancho_c - 1) << 2 | (alto_c - 1)) << 8 | L.ultimo);
    s->attr = hueco_celda[j];
    s->x = (int16_t)(128 + sx);
    s->dy2 = (int16_t)(dy * 2);
    s->dx2 = (int16_t)(dx * 2);
    L.ultimo = L.ultimo == SPR_MAX - 1 ? 2 : (uint16_t)(L.ultimo + 1);      // (como en objetos.s, bob_poner)
    ++L.spr;
    if (L.ultimo == SPR_MAX - 1) { L.llena = 1; L.spr -= SPR_MAX - 2; }
}

static inline int minimo(int a, int b) { return a < b ? a : b; }
static inline int maximo(int a, int b) { return a > b ? a : b; }

// Gráfico (cualquier alto) o bloque de tiles: el caso general; objetos.s hace en ensamblador el de una banda.
void bob_preparar(const Bob* b, int dx, int dy) {
    uint32_t g = b->gfx & 0xFFFFFF;
    int modo = (int)(b->gfx >> 24) & 3;
    const int16_t* h = (const int16_t*)g;
    int ancho = h[2], alto = h[3] + 1;
    if (ancho <= 0 || ancho > 32 || alto <= 0 || alto > 224) return;
    int x = b->x - h[0], y = b->y - h[1];
    // se ve en la escena nueva o en la interpolación desde la anterior
    int xmin = minimo(x, x + dx), xmax = maximo(x, x + dx), dymin = minimo(0, dy);
    if (xmax + ancho <= 0 || xmin >= 320) return;
    int ancho_c = (ancho + 7) >> 3, pb = (ancho + 15) / 16 * 2;
    Fuente f = {(const volatile uint8_t*)(g + 8), (int16_t)(5 * pb), 0, (int16_t)pb, (int16_t)(4 * pb)};
    for (int y0 = 0, banda = 0; y0 < alto; y0 += 32, ++banda) {
        int y1 = alto < y0 + 32 ? alto : y0 + 32;
        int sy = y + y0;
        if (maximo(sy, sy + dy) + (y1 - y0) <= 0) continue;
        if (sy + dymin >= LINEA_FIN) break;
        int alto_c = (y1 - y0 + 7) >> 3;
        int j = hueco_de(g | (uint32_t)banda << 24 | (uint32_t)modo << 27, &f, modo, y0, y1, ancho_c, alto_c, 1);
        if (j < 0) { ++dbg_sprites_perdidos; continue; }
        spr_poner(sy, x, ancho_c, alto_c, j, (int8_t)dx, (int8_t)dy);
    }
}

// Bloque de tiles: tiles de 16x16 del banco del nivel (cabecera +8; número > 0 opaco de 128 bytes, < 0 con máscara de
// 160, 0 vacío), filas seguidas de `cols` palabras.
void bloque_preparar(const Bob* b, int dx, int dy) {
    uint8_t tipo = (uint8_t)(b->gfx >> 24);
    int modo = tipo & 3, cols = (b->x & 15) + 1, filas = (tipo >> 3) + 1, bx = b->x & ~15;
    int dymin = minimo(0, dy), dymax = maximo(0, dy), dxmin = minimo(0, dx);
    const int16_t* w = (const int16_t*)(b->gfx & 0xFFFFFF);
    for (int r = 0; r < filas; ++r, w += cols) {
        int sy = b->y + 16 * r;
        if (sy + dymax <= -16) continue;
        if (sy + dymin >= LINEA_FIN) break;
        for (int c = 0; c < cols; ++c) {
            int16_t tid = w[c];
            int sx = bx + 16 * c;
            if (!tid || sx + dxmin >= 320) continue;
            Fuente f;
            uint32_t ta = (uint32_t)tile_fuente(tid, &f);
            int j = hueco_de(ta | (uint32_t)modo << 27 | 1u << 29 | (tid < 0 ? 1u << 30 : 0), &f, modo, 0, 16, 2, 2, 1);
            if (j < 0) { ++dbg_sprites_perdidos; continue; }
            spr_poner(sy, sx, 2, 2, j, (int8_t)dx, (int8_t)dy);
        }
    }
}

// Patrones de un gráfico de una banda que no estaban en ningún hueco (objetos.s ya ha mirado el índice): -1 si no hay
// sitio.
int bob_hueco_lento(uint32_t k, const Bob* b) {
    uint32_t g = b->gfx & 0xFFFFFF;
    int modo = (int)(b->gfx >> 24) & 3;
    const int16_t* h = (const int16_t*)g;
    int ancho = h[2], alto = h[3] + 1;
    int ancho_c = (ancho + 7) >> 3, alto_c = (alto + 7) >> 3, pb = (ancho + 15) / 16 * 2;
    Fuente f = {(const volatile uint8_t*)(g + 8), (int16_t)(5 * pb), 0, (int16_t)pb, (int16_t)(4 * pb)};
    int j = hueco_subir(k, clave_dispersion(k), &f, modo, 0, alto, ancho_c, alto_c, 1);
    if (j < 0) ++dbg_sprites_perdidos;
    return j;
}

// objetos.s: hace los sprites de los objetos apuntados desde L.sitio.
void lista_procesar(void);

// El registro de la nave: en la primera lista, el que tiene su rutina ($5EFE, tras la del movimiento $5EC4; no siempre
// el primero: un disparo nuevo va delante). 0 si no está.
#define NAVE_RUTINA 0x5EFE
static uint16_t nave_registro(void) {
    uint32_t r = VAR32(0xA88) & 0xFFFFFF;
    for (int16_t k = 0; k < 48 && r && *(volatile uint16_t*)r; ++k) {
        if ((*(volatile uint32_t*)(r + 2) & 0xFFFFFF) == NAVE_RUTINA) return (uint16_t)r;
        r = *(volatile uint32_t*)(r + 0x12) & 0xFFFFFF;
    }
    return 0;
}

// La nave y su movimiento desde la escena anterior (anterior - ahora, como lo apunta objetos.s): lo que aparece junto a
// ella (sus disparos) se mueve con ella en ese paso.
static void nave_mover(const Escena* o) {
    L.naved = 0;
    uint16_t w = nave_registro();
    if (!w || o->gen != gen) return;
    const volatile uint8_t* r = (const volatile uint8_t*)(0xFFFF0000u | w);
    uint16_t dibujo = *(const volatile uint16_t*)(r + 8);
    if (dibujo == 0x3130 || dibujo == 0xE48) return;            // no se dibuja en este paso
    const Bob* q = o->bobs;
    const Bob* qf = o->libre;
    while (q < qf && (q->obj != w || q->ord || (q->gfx & 0x04000000))) ++q;
    if (q >= qf) return;
    int16_t x = *(const volatile int16_t*)(r + 0x20), y = *(const volatile int16_t*)(r + 0x24);
    int16_t dx = (int16_t)(q->x - x), dy = (int16_t)(q->y - y);
    if (dx < -MAXD || dx > MAXD || dy < -MAXD || dy > MAXD) return;
    L.nave_x = x;
    L.nave_y = y;
    L.naved = (uint16_t)((uint8_t)dy << 8 | (uint8_t)dx);
}

// Empieza la lista de sprites de la escena e.
// Al acercarse la fila de más abajo del jefe del nivel 5, los sitios de sus tiles pasan de los objetos al mapa; al
// alejarse (se vuelve a un punto de antes), al revés. La caché de los objetos empieza de cero.
static void sitios_jefe_mirar(const Escena* e) {
    if (!nivel || nivel->til_umbral < 0 || !e->mapa || !zona) return;
    int16_t m0 = (int16_t)((uint16_t)(e->mapa_desp / 40) - nivel->til_umbral);
    if (sitios_jefe ? m0 < 24 : m0 > 3) return;
    sitios_jefe ^= 1;
    for (uint16_t i = nivel->til_base; i < nivel->til_n; ++i) zona->til_variante[i] = 0xFF;
    objetos_nivel((uint16_t)(tiles_celda + (sitios_jefe ? nivel->til_n : nivel->til_base)));
}

static void lista_iniciar(const Escena* e) {
    sitios_jefe_mirar(e);
    // la anterior aún no ha llegado a la pantalla (un paso muy corto): su cola de DMA y pub siguen en uso
    for (uint16_t k = 1; estado_spr == 2 && k; ++k) {}
    if ((spr_buf & 0x80) && estado_spr != 3 && estado_spr != 1) spr_buf ^= 1;   // la otra: la interrupción sigue con la suya
    ++paso;                                     // marca de los huecos de patrones usados en esta preparación
    estado_spr = 1;
    ncola = 0;
    L.ultimo = 1;
    L.llena = 0;
    L.sitio = e->bobs;
    if (!zona || !vale(e)) return;
    Spr* l = lista_llenar();
    l[0] = (Spr){0, 128 + LINEA_FIN, 3 << 8 | 1, 0, 0, 1};      // las líneas del marcador, sin sprites (ver arriba)
    l[1] = (Spr){0, 128 + LINEA_FIN, 3 << 8, 0, 0, 0};
    L.spr = l + 2;
    e->bobs[-1] = bob_final;
    const Escena* o = e->otra;
    if (o->gen == gen) { L.cursor = o->bobs; L.fin = o->libre; }
    else L.cursor = L.fin = &bob_final;
    nave_mover(o);
}

// Del bucle de dibujo del juego (objetos.s, eng_dibujo_c): L.activa = 1 si se puede hacer ya la lista de sprites. Hace
// falta la segunda lista (la interrupción sigue con la otra) y que la anterior ya esté en pantalla.
void lista_empezar(void) {
    L.activa = 0;
    if (!zona || !nivel || !(spr_buf & 0x80) || estado_spr == 2 || tienda_activa || menu_activo || !vale(construyendo)) return;
    lista_iniciar(construyendo);
    lista_procesar();                           // lo que haya apuntado antes de su bucle
    L.activa = 1;
}

// Los objetos que faltan (todos si la lista no se empezó en el bucle de dibujo) y los enlaces: el segundo sprite, con el
// de encima de todos, y el de debajo del todo, con las estrellas o con ninguno. Devuelve cuántos sprites tiene.
static uint8_t lista_acabar(Escena* e) {
    if (!zona || !vale(e)) return 0;
    lista_procesar();
    e->libre = bob_libre;
    e->nbobs = (uint16_t)((uint16_t)((uint8_t*)bob_libre - (uint8_t*)e->bobs) / (uint16_t)sizeof(Bob));
    if (e->nbobs > dbg_bobs_max) dbg_bobs_max = e->nbobs;
    Spr* l = lista_llenar();
    uint16_t u = L.ultimo, n = L.llena ? SPR_MAX : (uint16_t)(u + 1);
    uint16_t abajo = L.llena && u != SPR_MAX - 1 ? (uint16_t)(u + 1) : 2;
    int s0 = estrellas_primera(n);
    uint8_t fin = estrellas_hay && s0 < SPR_MAX ? (uint8_t)s0 : 0;
    if (u == 1) l[1].tam = (uint16_t)(3 << 8 | fin);
    else {
        l[1].tam = (uint16_t)(3 << 8 | u);
        l[abajo].tam = (uint16_t)((l[abajo].tam & 0xFF00) | fin);
    }
    return (uint8_t)n;
}

// ---- preparar una escena (hilo del juego, en el cambio de pantalla) -------------------------------------------

static int16_t prep_lej = -1, prep_map = -1;    // scroll de la escena preparada antes (-1 = no había)

static void preparar(Escena* e) {
    const Nivel* antes = nivel;
    if (e->lejana_img) nivel_elegir(e->lejana_img);
    if (!nivel) { L.activa = 0; e->libre = e->bobs; e->nbobs = 0; return; }     // (la siguiente no se empareja con esta)
    if (!L.activa || nivel != antes) lista_iniciar(e);
    L.activa = 0;
    if (zona) zona->til_cola = TIL_COLA;
    uint16_t sr = vdp_tomar();
    mapa_presentar(e);
    vdp_soltar(sr);
    uint8_t nspr = lista_acabar(e);
    Vista v;
    v.estrellas = estrellas_hay && nspr;
    if (v.estrellas) estrellas_velocidad((int16_t)VAR16(0xCD8));
    estrellas_hay = 0;
    v.spr = zona ? lista_llenar() : 0;
    v.n = nspr;
    v.sello = 0;                                // (se pone en el cambio de pantalla: escena_cambio)
    v.ncola = ncola;
    v.hay_lej = e->lejana_img != 0;
    v.lej_v = (int16_t)e->lejana_fila;
    v.lej_d = 0;
    if (v.hay_lej && prep_lej >= 0) {
        int d = prep_lej - v.lej_v;
        if (d > 96) d -= 192;
        else if (d < -96) d += 192;
        v.lej_d = delta(d, 0);
    }
    prep_lej = v.hay_lej ? v.lej_v : -1;
    v.hay_map = e->mapa != 0;
    v.map_s = (int16_t)((e->mapa_desp / 40) * 16 + e->mapa_fino);
    v.map_d = 0;
    if (v.hay_map && prep_map >= 0) v.map_d = delta(prep_map, v.map_s);
    prep_map = v.hay_map ? v.map_s : -1;
    pub = v;
    estado_spr = 3;
}

#ifdef CONTADOR
// ---- --contador: imágenes perdidas, bajo el marcador -----------------------------------------------------------
// Cada VBL del juego de más en un paso de partida es una imagen perdida (md/PLAN-FLUIDEZ.md). Se enseñan el total (4
// cifras) y el peor paso (1) en la fila 26 de la ventana, con 3 celdas libres entre el borde y la ventana. Cifras de
// 3x5 en 4x8, dos por celda. No cuentan los intervalos de más de 30 VBL (cargas y pausas).
#define CONTADOR_CELDA (BORDE_CELDA + 1)
#define CONTADOR_FILA 26
_Static_assert((CONTADOR_CELDA + 3) * 32 <= VRAM_WINDOW + 24 * 128, "las celdas del contador pisan la ventana");

static const uint8_t cont_fuente[10][5] = {{7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7}, {5,5,7,1,1},
                                           {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,1,1}, {7,5,7,5,7}, {7,5,7,1,7}};
static uint16_t cont_hora, cont_peor;
static uint8_t cont_total[4];                 // total en cifras (la de la izquierda primero): sin dividir

// Una celda con las cifras a y b (0-9, o 10 = en blanco): cada fila sale de las máscaras de 4 píxeles de sus dos
// cifras (sin desplazamientos variables, que en el 68000 son caros).
static const uint16_t cont_mascara[8] = {0x0000, 0x00F0, 0x0F00, 0x0FF0, 0xF000, 0xF0F0, 0xFF00, 0xFFF0};
static void cont_celda(uint16_t celda, int a, int b, uint32_t fondo, uint32_t tinta) {
    VDP_CTRL32 = CMD_VRAM_W(celda * 32);
    for (int f = 0; f < 8; ++f) {
        uint32_t m = 0;
        if (f >= 1 && f <= 5)
            m = (uint32_t)(a < 10 ? cont_mascara[cont_fuente[a][f - 1]] : 0) << 16 |
                (b < 10 ? cont_mascara[cont_fuente[b][f - 1]] : 0);
        VDP_DATA32 = (fondo & ~m) | (tinta & m);
    }
}

static void cont_pintar(void) {
    uint32_t v = (uint32_t)cont_total[0] << 24 | (uint32_t)cont_total[1] << 16 | cont_total[2] << 12 |
                 cont_total[3] << 8 | cont_peor;
    if (v == cont_visto || !nivel) return;
    cont_visto = v;
    // fondo: el índice que la línea de paleta 1 tiene en negro; tinta: el color más claro de la paleta del juego
    uint32_t fondo = nivel->trio[0], tinta = fondo;
    int mejor = -1;
    for (int i = 0; i < 16; ++i) {
        uint16_t c = ((volatile uint16_t*)(HW_BASE + 0x180))[i];
        int brillo = ((c >> 8) & 15) + ((c >> 4) & 15) + (c & 15);
        if (i != (int)fondo && brillo > mejor) { mejor = brillo; tinta = (uint32_t)i; }
    }
    uint16_t sr = vdp_tomar();
    uint32_t cf = nibble_x8[fondo], ct = nibble_x8[tinta];
    cont_celda(CONTADOR_CELDA, cont_total[0], cont_total[1], cf, ct);
    cont_celda(CONTADOR_CELDA + 1, cont_total[2], cont_total[3], cf, ct);
    cont_celda(CONTADOR_CELDA + 2, 10, cont_peor, cf, ct);
    VDP_CTRL32 = CMD_VRAM_W(VRAM_WINDOW + CONTADOR_FILA * 128 + 1 * 2);
    for (int k = 0; k < 3; ++k) VDP_DATA = (uint16_t)(0x8000 | 1 << 13 | (CONTADOR_CELDA + k));
    vdp_soltar(sr);
}

// En cada cambio de pantalla de una partida (sin meterla dentro de escena_cambio, para poder medirla: medir.py).
static __attribute__((noinline)) void cont_paso(void) {
    uint16_t ahora = *(volatile uint16_t*)(SOMBRA + 0x41C);
    uint16_t vbl = (uint16_t)(ahora - cont_hora) >> 1;
    uint16_t pide = (uint16_t)(*(volatile uint16_t*)(SOMBRA + 0x410) + 1) >> 1;
    cont_hora = ahora;
    if (vbl > pide && vbl <= 30) {
        uint16_t d = (uint16_t)(vbl - pide);
        for (uint16_t i = 0; i < d; ++i)
            for (int k = 3; k >= 0 && ++cont_total[k] > 9; --k) cont_total[k] = 0;
        if (d > cont_peor) cont_peor = d > 9 ? 9 : d;
    }
    cont_pintar();
}
#endif

// Cambio de pantalla del juego ($205E): la escena preparada se ve desde el vblank siguiente, como en el Amiga. Las
// esperas que no entran por $202E (las de $2026: menús, pantallas enteras) preparan aquí.
// Los pasos que no dibujan el juego ni objetos (menús, mensajes) son de menu.c: no se prepara la escena del juego (lo
// apuntado en ella sería de un paso antiguo).
void escena_cambio(void) {
    if (tienda_activa) {
        if (!menu_activo && !menu_hay()) {
            lista_hecha = 0;
            tienda_cambio();
            return;
        }
        tienda_salir();                         // un menú toma la pantalla
    }
    int objetos = bob_fin && bob_libre != construyendo->bobs;
    if (!juego_dibujado && !objetos && (menu_activo || menu_hay())) {
        lista_hecha = 0;
        menu_cambio();
        return;
    }
    juego_dibujado = 0;
#ifdef CONTADOR
    cont_paso();
#endif
    if (!lista_hecha) escena_lista();
    lista_hecha = 0;
    if (estado_spr == 3) {
        pub.sello = (uint16_t)(3 * *(volatile uint16_t*)(SOMBRA + 0x41C));
        estado_spr = 2;
    }
}

// La tienda (tienda.c) usa la RAM de la zona de las escenas y el VDP: sin escenas hasta que se cargue un nivel.
void escena_tienda(void) {
    uint16_t sr = vdp_tomar();
    zona = 0;
    pila_escena_fin = 0;
    bobs_cap = 0;
    spr_buf = 0;
    bob_libre = bob_fin = 0;                    // los bobs van a bob_registrar y de ahí a tienda_bob (enganches.s)
    escena_soltar();
    vdp_soltar(sr);
}

// Las pantallas fuera del juego (menu.c) toman el VDP: el nivel se vuelve a cargar al volver al juego.
void escena_soltar(void) {
    nivel = 0;
    vis_on = 0;
    estado_spr = 0;
    prep_lej = prep_map = -1;
}

// ---- paleta ---------------------------------------------------------------------------------------------------
// Línea 0 = la del Amiga; líneas 1-3 = igual con el índice trio[k-1] cambiado por COLOR00 (negro opaco).
extern const uint8_t menu_paletas[48];
static uint16_t paleta_antes[16];
static const uint8_t* paleta_trio = (const uint8_t*)1;
void escena_paleta(const volatile uint16_t* color) {
    const uint8_t* trio = menu_activo ? menu_paletas : nivel ? nivel->trio : tienda_activa ? tienda_trio : 0;
    int cambio = paleta_trio != trio;
    for (int i = 0; i < 16; ++i) {
        uint16_t a = color[i];
        if (a != paleta_antes[i]) { paleta_antes[i] = a; cambio = 1; }
    }
    if (!cambio) return;
    paleta_trio = trio;
#ifdef CONTADOR
    cont_visto = 0xFFFFFFFF;                    // el color de las cifras se elige otra vez (fundidos)
#endif
    uint16_t c0 = 0;
    VDP_CTRL32 = CMD_CRAM_W(0);
    if (trio == menu_paletas) {                 // menús: líneas 1-3 con los colores a medias del degradado (gen/menus.py)
        for (int16_t i = -16; i < 48; ++i) {
            uint8_t v = i < 0 ? (uint8_t)((i + 16) * 0x11) : menu_paletas[i];
            uint16_t p = paleta_antes[v >> 4], q = paleta_antes[v & 15];   // rojo y azul de p, verde de q
            VDP_DATA = (uint16_t)(((p & 0xE) << 8) | (q & 0xE0) | ((p >> 8) & 0xE));
        }
        return;
    }
    for (int16_t k = 0; k < 4; ++k) {
        int16_t z = k && trio ? trio[k - 1] : -1;
        for (int16_t i = 0; i < 16; ++i) {
            uint16_t a = paleta_antes[i];
            uint16_t r = (a >> 9) & 7, g = (a >> 5) & 7, b = (a >> 1) & 7;
            uint16_t c = (uint16_t)((b << 9) | (g << 5) | (r << 1));
            if (!i) c0 = c;
            VDP_DATA = i == z ? c0 : c;
        }
    }
}

// ---- en cada imagen (interrupción de imagen, al principio del vblank) -----------------------------------------

void sat_interpolar(const Spr* s, int n, const int16_t* t);   // objetos.s
void sat_copiar(const Spr* s, int n);
static uint8_t sat_quieta;                      // la tabla ya tiene la escena que se ve, sin interpolar

static void sat_escribir(const int16_t* t) {
    if (!t && sat_quieta) return;
    sat_quieta = !t;
    VDP_CTRL32 = CMD_VRAM_W(VRAM_SPRITES);
    const Spr* s = vis.spr;
    uint8_t n = vis.n;
    if (!n) { VDP_DATA32 = 0; VDP_DATA32 = 0; return; }
    if (t) sat_interpolar(s, n, t);
    else sat_copiar(s, n);
}

void escena_imagen(void) {
    if (menu_activo) { menu_imagen(); return; }
    if (tienda_activa) { tienda_imagen(); return; }
    if (estado_spr == 2) {
        const Copia* q = zona ? zona->cola : 0;
        for (uint8_t i = 0; i < pub.ncola; ++i, ++q) dma_vram(q->vram, q->src, q->palabras);
#ifdef DEPURAR
        if (vis_on) *(volatile uint8_t*)0xA1FF0A = fase;   // puerto del banco: imágenes que se ha visto la anterior
#endif
        vis = pub;
        fase = 0;
        vis_on = 1;
        sat_quieta = 0;
        estado_spr = 0;
        if (!zona) vis.estrellas = 0;
        else if (vis.estrellas) estrellas_reponer(vis.n);
        else if (estrellas_desde < vis.n) estrellas_desde = vis.n;
        menu_encender();
    }
    MUSICA_SOLTAR();                            // los DMA de este vblank están hechos
    if (!vis_on || !nivel) return;
    if (fase < 250) ++fase;
    // Interpolación por la hora: la escena nueva se alcanza 18/300 s (un paso de 3 VBL) después de su cambio de
    // pantalla; hasta entonces se ve la parte r/18 que falta de lo que se ha movido desde la anterior. Así cada imagen
    // avanza lo mismo (5/18 de paso en NTSC, 6/18 en PAL) aunque en NTSC los pasos duren 3 o 4 imágenes; repartir
    // cada paso entre sus imágenes hacía que lo rápido fuera a 1/3 de paso por imagen en unos y a 1/4 en otros.
    // En NTSC la primera imagen de la escena llega 0-4/300 s después de su hora; en PAL, 6. Si el juego va tarde, se
    // queda en la escena nueva.
    const int16_t* t = 0;
    int16_t q = (int16_t)(reloj_imagen() - vis.sello);
    if (q < 18) t = interp_tablas[q < 0 ? 18 : 18 - q] + MAXD;
    if (estado_spr == 0 || (spr_buf & 0x80)) sat_escribir(t);   // (con una lista, no mientras se llena)
    else ++dbg_spr_ocupada;
    if (vis.estrellas && t) estrellas_imagen(vis.n);
    if (vis.hay_lej) {
        int v = vis.lej_v + (t ? t[vis.lej_d] : 0);
        if (v < 0) v += 192;
        else if (v >= 192) v -= 192;
        if (v != (lejana_vs & 0xFF)) lejana_presentar(v);  // (nivel_cargar pone lejana_vs = $FFFF)
    }
    if (vis.hay_map) {
        VDP_CTRL32 = CMD_VSRAM_W(0);
        VDP_DATA = (uint16_t)((vis.map_s + (t ? t[vis.map_d] : 0)) & 255);
    }
}

// El marcador: los grupos que ha tocado alguna de sus rutinas (se vuelven a mirar en la imagen siguiente por si la
// rutina seguía escribiendo cuando llegó el vblank), las celdas que ha apuntado cada rutina y, por si acaso, un grupo cada
// 5 imágenes. Nadie más escribe en el búfer (reubicar.py, HUD_RANGES). La suma de un grupo con celdas puestas de una en
// una se vuelve a tomar en su repaso, sin convertirlo otra vez.
void escena_cada_imagen(void) {
    static uint8_t cuenta, grupo;
    if (!nivel) return;
    ++cuenta;
    uint32_t c = marcador_listas;
    uint8_t cb = marcador_listas_b;
    if (c | cb) {
        marcador_listas = marcador_listas_b = 0;
        for (int16_t k = 0; c; ++k, c >>= 1)
            if (c & 1) {
                if ((k >= 3 && k <= 8) || k >= 30) marcador_cifra(k);
                else marcador_celda(k);
                marcador_vieja |= (uint16_t)(1u << (k >> 2));
            }
        for (int16_t k = 32; cb; ++k, cb >>= 1)
            if (cb & 1) {
                marcador_cifra(k);
                marcador_vieja |= 1u << 8;
            }
    } else if (cuenta >= 5 && !marcador_sucio && !marcador_celdas && !marcador_celdas_b) {
        cuenta = 0;
        if (++grupo >= 10) grupo = 0;
        marcador_presentar((uint16_t)(1u << grupo));
        return;
    }
    if (!marcador_sucio) return;
    marcador_vieja = 0;
    --marcador_sucio;
    uint16_t g = marcador_grupos;
    if (!marcador_sucio) marcador_grupos = 0;
    marcador_presentar(g);
}
