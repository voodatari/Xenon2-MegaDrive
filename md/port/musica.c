// SPDX-License-Identifier: GPL-3.0-or-later
// Música grabada (construir.py --mp3): el MP3 del jugador, pasado a 8 bits a 26,4 kHz por herramientas/musica/mp3_dac,
// va en la ROM desde MUSICA_INI (más allá de los 4 MB: ROM de 8 MB con el mapa de Sega, el de Super Street Fighter
// II). El Z80 (musica.s80) la lee por su ventana y la saca al DAC; aquí solo se le dan órdenes, se le avisa antes de
// los DMA al VDP y se pone en el mapa la parte de la ROM que va a leer.
//
// Mapa: 8 ranuras de 512 KB en $000000-$3FFFFF; la 0-4 se quedan con las páginas 0-4 (el juego y el controlador
// acaban antes de $280000) y la 5-7 llevan las páginas de la música que hacen falta: la que lee el Z80 (BANCO / 16),
// la siguiente (o la del principio del bucle si es la última) y, al dar una orden, la de donde empieza. El registro de
// la ranura s está en $A130F1 + 2 s. El Z80 encuentra la ranura de cada página en TABLA (la escribe el 68000 con el
// bus pedido: mientras tanto el Z80 está parado y no puede estar leyendo una página que cambia).
//
// Bus del 68000: el Z80 lo usa para leer la ROM, y un DMA del VDP a la vez lo estropearía. Bit 0 de AVISO = veto: la
// interrupción de línea (arranque.s, unas 50 líneas antes del vblank) lo pone, vdp_dma (vdp.h) espera a que el Z80 lo
// confirme en ACK antes del primer DMA, y el final de la interrupción de imagen (musica_imagen) lo quita. Bits 1-3
// de AVISO: número de veto, uno nuevo cada vez que se pone (así un ACK viejo no pasa por la confirmación de uno
// nuevo); bits 4-7: número de orden (al cambiar, el Z80 lee ORDEN).
//
// Cada vez que el 68000 pide el bus del Z80 lo deja parado: unos 20 ciclos del Z80, que retrasan alguna muestra. Las
// muestras tienen un margen de unos 30 ciclos (herramientas/musica/z80_musica.py), así que vale con pedirlo poco y
// con las interrupciones cortadas (una interrupción de imagen en medio lo dejaría parado mucho rato).
#ifdef MUSICA
#include <stdint.h>
#include "juego.h"

#define Z80_RAM ((volatile uint8_t*)0xA00000)
#define Z80_BUS (*(volatile uint16_t*)0xA11100)
#define Z80_RESET (*(volatile uint16_t*)0xA11200)
#define MAPA(s) (*(volatile uint8_t*)(0xA130F1 + 2 * (s)))

#define VARS 0x0D00                 // musica.s80
#define V_AVISO (VARS + 0)
#define V_ORDEN (VARS + 1)
#define V_ACK (VARS + 2)
#define V_BANCO (VARS + 3)
#define V_TABLA (VARS + 16)

#define PAG_INI (MUSICA_INI >> 19)
#define PAG_NIV (MUSICA_NIV >> 19)
#define PAG_FIN ((MUSICA_FIN - 1) >> 19)
_Static_assert(PAG_INI >= 5 && PAG_FIN <= 15, "la música va en las páginas 5-15 (ROM de 8 MB)");

extern const uint8_t z80_programa[], z80_programa_fin[];
void efectos_iniciar(void);         // efectos.c
uint8_t efectos_preparar(uint8_t vbl, uint8_t* buf);
void efectos_cola(const uint8_t* buf, uint8_t n);
uint8_t imagen_con_vbl(void);       // controlador.c

// Estado: en el hueco de HW_BASE+$1A0 que usa la Paula imitada de sonido.c (con la música grabada no se usa; el
// juego no lo toca y empieza a cero), porque la RAM del controlador va justa. arranque.s usa los tres primeros.
#define musica_listo (*(volatile uint8_t*)(HW_BASE + 0x1A0))    // el Z80 tiene el programa
#define musica_aviso (*(volatile uint8_t*)(HW_BASE + 0x1A1))    // lo último escrito en AVISO (arranque.s pone el bit 0)
#define musica_seguro (*(volatile uint8_t*)(HW_BASE + 0x1A2))   // el Z80 ha confirmado el veto: se puede hacer DMA
#define pendiente (*(uint8_t*)(HW_BASE + 0x1A3))
#define banco_visto (*(volatile uint8_t*)(HW_BASE + 0x1A4))  // el último BANCO leído (para el banco de pruebas)    // página donde empieza la última orden, hasta que el Z80 llegue
#define pagina_de ((uint8_t*)(HW_BASE + 0x1A8))     // página que tiene cada ranura (5-7)

static inline uint16_t sr_cortar(void) {
    uint16_t sr;
    __asm__ volatile("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr) : : "cc", "memory");
    return sr;
}
static inline void sr_poner(uint16_t sr) { __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "cc", "memory"); }
static inline void pedir(void) {
    Z80_BUS = 0x0100;
    while (Z80_BUS & 0x0100) {}
}
static inline void soltar(void) { Z80_BUS = 0; }

