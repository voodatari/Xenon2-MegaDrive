// Esqueleto del port: arranque del VDP y núcleo de la interpolación a 50/60 imágenes por segundo.
//
// La "lógica" de prueba hace lo mismo que el juego: un paso cada 60 ms (16,67 por segundo) con posiciones en píxeles
// enteros. El dibujo va a la frecuencia de la consola (50 Hz PAL, 60 Hz NTSC): en cada vblank los sprites del VDP y el
// scroll vertical del plano B se colocan entre el paso anterior y el actual (una imagen de retraso, como el port de PC).
// Nada se pinta por software: solo tablas de sprites y registros de scroll.
#include <stdint.h>
#include "vdp.h"

// Tiempo en unidades de 1/300 s: un paso = 60 ms = 18; una imagen = 6 (PAL) o 5 (NTSC).
#define STEP_UNITS 18
#define NOBJ 24
#define CUT_PX 48 // salto mayor que esto entre dos pasos = corte, no se interpola

typedef struct {
    int16_t x[NOBJ], y[NOBJ];
    uint8_t live[NOBJ];
    int16_t scroll; // posición vertical del plano B (en píxeles del mundo)
} Snap;

static Snap snaps[3];
static volatile uint8_t i_prev = 0, i_cur = 1, i_next = 2;
static volatile uint8_t next_ready;  // la lógica ya dejó el paso siguiente en snaps[i_next]
static volatile uint16_t acc;        // unidades desde que empezó el paso en pantalla
static uint16_t frame_units;
static uint16_t sat[80 * 4];         // tabla de sprites en RAM, se copia por DMA en el vblank

// Contadores para comprobar desde el depurador (nombres fijos: se buscan con nm en el ELF).
volatile uint32_t dbg_vblanks, dbg_steps, dbg_holds, dbg_moves;
volatile int16_t dbg_x0;

// ----------------------------------------------------------------------------------------------------------------
// Lógica de prueba (enteros, 16,67 pasos por segundo)

static int16_t lx[NOBJ], ly[NOBJ], vx[NOBJ], vy[NOBJ], lscroll;

static void logic_init(void) {
    for (int i = 0; i < NOBJ; ++i) {
        lx[i] = 16 + i * 12;
        ly[i] = 20 + (i * 37) % 160;
        vx[i] = (int16_t)((i % 19) - 9); // -9..+9 px por paso, como las balas del juego
        vy[i] = (int16_t)(((i * 7) % 11) - 5);
        if (!vx[i] && !vy[i]) vy[i] = -9;
    }
}

static void logic_step(Snap* s) {
    for (int i = 0; i < NOBJ; ++i) {
        lx[i] += vx[i];
        ly[i] += vy[i];
        if (lx[i] < 0 || lx[i] > 312) { vx[i] = -vx[i]; lx[i] += 2 * vx[i]; }
        if (ly[i] < 0 || ly[i] > 184) { vy[i] = -vy[i]; ly[i] += 2 * vy[i]; }
        s->x[i] = lx[i];
        s->y[i] = ly[i];
        s->live[i] = 1;
    }
    lscroll -= 1; // el fondo baja 1 línea por paso, como el plano de tiles del juego
    s->scroll = lscroll;
}

// ----------------------------------------------------------------------------------------------------------------
// Vblank: avanzar el reloj, elegir la pareja de pasos e interpolar

static int16_t lerp(int16_t a, int16_t b, uint16_t t) { return (int16_t)(a + (int16_t)(((int32_t)(b - a) * t) >> 8)); }

void vblank(void) {
    ++dbg_vblanks;
    acc += frame_units;
    if (acc >= STEP_UNITS) {
        if (next_ready) { // el paso siguiente pasa a ser el actual
            uint8_t old = i_prev;
            i_prev = i_cur;
            i_cur = i_next;
            i_next = old;
            next_ready = 0;
            acc -= STEP_UNITS;
        } else { // la lógica va lenta: se queda en el paso actual (como la ralentización del original)
            acc = STEP_UNITS;
            ++dbg_holds;
        }
    }
    const Snap* p = &snaps[i_prev];
    const Snap* c = &snaps[i_cur];
    uint16_t t = (uint16_t)((acc * 256u) / STEP_UNITS);

    uint16_t* e = sat;
    int n = 0;
    for (int i = 0; i < NOBJ; ++i) {
        if (!c->live[i]) continue;
        int16_t x, y;
        int dx = c->x[i] - p->x[i], dy = c->y[i] - p->y[i];
        if (!p->live[i] || dx > CUT_PX || dx < -CUT_PX || dy > CUT_PX || dy < -CUT_PX) {
            if (t < 128) continue; // aparece a mitad del intervalo
            x = c->x[i];
            y = c->y[i];
        } else {
            x = lerp(p->x[i], c->x[i], t);
            y = lerp(p->y[i], c->y[i], t);
        }
        if (i == 0) {
            if (x != dbg_x0) ++dbg_moves;
            dbg_x0 = x;
        }
        e[0] = (uint16_t)(y + 128 + 12);
        e[1] = (uint16_t)(n + 1); // tamaño 8x8, enlace al siguiente
        e[2] = 0x8000 | 2;        // prioridad alta, paleta 0, tile 2
        e[3] = (uint16_t)(x + 128);
        e += 4;
        ++n;
    }
    if (n) e[-3] &= 0xFF00; // el último enlaza a 0
    else { e[0] = 0; e[1] = 0; e[2] = 0; e[3] = 0; n = 1; }
    vdp_dma(CMD_VRAM_DMA(VRAM_SPRITES), sat, (uint16_t)(n * 4));

    VDP_CTRL32 = CMD_VSRAM_W(2); // VSRAM 2 = scroll vertical del plano B
    VDP_DATA = (uint16_t)lerp(p->scroll, c->scroll, t);
}

