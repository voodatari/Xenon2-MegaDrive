// SPDX-License-Identifier: GPL-3.0-or-later
// Controlador de Xenon 2 para la Mega Drive (parte en C): VDP, mando y registros del Amiga en RAM.
//
// El juego lee el hardware del Amiga en HW_BASE + registro (custom $DFF000-$DFF1FF en orden; los 16 registros de
// cada CIA detrás). Aquí se rellena lo que lee y se lleva al VDP lo que escribe.
#include <stdint.h>
#include "juego.h"
#include "vdp.h"
#include "escena.h"

#define HW8(o) (*(volatile uint8_t*)(HW_BASE + (o)))
#define HW16(o) (*(volatile uint16_t*)(HW_BASE + (o)))
#define CIAA(r) HW8(0x200 + (r))
#define CIAB(r) HW8(0x210 + (r))
#define VAR16(a) (*(volatile uint16_t*)(SOMBRA + (a)))   // variables del juego ($000-$FFF del Amiga)
#define VAR32(a) (*(volatile uint32_t*)(SOMBRA + (a)))
extern uint8_t opciones[4];      // opciones.s: inmunidad, dinero infinito, sin inercia
#define DINERO_MAX 9999999       // el dinero [$C9A] se ve con 7 cifras

enum { JOY1DAT = 0x00C, VPOSR = 0x004, VHPOSR = 0x006, DMACONR = 0x002, INTREQR = 0x01E, INTENA = 0x09A, INTREQ = 0x09C,
       COLOR00 = 0x180 };
#define LINEA_V8 183                   // línea activa del VDP que equivale a la 256 del Amiga (PAL V30; NTSC aproximado)
#define INTREQ_VISTO 0xFFFF   // marca del controlador en la escritura de INTREQ (el juego nunca escribe este valor)
enum { CIA_PRA = 0, CIA_SDR = 12, CIA_ICR = 13 };

// Botones del mando de 3 botones (activos a 1 tras invertir).
enum { PAD_U = 1, PAD_D = 2, PAD_L = 4, PAD_R = 8, PAD_B = 0x10, PAD_C = 0x20, PAD_A = 0x40, PAD_S = 0x80 };

static uint8_t es_pal;
static uint8_t cuenta_ntsc;      // en NTSC la VBL del juego va en 5 de cada 6 imágenes (50 por segundo)
static uint8_t mando, mando_antes;
static uint8_t vbl_esta;         // imagen_entrada da al juego la VBL de esta imagen
static uint8_t tecla_cola[8], tecla_ini, tecla_fin;
volatile uint32_t dbg_imagenes, dbg_vbl_juego;

static uint8_t leer_mando(void) {
    volatile uint8_t* d = (volatile uint8_t*)0xA10003;
    *d = 0x40;
    __asm__ volatile("nop\n nop");
    uint8_t a = *d;               // TH=1: ?1CBRLDU
    *d = 0x00;
    __asm__ volatile("nop\n nop");
    uint8_t b = *d;               // TH=0: ?0SA00DU
    *d = 0x40;
    a = (uint8_t)~a;
    b = (uint8_t)~b;
    return (uint8_t)((a & 0x3F) | ((b & 0x30) << 2));   // U D L R B C A S
}

static void poner_tecla(uint8_t codigo, int suelta) {
    uint8_t n = (uint8_t)((tecla_fin + 1) & 7);
    if (n == tecla_ini) return;
    tecla_cola[tecla_fin] = (uint8_t)(codigo | (suelta ? 0x80 : 0));
    tecla_fin = n;
}

