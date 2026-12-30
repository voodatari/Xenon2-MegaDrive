// SPDX-License-Identifier: GPL-3.0-or-later
// Pantallas fuera del juego (título, créditos, récords, menús, mensajes) con el hardware del VDP.
//
// El juego las dibuja en su pantalla oculta con cuatro primitivas (enganches en enganches.s): el logotipo entero o
// reducido, líneas de la letra de 16x22 (enteras o reducidas), filas de la letra de 16x16 y estrellas de un píxel.
// Aquí se apuntan por pantalla del Amiga (las dos de la doble memoria: la clave es su dirección, [$406] al dibujar)
// y, en el cambio de pantallas, la que se ha terminado se lleva a los planos y sprites:
//  - logotipo: plano A, con las celdas de su zoom (convertidas al construir la ROM: gen/menus.py);
//  - líneas enteras: plano A o B, con las celdas de las letras; cada plano tiene un scroll vertical de 0-7 para que la
//    línea empiece en una fila de celdas (las que no caben van a sprites);
//  - líneas reducidas: un sprite por letra, con el patrón de ese zoom (DMA en el vblank);
//  - estrellas: las del juego ($854C) avanzan una vez por paso (cada 3 imágenes); aquí solo dicen qué pantallas las
//    llevan, y un campo de estrellas propio con las mismas reglas (48, z baja $200 por paso, posición 160 + 16x/z,
//    100 + 16y/z, color por profundidad) se mueve en cada imagen. Sprites de una celda detrás de los planos (el juego
//    solo las pinta donde la pantalla está a 0), al final de la tabla de sprites que se ve.
// Los planos, la tabla de sprites y las celdas del logotipo y de las letras reducidas van en dos juegos en la VRAM: el
// cambio de pantallas escribe los planos y los sprites del de atrás, el vblank sube sus celdas (en NTSC el logotipo y
// una línea reducida pueden no caber en un vblank) y el juego se cambia al principio de un vblank con todo subido,
// como el Amiga cambia de pantalla. Así nunca se ve un plano con celdas de otro zoom.
// La RAM: la de la caché de patrones de los objetos (en estas pantallas no hay nivel; al volver al juego se recarga).

#include <stdint.h>
#include "juego.h"
#include "vdp.h"
#include "escena.h"

#define VAR16(a) (*(volatile uint16_t*)(SOMBRA + (a)))
#define VAR32(a) (*(volatile uint32_t*)(SOMBRA + (a)))
#define OPERANDO16(pc) (*(volatile int16_t*)(int32_t)*(const int16_t*)(pc))   // variable abs.w de una instrucción

typedef struct __attribute__((packed, aligned(2))) { uint32_t off; uint8_t cw, ch; } ZoomInfo;
typedef struct { uint16_t celda0, n, ent0, fila, filas, col, cols; } LogoInfo;
extern const uint8_t menu_letras22[], menu_letras22s[], menu_linea22[], menu_letras16[], menu_puntos[], menu_zoom[], menu_logo_celdas[];
extern const uint16_t menu_logo_entradas[], menu_cuentas[2];
extern const ZoomInfo menu_zoom_info[15];
extern const LogoInfo menu_logo_info[16];
extern const uint8_t menu_mapa22[256], menu_mapa16[256], menu_color_estrella[8];

// Celdas de la VRAM en estas pantallas
#define C22 1                                   // letras de 16x22: 6 celdas cada una (41)
#define C16 (C22 + 41 * 6)                      // letras de 16x16: 4 celdas (38)
#define CPUNTO (C16 + 38 * 4)                   // un píxel de color 1-15
// Las letras de 16x22 de los planos (menu_letras22s: degradado suave) van en los huecos detrás de los planos del segundo
// juego: 21 en $9000 y el resto en $B000.
#define C22S(g) ((g) < 21 ? 0x480 + (g) * 6 : 0x580 + ((g) - 21) * 6)
#define LOGO_MAX 160                            // celdas del logotipo más grande (148: gen/menus.py)
#define ZOOM_MAX 120                            // letras reducidas: 20 x hasta 6 celdas
#define CLOGO(j) (416 + (j) * LOGO_MAX)         // logotipo del juego j
#define CZOOM(j) (416 + 2 * LOGO_MAX + (j) * ZOOM_MAX)
#define CFIN CZOOM(2)
_Static_assert(CFIN * 32 <= 0x8000, "las celdas pisan el segundo juego de planos");
static const uint16_t base_a[2] = {0xC000, 0x8000}, base_b[2] = {0xE000, 0xA000}, base_sat[2] = {0xD000, 0xD800};

#define LINEAS 12
#define ESTRELLAS 48
typedef struct {
    int16_t x, y;
    uint8_t letra;                              // 0: 16x22; 1: 16x16
    uint8_t z;                                  // 16 = entera
    uint8_t n;
    uint8_t paso, ns;                           // reducida: celdas por letra y letras con sprite (sprites())
    uint8_t zc;                                 // reducida: zoom de las celdas que sube patrones_zoom (0 = ninguna)
    uint8_t g[20];                              // letra + 1 de cada carácter (0 = nada)
} Linea;
typedef struct {
    uint32_t clave;
    uint8_t usada, logo, nl, np;                // np: el juego ha pintado estrellas
    Linea l[LINEAS];
} Pantalla;
typedef struct { int16_t x, y; uint16_t z8; } Estrella;   // z8 = z * 8 (z de $200 a $1FFF)
typedef struct { uint16_t x; uint8_t y, c; } Punto;      // posición en pantalla y color (c = 0: no se ve)
#define CRECEN 2
#define DIST_MAX 16                             // letras distintas de una línea que crece (si no, va a saltos)
// Línea reducida que crece o mengua (su zoom ha cambiado desde la pantalla anterior): se mueve en cada imagen.
typedef struct {
    int16_t yc2;                                // 2y + z: en el juego, el doble de su centro ([$7F7A])
    int16_t dyz;                                // lo que se mueve yc2 por zoom (en 1/256): algunas suben al crecer
    uint16_t c0;                                // primera celda (paso celdas por letra)
    uint8_t z, l, paso, s0, ns;                 // zoom del paso, el de las celdas subidas, sprites s0.. (ns)
    int8_t dz;                                  // zoom de este paso menos el del anterior
    uint8_t dur;                                // hora de esta publicación menos la de la anterior (1/300 s)
    int8_t de;                                  // la misma línea en las que crecían de la publicación anterior
    int16_t zv;                                 // zoom que se ve, en 1/16 (-1: aún no se ha visto)
    uint8_t nd;                                 // letras distintas (cada una tiene paso celdas desde c0)
    uint8_t ranura[20];                         // la de cada carácter (0xFF = sin sprite)
    uint8_t dist[DIST_MAX];                     // letra + 1 de cada ranura
    uint8_t antes;                              // la recta empezó tantas horas antes de esta publicación (sigue)
} Crece;
typedef struct {
    Pantalla pant[2];
    uint16_t firma[2][2][32];                   // juego, plano, fila: suma de lo escrito (0 = vacía)
    const Pantalla* pub;                        // la que ha publicado el cambio de pantallas (0 = nada nuevo)
    uint8_t juego;                              // juego de planos que se ve
    uint8_t listo;                              // el juego de atrás tiene ya sus celdas: cambiar en el vblank
    uint8_t logo_vram[2];                       // zoom del logotipo en CLOGO(j) (0 = ninguno)
    uint8_t vs[2];                              // scroll vertical de cada plano en el juego de atrás
    uint8_t dy[2];                              // líneas que baja la pantalla de cada juego (bajar)
    uint8_t nspr[2];                            // sprites de la tabla de cada juego (vdp_sat_cache), sin las estrellas
    uint8_t con_estrellas[2];                   // la pantalla del juego j lleva estrellas
    uint16_t azar;
    Estrella est[ESTRELLAS];
    Punto punto[ESTRELLAS];                     // dónde se ven en la imagen siguiente
    const Pantalla* ult;                        // la última publicada (de ahí sale dz)
    uint16_t sello[2];                          // hora del cambio de pantallas que publicó el juego j (1/300 s)
    uint16_t sello_ult;                         // la de la última publicación
    uint8_t dur;                                // desde la anterior (para las líneas que crecen)
    uint8_t durf;                               // dur filtrado: lo que dura cada zoom (los pasos no son regulares)
    uint8_t ult_j;                              // juego de planos de la última publicación
    uint8_t ncrecen[2];
    Crece crece[2][CRECEN];
} Menu;
// escena.c: la caché de los objetos (sin nivel no se usa). Con su alineación de verdad (una estructura): como uint8_t[]
// a secas el compilador accede a M byte a byte, y la interrupción de imagen leía M.pub a medio escribir (un DMA con
// origen y largo de basura tapaba toda la VRAM).
extern uint8_t H[] __attribute__((aligned(2)));
#define M (*(Menu*)H)
_Static_assert(sizeof(Menu) <= 1728, "no cabe en la caché de los objetos");
_Static_assert(sizeof(Crece) == 54, "Crece: antes va en el byte de relleno");

