// SPDX-License-Identifier: GPL-3.0-or-later
// Escena: lo que el juego dibuja en cada paso de lógica, recogido por los enganches de sus rutinas de dibujo
// (enganches.s), y su presentación con el hardware del VDP en el vblank que sigue al cambio de pantalla del juego.
//
// En el Amiga cada paso redibuja la pantalla oculta entera (capa lejana, tiles del mapa, objetos) y la cambia por la
// visible en $202E. Aquí cada paso llena una "escena" (escena_empezar en $17D6 ... escena_lista en el cambio) y la
// interrupción de imagen la lleva al VDP: la capa lejana es el plano B (con su scroll vertical), los tiles el plano A
// y los objetos sprites.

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
    uint16_t til_n;
    const uint16_t* til_directa;   // 16384: número de tile del mapa -> orden + 1 (máscara: 8192 + (tid & $1FFF))
    const uint16_t* til_lista;     // 4 entradas por tile (celda desde 1, volteos, línea de paleta)
    uint8_t trio[4];               // índice que cada línea de paleta 1-3 cambia por COLOR00 (negro opaco)
    const uint32_t* cat_claves;    // catálogo de patrones de los objetos (catalogo.py): claves ordenadas
    const uint32_t* cat_datos;     // dirección de sus patrones | línea de paleta << 24
    uint16_t cat_n;
} Nivel;
extern const Nivel niveles[];

// Objeto dibujado en el paso: gráfico | tipo << 24 y esquina de arriba a la izquierda. Tipo: bits 0-1 modo (0 normal,
// 1 destello, 2 detrás); bit 2 bloque de tiles (gráfico = sus números de tile; filas - 1 en los bits 3-7 del tipo y
// columnas - 1 en los 4 bits bajos de x, que va en la rejilla de 16).
typedef struct {
    uint32_t gfx;
    int16_t x, y;
} Bob;

// Zona libre: lo que queda de la zona de islas de los módulos detrás de las de los niveles 1-5 (construir.py). Solo
// vale con un nivel cargado (la tienda la ocupa entera): cada carga cambia de generación y lo apuntado con otra
// generación no se usa.
//  - foto del mapa: el juego cambia el mapa de trabajo (tiles animados) después de dibujarlo en $17D6 y antes de que
//    la interrupción presente el paso; para no ir un paso por delante, en $17D6 se copian las 13 filas visibles;
//  - objetos de cada escena.
#define FOTO_FILAS 13
#define BOBS_MAX 112
typedef struct {
    uint16_t foto[2][FOTO_FILAS * 20];
    Bob bobs[2][BOBS_MAX];
} ZonaLibre;
#define ZL ((ZonaLibre*)ZONA_LIBRE)
_Static_assert(sizeof(ZonaLibre) <= ZONA_LIBRE_FIN - ZONA_LIBRE, "la zona libre no da para tanto");

typedef struct {
    uint16_t gen;              // generación de la zona libre de sus objetos y su foto
    uint8_t nbobs;             // objetos guardados (los últimos BOBS_MAX: si no caben, se pierden los de debajo)
    uint8_t cabeza;            // hueco del siguiente (la lista es circular)
    uint8_t foto;              // 1 = foto del mapa tomada
    uint32_t lejana_img;       // 0 = sin capa lejana en este paso
    uint16_t lejana_fila;      // [$436]: fila de la imagen que va arriba de la pantalla (0-191)
    uint32_t mapa;             // dirección del mapa de trabajo (cabecera +4); 0 = este paso no dibuja el mapa
    uint16_t mapa_desp;        // [$CCE]: bytes desde el principio del mapa hasta la fila de arriba (40 por fila)
    uint16_t mapa_fino;        // [$CD6]: píxeles que la fila de arriba sube por encima de la pantalla (0-15)
} Escena;

static Escena escenas[2];
static Escena* construyendo = &escenas[0];
static Escena* volatile lista = 0;       // última escena terminada (la toma la interrupción de imagen)
static uint16_t gen = 1;
static uint8_t zona_libre_ok;

uint16_t dbg_escenas, dbg_presentadas, dbg_tiles_desconocidos, dbg_bobs_perdidos, dbg_sprites_perdidos,
    dbg_conversiones, dbg_negro_fallido, dbg_bloques_raros, dbg_bobs_max, dbg_bobs_repetidos, dbg_sat_llena,
    dbg_sin_hueco, dbg_sin_vram, dbg_copias;

void escena_carga(uint32_t sector) {
    if (!++gen) gen = 1;
    zona_libre_ok = (sector == 11 || sector == 250 || sector == 514 || sector == 799 || sector == 1154);
}

