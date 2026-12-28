// SPDX-License-Identifier: GPL-3.0-or-later
// La intro del disco 1 con el hardware del VDP (gen/intro.py la prepara al construir la ROM).
//
// Su código de secuencia corre tal cual (movido a la ROM; variables en SOMBRA + dirección). Lo que dibujaba en sus
// dos pantallas del Amiga ($70000 y $78000) se apunta por pantalla y, al cambiarlas ($C80), lo que se ve es:
//  - el cuadro de arriba ($7550, 320x94): plano B, con sus celdas preparadas al construir;
//  - un logotipo entero puesto aparte ($CD4 desde $111E): plano A; el scroll vertical de cada plano pone su primera
//    línea en una fila de celdas;
//  - las líneas de letras de 16x16 ($F56): un sprite por letra;
//  - la imagen del zoom ($D1A, una por paso): sprites de hasta 32x32. A tamaño entero, los logotipos son su versión
//    de 4 planos (celdas preparadas); reducida, se calcula aquí, al tamaño de cada instante: la intro da un tamaño por
//    paso (cada 4 VBL los logotipos, cada VBL las letras) y en la espera de su cambio de pantallas ya ha dibujado el
//    siguiente, así que se sabe adónde va y se pintan los tamaños de en medio, tantas imágenes como dé el 68000
//    (sin pasarse del momento del cambio: la intro no se retrasa respecto a la música). El original quita filas y
//    columnas con una máscara por tamaño; aquí, con tamaños fraccionarios, se toma la más cercana (vecino más
//    próximo). El dibujo: la imagen en un byte por píxel (dos copias: el color en el nibble alto y en el bajo) y, por
//    tamaño, un trozo de código hecho aquí que copia una fila de la imagen reducida a las celdas (16 ciclos por
//    píxel).
// Ritmo: la VBL de la intro (contador $C30) avanza con un acumulador: en la primera parte (hasta el logotipo de
// Xenon 2, 1280 VBL del Amiga) un poco más deprisa con el MP3 (music/introspeed.txt del port de PC), luego a 50 por
// segundo (5 de cada 6 imágenes en NTSC).
// Toda la RAM de la intro está en la del juego (que aún no ha empezado); al acabar el arranque la deja como estaba.

#include <stdint.h>
#include "juego.h"
#include "vdp.h"
#include "escena.h"

#define VAR8(a) (*(volatile uint8_t*)(SOMBRA + (a)))
#define VAR16(a) (*(volatile uint16_t*)(SOMBRA + (a)))
#define VAR32(a) (*(volatile uint32_t*)(SOMBRA + (a)))
#define HW8(o) (*(volatile uint8_t*)(HW_BASE + (o)))
#define HW16(o) (*(volatile uint16_t*)(HW_BASE + (o)))

enum { V_TECLA = 0xBDC, V_BORRA_MEDIA = 0xC2B, V_VBLS = 0xC2C, V_VBLS_NORMAL = 0xC2E, V_CUENTA = 0xC30,
       V_CUENTA_ANTES = 0xC32, V_DELANTE = 0xC34, V_DETRAS = 0xC38, V_TAMANO = 0xC3C, V_LLAMADAS = 0xC3E,
       V_PALETA = 0xC60 };
#define DIR(a) ((uint32_t)intro_codigo + ((a) - 0x400))   // dirección en la ROM del código de la intro
#ifndef INTRO_RITMO1
#define INTRO_RITMO1 54613            // VBL de la intro por imagen x 65536 en la primera parte (50/60: sin el MP3)
#endif
#define INTRO_RITMO2 54613            // después: 50 por segundo
#define PRIMERA_PARTE 1280

typedef struct __attribute__((packed, aligned(2))) { uint16_t a2, a4, w, h, desde, cw, ch; } Entera;
extern const uint8_t intro_codigo[], intro_letras[], intro_enteras[], intro_esparcir[];
extern const Entera intro_tabla[];
extern const uint16_t intro_ntabla, intro_celdas_enteras;
uint8_t mando_leer(void);
uint8_t consola_pal(void);
void escena_paleta(const volatile uint16_t* color);
#ifdef MUSICA
void musica_imagen(void);
void musica_intro(void);
#endif

// Patrones en la VRAM
#define T_LETRAS 1                    // 28 letras de 2x2 celdas
#define T_ENTERAS 128                 // logotipos de 4 planos y cuadro
#define CELDAS_MAX 144                // la imagen reducida más grande: 64x133 (8x17 celdas)
#define T_ZOOM(b) (1104 + (b) * CELDAS_MAX)
_Static_assert(T_ZOOM(2) * 32 <= VRAM_PLANE_A, "las celdas de la intro pisan los planos");
#define NLETRAS 28
#define TEXTOS 6
#define CZ_MAX 17560                  // 2 x (66 x 133): la imagen de 2 planos más grande en un byte por píxel
#define Y0 12                         // las 200 líneas del Amiga en las 224 de NTSC