// Mando -> joystick del puerto 2 del Amiga (JOY1DAT en cuadratura) y botón en el bit 7 del puerto A de la CIA-A.
// Botones extra -> teclas: START = P (pausa), A = ESPACIO, C = ESC.
int imagen_entrada(void) {
    ++dbg_imagenes;
    vbl_esta = 0;
    if (opciones[1] && VAR32(0xC9A) != DINERO_MAX) VAR32(0xC9A) = DINERO_MAX;
    HW16(VPOSR) = 0;                       // el haz del Amiga vuelve a la línea 0
    mando_antes = mando;
    mando = leer_mando();
    uint16_t j = 0;
    int r = (mando & PAD_R) != 0, l = (mando & PAD_L) != 0, d = (mando & PAD_D) != 0, u = (mando & PAD_U) != 0;
    if (r) j |= 0x0002;
    if (l) j |= 0x0200;
    if (r ^ d) j |= 0x0001;
    if (l ^ u) j |= 0x0100;
    HW16(JOY1DAT) = j;
    CIAA(CIA_PRA) = (uint8_t)(0x7E | ((mando & PAD_B) ? 0 : 0x80));
    static const uint8_t bot[3] = {PAD_S, PAD_A, PAD_C};
    static const uint8_t cod[3] = {0x19, 0x40, 0x45};
    for (int i = 0; i < 3; ++i) {
        uint8_t cambio = (uint8_t)(mando ^ mando_antes);
        if (cambio & bot[i]) poner_tecla(cod[i], !(mando & bot[i]));
    }
    if (!es_pal) {
        if (++cuenta_ntsc == 6) { cuenta_ntsc = 0; return 0; }
    }
    // En el Amiga, borrar VERTB en INTREQ cancela una VBL pendiente que aún no se ha atendido (el juego lo hace al
    // iniciarse, con las interrupciones enmascaradas). Aquí: si el juego ha borrado VERTB desde la última VBL y esta
    // interrupción llega tarde (estaba enmascarada: el contador de líneas ya ha pasado el principio del vblank),
    // no se cuenta. Solo escriben INTREQ el arranque del juego, su VBL y su manejador de teclado.
    uint16_t rq = HW16(INTREQ);
    uint8_t tarde = (uint8_t)(VDP_HV >> 8) - (es_pal ? 0xF0 : 0xE0);
    if (rq != INTREQ_VISTO && !(rq & 0x8000) && (rq & 0x0020) && tarde > 4) {
        HW16(INTREQ) = INTREQ_VISTO;
        return 0;
    }
    // la VBL del juego solo si la tiene activada (INTENA: SET con INTEN y VERTB)
    uint16_t ie = HW16(INTENA);
    if ((ie & 0x8000) && (ie & 0x4020) == 0x4020) { ++dbg_vbl_juego; vbl_esta = 1; return 1; }
    return 0;
}

// Una tecla pendiente se entrega como la daría la CIA-A: ICR con SP y el byte del teclado en SDR (invertido y rotado).
int imagen_tecla(void) {
    if (tecla_ini == tecla_fin) return 0;
    uint16_t ie = HW16(INTENA);
    if (!((ie & 0x8000) && (ie & 0x4008) == 0x4008)) return 0;
    uint8_t k = tecla_cola[tecla_ini];
    tecla_ini = (uint8_t)((tecla_ini + 1) & 7);
    uint8_t rot = (uint8_t)((k << 1) | (k >> 7));
    CIAA(CIA_SDR) = (uint8_t)~rot;
    CIAA(CIA_ICR) = 0x08;
    HW16(INTREQR) = 0x0008;
    return 1;
}

// Paleta: COLOR00-15 del Amiga ($0RGB, 4 bits) -> CRAM (3 bits por componente).
static void subir_paleta(void) {
    escena_paleta((volatile uint16_t*)(HW_BASE + COLOR00));
}