// Escena que se está llenando, lista para apuntar en la zona libre (0 si no vale).
static Escena* apuntando(void) {
    Escena* e = construyendo;
    if (!zona_libre_ok) return 0;
    if (e->gen != gen) { e->gen = gen; e->nbobs = e->cabeza = 0; e->foto = 0; }
    return e;
}

void escena_empezar(void) {
    Escena* e = construyendo;
    e->lejana_img = CAB32(0) & 0xFFFFFF;
    e->lejana_fila = VAR16(0x436);
    e->mapa = (*(volatile uint8_t*)(SOMBRA + 0xD85)) ? 0 : (CAB32(4) & 0xFFFFFF);
    e->mapa_desp = VAR16(0xCCE);
    e->mapa_fino = VAR16(0xCD6);
    e->foto = 0;
    if (e->mapa && apuntando()) {
        uint16_t m0 = (uint16_t)(e->mapa_desp / 40);
        int filas = m0 >= 300 ? 0 : (300 - m0 < FOTO_FILAS ? 300 - m0 : FOTO_FILAS);
        const volatile uint32_t* src = (const volatile uint32_t*)(e->mapa + m0 * 40);
        uint32_t* dst = (uint32_t*)ZL->foto[e - escenas];
        for (int i = 0; i < filas * 10; ++i) dst[i] = src[i];
        e->foto = 1;
    }
}

static inline int vale(const Escena* e) { return zona_libre_ok && e->gen == gen; }

// Las 20 palabras de la fila m del mapa tal como estaban al dibujar el paso (0 = fuera de la foto).
static const volatile uint16_t* mapa_fila(const Escena* e, uint16_t m) {
    if (!e->foto || !vale(e))
        return (const volatile uint16_t*)e->mapa + m * 20;
    uint16_t r = (uint16_t)(m - e->mapa_desp / 40);
    return r < FOTO_FILAS ? ZL->foto[e - escenas] + r * 20 : 0;
}

void escena_lista(void) {
    Escena* e = construyendo;
    if (e->nbobs > dbg_bobs_max) dbg_bobs_max = e->nbobs;
    construyendo = (e == &escenas[0]) ? &escenas[1] : &escenas[0];
    construyendo->nbobs = construyendo->cabeza = 0;
    construyendo->foto = 0;
    construyendo->gen = gen;
    lista = e;
    ++dbg_escenas;
}

// Apunta un objeto; el mismo gráfico en el mismo sitio dos veces seguidas se dibuja una (el jefe del nivel 3 repite
// piezas, y en la consola cada copia gasta sprites de la línea).
static void bob_apuntar(uint32_t gfx, int16_t x, int16_t y) {
    Escena* e = apuntando();
    if (!e) return;
    Bob* bs = ZL->bobs[e - escenas];
    if (e->nbobs) {
        const Bob* u = &bs[(e->cabeza ? e->cabeza : BOBS_MAX) - 1];
        if (u->gfx == gfx && u->x == x && u->y == y) { ++dbg_bobs_repetidos; return; }
    }
    if (e->nbobs >= BOBS_MAX) ++dbg_bobs_perdidos;
    else ++e->nbobs;
    Bob* b = &bs[e->cabeza];
    if (++e->cabeza >= BOBS_MAX) e->cabeza = 0;
    b->gfx = gfx;
    b->x = x;
    b->y = y;
}

// Gancho de los bloques de tiles de los objetos ($E8A/$E96): a1 tiles, d0 + 1 columnas, d1 + 1 filas, d2 y, d3 x / 2.
void escena_tiles(uint32_t tiles, int32_t d0, int32_t d1, int32_t d2, int32_t d3, uint32_t modo) {
    int cols = (int16_t)d0 + 1, filas = (int16_t)d1 + 1, x = 2 * (uint16_t)d3;
    if (cols < 1 || filas < 1) return;
    if (cols > 16 || filas > 32 || (x & 15)) { ++dbg_bloques_raros; return; }
    bob_apuntar((tiles & 0xFFFFFF) | (uint32_t)(modo | 4 | (filas - 1) << 3) << 24, (int16_t)(x | (cols - 1)),
                (int16_t)d2);
}

// Gancho de $129A/$137C (el bsr $107E de las rutinas de bobs): gráfico en a0, punto de anclaje en (d0, d1).
// Gráfico: +0 punto de anclaje x, +2 y, +4 ancho visible (1-32), +6 alto - 1, +8 filas de 4 planos y la máscara.
void escena_grafico(uint32_t grafico, int32_t x, int32_t y, uint32_t modo) {
    uint32_t g = grafico & 0xFFFFFF;
    if (g & 1) return;
    const volatile int16_t* h = (const volatile int16_t*)g;
    bob_apuntar(g | modo << 24, (int16_t)((int16_t)x - h[0]), (int16_t)((int16_t)y - h[1]));
}