typedef struct { uint16_t src; int16_t d0, d1; uint16_t w, h; uint8_t s, hay; } Zoom;
typedef struct { int16_t x, y; uint8_t n, pad; uint8_t c[20]; } Texto;   // c: letra + 1 (0 = espacio); pad: cuántas
typedef struct { uint8_t e, pad; int16_t x, y; } Pic;          // e: entrada de intro_tabla + 1
typedef struct { Zoom z; Pic pb, pa; uint8_t nt, pad; Texto t[TEXTOS]; } Pantalla;
typedef struct { uint8_t tipo, buf; int16_t x, y; uint8_t cw, ch; uint16_t tile0, bytes; } Vista;   // tipo 0 nada,
                                                                                                    // 1 RAM, 2 ROM
typedef struct {
    uint32_t sp;                      // +0: la pila del arranque (intro_s.s)
    Pantalla pant[2];                 // lo dibujado en $70000 y $78000
    Pantalla vp;                      // lo que se ve (copia)
    Vista vista[2], vv;               // la última hecha en cada búfer; la que se ve
    volatile uint8_t pub;             // 1 + búfer: vista nueva para el próximo vblank
    volatile uint8_t pub_p;           // vp nueva; 2: además es un cambio de pantallas
    volatile uint8_t saltar, esperando;
    volatile uint8_t mando_antes;     // lo lee el hilo de la intro mientras espera a que se suelte
    uint8_t ult_buf;
    volatile uint16_t fr;             // imágenes
    uint16_t t0;                      // imagen en que se ve el último cambio de pantallas
    uint16_t ult_f;                   // imagen en que se ve el último tamaño publicado
    volatile uint16_t pub_f;          // la vista publicada no se sube antes de esta imagen
    uint32_t acc;
    uint16_t ticks;
    Pic plano_b, plano_a;             // lo que hay en los planos
    uint16_t cz_src, cz_w1, cz_n;     // la imagen en un byte por píxel
    Zoom ult;
    uint16_t ult_s16;
    uint16_t lin_px;                  // coste medido del dibujo: líneas por píxel x 4096
    uint8_t retenido, pad2;           // la imagen del paso nuevo está hecha y sin publicar
    uint16_t cols[104], filas[136];
    uint16_t codigo[256];
    uint8_t celdas[2][CELDAS_MAX * 32];
    uint8_t cz[CZ_MAX];
} IntroRam;
#define IR ((IntroRam*)0xFF0000)
_Static_assert(sizeof(IntroRam) <= 0x7A00, "la RAM de la intro pisa sus pilas");

volatile uint8_t intro_activa;

static int lleno(const Zoom* z, uint16_t s16);
static void preparar(const Zoom* z);

static inline uint16_t tomar(void) {
    uint16_t sr;
    __asm__ volatile("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr) : : "memory");
    return sr;
}
static inline void soltar(uint16_t sr) { __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "memory"); }
static void copiar(void* d, const void* s, uint16_t bytes) {   // estructuras (sin memcpy)
    uint16_t* a = d;
    const uint16_t* b = s;
    for (uint16_t i = 0; i < bytes / 2; ++i) a[i] = b[i];
}
#define COPIAR(d, s) copiar(&(d), &(s), sizeof(d))

static void dma(uint16_t vram, const void* src, uint32_t palabras) {
    uint32_t s = (uint32_t)src;
    while (palabras) {
        uint32_t hasta = ((s | 0x1FFFF) + 1 - s) >> 1;
        uint32_t n = palabras < hasta ? palabras : hasta;
        if (n > 0x7FFF) n = 0x7FFF;
        vdp_dma(CMD_VRAM_DMA(vram), (const void*)s, (uint16_t)n);
        vram += (uint16_t)(n * 2);
        s += n * 2;
        palabras -= n;
    }
}

static const Entera* entera(uint16_t a2, uint16_t a4) {
    for (uint16_t i = 0; i < intro_ntabla; ++i)
        if ((a2 && intro_tabla[i].a2 == a2) || (a4 && intro_tabla[i].a4 == a4)) return &intro_tabla[i];
    return 0;
}

static uint16_t ritmo(uint16_t ticks) {
    if (consola_pal()) return ticks < PRIMERA_PARTE ? (uint16_t)((INTRO_RITMO1 * 6UL) / 5) : 0xFFFF;
    return ticks < PRIMERA_PARTE ? INTRO_RITMO1 : INTRO_RITMO2;
}