uint8_t menu_activo;
// H guarda lo de los menús (1) o es la caché de los objetos del nivel (0). Mientras hay nivel no se lee ni se escribe M.
static uint8_t m_valida;
static void tomar_h(void) {
    if (m_valida) return;
    uint16_t* w = (uint16_t*)&M;
    for (uint16_t i = 0; i < sizeof(Menu) / 2; ++i) w[i] = 0;
    m_valida = 1;
    escena_soltar();                            // la caché de los objetos ya no vale: el nivel se volverá a cargar
}

static inline uint16_t vdp_tomar(void) {
    uint16_t sr;
    __asm__ volatile("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr) : : "memory");
    return sr;
}
static inline void vdp_soltar(uint16_t sr) { __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "memory"); }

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

static void vram_cero(uint16_t vram, uint16_t largos) {
    VDP_CTRL32 = CMD_VRAM_W(vram);
    while (largos--) VDP_DATA32 = 0;
}

// ---- apuntar (hilo del juego, desde los enganches) -------------------------------------------------------------

static Pantalla* pantalla(uint32_t clave) {
    tomar_h();
    clave &= 0xFFFFFF;
    for (int i = 0; i < 2; ++i)
        if (M.pant[i].clave == clave) return &M.pant[i];
    // una libre; si no, la que no espera a verse
    Pantalla* p = !M.pant[0].clave ? &M.pant[0] : !M.pant[1].clave ? &M.pant[1] :
                  M.pub == &M.pant[1] ? &M.pant[0] : &M.pant[1];
    p->clave = clave;
    p->usada = 0;
    p->logo = p->nl = p->np = 0;
    return p;
}
static inline Pantalla* actual(void) { return pantalla(VAR32(0x406)); }
static void vaciar(Pantalla* p) {
    p->usada = 1;
    p->logo = p->nl = p->np = 0;
}

// $7EB6: borra la pantalla oculta.
void menu_borrar(void) { vaciar(actual()); }
// $6BC8/$6BCE: borra las dos.
static void publicar(Pantalla* p);
void menu_borrar_dos(void) {
    for (int i = 0; i < 2; ++i) M.pant[i].clave = 0;
    vaciar(pantalla(0x4C700));
    vaciar(pantalla(0x44000));
    publicar(actual());                         // la que se ve también queda en negro, sin esperar al cambio
}
// $8FA4: copia la pantalla a1 en la a0.
void menu_copiar(uint32_t dst, uint32_t src) {
    Pantalla* s = pantalla(src);
    Pantalla* d = pantalla(dst);
    if (s == d) return;
    uint32_t k = d->clave;
    const uint16_t* a = (const uint16_t*)s;
    uint16_t* b = (uint16_t*)d;
    for (uint16_t i = 0; i < sizeof(Pantalla) / 2; ++i) b[i] = a[i];
    d->clave = k;
}

// $7DE6 (logotipo entero) y $8092 (reducido: a0 imagen, d0-d3 posición y tamaño, zoom en $7DDA).
void menu_logo(uint32_t z) {
    Pantalla* p = actual();
    p->usada = 1;
    if (z >= 1 && z <= 16) p->logo = (uint8_t)z;
}
void menu_reducida(uint32_t a0, uint32_t d0, uint32_t d1, uint32_t d2, uint32_t d3) {
    (void)d0; (void)d1; (void)d2; (void)d3;
    int16_t z = OPERANDO16(0x809E);
    // (enganche en $80A6: d0-d1 ya son la esquina; el juego solo reduce el logotipo, en -112,-80 del centro)
    if ((a0 & 0xFFFFFF) == 0xC966 && (int16_t)d2 == 207 && (int16_t)d3 == 53)
        menu_logo((uint32_t)z);
    else
        actual()->usada = 1;
}

// Puntos a la derecha para centrar una línea de 20 letras (entera): en la rejilla de 16 puntos del juego, un texto con
// un número impar de letras queda 8 a la izquierda. (Las reducidas, en proporción.)
static int centrar(const uint8_t* g) {
    int a = 0, b = 19;
    uint8_t izq = menu_mapa22['>'], der = menu_mapa22['<'];     // (sin contar el cursor)
    while (a < 20 && (!g[a] || g[a] == izq)) ++a;
    while (b > a && (!g[b] || g[b] == der)) --b;
    return (a + b) & 1 ? 0 : 8;
}

static Linea* linea_nueva(Pantalla* p) {
    p->usada = 1;
    return p->nl < LINEAS ? &p->l[p->nl++] : 0;
}