// Gancho de $1438 (objeto detrás del decorado; a0 = registro del objeto: +$16 gráfico, +$20 x, +$24 y).
void escena_bob(uint32_t objeto, uint32_t modo) {
    const volatile uint8_t* o = (const volatile uint8_t*)(objeto & 0xFFFFFF);
    escena_grafico(*(const volatile uint32_t*)(o + 0x16), *(const volatile int16_t*)(o + 0x20),
                   *(const volatile int16_t*)(o + 0x24), modo);
}

// ---- nivel: patrones en la VRAM --------------------------------------------------------------------------------

#define LEJANA_CELDA 1                          // primera celda de la VRAM de la capa lejana
static const Nivel* nivel;
static uint16_t tiles_celda;                    // primera celda de los tiles del mapa
static uint8_t lejana_fila_en[32];              // fila de celdas de la imagen que tiene cada fila del plano B
static uint16_t mapa_fila_en[16];               // fila del mapa que tiene cada par de filas del plano A (+1; 0 = nada)
static uint16_t mapa_suma_en[16];               // suma de sus 20 palabras (el juego cambia el mapa de trabajo)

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
static void objetos_nivel(uint16_t libre);
static int tile_hueco(int16_t tid, uint16_t* e);
static uint16_t mapa_dinamicas;                 // filas del plano A (por su hueco 0-15) con tiles de la caché
static uint8_t plano_a_vacio;

static void nivel_cargar(const Nivel* n) {
    nivel = n;
    for (int i = 0; i < 32; ++i) lejana_fila_en[i] = 0xFF;
    for (int i = 0; i < 16; ++i) mapa_fila_en[i] = 0;
    mapa_dinamicas = 0;
    marcador_nivel();
    if (!n) return;
    dma_vram(LEJANA_CELDA * 32, n->lej_celdas, (uint32_t)n->lej_n * 16);
    tiles_celda = (uint16_t)(LEJANA_CELDA + n->lej_n);
    if ((uint32_t)(tiles_celda + n->til_n) * 32 <= VRAM_PATRONES_FIN)
        dma_vram((uint16_t)(tiles_celda * 32), n->til_celdas, (uint32_t)n->til_n * 16);
    else
        tiles_celda = 0;                        // no caben (nivel 4): pendiente de la caché de tiles
    VDP_CTRL32 = CMD_VRAM_W(VRAM_PLANE_A);      // plano A vacío
    for (int i = 0; i < 64 * 32; ++i) VDP_DATA = 0;
    plano_a_vacio = 1;
    objetos_nivel(tiles_celda ? (uint16_t)(tiles_celda + n->til_n) : (uint16_t)(LEJANA_CELDA + n->lej_n));
}

static void nivel_elegir(uint32_t lejana) {
    if (nivel && nivel->lejana == lejana) return;
    const Nivel* n = niveles;
    while (n->lejana && n->lejana != lejana) ++n;
    nivel_cargar(n->lejana ? n : 0);
}

// ---- capa lejana: plano B -------------------------------------------------------------------------------------

static void lejana_escribir_fila(int q, int c) {
    const uint16_t* t = nivel->lej_tabla + c * 40;
    VDP_CTRL32 = CMD_VRAM_W(VRAM_PLANE_B + q * 128);
    for (int x = 0; x < 40; ++x) {
        uint16_t e = t[x];
        VDP_DATA = e ? (uint16_t)(e + (LEJANA_CELDA - 1)) : 0;
    }
    lejana_fila_en[q] = (uint8_t)c;
}

// La pantalla (192 líneas de juego) muestra las filas de la imagen fila..fila+191 (con vuelta en 192). El plano B
// tiene 256 líneas y scroll vertical = fila: la línea y de la pantalla es la fila (fila + y) mod 256 del plano. Cada
// fila de celdas del plano lleva la fila de la imagen que le toca en la parte que se ve; como solo se ven 192 de las
// 256 líneas, la que cambia se reescribe mientras está oculta.
static void lejana_presentar(const Escena* e) {
    int v = e->lejana_fila;
    for (int q = 0; q < 32; ++q) {
        int u = q * 8;                          // la fila q del plano como línea sin vuelta (o + 256)
        if (u + 7 < v) u += 256;
        if (u > v + 191) continue;              // no se ve: se queda como esté
        int c = (u >> 3) % 24;
        if (lejana_fila_en[q] != c) lejana_escribir_fila(q, c);
    }
    VDP_CTRL32 = CMD_VSRAM_W(2);
    VDP_DATA = (uint16_t)v;
}

// ---- mapa: plano A --------------------------------------------------------------------------------------------
// La fila m del mapa (16 píxeles) va siempre a las filas de celdas 2m y 2m+1 (mod 32) del plano A, y el scroll
// vertical del plano es 16 * (fila de arriba) + [$CD6]: al avanzar solo se escribe la fila que entra.