// Imágenes que va a durar el paso que empieza a verse en esta imagen (escena_imagen, después de imagen_entrada y antes
// de la VBL del juego): las que pasen hasta que el juego reciba las VBL que le faltan para su cambio de pantalla
// ($2034: espera a que $41C - $404 llegue a $410, y $41C va de 2 en 2), contando esta si la recibe. El cambio llega en
// la imagen de la última y la escena siguiente se ve desde la de después. En NTSC el juego no recibe la VBL en una
// imagen de cada 6 (imagen_entrada). Si el juego va tarde (le falta el tiempo de la CPU), el paso dura más: la imagen
// se queda en la escena nueva hasta que llegue la otra.
uint8_t imagenes_por_paso(void) {
    int16_t paso = (int16_t)((VAR16(0x410) + 1) & ~1);
    int16_t falta = (int16_t)((paso - (int16_t)(VAR16(0x41C) - VAR16(0x404)) + 1) >> 1);
    if (vbl_esta) --falta;
    uint8_t n = 1, k = cuenta_ntsc;
    while (falta > 0 && n < 8) {
        ++n;
        if (!es_pal && ++k == 6) k = 0;
        else --falta;
    }
    return n;
}

void imagen_vdp(void) {
    HW16(INTREQ) = INTREQ_VISTO;   // lo que el juego escriba en INTREQ a partir de aquí es posterior a esta VBL
    escena_cada_imagen();
    subir_paleta();
}

static void vdp_iniciar(void) {
    (void)VDP_CTRL;
    vdp_reg(0x00, 0x14);          // HInt encendida: una por imagen, al final de la línea activa LINEA_V8 - 1
    // (espera del haz de $2034: la línea 256 del Amiga contada desde la VBL es la 183 activa de PAL V30)
    vdp_reg(0x01, 0x34 | (es_pal ? 0x08 : 0));  // pantalla apagada aún, VInt, DMA, V30 en PAL
    vdp_reg(0x02, VRAM_PLANE_A >> 10);
    vdp_reg(0x03, VRAM_WINDOW >> 10);
    vdp_reg(0x04, VRAM_PLANE_B >> 13);
    vdp_reg(0x05, VRAM_SPRITES >> 9);
    vdp_reg(0x07, 0x00);          // color de fondo: paleta 0, índice 0
    vdp_reg(0x0A, LINEA_V8 - 1);  // contador de la HInt
    vdp_reg(0x0B, 0x00);          // scroll de pantalla entera
    vdp_reg(0x0C, 0x81);          // H40
    vdp_reg(0x0D, VRAM_HSCROLL >> 10);
    vdp_reg(0x0F, 0x02);          // autoincremento 2
    vdp_reg(0x10, 0x01);          // planos de 64x32
    vdp_reg(0x11, 0x00);
    vdp_reg(0x12, 0x80 | 24);     // ventana desde la fila de celdas 24 (línea 192): marcador y borde de abajo
    VDP_CTRL32 = CMD_VRAM_W(0);   // VRAM a cero
    for (uint16_t i = 0; i < 0x8000; ++i) VDP_DATA = 0;
    VDP_CTRL32 = CMD_CRAM_W(0);
    for (int i = 0; i < 64; ++i) VDP_DATA = 0;
    VDP_CTRL32 = CMD_VSRAM_W(0);
    for (int i = 0; i < 40; ++i) VDP_DATA = 0;
    vdp_reg(0x01, 0x74 | (es_pal ? 0x08 : 0));  // pantalla encendida
}

void controlador_iniciar(void) {
    es_pal = (*(volatile uint8_t*)0xA10001 & 0x40) != 0;
    *(volatile uint8_t*)0xA10009 = 0x40;   // TH del puerto 1 como salida
    *(volatile uint8_t*)0xA10003 = 0x40;
    // Lo que el juego espera leer del Amiga: blitter libre, nada pendiente. El bit V8 de VPOSR (línea >= 256) lo pone
    // la interrupción de línea y lo borra la de imagen.
    HW16(DMACONR) = 0;
    HW16(VPOSR) = 0x0000;
    HW16(VHPOSR) = 0xFF00;
    HW16(INTREQR) = 0;
    CIAA(CIA_PRA) = 0xFE;
    vdp_iniciar();
    sonido_iniciar(es_pal);
}

// Excepción inesperada: fondo rojo (el número y los registros quedan en exc_numero/exc_regs para el depurador).
void controlador_fallo(void) {
    vdp_reg(0x01, 0x44);
    VDP_CTRL32 = CMD_CRAM_W(0);
    VDP_DATA = 0x000E;
}