// ---- lo que dibuja la intro ------------------------------------------------------------------------------------

static Pantalla* pantalla(uint32_t dir) { return &IR->pant[(dir >> 15) & 1]; }
static uint8_t delante(void) { return (uint8_t)((VAR32(V_DELANTE) >> 15) & 1); }
// Si se dibuja en la que se ve (el cuadro de $1106 va a las dos), se ve en el próximo vblank.
static void tocada(Pantalla* p) {
    if (p != &IR->pant[delante()]) return;
    uint16_t sr = tomar();
    COPIAR(IR->vp, *p);
    if (!IR->pub_p) IR->pub_p = 1;
    soltar(sr);
}

void intro_borrar(void) {
    Pantalla* p = pantalla(VAR32(V_DETRAS));
    p->z.hay = 0;
    p->pa.e = 0;
    p->nt = 0;
    if (!VAR8(V_BORRA_MEDIA)) p->pb.e = 0;        // con $C2B solo se borra de la línea 94 abajo: el cuadro queda
    tocada(p);
}

static void poner_pic(const Entera* e, int16_t d0, int16_t d1) {
    if (!e) return;
    Pantalla* p = pantalla(VAR32(V_DETRAS));
    Pic* q = e->a2 ? &p->pa : &p->pb;
    q->e = (uint8_t)(e - intro_tabla + 1);
    q->x = (int16_t)(d0 + 160);
    q->y = (int16_t)(d1 + 100);
    tocada(p);
}
void intro_entero(uint32_t a0, uint32_t d0, uint32_t d1, uint32_t d2, uint32_t d3) {
    (void)d2; (void)d3;
    poner_pic(entera((uint16_t)a0, 0), (int16_t)d0, (int16_t)d1);
}
void intro_entero4(uint32_t a0, uint32_t d0, uint32_t d1, uint32_t d2, uint32_t d3) {
    (void)d2; (void)d3;
    poner_pic(entera(0, (uint16_t)a0), (int16_t)d0, (int16_t)d1);
}

void intro_zoom(uint32_t a0, uint32_t d0, uint32_t d1, uint32_t d2, uint32_t d3) {
    Pantalla* p = pantalla(VAR32(V_DETRAS));
    Zoom* z = &p->z;
    int16_t s = (int16_t)VAR16(V_TAMANO);
    z->src = (uint16_t)a0;
    z->d0 = (int16_t)d0;
    z->d1 = (int16_t)d1;
    z->w = (uint16_t)((uint16_t)d2 + 1);
    z->h = (uint16_t)((uint16_t)d3 + 1);
    z->s = (uint8_t)(s < 0 ? 0 : s > 32 ? 32 : s);
    z->hay = z->s != 0;
    if (z->hay && !lleno(z, (uint16_t)(z->s * 16))) preparar(z);
    tocada(p);
}

static uint8_t letra(uint8_t c) {
    const volatile uint8_t* t = &VAR8(0x150B);
    for (uint8_t i = 0; i < NLETRAS; ++i)
        if (t[i] == c) return (uint8_t)(i + 1);
    return 0;
}

void intro_texto(uint32_t a0, uint32_t a3) {
    uint32_t base = (a3 & 0xFFFFFF) >= 0x78000 ? 0x78000 : 0x70000;
    Pantalla* p = pantalla(base);
    if (p->nt >= TEXTOS) return;
    Texto* t = &p->t[p->nt++];
    uint16_t off = (uint16_t)((a3 & 0xFFFFFF) - base);
    t->y = (int16_t)(off / 160);
    t->x = (int16_t)((off % 160) * 8);
    const volatile uint8_t* s = (const volatile uint8_t*)a0;
    uint8_t n = 0, vis = 0;
    while (n < 20 && s[n]) {
        uint8_t l = letra(s[n]);
        t->c[n] = l;
        if (l) ++vis;
        ++n;
    }
    t->n = n;
    t->pad = vis;
    tocada(p);
}

void intro_musica(void) {
#ifdef MUSICA
    musica_intro();
#endif
}

// ---- la imagen reducida ------------------------------------------------------------------------------------------

static int lleno(const Zoom* z, uint16_t s16) { return s16 >= 512 && z->src >= 0x1C28; }

static void medidas(const Zoom* z, uint16_t s16, uint16_t* w, uint16_t* h) {
    *w = (uint16_t)(((uint32_t)z->w * s16 + 256) >> 9);
    *h = (uint16_t)(((uint32_t)z->h * s16 + 256) >> 9);
}