static void mapa_escribir_fila(int slot, const volatile uint16_t* w, uint16_t m, uint16_t suma) {
    int dinamica = 0;
    for (int mitad = 0; mitad < 2; ++mitad) {
        VDP_CTRL32 = CMD_VRAM_W(VRAM_PLANE_A + (slot * 2 + mitad) * 128);
        for (int x = 0; x < 20; ++x) {
            int16_t tid = (int16_t)w[x];
            uint16_t e0 = 0, e1 = 0;
            if (tid) {
                uint16_t k = (uint16_t)((tid & 0x1FFF) + (tid < 0 ? 8192 : 0));
                uint16_t i = nivel->til_directa[k];
                if (i && tiles_celda) {
                    const uint16_t* l = nivel->til_lista + (i - 1) * 4 + mitad * 2;
                    e0 = l[0] ? (uint16_t)(l[0] + tiles_celda - 1) : 0;
                    e1 = l[1] ? (uint16_t)(l[1] + tiles_celda - 1) : 0;
                } else {
                    // tile que no está en el mapa inicial (el juego lo escribe al animar): de la caché de patrones
                    uint16_t e[4];
                    int ok = tile_hueco(tid, e);
                    // (si lo ha subido, el VDP apunta a sus patrones: vuelve a este sitio del plano A)
                    VDP_CTRL32 = CMD_VRAM_W(VRAM_PLANE_A + (slot * 2 + mitad) * 128 + x * 4);
                    if (ok) {
                        e0 = e[mitad];
                        e1 = e[2 + mitad];
                        dinamica = 1;
                    } else if (!mitad) {
                        ++dbg_tiles_desconocidos;
                    }
                }
            }
            VDP_DATA = e0;
            VDP_DATA = e1;
        }
    }
    mapa_fila_en[slot] = (uint16_t)(m + 1);
    mapa_suma_en[slot] = suma;
    if (dinamica) mapa_dinamicas |= (uint16_t)(1u << slot);
    else mapa_dinamicas &= (uint16_t)~(1u << slot);
}

// Los tiles de la caché que están en el plano A se marcan en cada presentación (así su hueco no se reutiliza); si
// alguno ya no estaba (el índice lo perdió y se ha vuelto a subir en otro hueco), su fila se reescribe.
static void mapa_marcar_dinamicas(const Escena* e) {
    for (int slot = 0; slot < 16; ++slot) {
        if (!(mapa_dinamicas & (1u << slot)) || !mapa_fila_en[slot]) continue;
        const volatile int16_t* w = (const volatile int16_t*)mapa_fila(e, (uint16_t)(mapa_fila_en[slot] - 1));
        if (!w) { mapa_fila_en[slot] = 0; continue; }     // fila que ya no se ve: se reescribirá si vuelve
        for (int x = 0; x < 20; ++x) {
            int16_t tid = w[x];
            if (!tid || nivel->til_directa[(tid & 0x1FFF) + (tid < 0 ? 8192 : 0)]) continue;
            uint16_t ent[4];
            uint16_t antes = dbg_conversiones;
            tile_hueco(tid, ent);
            if (dbg_conversiones != antes) { mapa_fila_en[slot] = 0; break; }
        }
    }
}

static void mapa_presentar(const Escena* e) {
    if (!e->mapa) {                             // sin mapa en este paso ([$D85], jefes): el plano A, vacío
        if (!plano_a_vacio) {
            VDP_CTRL32 = CMD_VRAM_W(VRAM_PLANE_A);
            for (int i = 0; i < 64 * 32 / 2; ++i) VDP_DATA32 = 0;
            for (int i = 0; i < 16; ++i) mapa_fila_en[i] = 0;
            mapa_dinamicas = 0;
            plano_a_vacio = 1;
        }
        return;
    }
    plano_a_vacio = 0;
    mapa_marcar_dinamicas(e);
    uint16_t m0 = (uint16_t)(e->mapa_desp / 40);
    for (int r = 0; r < FOTO_FILAS; ++r) {
        uint16_t m = (uint16_t)(m0 + r);
        if (m >= 300) break;
        const volatile uint16_t* w = mapa_fila(e, m);
        uint16_t suma = 0;
        for (int x = 0; x < 20; ++x) suma = (uint16_t)((suma << 1 | suma >> 15) + w[x]);
        int slot = m & 15;
        if (mapa_fila_en[slot] != m + 1 || mapa_suma_en[slot] != suma) mapa_escribir_fila(slot, w, m, suma);
    }
    VDP_CTRL32 = CMD_VSRAM_W(0);
    VDP_DATA = (uint16_t)((m0 * 16 + e->mapa_fino) & 255);
}

