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
} Nivel;
extern const Nivel niveles[];

typedef struct {
    uint32_t lejana_img;       // 0 = sin capa lejana en este paso
    uint16_t lejana_fila;      // [$436]: fila de la imagen que va arriba de la pantalla (0-191)
    uint32_t mapa;             // dirección del mapa de trabajo (cabecera +4); 0 = este paso no dibuja el mapa
    uint16_t mapa_desp;        // [$CCE]: bytes desde el principio del mapa hasta la fila de arriba (40 por fila)
    uint16_t mapa_fino;        // [$CD6]: píxeles que la fila de arriba sube por encima de la pantalla (0-15)
} Escena;

static Escena escenas[2];
static Escena* construyendo = &escenas[0];
static Escena* volatile lista = 0;       // última escena terminada (la toma la interrupción de imagen)

uint16_t dbg_escenas, dbg_presentadas, dbg_tiles_desconocidos;

void escena_empezar(void) {
    Escena* e = construyendo;
    e->lejana_img = CAB32(0) & 0xFFFFFF;
    e->lejana_fila = VAR16(0x436);
    e->mapa = (*(volatile uint8_t*)(SOMBRA + 0xD85)) ? 0 : (CAB32(4) & 0xFFFFFF);
    e->mapa_desp = VAR16(0xCCE);
    e->mapa_fino = VAR16(0xCD6);
}

void escena_lista(void) {
    Escena* e = construyendo;
    construyendo = (e == &escenas[0]) ? &escenas[1] : &escenas[0];
    lista = e;
    ++dbg_escenas;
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

static void nivel_cargar(const Nivel* n) {
    nivel = n;
    for (int i = 0; i < 32; ++i) lejana_fila_en[i] = 0xFF;
    for (int i = 0; i < 16; ++i) mapa_fila_en[i] = 0;
    if (!n) return;
    dma_vram(LEJANA_CELDA * 32, n->lej_celdas, (uint32_t)n->lej_n * 16);
    tiles_celda = (uint16_t)(LEJANA_CELDA + n->lej_n);
    if ((uint32_t)(tiles_celda + n->til_n) * 32 <= VRAM_PATRONES_FIN)
        dma_vram((uint16_t)(tiles_celda * 32), n->til_celdas, (uint32_t)n->til_n * 16);
    else
        tiles_celda = 0;                        // no caben (nivel 4): pendiente de la caché de tiles
    VDP_CTRL32 = CMD_VRAM_W(VRAM_PLANE_A);      // plano A vacío
    for (int i = 0; i < 64 * 32; ++i) VDP_DATA = 0;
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
                } else if (!mitad) {
                    ++dbg_tiles_desconocidos;
                }
            }
            VDP_DATA = e0;
            VDP_DATA = e1;
        }
    }
    mapa_fila_en[slot] = (uint16_t)(m + 1);
    mapa_suma_en[slot] = suma;
}

static void mapa_presentar(const Escena* e) {
    if (!e->mapa) return;                       // sin mapa en este paso: el plano A se queda (TODO: vaciarlo)
    uint16_t m0 = (uint16_t)(e->mapa_desp / 40);
    const volatile uint16_t* base = (const volatile uint16_t*)e->mapa;
    for (int r = 0; r < 13; ++r) {
        uint16_t m = (uint16_t)(m0 + r);
        if (m >= 300) break;
        const volatile uint16_t* w = base + m * 20;
        uint16_t suma = 0;
        for (int x = 0; x < 20; ++x) suma = (uint16_t)((suma << 1 | suma >> 15) + w[x]);
        int slot = m & 15;
        if (mapa_fila_en[slot] != m + 1 || mapa_suma_en[slot] != suma) mapa_escribir_fila(slot, w, m, suma);
    }
    VDP_CTRL32 = CMD_VSRAM_W(0);
    VDP_DATA = (uint16_t)((m0 * 16 + e->mapa_fino) & 255);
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

// En el vblank: la última escena terminada.
void escena_presentar(void) {
    const Escena* e = lista;
    if (!e) return;
    lista = 0;
    if (e->lejana_img) nivel_elegir(e->lejana_img);
    if (nivel) {
        lejana_presentar(e);
        mapa_presentar(e);
    }
    ++dbg_presentadas;
}