// $7F12: línea a1 de 20 caracteres de 16x22 en y = [$7DDC] - 8; $7F64 con zoom < 16: reducida.
void menu_texto(const uint8_t* s) {
    Linea* l = linea_nueva(actual());
    if (!l) return;
    l->y = (int16_t)(OPERANDO16(0x7F18) - 8);
    l->letra = 0;
    l->z = 16;
    l->n = 20;
    for (int i = 0; i < 20; ++i) l->g[i] = menu_mapa22[s[i]];
    l->x = (int16_t)centrar(l->g);
}
void menu_texto_zoom(const uint8_t* s) {
    int16_t z = OPERANDO16(0x7F76);
    if (z >= 16) return;                        // entera: la apunta $7F12
    if (z <= 0) { actual()->usada = 1; return; }
    // Créditos ($82AA): al pasar de la fase con el nombre a la del título que se va, el mismo paso dibuja el título
    // entero ($82C0) y, sin borrar, el de zoom 15 encima (con OR): en el Amiga salen las dos mezcladas una imagen. Aquí
    // la reducida ocupa el sitio de la entera del mismo texto.
    Pantalla* p = actual();
    Linea* l = 0;
    for (int i = 0; i < p->nl && !l; ++i) {
        Linea* e = &p->l[i];
        if (e->letra || e->z != 16) continue;
        int igual = 1;
        for (int k = 0; k < 20 && igual; ++k) igual = e->g[k] == menu_mapa22[s[k]];
        if (igual) l = e;
    }
    if (!l) l = linea_nueva(p);
    if (!l) return;
    l->x = (int16_t)(160 - 10 * z);
    l->y = (int16_t)((uint16_t)(2 * OPERANDO16(0x7F7A) - z) >> 1);
    l->letra = 0;
    l->z = (uint8_t)z;
    l->n = 20;
    for (int i = 0; i < 20; ++i) l->g[i] = menu_mapa22[s[i]];
}
// $8B6A: 15 caracteres de 16x16 desde a0 en la posición a1 de la pantalla.
void menu_fila16(const uint8_t* s, uint32_t pos) {
    Linea* l = linea_nueva(actual());
    if (!l) return;
    uint32_t o = (pos - VAR32(0x406)) & 0xFFFF;
    l->y = (int16_t)(o / 160);
    l->x = (int16_t)((o % 160) * 8 + 8);         // (centradas: el juego las pone 8 a la izquierda)
    l->letra = 1;
    l->z = 16;
    l->n = 15;
    for (int i = 0; i < 15; ++i) l->g[i] = s[i] == ' ' ? 0 : menu_mapa16[s[i]];
}
// $85A4: estrella en (d0, d1) con profundidad d2.
void menu_punto(uint32_t x, uint32_t y, uint32_t z) {
    Pantalla* p = actual();
    p->usada = 1;
    (void)x; (void)y; (void)z;
    p->np = 1;
}

// ---- entrar y salir --------------------------------------------------------------------------------------------

// ---- estrellas ------------------------------------------------------------------------------------------------

static uint16_t azar(void) {                    // xorshift de 16 bits
    uint16_t a = M.azar;
    a ^= (uint16_t)(a << 7);
    a ^= (uint16_t)(a >> 9);
    a ^= (uint16_t)(a << 8);
    return M.azar = a;
}
static inline uint16_t divu(uint32_t a, uint16_t b) {
    __asm__("divu.w %1,%0" : "+d"(a) : "d"(b) : "cc");
    return (uint16_t)a;
}
static inline uint8_t es_pal(void) { return (*(volatile uint8_t*)0xA10001 & 0x40) != 0; }

// 2^24 / z para z de $3FF a $1FFF (la división costaba unos 140 ciclos por estrella y por imagen).
extern const uint16_t estrella_inv[0x2000 - 0x3FF];
__asm__(".section .rodata\n.balign 2\nestrella_inv:\n.set zz,0x3FF\n.rept 0x2000-0x3FF\n.word 0x1000000/zz\n"
        ".set zz,zz+1\n.endr\n.text");

// Una estrella nueva lejos ($1FFF), en una dirección al azar (a esa distancia cae a menos de 64 píxeles del centro).
static void estrella_nacer(Estrella* e) {
    e->x = (int16_t)azar();
    e->y = (int16_t)azar();
    e->z8 = 0x1FFF * 8;
}

// Avanza una imagen y calcula dónde se ven. El juego baja z $200 por paso (16,67 pasos por segundo): $200 / 3 por
// imagen en PAL, $200 * 50 / 3 / 60 en NTSC. z8 lleva 3 bits de fracción.
static void estrellas_mover(void) {
    uint16_t dz = es_pal() ? 0x200 * 8 / 3 : 0x200 * 8 * 50 / 180;
    for (int i = 0; i < ESTRELLAS; ++i) {
        Estrella* e = &M.est[i];
        Punto* q = &M.punto[i];
        for (int intento = 0; intento < 2; ++intento) {
            // el juego: z de $1FFF a $3FF y nace otra (z - $200 <= $200); aquí lo mismo, de imagen en imagen
            if (e->z8 < 0x3FF * 8 + dz) estrella_nacer(e);
            else e->z8 = (uint16_t)(e->z8 - dz);
            uint16_t z = e->z8 >> 3;
            uint16_t r = estrella_inv[z - 0x3FF];               // 2^24 / z: 2048-16400 ($8588: asl.l #4, divs)
            int16_t px = (int16_t)(160 + (int16_t)(((int32_t)e->x * (int16_t)r) >> 20));
            int16_t py = (int16_t)(112 + (int16_t)(((int32_t)e->y * (int16_t)r) >> 20));
            if ((uint16_t)px < 320 && (uint16_t)py < 224) {
                q->x = (uint16_t)px;
                q->y = (uint8_t)py;
                q->c = menu_color_estrella[(z >> 10) & 7];
                break;
            }
            e->z8 = 0;                                          // fuera de la pantalla: otra
        }
    }
}

// Al entrar: repartidas en profundidad, como si llevaran rato.
static void estrellas_iniciar(void) {
    if (!M.azar) M.azar = 0x2A2A;
    for (int i = 0; i < ESTRELLAS; ++i) {
        estrella_nacer(&M.est[i]);
        M.est[i].z8 = (uint16_t)(0x3FF * 8 + 8 + (uint16_t)(((uint32_t)azar() * (0x1C00 * 8 - 16)) >> 16));
    }
    estrellas_mover();
}

// Al principio del vblank: las estrellas en la tabla de sprites que se ve, detrás de sus letras (la última letra ya
// enlaza con la primera estrella). Las que no se ven (color 0) van arriba, fuera de la pantalla.
static void estrellas_tabla(void) {
    int j = M.juego;
    if (!M.con_estrellas[j]) return;
    int n0 = M.nspr[j];
    int n = ESTRELLAS < 80 - n0 ? ESTRELLAS : 80 - n0;
    if (n <= 0) return;
    VDP_CTRL32 = CMD_VRAM_W(base_sat[j] + n0 * 8);
    // por estrella: (y + 128, o 0 si no se ve) << 16 | enlace; (CPUNTO - 1 + color) << 16 | x + 128. La última
    // enlaza con 0. Unos 120 ciclos por estrella (el bucle en C, unos 200).
    const Punto* q = M.punto;
    uint16_t enlace = (uint16_t)(n0 + 1);
    uint16_t cuenta = (uint16_t)(n - 2);
    if (n > 1) {
        uint32_t t0, t1, t2;
        __asm__ volatile(
            "lea 0xC00000,%%a1\n"
            "1:\n"
            "moveq #0,%3\n moveq #0,%4\n"
            "move.w (%0)+,%5\n"                // x
            "move.b (%0)+,%3\n"                // y
            "move.b (%0)+,%4\n"                // color
            "bne.s 2f\n"
            "moveq #0,%3\n moveq #1,%4\n"     // no se ve: y = 0
            "bra.s 3f\n"
            "2: add.w #128,%3\n"
            "3: swap %3\n move.w %1,%3\n move.l %3,(%%a1)\n"
            "add.w %6,%4\n swap %4\n add.w #128,%5\n move.w %5,%4\n move.l %4,(%%a1)\n"
            "addq.w #1,%1\n"
            "dbra %2,1b\n"
            : "+a"(q), "+d"(enlace), "+d"(cuenta), "=&d"(t0), "=&d"(t1), "=&d"(t2)
            : "d"((uint16_t)(CPUNTO - 1)) : "a1", "cc", "memory");
    }
    VDP_DATA32 = (uint32_t)(q->c ? q->y + 128 : 0) << 16;
    VDP_DATA32 = (uint32_t)(CPUNTO - 1 + (q->c ? q->c : 1)) << 16 | (uint16_t)(q->x + 128);
}