// La imagen de 2 planos de la intro (filas de palabras plano 0, plano 1 por cada 16 puntos) en un byte por píxel:
// color << 4 en cz y color en cz + n; filas de w + 2 bytes (pares: se escribe con palabras largas), con la columna w
// a 0. intro_esparcir (gen/intro.py): cada byte de un plano en 8 bytes de 0 o 1.
static void preparar(const Zoom* z) {
    if (IR->cz_src == z->src) return;
    uint16_t w = z->w, h = z->h, w2 = (uint16_t)(w + 2);
    uint16_t n = (uint16_t)(w2 * h);
    if ((uint32_t)n * 2 > CZ_MAX) return;
    const uint16_t* s = (const uint16_t*)DIR(z->src);
    const uint32_t* E = (const uint32_t*)intro_esparcir;
    uint8_t* fila = IR->cz;
    uint16_t g = (uint16_t)((w + 15) >> 4);
    for (uint16_t r = 0; r < h; ++r) {
        uint32_t* hi = (uint32_t*)fila;
        uint32_t* lo = (uint32_t*)(fila + n);
        for (uint16_t k = 0; k < g; ++k) {
            uint16_t p0 = *s++, p1 = *s++;
            const uint32_t* a = E + ((p0 >> 8) << 1);
            const uint32_t* b = E + ((p1 >> 8) << 1);
            uint32_t l0 = a[0] | (b[0] << 1), l1 = a[1] | (b[1] << 1);
            a = E + ((p0 & 0xFF) << 1);
            b = E + ((p1 & 0xFF) << 1);
            uint32_t l2 = a[0] | (b[0] << 1), l3 = a[1] | (b[1] << 1);
            lo[0] = l0; lo[1] = l1; lo[2] = l2; lo[3] = l3;
            hi[0] = l0 << 4; hi[1] = l1 << 4; hi[2] = l2 << 4; hi[3] = l3 << 4;
            lo += 4;
            hi += 4;
        }
        fila[w] = 0;
        fila[w + n] = 0;
        fila += w2;
    }
    IR->cz_src = z->src;
    IR->cz_w1 = w2;
    IR->cz_n = n;
}

static inline void fila(const uint16_t* codigo, const uint8_t* src, uint8_t* dst, int16_t paso) {
    register const uint8_t* a0 __asm__("a0") = src;
    register uint8_t* a1 __asm__("a1") = dst;
    register int16_t d1 __asm__("d1") = paso;
    register const uint16_t* a2 __asm__("a2") = codigo;
    __asm__ volatile("jsr (%3)" : "+a"(a1) : "a"(a0), "d"(d1), "a"(a2) : "d0", "cc", "memory");
}

// Celdas: bandas de 4 filas de celdas, columna a columna en cada una (gen/intro.py: bandas).
// Dibuja la imagen z a s16/16 de su tamaño (512 = entera) en el búfer libre. Devuelve el búfer.
static uint8_t dibujar(const Zoom* z, uint16_t s16) {
    uint8_t b = (uint8_t)(IR->ult_buf ^ 1);
    while (IR->pub == b + 1) {}                     // ese aún no se ha subido (no pasa: se alternan)
    Vista* v = &IR->vista[b];
    v->buf = b;
    v->x = (int16_t)(160 + (int16_t)(((int32_t)z->d0 * s16) >> 9));
    v->y = (int16_t)(100 + (int16_t)(((int32_t)z->d1 * s16) >> 9));
    v->tipo = 0;
    if (lleno(z, s16)) {
        const Entera* e = entera(z->src, 0);
        if (e) {
            v->tipo = 2;
            v->tile0 = (uint16_t)(T_ENTERAS + e->desde);
            v->cw = (uint8_t)e->cw;
            v->ch = (uint8_t)e->ch;
        }
    } else {
        uint16_t w, h;
        medidas(z, s16, &w, &h);
        uint16_t cw = (uint16_t)((w + 7) >> 3), ch = (uint16_t)((h + 7) >> 3);
        if (w && h && cw * ch <= CELDAS_MAX) {
            preparar(z);
            uint16_t sw = z->w, sh = z->h, n = IR->cz_n;
            // columnas y filas de la imagen que se toman: (2j + 1) * ancho / (2 * ancho reducido)
            uint16_t* co = IR->cols;
            uint32_t num = sw, den = 2u * w;
            uint16_t q = 0;
            for (uint16_t j = 0; j < w; ++j) {
                while (num >= den) { num -= den; ++q; }
                co[j] = q;
                num += 2u * sw;
            }
            for (uint16_t j = w; j < cw * 8; ++j) co[j] = sw;     // a la columna de ceros
            uint16_t* fi = IR->filas;
            num = sh; den = 2u * h; q = 0;
            for (uint16_t i = 0; i < h; ++i) {
                while (num >= den) { num -= den; ++q; }
                fi[i] = (uint16_t)(q * IR->cz_w1);
                num += 2u * sh;
            }
            // código de una fila: por cada par de puntos move.b c0(a0),d0 / or.b c1+n(a0),d0 / move.b d0,(a1)+;
            // tras cada celda adda.w d1,a1 (a la misma fila de la celda de la derecha)
            uint16_t* k = IR->codigo;
            for (uint16_t cx = 0; cx < cw; ++cx) {
                for (uint16_t p = 0; p < 4; ++p) {
                    *k++ = 0x1028; *k++ = co[cx * 8 + 2 * p];
                    *k++ = 0x8028; *k++ = (uint16_t)(co[cx * 8 + 2 * p + 1] + n);
                    *k++ = 0x12C0;
                }
                *k++ = 0xD2C1;
            }
            *k = 0x4E75;
            uint8_t* banda = IR->celdas[b];
            const uint8_t* cz = IR->cz;
            uint16_t y = 0;
            for (uint16_t by = 0; by < ch; by += 4) {
                uint16_t hb = (uint16_t)(ch - by);
                if (hb > 4) hb = 4;
                int16_t paso = (int16_t)(hb * 32 - 4);
                uint8_t* d = banda;
                for (uint16_t r = 0; r < hb * 8; ++r, ++y) {
                    if (y < h) {
                        fila(IR->codigo, cz + fi[y], d, paso);
                    } else {
                        uint8_t* e = d;
                        for (uint16_t cx = 0; cx < cw; ++cx) {
                            *(uint32_t*)e = 0;
                            e += paso + 4;
                        }
                    }
                    d += 4;                     // también de una celda a la de debajo (28 + 4 = 32)
                }
                banda += (uint16_t)(cw * hb * 32);
            }
            v->tipo = 1;
            v->tile0 = (uint16_t)T_ZOOM(b);
            v->cw = (uint8_t)cw;
            v->ch = (uint8_t)ch;
            v->bytes = (uint16_t)(cw * ch * 32);
        }
    }
    COPIAR(IR->ult, *z);
    IR->ult_s16 = s16;
    IR->ult_buf = b;
    return b;
}