// (las páginas de menos de 5, donde están las voces de la tienda, siempre están en el mapa)
static uint8_t siguiente(uint8_t k) { return k < 5 ? k : k == PAG_FIN ? PAG_NIV : (uint8_t)(k + 1); }

// Con el bus pedido: que estén en el mapa las páginas a, b y c (las de menos de 5 ya lo están).
static void mapear(uint8_t a, uint8_t b, uint8_t c) {
    uint8_t hace[3] = {a, b, c};
    for (int i = 0; i < 3; ++i) {
        uint8_t p = hace[i];
        if (p < 5 || pagina_de[5] == p || pagina_de[6] == p || pagina_de[7] == p) continue;
        for (int s = 5; s <= 7; ++s) {
            uint8_t q = pagina_de[s];
            if (q == a || q == b || q == c) continue;
            Z80_RAM[V_TABLA + q] = 0xFF;
            pagina_de[s] = p;
            MAPA(s) = p;
            Z80_RAM[V_TABLA + p] = (uint8_t)s;
            break;
        }
    }
}

void musica_iniciar(void) {
    musica_listo = 0;
    uint16_t sr = sr_cortar();
    // Con el Z80 en reset se pierden las escrituras en su RAM (consola y casi todos los emuladores; BlastEm no): se
    // carga fuera de reset con el bus pedido, y luego reset puesto, bus soltado y reset quitado (empieza en 0).
    Z80_RESET = 0x0100;
    pedir();
    const uint8_t* p = z80_programa;
    volatile uint8_t* d = Z80_RAM;
    while (p < z80_programa_fin) *d++ = *p++;
    Z80_RAM[V_AVISO] = 0;
    Z80_RAM[V_ORDEN] = 0;
    Z80_RAM[V_ACK] = 0;
    efectos_iniciar();
    for (int k = 0; k < 16; ++k) Z80_RAM[V_TABLA + k] = k < 5 ? (uint8_t)k : 0xFF;
    for (int s = 1; s <= 4; ++s) MAPA(s) = (uint8_t)s;   // el resto del mapa, como al encender (por si acaso)
    for (int s = 5; s <= 7; ++s) {
        pagina_de[s] = (uint8_t)s;
        MAPA(s) = (uint8_t)s;
        Z80_RAM[V_TABLA + s] = (uint8_t)s;
    }
    Z80_RESET = 0;
    soltar();
    for (volatile int i = 0; i < 64; ++i) {}          // el reset del Z80 tiene que durar un poco
    Z80_RESET = 0x0100;
    musica_aviso = 0;
    musica_seguro = 0;
    musica_listo = 1;
    sr_poner(sr);
}

// Lo que toca el Z80: de ini a fin y luego, sin parar, de vuelta a fin (múltiplos de 256 en la ROM).
typedef struct { uint32_t ini, vuelta, fin; } Trozo;
static const Trozo cancion = {MUSICA_INI, MUSICA_NIV, MUSICA_FIN};
extern const Trozo tienda_muestras[4];                    // tablas.s (gen/efectos.py): cada una acaba en silencio

static inline uint8_t banco_de(uint32_t a) { return (uint8_t)(a >> 15); }
static inline uint8_t ventana_de(uint32_t a) { return (uint8_t)(0x80 | ((a >> 8) & 0x7F)); }

// (con el bus pedido) Los valores de las instrucciones de musica.s80, en el orden de la tabla del final del programa.
static void poner_trozo(const Trozo* t) {
    uint8_t v[8], fb = banco_de(t->fin - 1);
    v[0] = banco_de(t->ini);
    v[1] = ventana_de(t->ini);
    v[2] = banco_de(t->vuelta);
    v[3] = ventana_de(t->vuelta);
    v[4] = v[5] = v[6] = fb;
    v[7] = t->fin & 0x7FFF ? ventana_de(t->fin) : 0;
    const uint8_t* fin = z80_programa_fin;
    __asm__("" : "+a"(fin));                       // (que el compilador no crea que se lee fuera de una tabla)
    const uint8_t* d = fin - 26;
    for (int i = 0; i < 8; ++i, d += 2) Z80_RAM[d[1] << 8 | d[0]] = v[i];
    const uint8_t* copia = fin - (t == &cancion ? 4 : 2);   // las muestras de la tienda, a media tasa
    for (int i = 0; i < 3; ++i, d += 2) {
        Z80_RAM[d[1] << 8 | d[0]] = copia[0];
        Z80_RAM[(d[1] << 8 | d[0]) + 1] = copia[1];
    }
}