uint8_t menu_apagada;                           // pantalla apagada desde que se sale hasta la primera imagen del juego
static inline uint8_t reg1(int encendida) {
    return (uint8_t)((encendida ? 0x74 : 0x34) | (*(volatile uint8_t*)0xA10001 & 0x40 ? 0x08 : 0));
}
static void entrar(void) {
    uint16_t sr = vdp_tomar();
    escena_soltar();
    vdp_reg(0x01, reg1(0));                     // pantalla apagada: DMA rápido
    vdp_reg(0x12, 0x00);                        // sin ventana
    vram_cero(0, 8);
    dma(C22 * 32, menu_letras22, (uint32_t)menu_cuentas[0] * 6 * 16);
    dma(C22S(0) * 32, menu_letras22s, 21 * 6 * 16);
    dma((uint16_t)(C22S(21) * 32), menu_letras22s + 21 * 6 * 32, (uint32_t)(menu_cuentas[0] - 21) * 6 * 16);
    dma(C16 * 32, menu_letras16, (uint32_t)menu_cuentas[1] * 4 * 16);
    dma(CPUNTO * 32, menu_puntos, 15 * 16);
    for (int j = 0; j < 2; ++j) {
        vram_cero(base_a[j], 1024);
        vram_cero(base_b[j], 1024);
        vram_cero(base_sat[j], 2);
        for (int k = 0; k < 2; ++k)
            for (int r = 0; r < 32; ++r) M.firma[j][k][r] = 0;
    }
    vdp_reg(0x02, base_a[0] >> 10);
    vdp_reg(0x04, base_b[0] >> 13);
    vdp_reg(0x05, base_sat[0] >> 9);
    VDP_CTRL32 = CMD_VSRAM_W(0);
    VDP_DATA32 = 0;
    M.juego = 0;
    M.nspr[0] = M.nspr[1] = 0;
    M.logo_vram[0] = M.logo_vram[1] = 0;
    M.listo = 0;
    M.pub = 0;
    M.con_estrellas[0] = M.con_estrellas[1] = 0;
    M.ncrecen[0] = M.ncrecen[1] = 0;
    M.ult = 0;
    estrellas_iniciar();
    menu_activo = 1;
    menu_apagada = 0;
    vdp_reg(0x01, reg1(1));
    vdp_soltar(sr);
}

// Al volver al juego (escena.c, antes de cargar el nivel): los registros del juego.
void menu_encender(void) {
    if (!menu_apagada) return;
    menu_apagada = 0;
    vdp_reg(0x01, reg1(1));
}

// Al volver al juego (escena.c, antes de cargar el nivel): los registros del juego. En el Amiga la pantalla del menú
// se sigue viendo hasta el primer cambio de pantallas del juego; aquí sus celdas se pisan al cargar el nivel, así que
// la pantalla se apaga hasta que la interrupción ponga la primera escena del juego.
void menu_salir(void) {
    m_valida = 0;                               // el nivel que se carga ahora usa H
    if (!menu_activo) return;
    menu_activo = 0;
    menu_apagada = 1;
    vdp_reg(0x01, reg1(0));
    vdp_reg(0x02, VRAM_PLANE_A >> 10);
    vdp_reg(0x04, VRAM_PLANE_B >> 13);
    vdp_reg(0x05, VRAM_SPRITES >> 9);
    vdp_reg(0x12, 0x80 | 24);
}

// El juego dibuja un paso ($17D6): lo apuntado en las pantallas ya no se ve.
void menu_juego(void) {
    if (m_valida) M.pant[0].usada = M.pant[1].usada = 0;
}

// ---- publicar (hilo del juego, en el cambio de pantallas) ------------------------------------------------------

typedef struct { int8_t vs; uint8_t libre[32]; } Plano;

static inline uint16_t entrada_letra(const Linea* l, int g, int col, int fila) {
    if (l->letra) return (uint16_t)(0x8000 | (C16 + g * 4 + col * 2 + fila));
    int c = col * 3 + fila;
    return (uint16_t)(0x8000 | menu_linea22[g * 6 + c] << 13 | (C22S(g) + c));
}

// Plano (0 A, 1 B) de cada línea entera (2 = sprites) y fila de celdas de arriba.
static void repartir(const Pantalla* p, uint8_t* donde, uint8_t* fila0, Plano* pl) {
    for (int k = 0; k < 2; ++k) {
        pl[k].vs = -1;
        for (int r = 0; r < 32; ++r) pl[k].libre[r] = 1;
    }
    if (p->logo) {
        const LogoInfo* li = &menu_logo_info[p->logo - 1];
        pl[0].vs = 0;
        for (int r = 0; r < li->filas; ++r) pl[0].libre[li->fila + r] = 0;
    }
    for (int i = 0; i < p->nl; ++i) {
        const Linea* l = &p->l[i];
        donde[i] = 2;
        if (l->z != 16 || l->y < 0 || l->y >= 200) continue;
        int alto = l->letra ? 2 : 3;
        int8_t vs = (int8_t)((-l->y) & 7);
        int r0 = (l->y + vs) >> 3;
        for (int k = 0; k < 2; ++k) {
            if (pl[k].vs >= 0 && pl[k].vs != vs) continue;
            int ok = 1;
            for (int r = 0; r < alto; ++r) ok &= pl[k].libre[(r0 + r) & 31];
            if (!ok) continue;
            for (int r = 0; r < alto; ++r) pl[k].libre[(r0 + r) & 31] = 0;
            pl[k].vs = vs;
            donde[i] = (uint8_t)k;
            fila0[i] = (uint8_t)r0;
            break;
        }
    }
}