// ---- marcador: plano window -----------------------------------------------------------------------------------
// La reubicación lleva las líneas 192-199 de las dos pantallas del Amiga a un búfer de la RAM (MARCADOR_RAM: 8 líneas
// de 4 planos de 40 bytes). Se convierte a 40 celdas del VDP en la fila 24 de la ventana (prioridad alta), solo los
// grupos de 4 celdas cuya suma ha cambiado. El color 0 del marcador es opaco: cada celda usa la línea de paleta 1-3
// cuyo índice cambiado por COLOR00 no aparece en ella. Filas 25-29 (borde de abajo): una celda opaca de COLOR00.

#define MARCADOR_CELDA 1460                     // 40 celdas + 1 de borde, debajo de VRAM_PATRONES_FIN
#define BORDE_CELDA (MARCADOR_CELDA + 40)
#define FILA_MARCADOR 24

// Byte de un plano del Amiga (bit 7 = píxel de la izquierda) -> bit 0 de cada nibble de una fila de celda del VDP.
#define PN(b, i) ((uint32_t)(((b) >> (i)) & 1) << ((i) * 4))
#define PT(b) (PN(b, 0) | PN(b, 1) | PN(b, 2) | PN(b, 3) | PN(b, 4) | PN(b, 5) | PN(b, 6) | PN(b, 7))
#define PT4(b) PT(b), PT(b + 1), PT(b + 2), PT(b + 3)
#define PT16(b) PT4(b), PT4(b + 4), PT4(b + 8), PT4(b + 12)
#define PT64(b) PT16(b), PT16(b + 16), PT16(b + 32), PT16(b + 48)
static const uint32_t plano_a_nibbles[256] = {PT64(0), PT64(64), PT64(128), PT64(192)};

static uint32_t marcador_suma[10];
static uint8_t marcador_valido;
volatile uint8_t marcador_sucio;                // lo ponen los enganches de las rutinas del marcador
static uint16_t marcador_fila[40];

// Nibbles que valen t (0-15): bit 0 de cada uno puesto.
static inline uint32_t nibbles_iguales(uint32_t fila, uint32_t t) {
    uint32_t x = fila ^ (t * 0x11111111u);
    return ~(x | x >> 1 | x >> 2 | x >> 3) & 0x11111111u;
}

static void marcador_celda(int c) {
    const volatile uint8_t* m = (const volatile uint8_t*)MARCADOR_RAM + c;
    uint32_t f[8];
    for (int l = 0; l < 8; ++l, m += 160)
        f[l] = plano_a_nibbles[m[0]] | plano_a_nibbles[m[40]] << 1 | plano_a_nibbles[m[80]] << 2 |
               plano_a_nibbles[m[120]] << 3;
    int linea = 0;
    if (nivel)
        for (int k = 1; k < 4 && !linea; ++k) {
            uint32_t t = nivel->trio[k - 1], hay = 0;
            for (int l = 0; l < 8; ++l) hay |= nibbles_iguales(f[l], t);
            if (!hay) {
                linea = k;
                for (int l = 0; l < 8; ++l) f[l] |= nibbles_iguales(f[l], 0) * t;
            }
        }
    VDP_CTRL32 = CMD_VRAM_W((MARCADOR_CELDA + c) * 32);
    for (int l = 0; l < 8; ++l) VDP_DATA32 = f[l];
    marcador_fila[c] = (uint16_t)(0x8000 | linea << 13 | (MARCADOR_CELDA + c));
}

static void marcador_presentar(void) {
    int cambio = 0;
    for (int g = 0; g < 10; ++g) {
        const volatile uint32_t* p = (const volatile uint32_t*)(MARCADOR_RAM + g * 4);
        uint32_t s = 0;
        for (int r = 0; r < 32; ++r, p += 10) s = (s << 1 | s >> 31) ^ *p;
        if (marcador_valido && s == marcador_suma[g]) continue;
        marcador_suma[g] = s;
        cambio = 1;
        for (int c = g * 4; c < g * 4 + 4; ++c) marcador_celda(c);
    }
    marcador_valido = 1;
    if (!cambio) return;
    VDP_CTRL32 = CMD_VRAM_W(VRAM_WINDOW + FILA_MARCADOR * 128);
    for (int c = 0; c < 40; ++c) VDP_DATA = marcador_fila[c];
}

// Al cambiar de nivel (cambia el trío de la paleta): celda de borde y filas 25-29 de la ventana, y el marcador entero.
static void marcador_nivel(void) {
    uint16_t e = 0;
    if (nivel) {
        uint32_t t = nivel->trio[0] * 0x11111111u;
        VDP_CTRL32 = CMD_VRAM_W(BORDE_CELDA * 32);
        for (int l = 0; l < 8; ++l) VDP_DATA32 = t;
        e = 0x8000 | 1 << 13 | BORDE_CELDA;
    }
    for (int q = FILA_MARCADOR + 1; q < 30; ++q) {
        VDP_CTRL32 = CMD_VRAM_W(VRAM_WINDOW + q * 128);
        for (int c = 0; c < 40; ++c) VDP_DATA = e;
    }
    marcador_valido = 0;
}