static int misma(const Zoom* a, const Zoom* b) {
    return a->hay && b->hay && a->src == b->src && a->d0 == b->d0 && a->d1 == b->d1;
}

// Imágenes (vblanks) hasta que la cuenta de la intro haya avanzado r más.
static uint16_t imagenes_hasta(uint16_t r) {
    uint32_t a = IR->acc;
    uint16_t t = IR->ticks, n = 0;
    while (r && n < 600) {
        a += ritmo(t);
        ++n;
        while (a >= 0x10000 && r) { a -= 0x10000; --r; ++t; }
    }
    return n;
}

// Hora en líneas desde el principio: el vblank suma una imagen al empezar (línea 224 de NTSC). El contador V de NTSC
// va de $00 a $EA y luego de $E5 a $FF (en $E5-$EA se toma la primera vuelta: hasta 27 líneas de error).
static uint32_t ahora(void) {
    uint16_t f;
    uint8_t v;
    do {
        f = IR->fr;
        v = (uint8_t)(VDP_HV >> 8);
    } while (f != IR->fr);
    uint16_t l = v <= 0xEA ? v : (uint16_t)(v - 0xE5 + 235);
    l = (uint16_t)(l >= 224 ? l - 224 : l + 262 - 224);
    return (uint32_t)f * 262 + l;
}

// Líneas que tarda el dibujo de z a s16 (con lo que se lleva la interrupción de imagen): medido en cada dibujo grande.
static uint16_t lineas(const Zoom* z, uint16_t s16) {
    if (lleno(z, s16)) return 4;
    uint16_t w, h;
    medidas(z, s16, &w, &h);
    uint32_t px = (uint32_t)((w + 7) & ~7) * h;
    return (uint16_t)(40 + h / 3 + ((px * IR->lin_px) >> 12));
}
static uint8_t dibujar_medido(const Zoom* z, uint16_t s16) {
    uint8_t libre = (uint8_t)(IR->ult_buf ^ 1);
    while (IR->pub == libre + 1) {}                 // la espera del búfer no es tiempo de dibujo
    uint32_t t = ahora();
    uint8_t b = dibujar(z, s16);
    uint32_t l = ahora() - t;
    uint16_t w, h;
    medidas(z, s16, &w, &h);
    uint32_t px = (uint32_t)((w + 7) & ~7) * h;
    if (IR->vista[b].tipo == 1 && px >= 2000 && l > 40 + h / 3u) {
        uint32_t k = ((l - 40 - h / 3u) << 12) / px;
        if (k > 2u * IR->lin_px) k = 2u * IR->lin_px;          // una medida rara no lo deja parado
        if (k > IR->lin_px) IR->lin_px = (uint16_t)k;
        else IR->lin_px = (uint16_t)(IR->lin_px - ((IR->lin_px - k) >> 4));
    }
    return b;
}