// Firma de una línea (sitio, tipo y letras): con ella y la fila de la línea sale la de cada fila de los planos sin
// construir sus 40 entradas, que solo se construyen y escriben si la firma de la fila cambia.
static uint32_t firma_linea(const Linea* l) {
    uint32_t s = (uint32_t)(uint16_t)l->x * 0x9E37u + l->letra * 0x51u + l->n;
    for (int q = 0; q < l->n; ++q) s = ((s << 5) | (s >> 27)) + l->g[q] + 0x3Bu;
    return s;
}
static void escribir_planos(const Pantalla* p, int j) {
    uint8_t donde[LINEAS], fila0[LINEAS];
    Plano pl[2];
    repartir(p, donde, fila0, pl);
    uint32_t fl[LINEAS];
    for (int i = 0; i < p->nl; ++i) fl[i] = donde[i] < 2 ? firma_linea(&p->l[i]) : 0;
    uint16_t e[40];
    for (int k = 0; k < 2; ++k) {
        M.vs[k] = (uint8_t)(pl[k].vs < 0 ? 0 : pl[k].vs);
        uint16_t base = k ? base_b[j] : base_a[j];
        for (int r = 0; r < 32; ++r) {
            uint16_t firma = 0;
            if (!pl[k].libre[r]) {
                uint32_t s = 0x1234u + (uint32_t)r * 0x101u;
                if (!k && p->logo) s += (uint32_t)p->logo * 0x7F4Au;
                for (int i = 0; i < p->nl; ++i) {
                    if (donde[i] != k) continue;
                    int fr = (r - fila0[i]) & 31;
                    if (fr >= (p->l[i].letra ? 2 : 3)) continue;
                    s = ((s << 7) | (s >> 25)) ^ (fl[i] + (uint32_t)fr * 0x3C6Fu);
                }
                firma = (uint16_t)((s ^ (s >> 16)) | 1);
                if (firma == M.firma[j][k][r]) continue;
                for (int c = 0; c < 40; ++c) e[c] = 0;
                if (!k && p->logo) {
                    const LogoInfo* li = &menu_logo_info[p->logo - 1];
                    if (r >= li->fila && r < li->fila + li->filas) {
                        const uint16_t* s = menu_logo_entradas + li->ent0 + (r - li->fila) * li->cols;
                        for (int c = 0; c < li->cols; ++c)
                            if (s[c]) e[li->col + c] = (uint16_t)(0x8000 + CLOGO(j) - 1 + s[c]);   // (con su paleta)
                    }
                }
                for (int i = 0; i < p->nl; ++i) {
                    if (donde[i] != k) continue;
                    const Linea* l = &p->l[i];
                    int fr = (r - fila0[i]) & 31;
                    if (fr >= (l->letra ? 2 : 3)) continue;
                    int c0 = l->x >> 3;
                    for (int q = 0; q < l->n; ++q) {
                        if (!l->g[q]) continue;
                        int c = c0 + 2 * q;
                        if (c >= 0 && c < 40) e[c] = entrada_letra(l, l->g[q] - 1, 0, fr);
                        if (c + 1 >= 0 && c + 1 < 40) e[c + 1] = entrada_letra(l, l->g[q] - 1, 1, fr);
                    }
                }
            }
            if (firma == M.firma[j][k][r]) continue;
            M.firma[j][k][r] = firma;
            uint16_t sr = vdp_tomar();
            VDP_CTRL32 = CMD_VRAM_W(base + r * 128);
            if (!firma)
                for (int c = 0; c < 20; ++c) VDP_DATA32 = 0;
            else
                for (int c = 0; c < 40; ++c) VDP_DATA = e[c];
            vdp_soltar(sr);
        }
    }
    // las líneas que no han cabido en los planos van con las reducidas (sprites)
    for (int i = 0; i < p->nl; ++i)
        if (donde[i] == 2 && p->l[i].z == 16) ((Linea*)&p->l[i])->z = 17;   // 17: entera en sprites
}

// Líneas que baja la pantalla: las 200 del Amiga van en el centro de las 224; los menús (sin logotipo, solo líneas
// enteras desde la 4 y con sitio debajo) quedaban pegados arriba y bajan más, todos lo mismo. Su título (SELECT) crece
// solo, del centro a la línea 4, y mengua al revés: la bajada va con su zoom, para que llegue justo a su sitio. El de
// las puntuaciones (HIGH SCORE) hace el mismo camino, pero su pantalla llena las 200 líneas y no baja más.
#define BAJA 12
#define BAJA_MENU 31
static uint8_t bajar(const Pantalla* p) {
    int y0 = 200, y1 = 0;
    if (p->logo) return BAJA;
    for (int i = 0; i < p->nl; ++i) {
        const Linea* l = &p->l[i];
        if (l->letra) return BAJA;
        if (l->g[5] == menu_mapa22['H'] && l->g[6] == menu_mapa22['I'] && l->g[7] == menu_mapa22['G']) return BAJA;
        if (l->z < 16) {
            // (el juego pone el centro en 100 + (destino - 100) * z / 16: con destino 12, 100 - 5,5z; los otros, 80 o 100)
            if (p->nl != 1 || 2 * l->y + l->z > 203 - 11 * l->z) return BAJA;
            return (uint8_t)(BAJA + ((BAJA_MENU - BAJA) * l->z + 8) / 16);
        }
        if (l->y < y0) y0 = l->y;
        if (l->y + 22 > y1) y1 = l->y + 22;
    }
    return y0 == 4 && y1 <= 170 ? BAJA_MENU : BAJA;
}

static uint8_t spr_dy;                          // lo que bajan los que se escriben (publicar)
static int8_t dy_dif;                           // y lo que bajan más que los de la publicación anterior (M.ult)
static uint16_t spr_tam;                        // tamaño del último sprite escrito (para cerrar la lista)
static void spr(uint16_t sat, int n, int y, uint16_t tam, uint16_t attr, int x) {
    uint16_t sr = vdp_tomar();
    VDP_CTRL32 = CMD_VRAM_W(sat + n * 8);
    VDP_DATA = (uint16_t)(y + 128 + spr_dy);
    VDP_DATA = (uint16_t)(tam << 8 | (n + 1));
    VDP_DATA = attr;
    VDP_DATA = (uint16_t)(x + 128);
    vdp_soltar(sr);
    spr_tam = tam;
}

