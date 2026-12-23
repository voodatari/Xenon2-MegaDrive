// SPDX-License-Identifier: GPL-3.0-or-later
// Acceso mínimo al VDP de la Mega Drive (modo 5).
#pragma once
#include <stdint.h>

#define VDP_DATA (*(volatile uint16_t*)0xC00000)
#define VDP_DATA32 (*(volatile uint32_t*)0xC00000)
#define VDP_CTRL (*(volatile uint16_t*)0xC00004)
#define VDP_CTRL32 (*(volatile uint32_t*)0xC00004)
#define VDP_HV (*(volatile uint16_t*)0xC00008)

// Órdenes de dirección: escritura en VRAM, CRAM y VSRAM; con DMA desde la memoria del 68000.
#define VDP_CMD(cd, a) ((((uint32_t)(cd) & 3u) << 30) | (((uint32_t)(a) & 0x3FFFu) << 16) | \
                        (((uint32_t)(cd) & 0x3Cu) << 2) | ((uint32_t)(a) >> 14))
#define CMD_VRAM_W(a) VDP_CMD(0x01, a)
#define CMD_CRAM_W(a) VDP_CMD(0x03, a)
#define CMD_VSRAM_W(a) VDP_CMD(0x05, a)
#define CMD_VRAM_DMA(a) VDP_CMD(0x21, a)
#define CMD_CRAM_DMA(a) VDP_CMD(0x23, a)
#define CMD_VSRAM_DMA(a) VDP_CMD(0x25, a)

// Distribución de la VRAM (64 KB), planos de 64x32 celdas:
//   $0000-$BBFF patrones (1504 celdas); $BC00-$BEFF filas 24-29 de la ventana (marcador y borde: la ventana empieza
//   en $B000 pero sus filas 0-23 nunca se muestran y ahí van patrones); $C000 plano A; $D000 sprites (640 B);
//   $D280-$D3FF libre; $D400 scroll horizontal (pantalla entera: 4 bytes); $D404-$DFFF libre; $E000 plano B;
//   $F000-$FFFF libre (patrones de sprites).
#define VRAM_PATRONES_FIN 0xBC00
#define VRAM_WINDOW 0xB000
#define VRAM_PLANE_A 0xC000
#define VRAM_SPRITES 0xD000
#define VRAM_HSCROLL 0xD400
#define VRAM_PLANE_B 0xE000

static inline void vdp_reg(unsigned r, unsigned v) { VDP_CTRL = (uint16_t)(0x8000u | (r << 8) | (v & 0xFFu)); }

// Copia por DMA `words` palabras de la memoria del 68000 a VRAM/CRAM/VSRAM (cmd = CMD_*_DMA).
// La fuente no puede cruzar un límite de 128 KB.
static inline void vdp_dma(uint32_t cmd, const void* src, uint16_t words) {
    uint32_t s = (uint32_t)src >> 1;
    vdp_reg(0x13, words);
    vdp_reg(0x14, words >> 8);
    vdp_reg(0x15, s);
    vdp_reg(0x16, s >> 8);
    vdp_reg(0x17, (s >> 16) & 0x7F);
    volatile uint32_t c = cmd; // la última palabra de la orden sale de la RAM
    VDP_CTRL32 = c;
}
