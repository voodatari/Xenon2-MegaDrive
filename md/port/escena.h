// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

void escena_carga(uint32_t sector);
void escena_empezar(void);
void escena_lista(void);
void escena_cambio(void);
void escena_bob(uint32_t objeto, uint32_t modo);
void escena_grafico(uint32_t grafico, int32_t x, int32_t y, uint32_t modo);
void escena_tiles(uint32_t tiles, int32_t d0, int32_t d1, int32_t d2, int32_t d3, uint32_t modo);
void escena_imagen(void);
void escena_copia_mapa(void);
void escena_cambia_mapa(void);
uint16_t reloj_imagen(void);
void escena_cada_imagen(void);
void escena_paleta(const volatile uint16_t* color);
void escena_soltar(void);
// menu.c
extern uint8_t menu_activo;
void menu_salir(void);
void menu_encender(void);
void menu_juego(void);
void menu_cambio(void);
int menu_hay(void);
void menu_imagen(void);
extern uint8_t menu_apagada;
// tienda.c
extern uint8_t tienda_activa;
extern const uint8_t tienda_trio[4];
void tienda_cambio(void);
void tienda_imagen(void);
void tienda_salir(void);

// sonido.c
void sonido_iniciar(int pal);
void sonido_carga(uint32_t sector);
void sonido_dmacon(uint32_t v);
void sonido_imagen(void);
void sonido_ocio(void);