// ---- objetos: sprites del VDP ---------------------------------------------------------------------------------
// Cada objeto es una o varias bandas de hasta 32 líneas; cada banda, un sprite del VDP (hasta 4x4 celdas) con
// prioridad baja: encima de los dos planos y debajo del marcador. Los bloques de tiles de los objetos dan un sprite de
// 2x2 celdas por tile. Los patrones se convierten la primera vez que hacen falta a una caché en la VRAM libre, que se
// reparte en unidades de 4 celdas: cada sprite toma las unidades seguidas que necesita. Un índice por dispersión da el
// hueco de cada (gráfico, banda, modo). Las unidades usadas en esta presentación o en la anterior no se reutilizan (la
// anterior puede seguir en pantalla mientras se sube la nueva). Modo 1 (destello): la silueta en el color 7 ($1370
// y $1BD0 ponen a 1 los planos 0-2 y a 0 el 3 donde hay máscara; un tile opaco, entero).

#define HUECOS 96
#define UNIDADES_MAX 256
#define LINEA_FIN 192                           // el juego no dibuja de aquí abajo (y el marcador lo taparía)
static uint32_t hueco_clave[HUECOS];
static uint16_t hueco_celda[HUECOS];
static uint8_t hueco_paso[HUECOS];
static uint8_t hueco_linea[HUECOS];
static uint8_t hueco_u0[HUECOS], hueco_nu[HUECOS];   // primera unidad y cuántas
static uint8_t unidad_paso[UNIDADES_MAX];       // última presentación que usó cada unidad
static uint16_t zona_celda[3], zona_u0[4];      // zona z: unidades zona_u0[z]..zona_u0[z+1]-1 desde la celda zona_celda[z]
static uint16_t n_unidades, rover;
static uint8_t turno;
static uint8_t indice[256];                     // dispersión de la clave -> hueco + 1 (dos posiciones: h y h ^ 128)
static uint8_t paso;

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
    zona_u0[3] = n_unidades = u;
    for (int i = 0; i < UNIDADES_MAX; ++i) unidad_paso[i] = (uint8_t)(paso - 100);
    for (int i = 0; i < HUECOS; ++i) { hueco_clave[i] = 0; hueco_paso[i] = (uint8_t)(paso - 100); }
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

static inline void hueco_usar(int j) {
    hueco_paso[j] = paso;
    for (int i = 0; i < hueco_nu[j]; ++i) unidad_paso[hueco_u0[j] + i] = paso;
}

// Dónde están los píxeles: fila y en d + y * fila; plano p en + po + p * ps; máscara en + mo (mo < 0: opaco).
typedef struct {
    const volatile uint8_t* d;
    int16_t fila, po, ps, mo;
} Fuente;

// 8 píxeles (columna de bytes c, fila y): color de 4 bits por píxel con la máscara aplicada, y la máscara (bit 0 de
// cada nibble).
static inline uint32_t fuente_fila(const Fuente* f, int y, int c, uint32_t* mascara) {
    const volatile uint8_t* r = f->d + y * f->fila + c;
    uint32_t m = f->mo < 0 ? 0x11111111u : plano_a_nibbles[r[f->mo]];
    const volatile uint8_t* q = r + f->po;
    *mascara = m;
    return (plano_a_nibbles[q[0]] | plano_a_nibbles[q[f->ps]] << 1 | plano_a_nibbles[q[2 * f->ps]] << 2 |
            plano_a_nibbles[q[3 * f->ps]] << 3) & (m * 15);
}

// Sube los patrones de una banda (columna a columna, como los lee el VDP) y devuelve su línea de paleta.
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
            if (!linea) ++dbg_negro_fallido;
            else t = nivel->trio[linea - 1];
        }
    }
    VDP_CTRL32 = CMD_VRAM_W(celda * 32);
    for (int c = 0; c < ancho_c; ++c)
        for (int r = 0; r < alto_c; ++r)
            for (int i = 0; i < 8; ++i) {
                int y = y0 + r * 8 + i;
                uint32_t v = 0;
                if (y < y1) {
                    uint32_t m;
                    v = fuente_fila(f, y, c, &m);
                    if (modo == 1) v = m * 7;
                    else if (t) v |= (nibbles_iguales(v, 0) & m) * t;
                }
                VDP_DATA32 = v;
            }
    ++dbg_conversiones;
    return linea;
}

// Patrones de la clave en el catálogo del nivel (búsqueda binaria), o 0.
static const uint32_t* catalogo_buscar(uint32_t k) {
    if (!nivel) return 0;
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
    return (uint8_t)((k >> 1) ^ (k >> 8) ^ (k >> 15) ^ (k >> 23));
}