// Tabla de sprites del juego j: letras (encima: primero) y estrellas (prioridad baja: detrás de los planos).
// Devuelve cuántos; las letras reducidas toman sus celdas desde CZOOM en este orden (el vblank copia sus patrones).
static int8_t cambio_zoom(const Pantalla* p, const Linea* l, int z, int16_t* dyc);
static int continua(const Linea* l);
static inline uint8_t celdas_zoom(int z) {
    const ZoomInfo* zi = &menu_zoom_info[(z > 15 ? 15 : z) - 1];
    return (uint8_t)(zi->cw * zi->ch);
}
// Ranura de cada carácter de la línea: sus letras distintas, en el orden en que salen (cada una se sube una vez).
static uint8_t ranuras(const uint8_t* g, int n, uint8_t* ranura, uint8_t* dist) {
    uint8_t nd = 0;
    for (int q = 0; q < 20; ++q) {
        ranura[q] = 0xFF;
        if (q >= n || !g[q]) continue;
        uint8_t r = 0;
        while (r < nd && dist[r] != g[q]) ++r;
        if (r == nd) dist[nd++] = g[q];
        ranura[q] = r;
    }
    return nd;
}
static int sprites(const Pantalla* p, int j) {
    uint16_t sat = base_sat[j];
    int n = 0;
    M.ncrecen[j] = 0;
    uint16_t celda = CZOOM(j);
    for (int i = 0; i < p->nl && n < 80; ++i) {
        Linea* l = (Linea*)&p->l[i];            // (paso, ns y zc: para patrones_zoom)
        if (l->z == 16) continue;
        // reducida (z < 16) o entera que llega creciendo (18): ¿crece o mengua desde la pantalla anterior? Entonces
        // se mueve en cada imagen (zoom_imagen), con sitio para las celdas de los zooms por los que pasa
        int zt = l->z >= 18 ? 16 : l->z;
        int sigue = l->z == 19 ? continua(l) : -1;
        int8_t dz = 0;
        int16_t dyc = 0;
        uint8_t paso = 0;
        if (l->z != 17 && l->y < 200) {
            dz = sigue >= 0 ? 1 : cambio_zoom(p, l, zt, &dyc);
            int zs = zt - dz;
            if (zs < 1 || zs > 16 || !M.dur || M.ncrecen[j] >= CRECEN) dz = 0;
            uint8_t rr0[20], dd0[20];
            if (ranuras(l->g, l->n, rr0, dd0) > DIST_MAX) dz = 0;
            paso = celdas_zoom(dz > 0 ? zt + 1 : dz < 0 ? zs : zt);
            int nd = ranuras(l->g, l->n, rr0, dd0);
            if (dz && celda + nd * paso > CZOOM(j) + ZOOM_MAX) { dz = 0; paso = celdas_zoom(zt); }
            if (celda + nd * paso > CZOOM(j) + ZOOM_MAX) paso = 0;   // no caben sus celdas: sin sprites
        }
        if (l->z == 17 || (l->z >= 18 && !dz)) {   // entera, en sprites
            for (int q = 0; q < l->n && n < 80; ++q) {
                if (!l->g[q]) continue;
                int g = l->g[q] - 1;
                spr(sat, n++, l->y, l->letra ? 0x05 : 0x06, (uint16_t)(0x8000 | (l->letra ? C16 + g * 4 : C22 + g * 6)),
                    l->x + 16 * q);
            }
            continue;
        }
        if (l->y >= 200) continue;
        int zs = zt - dz;                       // el zoom con que empieza (dz = 0: el del paso)
        l->paso = paso;
        l->zc = (uint8_t)(zs < 16 ? zs : 0);    // patrones_zoom sube este; 0 = las celdas de las enteras
        uint16_t tam = 0x06;
        if (zs < 16) {
            const ZoomInfo* zi = &menu_zoom_info[zs - 1];
            tam = (uint16_t)((zi->cw - 1) << 2 | (zi->ch - 1));
        }
        uint8_t s0 = (uint8_t)n;
        uint8_t rr[20], dd[20];
        uint8_t nd = ranuras(l->g, l->n, rr, dd);
        if (!paso) continue;
        for (int q = 0; q < l->n && n < 80; ++q) {
            if (rr[q] == 0xFF) continue;
            uint16_t patron = zs < 16 ? (uint16_t)(celda + rr[q] * paso) : (uint16_t)(C22 + (l->g[q] - 1) * 6);
            spr(sat, n++, (2 * l->y + zt - dyc - zs) >> 1, tam, (uint16_t)(0x8000 | patron),
                160 - 10 * zs + zs * q + ((centrar(l->g) * zs) >> 4));
            ++l->ns;
        }
        if (dz && l->ns) {
            Crece* c = &M.crece[j][M.ncrecen[j]++];
            c->yc2 = (int16_t)(2 * l->y + zt - dyc);   // el de la anterior: de ahí sale
            c->dyz = (int16_t)(dyc * 256 / dz);
            c->c0 = celda;
            c->z = (uint8_t)zt;
            c->l = (uint8_t)(zs < 16 ? zs : 16);
            c->paso = paso;
            c->s0 = s0;
            c->ns = l->ns;
            c->dz = dz;
            c->dur = M.durf;
            c->zv = -1;
            c->de = -1;
            c->nd = nd;
            for (int q = 0; q < 20; ++q) c->ranura[q] = rr[q];
            for (int q = 0; q < nd; ++q) c->dist[q] = dd[q];
            c->antes = 0;
            if (sigue >= 0) {                   // la misma recta que la anterior, desde donde va
                const Crece* a = &M.crece[M.ult_j][sigue];
                c->yc2 = (int16_t)(a->yc2 - 2 * dy_dif);
                c->dyz = a->dyz;
                c->dur = a->dur;
                c->antes = (uint8_t)(a->antes + M.dur > 255 ? 255 : a->antes + M.dur);
                c->de = (int8_t)sigue;
                celda = (uint16_t)(celda + nd * paso);
                continue;
            }
            // la misma línea en la pantalla anterior, si también crecía (zoom_imagen sigue desde donde se veía)
            if (M.ult_j != j)
                for (int k = 0; k < M.ncrecen[M.ult_j]; ++k) {
                    const Crece* a = &M.crece[M.ult_j][k];
                    int16_t dy = (int16_t)(a->yc2 + a->dyz * a->dz / 256 - 2 * dy_dif - c->yc2);
                    if (a->z != zs || a->dz != dz || dy < -2 || dy > 2) continue;
                    int q = 0;
                    while (q < 20 && a->ranura[q] == c->ranura[q] &&
                           (c->ranura[q] == 0xFF || a->dist[a->ranura[q]] == c->dist[c->ranura[q]])) ++q;
                    if (q == 20) { c->de = (int8_t)k; break; }
                }
        }
        celda = (uint16_t)(celda + nd * paso);
    }
    M.con_estrellas[j] = p->np && n < 80;
    if (M.con_estrellas[j]) return n;           // la última enlaza con la primera estrella (estrellas_tabla)
    uint16_t sr = vdp_tomar();
    VDP_CTRL32 = CMD_VRAM_W(sat + (n ? n - 1 : 0) * 8 + 2);   // el último acaba la lista
    VDP_DATA = n ? (uint16_t)(spr_tam << 8) : 0;
    if (!n) { VDP_CTRL32 = CMD_VRAM_W(sat); VDP_DATA = 0; }
    vdp_soltar(sr);
    return n;
}

// Patrones de las letras reducidas de la pantalla publicada en el juego j, en el orden de sprites() (en el vblank).
// Las celdas de las letras distintas dist[0..nd-1] en el zoom z, paso celdas cada una desde celda.
/* Copia n celdas (32 bytes cada una) al puerto de datos del VDP: 8 move.l (a0)+,(a1) por celda, ~21 ciclos por palabra
 * larga frente a los 48 del bucle que genera el compilador. */
static void celdas_copiar(const uint32_t* o, uint16_t n) {
    if (!n) return;
    const uint32_t* a0 = o;
    uint16_t d0 = (uint16_t)(n - 1);
    __asm__ volatile(
        "lea 0xC00000,%%a1\n"
        "1:\n"
        "move.l (%0)+,(%%a1)\n move.l (%0)+,(%%a1)\n move.l (%0)+,(%%a1)\n move.l (%0)+,(%%a1)\n"
        "move.l (%0)+,(%%a1)\n move.l (%0)+,(%%a1)\n move.l (%0)+,(%%a1)\n move.l (%0)+,(%%a1)\n"
        "dbra %1,1b\n"
        : "+a"(a0), "+d"(d0) : : "a1", "memory");
}

static void letras_subir(uint16_t celda, uint8_t paso, const uint8_t* dist, int nd, int z) {
    const ZoomInfo* zi = &menu_zoom_info[z - 1];
    uint16_t ncel = (uint16_t)(zi->cw * zi->ch);
    for (int r = 0; r < nd; ++r) {
        const uint32_t* o = (const uint32_t*)(menu_zoom + zi->off + (uint32_t)(uint16_t)((dist[r] - 1) * ncel) * 32);
        VDP_CTRL32 = CMD_VRAM_W((uint16_t)(celda * 32));
        celdas_copiar(o, ncel);
        celda = (uint16_t)(celda + paso);
    }
}
// (las celdas, en el orden de sprites(): cada línea con paso toma las de sus letras distintas)
static void patrones_zoom(const Pantalla* p, int j) {
    uint16_t celda = CZOOM(j);
    for (int i = 0; i < p->nl; ++i) {
        const Linea* l = &p->l[i];
        if (!l->paso) continue;
        uint8_t rr[20], dd[20];
        int nd = ranuras(l->g, l->n, rr, dd);
        if (l->zc && l->ns) letras_subir(celda, l->paso, dd, nd, l->zc);
        celda = (uint16_t)(celda + nd * l->paso);
    }
}