static void esperar_imagen(void) {
    uint16_t f = IR->fr;
    while (IR->fr == f) {}
}

static void publicar(uint8_t b, uint16_t f) {
    uint16_t sr = tomar();
    IR->pub_f = f;
    IR->pub = (uint8_t)(b + 1);
    soltar(sr);
    IR->retenido = 0;
}

// $C80: espera a que hayan pasado [$C2C] VBL desde el último cambio y cambia las pantallas. Mientras, los tamaños de
// en medio de la imagen reducida (el que se ve va hacia el que ya está dibujado detrás) y, antes del cambio, la imagen
// del paso nuevo a su tamaño, para que se vea con él. Devuelve 1 si hay que saltar la intro.
int intro_cambio(void) {
    Pantalla* atras = pantalla(VAR32(V_DETRAS));
    const Zoom* zn = &atras->z;
    const Zoom* zk = &IR->vp.z;
    uint16_t sk = (uint16_t)(zk->s * 16), sn = (uint16_t)(zn->s * 16);
    int seguir = misma(zk, zn) && sk != sn;
    int hecho = !zn->hay || (misma(&IR->ult, zn) && IR->ult_s16 == sn);
    for (;;) {
        if (IR->saltar) return 1;
        uint16_t d = (uint16_t)(VAR16(V_CUENTA) - VAR16(V_CUENTA_ANTES));
        uint16_t vbls = VAR16(V_VBLS);
        if (d >= vbls) break;
        if (hecho) {
            esperar_imagen();
            continue;
        }
        uint16_t ftick = (uint16_t)(IR->fr + imagenes_hasta((uint16_t)(vbls - d)));
        // El del paso nuevo se ve en el vblank de después del de la cuenta: se puede acabar dentro de la imagen ftick
        // (tras el último de en medio, que se ve en ella), con margen para el cambio de pantallas
        uint32_t t = ahora(), limite = (uint32_t)(ftick + 1) * 262 - 24;
        uint16_t le = lineas(zn, sn);
        if (seguir) {
            uint16_t li = lineas(zk, sk > sn ? sk : sn);
            if (t + li + li / 4 + le < limite) {          // con margen: si se alarga, retrasa el cambio
                // Los que caben antes del del paso nuevo, a intervalos iguales desde el último que se ve: si no, a
                // tamaños grandes salían a golpes (dos seguidos y tres imágenes quietas)
                uint16_t q = (uint16_t)((limite - t - le) / li);
                uint16_t fin = (uint16_t)(ftick + 1);
                int16_t resto = (int16_t)(fin - IR->ult_f);
                uint16_t fmin = (uint16_t)((t + li) / 262 + 1);          // la primera imagen a la que llega
                uint16_t fi = (uint16_t)(IR->ult_f + (resto + (q + 1) / 2) / (q + 1));
                if ((int16_t)(fi - IR->ult_f) < 1) fi = (uint16_t)(IR->ult_f + 1);
                if ((int16_t)(fi - fmin) < 0) fi = fmin;
                if ((int16_t)(fin - fi) > 0) {
                    if ((uint32_t)fi * 262 > t + li + 262) {          // aún sobra una imagen
                        esperar_imagen();
                        continue;
                    }
                    int16_t iv = (int16_t)(fin - IR->t0);
                    int16_t s16 = (int16_t)(sk + ((int32_t)(int16_t)(sn - sk) * (int16_t)(fi - IR->t0)) / iv);
                    if (!(misma(&IR->ult, zk) && IR->ult_s16 == (uint16_t)s16)) publicar(dibujar_medido(zk, (uint16_t)s16), fi);
                    IR->ult_f = fi;
                    continue;
                }
            }
        }
        dibujar_medido(zn, sn);                   // el del paso nuevo, guardado hasta el cambio
        IR->retenido = 1;
        hecho = 1;
    }
    VAR16(V_CUENTA_ANTES) = VAR16(V_CUENTA);
    uint32_t a = VAR32(V_DETRAS);
    VAR32(V_DETRAS) = VAR32(V_DELANTE);
    VAR32(V_DELANTE) = a;
    if (zn->hay && !hecho) {
        dibujar_medido(zn, sn);
        IR->retenido = 1;
    }
    uint16_t sr = tomar();
    COPIAR(IR->vp, *atras);
    IR->pub_p = 2;
    IR->t0 = IR->ult_f = IR->pub_f = (uint16_t)(IR->fr + 1);     // se ve en el vblank siguiente (antes se apuntaba
                                                                  // allí, y el primer tamaño del paso salía con el t0 viejo)
    if (!zn->hay) {
        uint8_t b = (uint8_t)(IR->ult_buf ^ 1);
        IR->vista[b].tipo = 0;
        IR->ult.hay = 0;
        IR->ult_buf = b;
        IR->pub = (uint8_t)(b + 1);
    } else if (IR->retenido) {
        IR->pub = (uint8_t)(IR->ult_buf + 1);
    }
    IR->retenido = 0;
    soltar(sr);
    return 0;
}