// Hueco con los patrones de la clave (los sube si no están); -1 si no queda sitio.
static int hueco_de(uint32_t k, const Fuente* f, int modo, int y0, int y1, int ancho_c, int alto_c) {
    uint8_t h = clave_dispersion(k);
    for (int w = 0; w < 2; ++w, h ^= 128) {
        int s = indice[h];
        if (s && hueco_clave[s - 1] == k) { hueco_usar(s - 1); return s - 1; }
    }
    int j = hueco_libre();
    if (j < 0) { ++dbg_sin_hueco; return -1; }
    int nu = (ancho_c * alto_c + 3) >> 2;
    int u = unidades_libres(nu);
    if (u < 0) { ++dbg_sin_vram; return -1; }
    for (int i = 0; i < HUECOS; ++i)            // lo que ocupaba esas unidades ya no está
        if (hueco_clave[i] && hueco_u0[i] < u + nu && hueco_u0[i] + hueco_nu[i] > u) hueco_clave[i] = 0;
    int z = 0;
    while (u >= zona_u0[z + 1]) ++z;
    int s = indice[h];                          // h = la primera posición otra vez
    if (s && hueco_clave[s - 1] != 0 && (uint8_t)(paso - hueco_paso[s - 1]) < 2) h ^= 128;
    indice[h] = (uint8_t)(j + 1);
    hueco_clave[j] = k;
    hueco_u0[j] = (uint8_t)u;
    hueco_nu[j] = (uint8_t)nu;
    hueco_celda[j] = (uint16_t)(zona_celda[z] + 4 * (u - zona_u0[z]));
    hueco_usar(j);
    const uint32_t* c = catalogo_buscar(k);
    if (c) {
        dma_vram((uint16_t)(hueco_celda[j] * 32), (const void*)(*c & 0xFFFFFF), (uint32_t)ancho_c * alto_c * 16);
        hueco_linea[j] = (uint8_t)(*c >> 24);
        ++dbg_copias;
        ++dbg_conversiones;             // (mapa_marcar_dinamicas mira si cambia)
        return j;
    }
    hueco_linea[j] = banda_subir(f, modo, y0, y1, ancho_c, alto_c, hueco_celda[j]);
#ifdef DEPURAR
    *(volatile uint32_t*)0xA1FF00 = nivel ? nivel->lejana : 0;   // puerto del banco: patrones convertidos aquí
    *(volatile uint32_t*)0xA1FF04 = k;
#endif
    return j;
}

// Tabla de sprites: la entrada anterior se escribe cuando se sabe su enlace (subir patrones mueve la dirección del
// VDP: se fija antes de cada entrada).
static int sat_n;
static uint16_t sat_y, sat_t, sat_a, sat_x;

static void sat_poner(int sy, int sx, int ancho_c, int alto_c, int j) {
    if (sat_n >= 80) { ++dbg_sat_llena; return; }
    if (sat_n) {
        VDP_CTRL32 = CMD_VRAM_W(VRAM_SPRITES + (sat_n - 1) * 8);
        VDP_DATA = sat_y; VDP_DATA = (uint16_t)(sat_t | sat_n); VDP_DATA = sat_a; VDP_DATA = sat_x;
    }
    sat_y = (uint16_t)(128 + sy);
    sat_t = (uint16_t)(((ancho_c - 1) << 2 | (alto_c - 1)) << 8);
    sat_a = (uint16_t)(hueco_linea[j] << 13 | hueco_celda[j]);
    sat_x = (uint16_t)(128 + sx);
    ++sat_n;
}

static void bob_presentar(const Bob* b) {
    uint32_t g = b->gfx & 0xFFFFFF;
    int modo = (int)(b->gfx >> 24) & 3;
    int ancho = *(const volatile int16_t*)(g + 4), alto = *(const volatile int16_t*)(g + 6) + 1;
    if (ancho <= 0 || ancho > 32 || alto <= 0 || alto > 224) return;
    if (b->x + ancho <= 0 || b->x >= 320) return;
    int ancho_c = (ancho + 7) >> 3, pb = (ancho + 15) / 16 * 2;
    Fuente f = {(const volatile uint8_t*)(g + 8), (int16_t)(5 * pb), 0, (int16_t)pb, (int16_t)(4 * pb)};
    for (int y0 = 0, banda = 0; y0 < alto; y0 += 32, ++banda) {
        int y1 = alto < y0 + 32 ? alto : y0 + 32;
        int sy = b->y + y0;
        if (sy + (y1 - y0) <= 0) continue;
        if (sy >= LINEA_FIN) break;
        int alto_c = (y1 - y0 + 7) >> 3;
        int j = hueco_de(g | (uint32_t)banda << 24 | (uint32_t)modo << 27, &f, modo, y0, y1, ancho_c, alto_c);
        if (j < 0) { ++dbg_sprites_perdidos; continue; }
        sat_poner(sy, b->x, ancho_c, alto_c, j);
    }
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
    int j = hueco_de(ta | 1u << 29 | (tid < 0 ? 1u << 30 : 0), &f, 0, 0, 16, 2, 2);
    if (j < 0) return 0;
    uint16_t a = (uint16_t)(hueco_linea[j] << 13 | hueco_celda[j]);
    e[0] = a; e[1] = (uint16_t)(a + 1); e[2] = (uint16_t)(a + 2); e[3] = (uint16_t)(a + 3);
    return 1;
}

