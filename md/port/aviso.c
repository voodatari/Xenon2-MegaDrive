// SPDX-License-Identifier: GPL-3.0-or-later
// Aviso al encender, antes de la intro: qué es esta ROM, la versión (md/VERSION), el mapa que necesita y que habrá
// fallos. Se quita con cualquier botón, o solo a los 30 s. Sin interrupciones (se llama desde el arranque): mira el
// vblank en el registro de estado del VDP. Las ROMs de pruebas (--sin-intro) no lo llevan.
#include <stdint.h>
#include "vdp.h"

#ifdef SIN_AVISO
void aviso_mostrar(void) {}
#else
#include "fuente.h"

uint8_t mando_leer(void);       // controlador.c
uint8_t consola_pal(void);
void controlador_vdp(void);

#define NARANJA 0x2000          // paleta 1 en el mapa del plano
#define BOTONES 0xF0            // B, C, A y START

static const struct {
    uint16_t paleta;
    const char* texto;
} lineas[] = {
    {NARANJA, "XENON 2 MEGABLAST FOR MEGA DRIVE"},
    {0, ""},
    {0, "A recompilation of the original"},
    {0, "Amiga game code, running at 60 fps"},
    {0, ""},
    {NARANJA, "PRELIMINARY VERSION " X2MD_VERSION},
    {0, "Expect bugs"},
    {0, ""},
    {0, "It needs the SEGA mapper (SSF2),"},
    {0, "8 MB: use a flashcart or an"},
    {0, "emulator that supports it"},
    {0, ""},
    {0, ""},
    {NARANJA, "PRESS ANY BUTTON"},
};
#define N_LINEAS (int)(sizeof lineas / sizeof lineas[0])

static void esperar_vblank(void) {
    while (VDP_CTRL & 0x0008) {}
    while (!(VDP_CTRL & 0x0008)) {}
}

void aviso_mostrar(void) {
    vdp_reg(0x12, 0x00);                        // sin ventana: el texto ocupa la pantalla entera
    VDP_CTRL32 = CMD_VRAM_W(32);                // la fuente en las celdas 1-96
    for (int c = 0; c < 96; ++c)
        for (int y = 0; y < 8; ++y) {
            uint8_t b = fuente8x8[c][y];
            uint32_t fila = 0;
            for (int x = 0; x < 8; ++x, b <<= 1) fila = (fila << 4) | (b >> 7);
            VDP_DATA32 = fila;
        }
    VDP_CTRL32 = CMD_CRAM_W(2);                 // color 1 de las paletas 0 (blanco) y 1 (naranja)
    VDP_DATA = 0x0EEE;
    VDP_CTRL32 = CMD_CRAM_W(34);
    VDP_DATA = 0x008E;
    const int fila0 = ((consola_pal() ? 30 : 28) - N_LINEAS) / 2;
    for (int i = 0; i < N_LINEAS; ++i) {
        const char* t = lineas[i].texto;
        int n = 0;
        while (t[n]) ++n;
        VDP_CTRL32 = CMD_VRAM_W(VRAM_PLANE_A + ((fila0 + i) * 64 + (40 - n) / 2) * 2);
        for (int k = 0; k < n; ++k) VDP_DATA = (uint16_t)(lineas[i].paleta | (t[k] - 32 + 1));
    }
    // un botón que ya estuviera pulsado al encender no cuenta
    uint16_t quedan = 30 * 60;
    while (quedan && (mando_leer() & BOTONES)) esperar_vblank(), --quedan;
    while (quedan && !(mando_leer() & BOTONES)) esperar_vblank(), --quedan;
    for (uint16_t i = 0; i < 180 && (mando_leer() & BOTONES); ++i) esperar_vblank();
    controlador_vdp();                          // VRAM, colores y registros como al arrancar
}
#endif