// ---- en cada imagen ------------------------------------------------------------------------------------------------

static void escribir_sprite(int16_t x, int16_t y, uint8_t tam, uint16_t tile, uint8_t enlace) {
    VDP_DATA = (uint16_t)(128 + Y0 + y);
    VDP_DATA = (uint16_t)((tam << 8) | enlace);
    VDP_DATA = tile;
    VDP_DATA = (uint16_t)(128 + x);
}

static int visible(int16_t x, int16_t y, int16_t w, int16_t h) {
    return x + w > 0 && x < 320 && y + h > -Y0 && y < 200 + Y0;
}

// Tabla de sprites: las letras y la imagen reducida (trozos de hasta 4x4 celdas).
static void sprites(void) {
    uint8_t n = 0;
    const Pantalla* p = &IR->vp;
    const Vista* v = &IR->vv;
    // cuántos
    for (uint8_t i = 0; i < p->nt; ++i) n = (uint8_t)(n + p->t[i].pad);
    if (v->tipo)
        for (uint16_t by = 0; by < v->ch; by += 4)
            for (uint16_t bx = 0; bx < v->cw; bx += 4)
                if (visible((int16_t)(v->x + bx * 8), (int16_t)(v->y + by * 8), 32, 32)) ++n;
    if (n > 80) n = 80;
    VDP_CTRL32 = CMD_VRAM_W(VRAM_SPRITES);
    if (!n) {
        escribir_sprite(0, -128 - Y0, 0, 0, 0);
        return;
    }
    uint8_t i = 0;
    for (uint8_t t = 0; t < p->nt && i < n; ++t)
        for (uint8_t k = 0; k < p->t[t].n && i < n; ++k) {
            uint8_t l = p->t[t].c[k];
            int16_t x = (int16_t)(p->t[t].x + 16 * k);
            if (!l) continue;
            ++i;
            escribir_sprite(x, p->t[t].y, 0x5, (uint16_t)(T_LETRAS + (l - 1) * 4), i < n ? i : 0);
        }
    if (v->tipo)
        for (uint16_t by = 0; by < v->ch && i < n; by += 4) {
            uint16_t hb = (uint16_t)(v->ch - by);
            if (hb > 4) hb = 4;
            for (uint16_t bx = 0; bx < v->cw && i < n; bx += 4) {
                uint16_t gw = (uint16_t)(v->cw - bx);
                if (gw > 4) gw = 4;
                int16_t x = (int16_t)(v->x + bx * 8), y = (int16_t)(v->y + by * 8);
                if (!visible(x, y, 32, 32)) continue;
                ++i;
                uint16_t tile = (uint16_t)(v->tile0 + by * v->cw + bx * hb);
                escribir_sprite(x, y, (uint8_t)(((gw - 1) << 2) | (hb - 1)), tile, i < n ? i : 0);
            }
        }
}

// Un logotipo o el cuadro en un plano: el scroll vertical pone su primera línea en una fila de celdas.
static void pic_plano(uint16_t plano, const Pic* q, uint16_t valor) {
    const Entera* e = &intro_tabla[q->e - 1];
    int16_t yy = (int16_t)(q->y + Y0);
    int16_t k0 = (int16_t)((yy + 7) >> 3);
    for (uint16_t cy = 0; cy < e->ch; ++cy) {
        uint16_t hb = (uint16_t)(e->ch - (cy & ~3));
        if (hb > 4) hb = 4;
        uint16_t f = (uint16_t)((k0 + cy) & 31);
        uint16_t col = (uint16_t)((q->x >> 3) & 63);
        VDP_CTRL32 = CMD_VRAM_W((uint16_t)(plano + (f * 64 + col) * 2));
        for (uint16_t cx = 0; cx < e->cw; ++cx)
            VDP_DATA = valor ? (uint16_t)(T_ENTERAS + e->desde + (cy & ~3) * e->cw + cx * hb + (cy & 3)) : 0;
    }
}
static void plano(uint16_t base, Pic* hay, const Pic* nuevo, uint16_t vsram) {
    if (hay->e == nuevo->e && hay->x == nuevo->x && hay->y == nuevo->y) return;
    if (hay->e) pic_plano(base, hay, 0);
    COPIAR(*hay, *nuevo);
    if (hay->e) {
        pic_plano(base, hay, 1);
        int16_t yy = (int16_t)(hay->y + Y0);
        VDP_CTRL32 = CMD_VSRAM_W(vsram);
        VDP_DATA = (uint16_t)((((yy + 7) >> 3) << 3) - yy);
    }
}