// Línea entera (z 16) que en la publicación anterior aún crecía hacia 16 y no había llegado (el zoom que se ve va un
// paso por detrás): la que crecía (índice en M.crece[M.ult_j]), o -1. Así no salta al tamaño entero: sigue su recta.
static int continua(const Linea* l) {
    if (l->letra || !M.ult) return -1;
    uint8_t rr[20], dd[20];
    if (ranuras(l->g, l->n, rr, dd) > DIST_MAX) return -1;
    int16_t c2 = (int16_t)(2 * l->y + 16 + 2 * dy_dif);
    for (int k = 0; k < M.ncrecen[M.ult_j]; ++k) {
        const Crece* a = &M.crece[M.ult_j][k];
        if (a->z != 16 || a->dz <= 0 || a->zv < 0 || a->zv >= 16 * 16) continue;
        int16_t dy = (int16_t)(a->yc2 + a->dyz * a->dz / 256 - c2);
        if (dy < -2 || dy > 2) continue;
        int q = 0;
        while (q < 20 && a->ranura[q] == rr[q] && (rr[q] == 0xFF || a->dist[a->ranura[q]] == dd[rr[q]])) ++q;
        if (q == 20) return k;
    }
    return -1;
}

// Zoom z de la línea l de la pantalla que se publica menos el de la misma línea (las mismas letras; si hay varias,
// la de centro más cercano) en la anterior publicada, y cuánto se ha movido su centro (dyc, en 2y + z); 0 si no
// estaba o el salto es raro. Las dos, en líneas de la pantalla de verdad (no bajan lo mismo: dy_dif).
static int8_t cambio_zoom(const Pantalla* p, const Linea* l, int z, int16_t* dyc) {
    const Pantalla* a = M.ult;
    *dyc = 0;
    if (!a || a == p || l->letra) return 0;
    int16_t c = (int16_t)(2 * l->y + z + 2 * dy_dif);
    int mejor = 0x7FFF;
    int8_t dz = 0;
    for (int i = 0; i < a->nl; ++i) {
        const Linea* e = &a->l[i];
        if (e->letra || e->z > 16 || e->n != l->n) continue;
        int16_t d = (int16_t)(c - (2 * e->y + e->z));
        int ad = d < 0 ? -d : d;
        if (ad > 64 || ad >= mejor) continue;
        int k = 0;
        while (k < l->n && e->g[k] == l->g[k]) ++k;
        if (k < l->n) continue;
        int v = z - e->z;
        mejor = ad;
        dz = (int8_t)(v >= -3 && v <= 3 ? v : 0);
        *dyc = dz ? d : 0;
    }
    return dz;
}

// En cada imagen, al principio del vblank: las líneas que crecen o menguan del juego que se ve. El juego cambia el
// zoom una vez por paso (en los menús, unas 5,7 imágenes, no siempre las mismas); aquí la línea va del zoom de la
// pantalla anterior (zs) al de esta (z) en lo que duró el paso (dur, entre las dos publicaciones), desde una imagen
// después de su publicación: un paso de retraso, sin adivinar el siguiente. Como los pasos no duran siempre lo
// mismo, el zoom que se ve (zv) no salta a esa recta: avanza lo de una imagen y se le acerca un cuarto de lo que le
// falta, sin volver atrás y sin pasarse más de medio zoom; al cambiar de pantalla sigue desde donde estaba. Las
// letras son las del juego en cada zoom entero (el ancho en píxeles es el zoom); su sitio, el del zoom
// fraccionario. Sus celdas se suben al cambiar de zoom entero (antes que nada en el vblank: se ven con la tabla de
// sprites nueva).
static int zoom_imagen(void) {
    int d = M.juego;
    int nc = M.ncrecen[d];
    int subio = 0;
    if (!nc) return 0;
    int16_t t0 = (int16_t)(reloj_imagen() - M.sello[d]) - (es_pal() ? 6 : 5);
    if (t0 < 0) t0 = 0;
    uint16_t sat = base_sat[d];
    int n0 = M.nspr[d];
    for (int i = 0; i < nc; ++i) {
        Crece* c = &M.crece[d][i];
        int16_t zs = (int16_t)((c->z - c->dz) * 16), ze = (int16_t)(c->z * 16);
        uint16_t ta = (uint16_t)(t0 + c->antes);
        uint16_t t = ta < c->dur ? ta : c->dur;
        int16_t obj = (int16_t)(zs + c->dz * (int16_t)divu((uint32_t)t * 16 + (c->dur >> 1), c->dur));   // 1/16
        int16_t zv = c->zv;
        if (zv < 0 && c->de >= 0) zv = M.crece[d ^ 1][c->de].zv;   // primera imagen: sigue a la anterior
        if (zv < 0) zv = obj;
        else {
            int16_t paso = (int16_t)(c->dz * (int16_t)divu((uint32_t)(es_pal() ? 6 : 5) * 16 + (c->dur >> 1), c->dur));
            int16_t v = (int16_t)(zv + paso);
            v = (int16_t)(v + ((obj - v) >> 2));
            if (c->dz > 0 ? v < zv : v > zv) v = zv;   // nunca hacia atrás
            zv = v;
        }
        // (medio zoom de margen a cada lado, sin pasar de los zooms con celdas reservadas)
        int16_t lo = (int16_t)(c->dz > 0 ? zs - 8 : ze - 8), hi = (int16_t)(c->dz > 0 ? ze + (c->z < 16 ? 8 : 0) : zs + 7);
        if (zv < lo) zv = lo;
        if (zv > hi) zv = hi;
        c->zv = zv;
        int z = (zv + 8) >> 4;
        if (z < 1) z = 1;
        int nuevo = z != c->l;                  // otro zoom entero: otras celdas, tamaño y patrones
        uint16_t tam = 0x06;
        if (z < 16) {
            const ZoomInfo* zi = &menu_zoom_info[z - 1];
            tam = (uint16_t)((zi->cw - 1) << 2 | (zi->ch - 1));
            if (nuevo) { letras_subir(c->c0, c->paso, c->dist, c->nd, z); subio = 1; }
        }
        c->l = (uint8_t)z;
        int32_t yc = (int32_t)c->yc2 * 16 + (((int32_t)(int16_t)(zv - zs) * c->dyz) >> 8);   // 2y + z, en 1/16
        uint16_t y = (uint16_t)(zv < 8 ? 0 : (int16_t)((yc - zv) >> 5) + 128 + M.dy[d]);
        // la tabla de sprites con incremento 8: una pasada por campo (y; tamaño y patrón si cambian; x)
        uint16_t base = (uint16_t)(sat + c->s0 * 8);
        int ns = c->ns;
        vdp_reg(0x0F, 8);
        VDP_CTRL32 = CMD_VRAM_W(base);
        for (int k = 0; k < ns; ++k) VDP_DATA = y;
        if (nuevo) {
            VDP_CTRL32 = CMD_VRAM_W(base + 2);
            for (int k = 0, s = c->s0; k < ns; ++k, ++s)
                VDP_DATA = (uint16_t)(tam << 8 | (s + 1 < n0 || M.con_estrellas[d] ? s + 1 : 0));
            VDP_CTRL32 = CMD_VRAM_W(base + 4);
            for (int q = 0, k = 0; q < 20 && k < ns; ++q) {
                uint8_t r = c->ranura[q];
                if (r == 0xFF) continue;
                VDP_DATA = (uint16_t)(0x8000 | (z < 16 ? c->c0 + r * c->paso : C22 + (c->dist[r] - 1) * 6));
                ++k;
            }
        }
        VDP_CTRL32 = CMD_VRAM_W(base + 6);
        int16_t x16 = (int16_t)(160 * 16 - 10 * zv + 8 + 128 * 16);
        int ca = 0, cb = 19;                    // (centrar, con las ranuras)
        while (ca < 20 && c->ranura[ca] == 0xFF) ++ca;
        while (cb > ca && c->ranura[cb] == 0xFF) --cb;
        if (!((ca + cb) & 1)) x16 = (int16_t)(x16 + (zv >> 1));
        for (int q = 0, k = 0; q < 20 && k < ns; ++q, x16 = (int16_t)(x16 + zv)) {
            if (c->ranura[q] == 0xFF) continue;
            VDP_DATA = (uint16_t)(x16 >> 4);
            ++k;
        }
        vdp_reg(0x0F, 2);
    }
    return subio;
}