// ----------------------------------------------------------------------------------------------------------------
// Arranque del VDP

static void vdp_init(int pal) {
    (void)VDP_CTRL;
    vdp_reg(0x00, 0x04);                 // sin HInt
    vdp_reg(0x01, pal ? 0x3C : 0x34);    // pantalla apagada, VInt, DMA, modo 5, V30 en PAL
    vdp_reg(0x02, VRAM_PLANE_A >> 10);
    vdp_reg(0x03, VRAM_WINDOW >> 10);
    vdp_reg(0x04, VRAM_PLANE_B >> 13);
    vdp_reg(0x05, VRAM_SPRITES >> 9);
    vdp_reg(0x07, 0x00);
    vdp_reg(0x0A, 0xFF);
    vdp_reg(0x0B, 0x00);                 // scroll vertical y horizontal de pantalla completa
    vdp_reg(0x0C, 0x81);                 // H40 (320 px)
    vdp_reg(0x0D, VRAM_HSCROLL >> 10);
    vdp_reg(0x0F, 0x02);
    vdp_reg(0x10, 0x01);                 // planos de 64x32 celdas
    vdp_reg(0x11, 0x00);
    vdp_reg(0x12, 0x00);                 // sin plano window de momento

    VDP_CTRL32 = CMD_VRAM_W(0);          // VRAM, CRAM y VSRAM a cero
    for (unsigned i = 0; i < 0x10000 / 4; ++i) VDP_DATA32 = 0;
    VDP_CTRL32 = CMD_CRAM_W(0);
    for (unsigned i = 0; i < 64; ++i) VDP_DATA = 0;
    VDP_CTRL32 = CMD_VSRAM_W(0);
    for (unsigned i = 0; i < 40; ++i) VDP_DATA = 0;
}

static const uint16_t palette[16] = {
    0x000, 0x222, 0x420, 0x240, 0x024, 0x442, 0x0EE, 0xEEE,
    0x00E, 0x0E0, 0xE00, 0xEE0, 0x0AE, 0xA0E, 0xE0A, 0x888,
};

static void load_test_graphics(void) {
    VDP_CTRL32 = CMD_CRAM_W(0);
    for (int i = 0; i < 16; ++i) VDP_DATA = palette[i];
    // Tile 1: rayas para ver el scroll. Tile 2: bola 8x8 para los sprites.
    static const uint32_t tile1[8] = {0x11111111, 0x22222222, 0x22222222, 0x33333333,
                                      0x33333333, 0x44444444, 0x44444444, 0x55555555};
    static const uint32_t tile2[8] = {0x00777700, 0x07EEEE70, 0x7EEEEEE7, 0x7EEEEEE7,
                                      0x7EEEEEE7, 0x7EEEEEE7, 0x07EEEE70, 0x00777700};
    VDP_CTRL32 = CMD_VRAM_W(32);
    for (int i = 0; i < 8; ++i) VDP_DATA32 = tile1[i];
    for (int i = 0; i < 8; ++i) VDP_DATA32 = tile2[i];
    VDP_CTRL32 = CMD_VRAM_W(VRAM_PLANE_B); // plano B: una columna de tiles de rayas cada dos
    for (int row = 0; row < 32; ++row)
        for (int col = 0; col < 64; ++col) VDP_DATA = ((col + row) & 1) ? 1 : 0;
}

int main(void) {
    int pal = vdp_is_pal();
    frame_units = pal ? 6 : 5;
    vdp_init(pal);
    load_test_graphics();
    logic_init();
    logic_step(&snaps[0]);
    snaps[1] = snaps[0];
    vdp_reg(0x01, pal ? 0x7C : 0x74);    // pantalla encendida
    __asm__ volatile("move.w #0x2000,%sr");
    for (;;) {
        while (next_ready) {}
        logic_step(&snaps[i_next]);
        ++dbg_steps;
        next_ready = 1;
    }
}