// Bloque de tiles: tiles de 16x16 del banco del nivel (cabecera +8; número > 0 opaco de 128 bytes, < 0 con máscara de
// 160, 0 vacío), filas seguidas de `cols` palabras.
static void bloque_presentar(const Bob* b) {
    uint8_t tipo = (uint8_t)(b->gfx >> 24);
    int modo = tipo & 3, cols = (b->x & 15) + 1, filas = (tipo >> 3) + 1, bx = b->x & ~15;
    const volatile int16_t* w = (const volatile int16_t*)(b->gfx & 0xFFFFFF);
    for (int r = 0; r < filas; ++r, w += cols) {
        int sy = b->y + 16 * r;
        if (sy <= -16) continue;
        if (sy >= LINEA_FIN) break;
        for (int c = 0; c < cols; ++c) {
            int16_t tid = w[c];
            int sx = bx + 16 * c;
            if (!tid || sx >= 320) continue;
            Fuente f;
            uint32_t ta = (uint32_t)tile_fuente(tid, &f);
            int j = hueco_de(ta | (uint32_t)modo << 27 | 1u << 29 | (tid < 0 ? 1u << 30 : 0), &f, modo, 0, 16, 2, 2);
            if (j < 0) { ++dbg_sprites_perdidos; continue; }
            sat_poner(sy, sx, 2, 2, j);
        }
    }
}

static void objetos_presentar(const Escena* e) {
    sat_n = 0;
    sat_y = sat_t = sat_a = sat_x = 0;
    const Bob* bs = ZL->bobs[e - escenas];
    int i = e->cabeza;
    for (int k = vale(e) ? e->nbobs : 0; k > 0; --k) {   // el último que dibuja el juego, encima: primero
        if (--i < 0) i = BOBS_MAX - 1;
        const Bob* b = &bs[i];
        if ((b->gfx >> 24) & 4) bloque_presentar(b);
        else bob_presentar(b);
    }
    // la última acaba la lista (enlace 0); sin ninguna, una fuera de la pantalla
    VDP_CTRL32 = CMD_VRAM_W(VRAM_SPRITES + (sat_n ? sat_n - 1 : 0) * 8);
    VDP_DATA = sat_y; VDP_DATA = sat_t; VDP_DATA = sat_a; VDP_DATA = sat_x;
}

// ---- paleta ---------------------------------------------------------------------------------------------------
// Línea 0 = la del Amiga; líneas 1-3 = igual con el índice trio[k-1] cambiado por COLOR00 (negro opaco).
static uint16_t cram[64];
void escena_paleta(const volatile uint16_t* color) {
    for (int i = 0; i < 16; ++i) {
        uint16_t a = color[i];
        uint16_t r = (a >> 9) & 7, g = (a >> 5) & 7, b = (a >> 1) & 7;
        uint16_t c = (uint16_t)((b << 9) | (g << 5) | (r << 1));
        cram[i] = cram[16 + i] = cram[32 + i] = cram[48 + i] = c;
    }
    if (nivel)
        for (int k = 1; k < 4; ++k) cram[k * 16 + nivel->trio[k - 1]] = cram[0];
    vdp_dma(CMD_CRAM_DMA(0), cram, 64);
}

// En cada vblank: el marcador si alguna de sus rutinas lo ha tocado (se vuelve a mirar en la imagen siguiente por si
// la rutina seguía escribiendo cuando llegó el vblank).
void escena_cada_imagen(void) {
    if (!marcador_sucio) return;
    --marcador_sucio;
    if (nivel) marcador_presentar();
}

// En el vblank: la última escena terminada.
void escena_presentar(void) {
    const Escena* e = lista;
    if (!e) return;
    lista = 0;
    if (e->lejana_img) nivel_elegir(e->lejana_img);
    ++paso;                                     // marca de los huecos de patrones usados en esta presentación
    if (nivel) {
        lejana_presentar(e);
        mapa_presentar(e);
        marcador_presentar();
        objetos_presentar(e);
    }
    ++dbg_presentadas;
}