void intro_imagen(uint32_t pc) {
    IR->fr++;
    IR->acc += ritmo(IR->ticks);
    while (IR->acc >= 0x10000) {
        IR->acc -= 0x10000;
        VAR16(V_CUENTA)++;
        IR->ticks++;
    }
    // mando: cualquier botón es el disparo (puerto A de la CIA-A, bit 7 a 0); antes de la espera del disparo con los
    // tres logotipos ($1418), salta la intro
    uint8_t fuego = (uint8_t)(mando_leer() & 0xF0);
    HW8(0x200) = fuego ? 0x7E : 0xFE;
    if (pc >= DIR(0x140E) && pc < DIR(0x1422)) IR->esperando = 1;
    if (!IR->esperando && (fuego & ~IR->mando_antes)) IR->saltar = 1;
    IR->mando_antes = fuego;
    int cambio = 0;
    if (IR->pub && (int16_t)(IR->fr - IR->pub_f) >= 0) {
        uint8_t b = (uint8_t)(IR->pub - 1);
        const Vista* v = &IR->vista[b];
        if (v->tipo == 1) dma((uint16_t)(T_ZOOM(b) * 32), IR->celdas[b], v->bytes / 2);
        COPIAR(IR->vv, *v);
        IR->pub = 0;
        cambio = 1;
    }
    MUSICA_SOLTAR();
    if (IR->pub_p) {
        IR->pub_p = 0;
        plano(VRAM_PLANE_B, &IR->plano_b, &IR->vp.pb, 2);
        plano(VRAM_PLANE_A, &IR->plano_a, &IR->vp.pa, 0);
        cambio = 1;
    }
    if (cambio) sprites();
    escena_paleta((volatile uint16_t*)(HW_BASE + 0x180));
#ifdef MUSICA
    musica_imagen();
#endif
}

// ---- entrada y salida ----------------------------------------------------------------------------------------------

uint32_t intro_preparar(void) {
    uint32_t* r = (uint32_t*)IR + 1;
    while (r < (uint32_t*)(IR + 1)) *r++ = 0;
    for (uint16_t a = 0xB00; a < 0x1000; ++a) VAR8(a) = intro_codigo[a - 0x400];
    for (uint16_t a = 0x149E; a < 0x1528; ++a) VAR8(a) = intro_codigo[a - 0x400];
    // lo que hacía su arranque ($400-$56C). [$C2C] = 5 VBL por paso: el bit 7 de CRA de la CIA-A ($BFEE01), que miraba
    // para poner 4 en un Amiga de 50 Hz, siempre se lee a 0 en la 8520 (port de PC, src/machine.cpp)
    VAR16(V_VBLS) = 5;
    VAR16(V_VBLS_NORMAL) = 5;
    VAR16(V_CUENTA) = 0;
    VAR16(V_CUENTA_ANTES) = 0;
    VAR32(V_DETRAS) = 0x70000;
    VAR32(V_DELANTE) = 0x78000;
    VAR16(V_TAMANO) = 0;
    VAR8(V_BORRA_MEDIA) = 0;
    VAR8(V_TECLA) = 0;
    for (int i = 0; i < 3; ++i) VAR32(V_LLAMADAS + 4 * i) = DIR(0xC4A);   // rts
    for (int i = 0; i < 16; ++i) HW16(0x180 + 2 * i) = VAR16(V_PALETA + 2 * i);
    IR->cz_src = 0xFFFF;
    IR->lin_px = 170;
    IR->ult_buf = 1;
    vdp_reg(0x11, 0x00);
    vdp_reg(0x12, 0x00);                          // sin ventana
    dma(T_LETRAS * 32, intro_letras, NLETRAS * 4 * 16);
    dma(T_ENTERAS * 32, intro_enteras, (uint32_t)intro_celdas_enteras * 16);
    VDP_CTRL32 = CMD_VSRAM_W(0);
    VDP_DATA = 0;
    VDP_DATA = 0;
    intro_activa = 1;
    return DIR(0x125C);
}

void intro_terminar(void) {
    uint16_t f = IR->fr;
    while (IR->mando_antes && (uint16_t)(IR->fr - f) < 600) esperar_imagen();
    for (int i = 0; i < 16; ++i) HW16(0x180 + 2 * i) = 0;
    esperar_imagen();
}