// Cambio de pantallas del juego ($205E, escena_cambio): la pantalla terminada se escribe en el juego de atrás.
void menu_cambio(void) {
    Pantalla* p = actual();
    if (p->usada || menu_activo) publicar(p);
}
int menu_hay(void) { return m_valida && actual()->usada; }

static void publicar(Pantalla* p) {
    if (!menu_activo) entrar();
    // Si la anterior aún no se ha visto (dos cambios en la misma imagen), se escribe encima en el juego de planos de
    // atrás: su cambio queda anulado hasta acabar (M.pub = 0), así la interrupción de imagen no enseña nada a medias.
    // Esperar al vblank retrasaría al juego una imagen. Las interrupciones solo se cortan al escribir cada fila o
    // sprite en el VDP: el resto es cálculo, y cortarlas todo el rato (unas 200 líneas) retrasaba la interrupción de
    // imagen tanto que el sonido se quedaba sin muestras.
    M.pub = 0;
    M.listo = 0;                                // (un cambio que esperaba sus celdas, anulado: se vuelve a subir)
    int j = M.juego ^ 1;
    uint16_t ahora = (uint16_t)(3 * VAR16(0x41C)), dur = (uint16_t)(ahora - M.sello_ult);
    M.dur = (uint8_t)(M.ult && dur && dur < 200 ? dur : 0);
    // Los pasos del juego mientras crecen las líneas no duran lo mismo (de 5 a 11 imágenes) y el último suele ser más
    // corto: con lo que duró cada uno, el zoom iba a tirones y aceleraba al final. Con la media (3 a 1) va a un ritmo casi fijo; si
    // el siguiente llega antes o después, zoom_imagen se le acerca poco a poco.
    M.durf = (uint8_t)(!M.dur ? 0 : !M.durf ? M.dur : (3 * M.durf + M.dur + 2) >> 2);
    M.sello_ult = M.sello[j] = ahora;
    uint8_t dy = bajar(p);
    dy_dif = (int8_t)(M.ult ? dy - M.dy[M.ult_j] : 0);
    M.dy[j] = spr_dy = dy;
    // las enteras que llegan creciendo (zoom 15 en la anterior) van en sprites mientras crecen (z = 18), y también las
    // que aún no se veían enteras (19: siguen su recta, continua); las que no caben en los planos, también (z = 17). En una copia: la pantalla sigue siendo la del juego si la vuelve a mostrar
    for (int i = 0; i < p->nl; ++i) {
        Linea* l = &p->l[i];
        l->zc = l->ns = l->paso = 0;
        int16_t dyc;
        if (!l->letra && l->z == 16 && M.dur && cambio_zoom(p, l, 16, &dyc) > 0) l->z = 18;
        else if (l->z == 16 && M.dur && continua(l) >= 0) l->z = 19;
    }
    escribir_planos(p, j);
    M.nspr[j] = (uint8_t)sprites(p, j);
    for (int i = 0; i < p->nl; ++i)
        if (p->l[i].z >= 17) p->l[i].z = 16;
    M.ult = p;
    M.ult_j = (uint8_t)j;
    M.pub = p;
}

// El juego de planos j pasa a verse (al principio del vblank, con sus celdas subidas).
static void cambiar(int j) {
    vdp_reg(0x02, base_a[j] >> 10);
    vdp_reg(0x04, base_b[j] >> 13);
    vdp_reg(0x05, base_sat[j] >> 9);
    vdp_sat_cache(base_sat[j], M.nspr[j]);
    VDP_CTRL32 = CMD_VSRAM_W(0);
    VDP_DATA = (uint16_t)(M.vs[0] - M.dy[j]);
    VDP_DATA = (uint16_t)(M.vs[1] - M.dy[j]);
    M.juego = (uint8_t)j;
    M.listo = 0;
}

// En cada imagen (interrupción de imagen). Si el juego de atrás ya tenía sus celdas, se cambia lo primero; luego las
// estrellas de esta imagen. Si hay una pantalla nueva, sus celdas van al juego de atrás (aunque el DMA se salga del
// vblank: no se ven) y se cambia al principio del vblank siguiente. Siempre una imagen después (aunque no haya nada
// que subir): así todas las pantallas duran lo que en el juego, y el cambio, con la caché de los sprites, cabe en el
// vblank. Al final, las estrellas de la imagen siguiente.
void menu_imagen(void) {
    int j = M.juego ^ 1;
    int cambio = M.listo;
    if (cambio) cambiar(j);
    int subio = zoom_imagen();
    estrellas_tabla();
    // (si ya se subieron letras en este vblank, la pantalla nueva espera a la imagen siguiente: las dos subidas no
    // caben en un vblank y fuera de él el VDP admite muy poco)
    const Pantalla* p = cambio || subio ? 0 : M.pub;
    if (p) {
        M.pub = 0;
        if (p->logo && p->logo != M.logo_vram[j]) {
            const LogoInfo* li = &menu_logo_info[p->logo - 1];
            uint16_t n = li->n < LOGO_MAX ? li->n : LOGO_MAX;
            dma((uint16_t)(CLOGO(j) * 32), menu_logo_celdas + (uint32_t)li->celda0 * 32, (uint32_t)n * 16);
            M.logo_vram[j] = p->logo;
        }
        // (las líneas reducidas: z < 16; las enteras que fueron a sprites tienen sus celdas fijas)
        patrones_zoom(p, j);
        M.listo = 1;
    }
    MUSICA_SOLTAR();                            // las estrellas son trabajo de la CPU (en NTSC acaba hacia la línea 40)
    estrellas_mover();
}