// orden: 0 parar, 1 desde el principio de t, 2 desde el bucle (la canción).
static void ordenar(uint8_t orden, const Trozo* t) {
    if (!musica_listo) return;
#ifdef EFECTOS_PRUEBA
    orden = 0;                      // solo los efectos
#endif
    uint16_t sr = sr_cortar();
    pedir();
    Z80_RAM[V_ORDEN] = orden;
    if (orden) {
        poner_trozo(t);
        uint8_t k = Z80_RAM[V_BANCO] >> 4;                 // la que lee ahora (que no se cambie mientras)
        uint8_t p = (uint8_t)((orden == 1 ? t->ini : t->vuelta) >> 19);
        mapear(k, p, siguiente(p));
        pendiente = p;
    } else {
        pendiente = 0;
    }
    musica_aviso = (uint8_t)(musica_aviso + 0x10);        // número de orden nuevo (el veto se queda)
    Z80_RAM[V_AVISO] = musica_aviso;
    soltar();
    sr_poner(sr);
}

// Enganches de la música del juego (enganches.s): music_init ($19F9E) y music_stop ($19FBA), con la dirección de
// vuelta de quien las llama. El título ($8230: vuelve a $8236) empieza la canción desde el principio; los niveles,
// desde el principio del bucle. music_init llama a music_stop ($1A008, vuelve a $1A00C): esa no cuenta.
// La intro (intro.c) empieza la canción desde el principio y el título la deja seguir: hasta que el título la pide,
// las paradas del juego no cuentan.
#define musica_seguir (*(volatile uint8_t*)(HW_BASE + 0x1A5))
void musica_intro(void) {
    ordenar(1, &cancion);
    musica_seguir = 1;
}
void musica_inicio(uint32_t vuelta) {
    int titulo = (vuelta & 0xFFFFFF) == 0x8236;
    if (musica_seguir) {
        musica_seguir = 0;
        if (titulo) return;
    }
    ordenar(titulo ? 1 : 2, &cancion);
}
void musica_fin(uint32_t vuelta) {
    if (musica_seguir) return;
    if ((vuelta & 0xFFFFFF) != 0x1A00C) ordenar(0, 0);
}

// La tienda no tiene música: sus 4 muestras (las 3 voces del vendedor y la puerta) van al DAC, cada una cortando a la
// anterior, como en su canal de Paula (AUD0, el único que las toca).
void musica_muestra(uint8_t n) { ordenar(1, &tienda_muestras[n & 3]); }
void musica_callar(void) { ordenar(0, 0); }

// Antes de un DMA al VDP (vdp.h, con las interrupciones cortadas): veto puesto y confirmado por el Z80. Tarda como
// mucho un grupo de 4 muestras y lo que tarde en salir la primera del siguiente: unos 0,3 ms.
void musica_vedar(void) {
    if (!musica_listo) {
        musica_seguro = 1;
        return;
    }
    if (!(musica_aviso & 1)) {
        musica_aviso = (uint8_t)((musica_aviso & 0xF0) | ((musica_aviso + 2) & 0x0E) | 1);   // veto nuevo
        pedir();
        Z80_RAM[V_AVISO] = musica_aviso;
        soltar();
    }
    for (;;) {
        pedir();
        uint8_t ack = Z80_RAM[V_ACK];
        soltar();
        if (ack == musica_aviso) break;
        for (volatile int i = 0; i < 20; ++i) {}       // unos 40 us entre una mirada y otra
    }
    musica_seguro = 1;
}

// Tras los DMA del principio del vblank (MUSICA_SOLTAR en escena_imagen, menu_imagen y tienda_imagen): veto quitado.
// Lo que sigue (estrellas, la VBL del juego, el mando...) no hace DMA. Con el veto hasta el final de la interrupción
// de imagen (en NTSC, en los menús, la línea 50 de la imagen siguiente) el Z80 se quedaba sin leer la ROM la mitad
// del tiempo; como copia unas 1,9 veces lo que suena, no le llegaba, y el anillo se vaciaba cada pocas imágenes
// (silencios de 1 a 6 ms, medidos con un tono puro en lugar de la música). Un DMA de después lo vuelve a poner
// (musica_vedar).
void musica_soltar(void) {
    if (!musica_listo || !(musica_aviso & 1)) return;
    uint16_t sr = sr_cortar();
    musica_aviso &= (uint8_t)~1;
    pedir();
    Z80_RAM[V_AVISO] = musica_aviso;
    soltar();
    musica_seguro = 0;
    sr_poner(sr);
}
// Al final de la interrupción de imagen: veto quitado, en el mapa la página que lee el Z80 y la siguiente, y las
// escrituras al FM de los efectos de esta imagen (efectos.c) a su cola, todo en una sola petición del bus.
void musica_imagen(void) {
    if (!musica_listo) return;
    uint8_t buf[2 * 40];
    uint8_t n = efectos_preparar(imagen_con_vbl(), buf);
    pedir();
    efectos_cola(buf, n);
    uint8_t b = Z80_RAM[V_BANCO];
    uint8_t k = b >> 4;
    banco_visto = b;
    musica_aviso &= (uint8_t)~1;
    Z80_RAM[V_AVISO] = musica_aviso;
    if (pendiente && k != pendiente) {
        mapear(pendiente, siguiente(pendiente), k);    // la orden aún no ha llegado al Z80
    } else {
        pendiente = 0;
        mapear(k, siguiente(k), k);
    }
    soltar();
    musica_seguro = 0;
}
#endif
