// SPDX-License-Identifier: GPL-3.0-or-later
// La tienda (módulo 6 del disco 2) con el hardware del VDP.
//
// El código de la tienda dibuja en su pantalla oculta como en el Amiga (los enganches de enganches.s solo miran lo que
// hace y le dejan seguir: la lógica va al ciclo con el original). Aquí se apunta, por pantalla del Amiga, lo que se ve:
//  - fondo (plano B, convertido al construir la ROM: gen/tienda.py): lo que la tienda dibuja al empezar y la cara del
//    vendedor; la boca son 4 imágenes (se cambian unas filas del mapa);
//  - "sellos": bobs, tiras de las persianas y ruido de las casillas vacías, cada uno con su imagen ya convertida en
//    patrones de sprites. Lo que la tienda redibuja en cada paso (casillas, cara, persianas) se borra al empezar el
//    paso siguiente en esa pantalla; lo que pinta en las dos pantallas a la vez ($553F8: cursor, botones, luces) se
//    queda hasta que otro dibujo lo pisa en el mismo sitio;
//  - letras y cifras del dinero: plano A, con unas celdas propias que se escriben como el juego escribe la pantalla.
// Los objetos de las casillas tienen un sitio fijo en la VRAM por casilla: se cambian sobre la marcha y solo en las
// celdas que varían (con la caché de los demás sprites había que subir 10 KB por paso y la tienda iba al 80 %).
// En el cambio de pantallas se escribe la tabla de sprites de atrás; los patrones que falten van a una caché en la VRAM
// (por DMA en el vblank) y el vblank enseña la tabla nueva cuando están todos.
// La RAM: la de la copia del mapa del segundo jugador (ZONA_1P), que es la zona de las escenas del nivel (escena.c).

#include <stdint.h>
#include "juego.h"
#include "vdp.h"
#include "escena.h"

#define VAR16(a) (*(volatile uint16_t*)(SOMBRA + (a)))
#define VAR32(a) (*(volatile uint32_t*)(SOMBRA + (a)))
#define M6(a) ((uint32_t)(a) - 0x54E00UL + TIENDA_ROM)   // dirección del módulo de la tienda en la ROM

typedef struct __attribute__((packed, aligned(2))) {
    uint16_t celda;                             // primera celda en tienda_spr_celdas
    uint8_t ncel, npz;
    uint16_t pz;                                // primera pieza
    uint8_t w, h, opaco, linea;
    int8_t dx, dy;                              // esquina respecto al punto de anclaje
} Gid;
typedef struct { int8_t dx, dy; uint8_t tam, c0; } Pieza;
_Static_assert(sizeof(Gid) == 12 && sizeof(Pieza) == 4, "gen/tienda.py");

extern const uint16_t tienda_fondo_n, tienda_nclaves, tienda_ngid, tienda_fondo_mapa[1000], tienda_parches[];
extern const uint8_t tienda_trio[4];
extern const uint32_t tienda_claves[];
extern const uint16_t tienda_hash[];
extern const Gid tienda_gid[];
extern const Pieza tienda_piezas[];
extern const uint32_t tienda_letras[], tienda_digitos[];
extern const uint8_t tienda_fondo_celdas[], tienda_spr_celdas[];
extern const uint16_t tienda_spr_ids[];         // número de dibujo de cada celda de tienda_spr_celdas
extern const uint8_t tienda_persiana[];         // persiana de casilla y 4 ruidos: 4 columnas de 28 filas de 4 bytes

// Lo que dibuja la tienda (direcciones del Amiga)
#define CARA 0x5F43E
#define BARBILLA 0x5FF9E
#define BOCA 0x601CE
#define BOCA_PASO 1904
#define VUELTA_DOS_A 0x5540C                    // $553F8: el mismo bob en las dos pantallas
#define VUELTA_DOS_B 0x5541C
#define VUELTA_FONDO 0x56A44                    // $569BC: fondo de una casilla con objeto
#define VUELTA_OBJETO 0x56A86                   // y el objeto, centrado
#define PERSIANA 0x59F88                        // casilla cerrada (estado -9): está en el fondo
#define PERSIANA_FIN 0x5AAF8                    // ... y sus 8 posiciones
#define PUERTA_ARRIBA 0x61F8E                   // la puerta del vendedor, 96x40 cada mitad
#define PUERTA_ABAJO 0x6284E
#define PANEL 0x6310E                           // la persiana del panel, 96x68
#define BORDES 0x5721C                          // bordes de la puerta (3 de arriba y 3 de abajo)
#define BORDES_FIN 0x5767C
#define FILAS_TEXTO 0x56DA2                     // operando del lea de la tabla de filas de $56D8C

// VRAM
#define TEXTO_N 154                             // celdas del plano A: texto (14x10) y dinero (7x2)
#define RECORTE_N 32                            // celdas de las piezas recortadas por abajo (una tanda por tabla)
#define RECORTE0 (1536 - 2 * RECORTE_N)
#define RANURA0 (RECORTE0 - 32)                 // las 2 ranuras de las casillas que se abren o se cierran (16 celdas)
#define CASILLAS 20                             // 5 x 4; la (i, j) en (4 + 41 i, 4 + 41 j)
#define CASILLA0 (RANURA0 - CASILLAS * 16)      // sus sitios, 16 celdas cada una
#define CACHE_FIN CASILLA0
// Las persianas grandes (panel y puerta, 268 celdas) usan el sitio de las casillas: nunca se ven a la vez que sus
// objetos (entre una cosa y otra hay al menos 10 pasos). En la caché no cabían seguidas.
// Caché de patrones de los demás sprites, en grupos de 4 celdas: de cache0 a CACHE_FIN y dos zonas más.
#define UC 4
#define MEDIA0 1684                             // $D280-$DFFF: de la tabla de sprites al plano B
#define MEDIA_U 27
#define ALTA0 1920                              // $F000-$FFFF
#define ALTA_U 32
#define HSCROLL_TIENDA (VRAM_PLANE_A + 24 * 128)    // una fila del plano A siempre vacía: scroll horizontal 0
#define BASE_SAT 0xD000
#define ARRIBA 12                               // las 200 líneas del Amiga, en el centro de las 224

#define NDYN 56
#define NPER 24
#define NGID 400
#define UNIDADES 128
#define NCOLA 32                                // potencia de 2
#define HASH_BITS 10                            // como en gen/tienda.py
#define NR 40
typedef struct { int16_t x0, y0, x1, y1; } Rect;
typedef struct {
    Rect c;                                     // lo que ocupa (se calcula una vez, no en cada solape); el punto de
    uint16_t gid;                               // anclaje es su esquina menos la de su gráfico
    uint8_t c0, recorte;
} Sello;
// c0: rectángulos de lo opaco anteriores a él; recorte: última línea que se ve ([$420] al dibujarlo)
_Static_assert(sizeof(Sello) == 12, "Sello: se copia como 3 palabras largas");
typedef struct {
    Sello dyn[NDYN];
    Sello per[NPER];
    Rect r[NR];                                 // lo opaco dibujado en este paso (tapa a los sellos de antes)
    uint8_t ndyn, nper, nr, boca, vacia, sucia;
    int8_t fondo;                               // sello del fondo de casilla recién puesto (-1 = no)
    uint8_t per_toca;                           // algún sello de per pisa el interior de una casilla
    Rect toca;                                  // lo que ocupan esos, todos juntos
} Pant;
typedef struct { uint16_t vram, palabras; const uint8_t* src; } Copia;
// Persianas: el juego las mueve 3 o 4 puntos por paso; aquí la posición que se ve la sigue en cada imagen.
typedef struct { int16_t pos, vel, meta; } Movil;           // 1/256 de punto
enum { M_PUERTA, M_PANEL, M_CASILLAS, N_MOVILES };          // [$4EC] (0-48), [$4EE] (0-68), alto de la persiana (0-28)
#define N_HOJAS 9
#define N_PIEZAS 32
typedef struct {
    // depuración, al principio (el banco las lee en ZONA_1P: +0 sin clave, +2 sin VRAM, +4 sprites, +6 cola llena,
    // +8 las últimas claves sin gráfico)
    uint16_t sin_clave, sin_vram, sprites_max, cola_llena;
    uint32_t claves[4];
    Pant pant[2];
    uint32_t texto[TEXTO_N * 8];                // celdas del plano A (una palabra larga por fila de 8 puntos)
    uint8_t texto_sucio[(TEXTO_N + 7) / 8];
    uint16_t texto_hay;                         // bit f: puede haber letras en la fila de celdas 14 + f
    uint8_t gid_unidad[NGID];                   // su primer grupo de la caché + 1 (0 = no está)
    uint8_t gid_paso[NGID];                     // último paso que lo ha usado (8 bits: con la RAM justa)
    uint16_t rueda;                             // la siguiente unidad que se da (en anillo)
    uint16_t unidad[UNIDADES];                  // gid + 1 de cada grupo de celdas de la caché
    Copia cola[NCOLA];
    uint8_t ncola, icola;                       // copias puestas y hechas (dan la vuelta; en cola[n & (NCOLA - 1)])
    uint8_t cola_pend;                          // las que tiene que haber hechas para enseñar la tabla publicada
    uint8_t lleno;                              // no cupo un dibujo adelantado: no se intenta más hasta publicar
    uint8_t pend, sat_pend, sat_vis, boca_pend, boca_vis, vacia_pend, vacia_vis, encendida, iniciando;
    uint16_t paso, paso_pend, paso_vis;
    uint16_t texto0, cache0, nu;                // celdas del texto, de la caché; unidades de la caché baja
    uint8_t sat_n_pend;                         // sprites de la tabla que espera 
    Movil movil[N_MOVILES];
    int16_t meta_pend[N_MOVILES];               // las del paso publicado (al enseñar su tabla)
    int16_t meta_h;                             // casillas: lo último dibujado
    uint16_t gid_hoja[N_HOJAS];
    int16_t pz_y[N_PIEZAS];                     // y de cada pieza de las hojas con el móvil a 0 (+128; $4000: sube)
    uint8_t pz_panel, pz_total;
    uint8_t ini_panel[2], ini_puerta[2];        // por tabla: sprite donde empiezan (SIN_HOJA = no están)
    uint8_t ranuras[2];                         // la tabla usa las ranuras
    uint8_t vez;                                // imágenes (el ruido de las ranuras cambia en cada una)
    uint8_t nrecorte;                           // celdas de recorte usadas en la tabla que se escribe
    uint16_t cas_gid[CASILLAS];                 // lo que hay (o habrá) en el sitio de cada casilla; 0xFFFF = nada
    uint16_t cas_falta[CASILLAS];               // sus celdas sin subir (un bit cada una)
    uint8_t cas_hay;                            // alguna tiene celdas sin subir
    uint8_t hojas_vram;                         // las persianas están en el sitio de las casillas
    uint16_t hoja_celda[N_HOJAS];               // dónde va cada una
    uint8_t texto_pend;                         // alguna celda del texto sin subir
    uint16_t sat[80 * 4];                       // la tabla del paso publicado (se copia al enseñarla)
    uint8_t recorte[RECORTE_N * 32] __attribute__((aligned(2)));   // sus patrones (el DMA del vblank los copia: en
                                                // dirección par, que el VDP y las palabras largas lo exigen)
} Tienda;
#define T (*(Tienda*)ZONA_1P)
_Static_assert((__builtin_offsetof(Tienda, recorte) & 1) == 0, "recorte en dirección par");
_Static_assert(sizeof(Tienda) <= GUARDA_MAPA - ZONA_1P, "no cabe en la copia del mapa del segundo jugador");

uint8_t tienda_activa;

// Las hojas que se deslizan: la persiana del panel y las 8 piezas de la puerta. y con el móvil a 0; signo: hacia dónde.
static const struct { uint32_t clave; int16_t x, y; int8_t signo; } hojas[N_HOJAS] = {
    {M6(PANEL) | 68UL << 24 | 0x80000000UL, 215, 182, -1},
    {M6(BORDES), 215, 1, 1}, {M6(0x5731C), 247, 1, 1}, {M6(0x573CC), 279, 1, 1},
    {M6(0x574CC), 215, 112, -1}, {M6(0x575CC), 247, 112, -1}, {M6(BORDES_FIN), 279, 112, -1},
    {M6(PUERTA_ARRIBA) | 40UL << 24 | 0x80000000UL, 215, -39, 1},
    {M6(PUERTA_ABAJO) | 40UL << 24 | 0x80000000UL, 215, 113, -1},
};

static inline uint16_t vdp_tomar(void) {
    uint16_t sr;
    __asm__ volatile("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr) : : "memory");
    return sr;
}
static inline void vdp_soltar(uint16_t sr) { __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "memory"); }
static inline uint8_t reg1(int encendida) {
    return (uint8_t)((encendida ? 0x74 : 0x34) | (*(volatile uint8_t*)0xA10001 & 0x40 ? 0x08 : 0));
}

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

// ---- gráficos ---------------------------------------------------------------------------------------------------

static int gid_de(uint32_t clave) {
    // tienda_hash la genera gen/tienda.py (mismo producto; si el sitio está cogido, el siguiente)
    unsigned h = (uint16_t)(((uint16_t)clave ^ (uint16_t)(clave >> 16)) * 0x9E37u) >> (16 - HASH_BITS);
    for (;; h = (h + 1) & ((1 << HASH_BITS) - 1)) {
        uint16_t g = tienda_hash[h];
        if (g == 0xFFFF) return -1;
        if (tienda_claves[g] == clave) return g;
    }
}

static void sin_clave(uint32_t clave) {
    for (int i = 0; i < 4; ++i)
        if (T.claves[i] == clave) return;
    T.claves[T.sin_clave & 3] = clave;
    ++T.sin_clave;
}

static inline Pant* pant_de(uint32_t pantalla) { return &T.pant[(pantalla & 0xFFFFFF) >= 0x4C700]; }

// ¿Tapan los rectángulos r[i..n) entero el rectángulo (x0, y0)-(x1, y1)? (se le quitan uno a uno)
static int cubierto(int x0, int y0, int x1, int y1, const Rect* r, int i, int n) {
    for (; i < n; ++i) {
        const Rect* q = &r[i];
        if (q->x1 <= x0 || q->x0 >= x1 || q->y1 <= y0 || q->y0 >= y1) continue;
        if (y0 < q->y0 && !cubierto(x0, y0, x1, q->y0, r, i + 1, n)) return 0;
        if (y1 > q->y1 && !cubierto(x0, q->y1, x1, y1, r, i + 1, n)) return 0;
        int ya = y0 > q->y0 ? y0 : q->y0, yb = y1 < q->y1 ? y1 : q->y1;
        if (x0 < q->x0 && !cubierto(x0, ya, q->x0, yb, r, i + 1, n)) return 0;
        if (x1 > q->x1 && !cubierto(q->x1, ya, x1, yb, r, i + 1, n)) return 0;
        return 1;
    }
    return 0;
}

#define SIN_HOJA 0xFF
#define PISA_CASILLA 200                        // recorte de un sello de per (nunca se recorta) que pisa una casilla
#define PANEL_X 208                             // a la izquierda, las casillas; desde aquí, el vendedor y el panel

static inline void poner(Sello* s, int gid, int x, int y) {
    const Gid* g = &tienda_gid[gid];
    s->gid = (uint16_t)gid;
    s->c.x0 = (int16_t)(x + g->dx);
    s->c.y0 = (int16_t)(y + g->dy);
    s->c.x1 = (int16_t)(s->c.x0 + g->w);
    s->c.y1 = (int16_t)(s->c.y0 + g->h);
}
static inline int ancla_x(const Sello* s) { return s->c.x0 - tienda_gid[s->gid].dx; }
static inline int ancla_y(const Sello* s) { return s->c.y0 - tienda_gid[s->gid].dy; }

// Quita los sellos que lo opaco dibujado después de ellos en este paso tapa enteros.
static void tapar_lista(Pant* p, Sello* s, uint8_t* n, const Rect* q, int en_lista, int casilla) {
    const int16_t qx0 = q->x0, qy0 = q->y0, qx1 = q->x1, qy1 = q->y1;
    Sello* d = s;
    for (const Sello* f = s + *n; s != f; ++s) {
        if (s->c.x1 > qx0 && s->c.x0 < qx1 && s->c.y1 > qy0 && s->c.y0 < qy1 &&
            (!casilla || s->recorte == PISA_CASILLA) &&
            (en_lista ? cubierto(s->c.x0, s->c.y0, s->c.x1, s->c.y1, p->r, s->c0, p->nr)
                      : cubierto(s->c.x0, s->c.y0, s->c.x1, s->c.y1, q, 0, 1))) {
            --*n;
            continue;
        }
        if (d != s) *d = *s;
        ++d;
    }
}
// ¿Pisa el sello (de per: cursor, luces) el interior de una casilla (x 4+41i, y 4+41j, 32x28)?
static int en_casilla(const Sello* s) {
    int a = s->c.x0, b = s->c.x1, k;
    if (a >= 200) return 0;
    for (k = 4; k < 205 && (b <= k || a >= k + 32); k += 41) {}
    if (k >= 205) return 0;
    a = s->c.y0;
    b = s->c.y1;
    for (k = 4; k < 164 && (b <= k || a >= k + 28); k += 41) {}
    return k < 164;
}
static void tapar(Pant* p, int x0, int y0, int x1, int y1) {
    Rect q = {(int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1};
    int en_lista = p->nr < NR;                  // (si no cabe, solo cuenta este)
    p->fondo = -1;
    if (x0 < PANEL_X) {
        // una casilla: en este paso solo la pisan sus propios sellos, que son los últimos; la lista larga, solo la de
        // los que se quedan y si alguno (el cursor) pisa una casilla. Recorrerlo todo por cada casilla hacía que la
        // tienda con muchos artículos fuera al 60 % de su velocidad al mover el cursor.
        while (p->ndyn) {
            const Sello* s = &p->dyn[p->ndyn - 1];
            if (s->c.x0 < x0 || s->c.y0 < y0 || s->c.x1 > x1 || s->c.y1 > y1) break;
            --p->ndyn;
        }
        if (!p->per_toca || q.x1 <= p->toca.x0 || q.x0 >= p->toca.x1 || q.y1 <= p->toca.y0 || q.y0 >= p->toca.y1) return;
        if (en_lista) p->r[p->nr++] = q;
    } else {
        if (en_lista) p->r[p->nr++] = q;
        tapar_lista(p, p->dyn, &p->ndyn, &q, en_lista, 0);
    }
    tapar_lista(p, p->per, &p->nper, &q, en_lista, x0 < PANEL_X);
}

// Lo que la tienda redibuja en cada paso: al empezar el paso en esta pantalla se olvida el anterior.
static void paso_empieza(Pant* p) {
    if (!p->sucia) return;
    p->sucia = 0;
    p->ndyn = 0;
    p->fondo = -1;
}

// Pide ya los patrones de un dibujo del paso que se está haciendo: se suben mientras el juego sigue dibujando, y al
// publicar el paso ya están casi todos (antes la tienda esperaba a que acabara de subirlos, casi una imagen por paso).
// Si no hay sitio, no pasa nada: se vuelve a pedir al publicar.
static inline uint16_t cargar(int gid);
static void adelantar(int gid) {
    // (solo con el paso anterior ya en pantalla: antes habría tres tablas a la vez y no caben)
    if (gid < tienda_nclaves + 8 && !*(volatile uint8_t*)&T.pend && !T.lleno && !cargar(gid))   // (si ya está, se
        T.lleno = 1;                                                                            // apunta que se usa)
}

// La casilla (0..19) de un objeto sobre su fondo, o -1. (Sin multiplicar: se mira en cada objeto de cada paso.)
static int casilla_de(const Sello* s, const Gid* g) {
    static const uint8_t en[5] = {4, 45, 86, 127, 168};
    static const int8_t col[6] = {0, 1, 2, 3, -1, 4};
    if (!(g->opaco & 2)) return -1;
    const uint16_t x = (uint16_t)(s->c.x0 - g->dx), y = (uint16_t)(s->c.y0 - g->dy);
    if (x > 168 || y > 127) return -1;
    const int i = col[x >> 5], j = y >> 5;
    if (i < 0 || en[i] != x || en[j] != y) return -1;
    return (j << 2) + j + i;
}

// Deja en el sitio de la casilla k el dibujo gid: apunta las celdas que cambian, y el vblank las sube. Se cambia sobre
// el que se está viendo (es el mismo objeto un paso después, en el mismo sitio).
static void casilla_pedir(int k, int gid) {
    uint16_t* const de = &T.cas_gid[k];
    const uint16_t antes = *de;
    if (antes == gid) return;
    T.hojas_vram = 0;                           // (pisa las persianas)
    uint16_t* const falta = &T.cas_falta[k];
    uint16_t m = 0xFFFF;
    if (antes != 0xFFFF) {
        m = *falta;
        const uint32_t* a = (const uint32_t*)(tienda_spr_ids + tienda_gid[antes].celda);
        const uint32_t* b = (const uint32_t*)(tienda_spr_ids + tienda_gid[gid].celda);
        for (uint16_t bit = 1; bit; bit = (uint16_t)(bit << 2)) {   // de dos en dos celdas
            const uint32_t d = *a++ ^ *b++;
            if (!d) continue;
            if (d >> 16) m |= bit;
            if ((uint16_t)d) m |= (uint16_t)(bit << 1);
        }
    }
    // (en este orden: el vblank no puede ver celdas apuntadas con el dibujo anterior)
    *(volatile uint16_t*)falta = 0;
    *(volatile uint16_t*)de = (uint16_t)gid;
    *(volatile uint16_t*)falta = m;
    if (m) *(volatile uint8_t*)&T.cas_hay = 1;
}

static void sellar(Pant* p, int gid, int x, int y) {
    const Gid* g = &tienda_gid[gid];
    const int16_t x0 = (int16_t)(x + g->dx), y0 = (int16_t)(y + g->dy);
    const int16_t x1 = (int16_t)(x0 + g->w), y1 = (int16_t)(y0 + g->h);
    paso_empieza(p);
    if (g->opaco & 1) {
        int8_t f = p->fondo;
        tapar(p, x0, y0, x1, y1);
        p->fondo = f;
    }
    if (p->ndyn >= NDYN) return;
    Sello* s = &p->dyn[p->ndyn++];
    s->c.x0 = x0;
    s->c.y0 = y0;
    s->c.x1 = x1;
    s->c.y1 = y1;
    s->gid = (uint16_t)gid;
    adelantar(gid);
    s->c0 = p->nr;
    int16_t r = (int16_t)VAR16(0x420);
    s->recorte = (uint8_t)(r < 0 ? 0 : r > 199 ? 199 : r);
}

// ---- letras y cifras: plano A -----------------------------------------------------------------------------------

static int texto_celda(int cx, int cy) {
    if (cx >= 26 && cx < 40 && cy >= 14 && cy < 24) return (cy - 14) * 14 + (cx - 26);
    if (cx >= 17 && cx < 24 && cy >= 21 && cy < 23) return 140 + (cy - 21) * 7 + (cx - 17);
    return -1;
}

// 8 puntos (una fila de una letra) en x (múltiplo de 8), y: con o = 1 se suman los 4 de la izquierda a la derecha.
static void texto_fila(int x, int y, uint32_t fila, int o) {
    int c = texto_celda(x >> 3, y >> 3);
    if (c < 0) return;
    uint32_t* d = &T.texto[c * 8 + (y & 7)];
    uint32_t v = o ? *d | fila >> 16 : fila;
    if (v == *d) return;
    *d = v;
    if (c < 140) T.texto_hay |= (uint16_t)(1 << ((y >> 3) - 14));
    T.texto_sucio[c >> 3] |= (uint8_t)(1 << (c & 7));
    T.texto_pend = 1;
}

// Pone a 0 los puntos x0..x1-1 de las líneas y0..y1-1 (borrado en negro o tira opaca encima, siempre x 215-310: solo
// toca las letras del panel, filas de celdas 14 a 23).
static void texto_borrar(int x0, int y0, int x1, int y1) {
    if (!T.texto_hay) return;
    if (y0 < 112) y0 = 112;
    if (y1 > 192) y1 = 192;
    while (y0 < y1) {
        int f = (y0 >> 3) - 14, ye = (y0 | 7) + 1;
        if (ye > y1) ye = y1;
        if (T.texto_hay & 1 << f) {
            if (ye - y0 == 8) T.texto_hay &= (uint16_t)~(1 << f);
            int c = f * 14 + (x0 >> 3) - 26;
            for (int x = x0 & ~7; x < x1; x += 8, ++c) {
                uint32_t m = 0xFFFFFFFFUL, antes = 0;
                if (x < x0) m >>= (x0 - x) * 4;
                if (x + 8 > x1) m &= 0xFFFFFFFFUL << (x + 8 - x1) * 4;
                uint32_t* t = &T.texto[c * 8 + (y0 & 7)];
                for (int k = ye - y0; k; --k, ++t) { antes |= *t & m; *t &= ~m; }
                if (antes) { T.texto_sucio[c >> 3] |= (uint8_t)(1 << (c & 7)); T.texto_pend = 1; }
            }
        }
        y0 = ye;
    }
}

// $56D94 (lea $4C700,a0 de $56D8C): la letra d0 en la columna [$4F6] (de 4 puntos) y la fila [$4F8].
void tienda_letra(uint32_t d0) {
    if (!tienda_activa) return;
    int c = (int)(d0 & 0xFF) - 32;
    if (c < 0 || c >= 64) return;
    const int16_t* filas = (const int16_t*)(*(const volatile uint32_t*)M6(FILAS_TEXTO) & 0xFFFFFF);
    int y = filas[VAR16(0x4F8)] / 160;
    uint16_t col = VAR16(0x4F6);
    for (int j = 0; j < 8; ++j) texto_fila((col >> 1) * 8, y + j, tienda_letras[c * 8 + j], col & 1);
}

// $56CB2: el dinero [$C9A] con 7 cifras ($1636) en x = 136, y = 172.
void tienda_cifras(void) {
    if (!tienda_activa) return;
    uint32_t v = VAR32(0xC9A);
    static const uint32_t pot[7] = {1000000, 100000, 10000, 1000, 100, 10, 1};
    for (int k = 0; k < 7; ++k) {
        int d = 0;
        while (v >= pot[k] && d < 9) { v -= pot[k]; ++d; }
        for (int j = 0; j < 8; ++j) texto_fila(136 + 8 * k, 172 + j, tienda_digitos[d * 8 + j], 0);
    }
}

// ---- lo que dibuja la tienda (hilo del juego) -------------------------------------------------------------------

static inline int alto_visto(void) { return *(volatile int16_t*)&T.movil[M_CASILLAS].pos >> 8; }
static inline int gid_ranura(int x, int y) { return tienda_nclaves + 8 + ((x + y) & 1); }

// $129A (bsr $107E) en la tienda: gráfico, punto de anclaje y la vuelta de quien llamó a $129A.
void tienda_bob(uint32_t grafico, int32_t x, int32_t y, uint32_t vuelta) {
    if (T.iniciando) return;                    // la rejilla del principio: está en el fondo
    uint32_t a = grafico & 0xFFFFFF;
    if (a >= M6(BORDES) && a <= M6(BORDES_FIN)) return;     // los bordes de la puerta: van con sus hojas
    vuelta &= 0xFFFFFF;
    Pant* p = pant_de(VAR32(0x406));
    x = (int16_t)x;
    y = (int16_t)y;
    if (vuelta == M6(VUELTA_DOS_A) || vuelta == M6(VUELTA_DOS_B)) {
        int g = gid_de(a);
        if (g < 0) { sin_clave(a); return; }
        for (uint8_t i = 0; i < p->nper; ++i)    // en el mismo sitio: lo pisa
            if (ancla_x(&p->per[i]) == x && ancla_y(&p->per[i]) == y) {
                for (; i + 1 < p->nper; ++i) p->per[i] = p->per[i + 1];
                --p->nper;
                break;
            }
        if (p->nper >= NPER) {
            for (uint8_t i = 0; i + 1 < p->nper; ++i) p->per[i] = p->per[i + 1];
            --p->nper;
        }
        Sello* s = &p->per[p->nper++];
        poner(s, g, x, y);
        s->c0 = p->nr;
        s->recorte = en_casilla(s) ? PISA_CASILLA : 199;
        p->per_toca = 0;
        p->toca.x0 = p->toca.y0 = 32000;
        p->toca.x1 = p->toca.y1 = -32000;
        s = p->per;
        for (uint8_t i = p->nper; i; --i, ++s)
            if (s->recorte == PISA_CASILLA) {
                p->per_toca = 1;
                if (s->c.x0 < p->toca.x0) p->toca.x0 = s->c.x0;
                if (s->c.y0 < p->toca.y0) p->toca.y0 = s->c.y0;
                if (s->c.x1 > p->toca.x1) p->toca.x1 = s->c.x1;
                if (s->c.y1 > p->toca.y1) p->toca.y1 = s->c.y1;
            }
        return;
    }
    if (vuelta == M6(VUELTA_OBJETO) && p->fondo >= 0 && p->fondo < p->ndyn) {
        int g = gid_de(a | 0x01000000);         // el objeto sobre el fondo de su casilla: una imagen
        if (g >= 0) {
            Sello* s = &p->dyn[(uint8_t)p->fondo];
            poner(s, g, ancla_x(s), ancla_y(s));
            int k = casilla_de(s, &tienda_gid[g]);
            if (k >= 0) casilla_pedir(k, g);
            else adelantar(g);
            p->fondo = -1;
            return;
        }
    }
    int g = gid_de(a);
    if (g < 0) { sin_clave(a); return; }
    if (a >= M6(PERSIANA) && a <= M6(PERSIANA_FIN)) {        // casilla cerrada o moviéndose
        T.meta_h = tienda_gid[g].h;
        if (a != M6(PERSIANA) || alto_visto() < 28) sellar(p, gid_ranura(x, y), x, y);
        return;
    }
    sellar(p, g, x, y);
    p->fondo = vuelta == M6(VUELTA_FONDO) ? (int8_t)(p->ndyn - 1) : -1;
}

// Pantalla y posición de una dirección de pantalla del Amiga (a1 de $56912 y $553F2).
static Pant* posicion(uint32_t a1, int* x, int* y) {
    a1 &= 0xFFFFFF;
    uint32_t base = a1 >= 0x4C700 ? 0x4C700 : 0x44000;
    uint32_t o = a1 - base;
    *y = (int)(o / 160);
    *x = (int)(o % 160) * 8;
    return &T.pant[base == 0x4C700];
}

// bsr $56912: tira de 7 palabras por línea (x 215-310 opacos), d0 + 1 líneas de a0 en a1.
void tienda_tira(uint32_t a0, uint32_t a1, uint32_t d0) {
    if (!tienda_activa || T.iniciando) return;
    int x, y, n = (int16_t)d0 + 1;
    Pant* p = posicion(a1, &x, &y);
    x += 7;
    uint32_t src = a0 & 0xFFFFFF;
    paso_empieza(p);
    if (src >= M6(PUERTA_ARRIBA) && src < M6(PANEL) + 68 * 56) {   // las persianas: tienda_cambio, con [$4EC] y [$4EE]
        if (src == M6(PANEL)) texto_borrar(x, y, x + 96, y + n);
        return;
    }
    tapar(p, x, y, x + 96, y + n);
    texto_borrar(x, y, x + 96, y + n);
    if (src == M6(CARA) || src == M6(BARBILLA)) return;   // el fondo
    for (int k = 0; k < 4; ++k)
        if (src == M6(BOCA) + (uint32_t)k * BOCA_PASO) { p->boca = (uint8_t)k; return; }
    uint32_t clave = src | (uint32_t)n << 24 | 0x80000000UL;
    int g = gid_de(clave);
    if (g < 0) { sin_clave(clave); return; }
    sellar(p, g, x, y);
}

// bsr $553F2: borra en negro d0 líneas (x 215-310) desde a1.
void tienda_negro(uint32_t a1, uint32_t d0) {
    if (!tienda_activa) return;
    int x, y, n = (uint16_t)d0;
    if (n <= 0) return;
    Pant* p = posicion(a1, &x, &y);
    x += 7;
    tapar(p, x, y, x + 96, y + n);
    texto_borrar(x, y, x + 96, y + n);
}

// $56C02 (move.w 2(a1),d0): ruido de la casilla a1 (32x28 en su posición).
void tienda_ruido(uint32_t a1) {
    if (!tienda_activa || T.iniciando) return;
    const volatile int16_t* c = (const volatile int16_t*)(a1 & 0xFFFFFF);
    if (c[0] < 0) return;                       // con la persiana (tienda_bob)
    T.meta_h = 0;
    int x = c[1], y = c[2];
    Pant* p = pant_de(VAR32(0x406));
    sellar(p, alto_visto() > 0 ? gid_ranura(x, y) : tienda_nclaves + ((x * 3 + y * 5 + T.paso * 7) >> 2 & 7), x, y);
}

// $56756: vuelve a poner las barras del marco (x 208-319, líneas 0-8 y 105-113) al acabar las persianas.
void tienda_marco(void) {
    if (!tienda_activa) return;
    Pant* p = pant_de(VAR32(0x406));
    tapar(p, 208, 0, 320, 9);
    tapar(p, 208, 105, 320, 114);
}

// $55198: borra la pantalla oculta y pone el punto del final (4x3 en x 172, y 100).
void tienda_vaciar(void) {
    if (!tienda_activa) return;
    Pant* p = pant_de(VAR32(0x406));
    p->ndyn = p->nper = p->per_toca = 0;
    p->sucia = 0;
    p->fondo = -1;
    p->vacia = 1;
    T.texto_hay = 0;
    for (int c = 0; c < TEXTO_N; ++c) {         // solo las que cambian: el final vacía la pantalla en cada paso y
        uint32_t* t = &T.texto[c * 8];          // solo se suben 40 celdas por imagen
        uint32_t o = 0;
        for (int j = 0; j < 8; ++j) { o |= t[j]; t[j] = 0; }
        if (o) { T.texto_sucio[c >> 3] |= (uint8_t)(1 << (c & 7)); T.texto_pend = 1; }
    }
    sellar(p, tienda_ngid - 1, 172, 100);
}

// ---- entrar y salir ---------------------------------------------------------------------------------------------

static void fondo_fila(int r) {
    if (r < 25) dma((uint16_t)(VRAM_PLANE_B + r * 128), tienda_fondo_mapa + r * 40, 40);
    else vram_cero((uint16_t)(VRAM_PLANE_B + r * 128), 20);
}

static void parche(int k, int base) {
    const uint16_t* q = tienda_parches;
    for (int i = 0; i < k; ++i) q += 1 + 2 * q[0];
    for (uint16_t n = *q++; n; --n, q += 2) {
        VDP_CTRL32 = CMD_VRAM_W(VRAM_PLANE_B + q[0] / 40 * 128 + q[0] % 40 * 2);
        VDP_DATA = base ? tienda_fondo_mapa[q[0]] : q[1];
    }
}

void escena_tienda(void);
// $54E32 (movea.l $406.w,a0 al empezar la tienda): toma el VDP.
void tienda_entrar(void) {
    if (tienda_ngid > NGID) return;             // (no pasa: lo comprueba gen/tienda.py)
    menu_salir();
    escena_tienda();                            // sin escenas del juego (su RAM es la nuestra)
    uint16_t sr = vdp_tomar();
    menu_apagada = 0;
    uint16_t* w = (uint16_t*)&T;
    for (uint16_t i = 0; i < sizeof(Tienda) / 2; ++i) w[i] = 0;
    for (int k = 0; k < 2; ++k) T.pant[k].fondo = -1;
    T.texto0 = tienda_fondo_n;
    T.cache0 = (uint16_t)((T.texto0 + TEXTO_N + 7) & ~7);
    T.nu = (uint16_t)((CACHE_FIN - T.cache0) / UC);
    if (T.nu + MEDIA_U + ALTA_U > UNIDADES) T.nu = UNIDADES - MEDIA_U - ALTA_U;
    T.paso = 2;
    T.paso_vis = 1;
    for (int k = 0; k < CASILLAS; ++k) T.cas_gid[k] = 0xFFFF;
    T.iniciando = 1;
    T.movil[M_PUERTA].pos = T.movil[M_PUERTA].meta = T.meta_pend[M_PUERTA] = 48 << 8;
    T.movil[M_PANEL].pos = T.movil[M_PANEL].meta = T.meta_pend[M_PANEL] = 68 << 8;
    T.movil[M_CASILLAS].pos = T.movil[M_CASILLAS].meta = T.meta_pend[M_CASILLAS] = 28 << 8;
    T.meta_h = 28;
    for (int k = 0, celda = CASILLA0; k < N_HOJAS; ++k) {
        int id = gid_de(hojas[k].clave);
        const Gid* g = &tienda_gid[id];
        T.gid_hoja[k] = (uint16_t)id;
        T.hoja_celda[k] = (uint16_t)celda;
        celda += g->ncel;
        for (int i = 0; i < g->npz && T.pz_total < N_PIEZAS; ++i)
            T.pz_y[T.pz_total++] = (int16_t)((hojas[k].y + tienda_piezas[g->pz + i].dy + 128 + ARRIBA) |
                                             (k && hojas[k].signo < 0 ? 0x4000 : 0));
        if (!k) T.pz_panel = T.pz_total;
    }
    for (int k = 0; k < 2; ++k) T.ini_panel[k] = T.ini_puerta[k] = SIN_HOJA;
    vram_cero(RANURA0 * 32, 32 * 8);
    vdp_reg(0x01, reg1(0));
    vdp_reg(0x02, VRAM_PLANE_A >> 10);
    vdp_reg(0x04, VRAM_PLANE_B >> 13);
    vdp_reg(0x05, BASE_SAT >> 9);
    vdp_reg(0x12, 0x00);                        // sin ventana
    vdp_reg(0x0D, HSCROLL_TIENDA >> 10);
    VDP_CTRL32 = CMD_VSRAM_W(0);
    VDP_DATA = (uint16_t)-ARRIBA;
    VDP_DATA = (uint16_t)-ARRIBA;
    dma(0, tienda_fondo_celdas, (uint32_t)tienda_fondo_n * 16);
    for (int r = 0; r < 32; ++r) fondo_fila(r);
    if (VAR16(0x428)) parche(3, 0);             // dos jugadores
    vram_cero((uint16_t)(T.texto0 * 32), TEXTO_N * 8);
    vram_cero(VRAM_PLANE_A, 64 * 32 / 2);
    for (int c = 0; c < TEXTO_N; ++c) {
        int cx = c < 140 ? 26 + c % 14 : 17 + (c - 140) % 7, cy = c < 140 ? 14 + c / 14 : 21 + (c - 140) / 7;
        VDP_CTRL32 = CMD_VRAM_W(VRAM_PLANE_A + cy * 128 + cx * 2);
        VDP_DATA = (uint16_t)(T.texto0 + c);
    }
    vram_cero(BASE_SAT, 2);
    tienda_activa = 1;
    vdp_soltar(sr);
}

// $54EB6 (copia de la pantalla del principio en la otra): lo que viene ya no está en el fondo.
void tienda_inicio_hecho(void) { T.iniciando = 0; }

// Al cargar un nivel (escena.c) o si un menú toma la pantalla: los registros del juego, con la pantalla apagada hasta
// la primera escena del juego (menu_encender).
void tienda_salir(void) {
    if (!tienda_activa) return;
    tienda_activa = 0;
    uint16_t sr = vdp_tomar();
    vdp_reg(0x01, reg1(0));
    VDP_CTRL32 = CMD_VRAM_W(VRAM_HSCROLL);
    VDP_DATA32 = 0;
    vdp_reg(0x0D, VRAM_HSCROLL >> 10);
    vdp_reg(0x05, VRAM_SPRITES >> 9);
    vdp_reg(0x12, 0x80 | 24);
    menu_apagada = 1;
    vdp_soltar(sr);
}

// ---- caché de patrones de los sprites ---------------------------------------------------------------------------

static inline uint16_t unidad_celda(int u) {
    if (u < T.nu) return (uint16_t)(T.cache0 + u * UC);
    u -= T.nu;
    return (uint16_t)(u < MEDIA_U ? MEDIA0 + u * UC : ALTA0 + (u - MEDIA_U) * UC);
}

// La copia ya es del vblank al subir ncola (se escribe entera antes).
static void encolar(uint16_t vram, uint16_t palabras, const uint8_t* src) {
    Copia* q = &T.cola[T.ncola & (NCOLA - 1)];
    q->vram = vram;
    q->palabras = palabras;
    q->src = src;
    __asm__ volatile("" : : : "memory");
    ++T.ncola;
}

// Sitio para un gid que no está: la caché se da en anillo, como van llegando. Lo que hay delante de la rueda es lo más
// antiguo; se quita, salvo que lo use la tabla que se ve o la que se hace, que se salta. (Buscar huecos y limpiar la
// caché entera costaba unos 11.000 ciclos por cada dibujo nuevo, 11 por paso con la tienda llena.)
static __attribute__((noinline)) uint16_t cargar_nuevo(int gid) {
    const Gid* g = &tienda_gid[gid];
    const int nu = (g->ncel + UC - 1) / UC;
    if ((uint8_t)(T.ncola - T.icola) >= NCOLA) { ++T.cola_llena; return 0; }
    const int media = T.nu, alta = T.nu + MEDIA_U, total = T.nu + MEDIA_U + ALTA_U;
    int u = T.rueda, visto = 0;
    for (;;) {
        const int fin = u < media ? media : u < alta ? alta : total;   // no cruza de una zona de la VRAM a otra
        if (u + nu > fin) {
            visto += fin - u;
            u = fin < total ? fin : 0;
        } else {
            const uint16_t* q = &T.unidad[u];
            int k = nu;
            uint16_t o = 0;
            for (; k; --k)
                if ((o = *q++) && (int8_t)(T.gid_paso[o - 1] - (uint8_t)T.paso_vis) >= 0) break;
            if (!k) break;
            const int sig = T.gid_unidad[o - 1] - 1 + (tienda_gid[o - 1].ncel + UC - 1) / UC;
            visto += sig - u;
            u = sig;
        }
        if (visto > total) return 0;            // una vuelta entera: no cabe
    }
    for (int k = 0; k < nu; ++k) {              // fuera los que estaban (enteros, también lo que sobresalga)
        const uint16_t o = T.unidad[u + k];
        if (!o) continue;
        uint16_t* q = &T.unidad[T.gid_unidad[o - 1] - 1];
        for (int v = (tienda_gid[o - 1].ncel + UC - 1) / UC; v; --v) *q++ = 0;
        T.gid_unidad[o - 1] = 0;
    }
    uint16_t* q = &T.unidad[u];
    for (int k = nu; k; --k) *q++ = (uint16_t)(gid + 1);
    T.rueda = (uint16_t)(u + nu < total ? u + nu : 0);
    T.gid_unidad[gid] = (uint8_t)(u + 1);
    const uint16_t c = unidad_celda(u);
    encolar((uint16_t)(c * 32), (uint16_t)(g->ncel * 16), tienda_spr_celdas + (uint32_t)g->celda * 32);
    return c;
}

// Celda de la VRAM con los patrones del gid (los pide por DMA si no están); 0 si no caben.
static inline uint16_t cargar(int gid) {
    T.gid_paso[gid] = (uint8_t)T.paso;
    const uint8_t u = T.gid_unidad[gid];
    return u ? unidad_celda(u - 1) : cargar_nuevo(gid);
}

// ---- publicar (hilo del juego, en el cambio de pantallas) -------------------------------------------------------

// Pieza que el recorte de abajo corta: sus columnas hasta la línea r (incluida), copiadas en las celdas de recorte de
// la tabla j. Devuelve la celda (0 si no caben) y el tamaño del sprite en *tam.
static uint16_t recortar(int j, const Gid* g, const Pieza* pz, int filas, uint8_t* tam) {
    int cw = (pz->tam >> 2) + 1, ch = (pz->tam & 3) + 1, ch2 = (filas + 7) >> 3;
    if (T.nrecorte + cw * ch2 > RECORTE_N) return 0;
    uint16_t celda = (uint16_t)(RECORTE0 + j * RECORTE_N + T.nrecorte);
    uint32_t* d = (uint32_t*)&T.recorte[T.nrecorte * 32];
    for (int c = 0; c < cw; ++c) {
        const uint32_t* o = (const uint32_t*)(tienda_spr_celdas + (uint32_t)(g->celda + pz->c0 + c * ch) * 32);
        for (int k = 0; k < ch2 * 8; ++k) *d++ = k < filas ? o[k] : 0;
    }
    T.nrecorte = (uint8_t)(T.nrecorte + cw * ch2);
    *tam = (uint8_t)((cw - 1) << 2 | (ch2 - 1));
    return celda;
}

static inline void poner_sprite(int n, int y, uint8_t tam, uint16_t celda, uint16_t x) {
    if (n >= 80) return;
    uint16_t* d = &T.sat[n * 4];
    *d++ = (uint16_t)(y + 128 + ARRIBA);
    *d++ = (uint16_t)(tam << 8 | (n + 1));
    *d++ = celda;
    *d = x;                                     // (tal cual: 0 = máscara)
}

// No caben los patrones de s (las 20 casillas con un objeto distinto y todas cambiando de dibujo a la vez): se queda en
// este paso con el dibujo que se ve ahora en su sitio, que ya está en la VRAM. (Queda apuntado en s: en el paso
// siguiente es "el que se ve ahora".)
static uint16_t repetir(Sello* s) {
    const int x = ancla_x(s), y = ancla_y(s);
    for (int k = 0; k < 2; ++k) {
        const Sello* q = T.pant[k].dyn;
        for (uint8_t i = T.pant[k].ndyn; i; --i, ++q)
            if (q != s && q->gid < tienda_nclaves && T.gid_unidad[q->gid] && ancla_x(q) == x && ancla_y(q) == y) {
                poner(s, q->gid, x, y);
                return cargar(q->gid);
            }
    }
    ++T.sin_vram;
    return 0;
}

static int sprites_sello(int j, int n, Sello* s) {
    uint16_t v = (uint16_t)(s->gid - (tienda_nclaves + 8));
    if (v < 2) T.ranuras[j] = 1;
    uint16_t c;
    const int k = casilla_de(s, &tienda_gid[s->gid]);
    if (k >= 0) {
        casilla_pedir(k, s->gid);
        c = (uint16_t)(CASILLA0 + 16 * k);
    } else {
        c = v < 2 ? (uint16_t)(RANURA0 + 16 * v) : cargar(s->gid);
        if (!c) c = repetir(s);
        if (!c) return n;
    }
    const Gid* g = &tienda_gid[s->gid];
    const Pieza* pz = &tienda_piezas[g->pz];
    const int ax = s->c.x0 - g->dx, ay = s->c.y0 - g->dy;
    // lo normal: entero en pantalla y sin recorte, sin mirar pieza a pieza
    if (s->c.x0 >= 0 && s->c.x1 <= 320 && s->c.y0 >= 0 && s->c.y1 <= 200 &&
        (s->recorte >= 199 || s->c.y1 + 8 <= s->recorte)) {
        uint16_t* d = &T.sat[n * 4];
        const uint16_t atr = (uint16_t)(g->linea << 13 | c);
        const int16_t sx = (int16_t)(ax + 128), sy = (int16_t)(ay + 128 + ARRIBA);
        for (uint8_t i = g->npz; i && n < 80; --i, ++pz) {
            *d++ = (uint16_t)(sy + pz->dy);
            *d++ = (uint16_t)(pz->tam << 8 | ++n);
            *d++ = (uint16_t)(atr + pz->c0);
            *d++ = (uint16_t)(sx + pz->dx);
        }
        return n;
    }
    for (uint8_t i = 0; i < g->npz && n < 80; ++i, ++pz) {
        int x = ax + pz->dx, y = ay + pz->dy;
        int w = ((pz->tam >> 2) + 1) * 8, h = ((pz->tam & 3) + 1) * 8;
        if (x + w <= 0 || x >= 320 || y + h <= 0 || y >= 240 || x <= -128 || y <= -128) continue;
        if (y > s->recorte) continue;
        uint8_t tam = pz->tam;
        uint16_t celda = (uint16_t)(c + pz->c0);
        if (y + h - 1 > s->recorte && s->recorte < 199) {
            celda = recortar(j, g, pz, s->recorte - y + 1, &tam);
            if (!celda) continue;
        }
        poner_sprite(n, y, tam, (uint16_t)(g->linea << 13 | celda), (uint16_t)(x + 128));
        ++n;
    }
    return n;
}

// Las líneas y..y+h-1 (h = 8, 16 o 32) sin los sprites que vengan después: un sprite en x = 0 tapa a los siguientes de
// sus líneas si antes hay otro en ellas con otra x (el primero, fuera de la pantalla).
static int mascara(int n, int y, int h) {
    uint8_t tam = (uint8_t)(h / 8 - 1);
    poner_sprite(n, y, tam, 0, 1);
    poner_sprite(n + 1, y, tam, 0, 0);
    return n + 2;
}

// Las hojas k0..k1-1 en la tabla desde el sprite n; su posición la pone mover_hojas en cada imagen.
static int hojas_sprites(int n, int k0, int k1) {
    for (int k = k0; k < k1; ++k) {
        const Gid* g = &tienda_gid[T.gid_hoja[k]];
        const Pieza* pz = &tienda_piezas[g->pz];
        const uint16_t c = T.hoja_celda[k];
        for (uint8_t i = g->npz; i; --i, ++pz, ++n)
            poner_sprite(n, -128, pz->tam, (uint16_t)(g->linea << 13 | (c + pz->c0)),
                         (uint16_t)(hojas[k].x + pz->dx + 128));
    }
    return n;
}

static inline int movil_pos(int m) { return (T.movil[m].pos + 128) >> 8; }

// Las persianas de la tabla j en su sitio de esta imagen: solo las y (el VDP avanza de sprite en sprite).
static void mover_hojas(int j) {
    if (T.ini_panel[j] == SIN_HOJA && T.ini_puerta[j] == SIN_HOJA) return;
    vdp_reg(0x0F, 8);
    if (T.ini_panel[j] != SIN_HOJA) {
        int k = movil_pos(M_PANEL);
        VDP_CTRL32 = CMD_VRAM_W(BASE_SAT + T.ini_panel[j] * 8);
        for (int i = 0; i < T.pz_panel; ++i) VDP_DATA = (uint16_t)(k ? T.pz_y[i] - k : 0);   // (0: fuera)
    }
    if (T.ini_puerta[j] != SIN_HOJA) {
        int k = movil_pos(M_PUERTA);
        VDP_CTRL32 = CMD_VRAM_W(BASE_SAT + T.ini_puerta[j] * 8);
        for (int i = T.pz_panel; i < T.pz_total; ++i)
            VDP_DATA = (uint16_t)(!k ? 0 : T.pz_y[i] & 0x4000 ? (T.pz_y[i] & 0x3FFF) - k : T.pz_y[i] + k);
    }
    vdp_reg(0x0F, 2);
}

// Sube las persianas a su sitio (una vez, hasta que una casilla las pise). Con el paso anterior ya en pantalla.
static int hojas_cargar(void) {
    if (T.hojas_vram) return 1;
    if ((uint8_t)(T.ncola - T.icola) > NCOLA - N_HOJAS - 1) { ++T.cola_llena; return 0; }
    for (int k = 0; k < CASILLAS; ++k) { T.cas_falta[k] = 0; T.cas_gid[k] = 0xFFFF; }
    T.cas_hay = 0;
    for (int k = 0; k < N_HOJAS; ++k) {
        const Gid* g = &tienda_gid[T.gid_hoja[k]];
        encolar((uint16_t)(T.hoja_celda[k] * 32), (uint16_t)(g->ncel * 16), tienda_spr_celdas + (uint32_t)g->celda * 32);
    }
    T.hojas_vram = 1;
    return 1;
}

// ¿Está entero en la ventana del vendedor (detrás de la puerta)?
static int en_ventana(const Sello* s) {
    return ancla_x(s) >= PANEL_X && s->c.y0 >= 9 && s->c.y1 <= 105;
}
static int sprites_lista(int j, int n, Sello* s, int cuantos, int ventana) {
    for (s += cuantos; cuantos; --cuantos) {
        --s;                                    // encima: lo último dibujado
        if (ventana < 0 || en_ventana(s) == ventana) n = sprites_sello(j, n, s);
    }
    return n;
}

void tienda_cambio(void) {
    Pant* p = pant_de(VAR32(0x406));
    // Un paso no pisa al anterior: hasta que se vea (sus patrones pueden tardar un par de imágenes), la tabla y la
    // cola son suyas. Lo demás se hace con las interrupciones abiertas: cerradas, el vblank siguiente empezaba con la
    // imagen por la línea 30-60. (El límite, por si no hay vblank: unas 10 imágenes.)
    for (uint32_t i = 60000; i && *(volatile uint8_t*)&T.pend; --i) {}
    T.pend = 0;
    int j = T.sat_vis ^ 1;
    int n = 0;
    T.nrecorte = 0;
    T.ranuras[j] = 0;
    T.ini_panel[j] = T.ini_puerta[j] = SIN_HOJA;
    T.meta_pend[M_PUERTA] = (int16_t)(VAR16(0x4EC) << 8);
    T.meta_pend[M_PANEL] = (int16_t)(VAR16(0x4EE) << 8);
    T.meta_pend[M_CASILLAS] = (int16_t)(T.meta_h << 8);
    int puerta = !p->vacia && (T.meta_pend[M_PUERTA] || T.movil[M_PUERTA].pos);
    int panel = !p->vacia && (T.meta_pend[M_PANEL] || T.movil[M_PANEL].pos);
    if ((puerta || panel) && !hojas_cargar()) puerta = panel = 0;
    int v = puerta ? 0 : -1;                    // con la puerta, primero lo que no está detrás de ella
    n = sprites_lista(j, n, p->per, p->nper, v);
    n = sprites_lista(j, n, p->dyn, p->ndyn, v);
    if (panel) {                                // sale por abajo de su hueco: tapada desde la línea 183
        n = mascara(n, 183, 32);
        n = mascara(n, 208, 16);
        T.ini_panel[j] = (uint8_t)n;
        n = hojas_sprites(n, 0, 1);
    }
    if (puerta) {                               // se esconde tras el marco (y el margen de arriba): hasta la línea 8 y
        n = mascara(n, 9 - 32, 32);             // de la 105 a la 152
        n = mascara(n, 105, 32);
        n = mascara(n, 137, 16);
        T.ini_puerta[j] = (uint8_t)n;
        n = hojas_sprites(n, 1, N_HOJAS);
        n = sprites_lista(j, n, p->per, p->nper, 1);
        n = sprites_lista(j, n, p->dyn, p->ndyn, 1);
    }
    if (T.nrecorte && (uint8_t)(T.ncola - T.icola) < NCOLA)     // las piezas recortadas, con los demás patrones
        encolar((uint16_t)((RECORTE0 + j * RECORTE_N) * 32), (uint16_t)(T.nrecorte * 16), T.recorte);
    T.cola_pend = T.ncola;
    if (n > T.sprites_max) T.sprites_max = (uint16_t)n;
    if (n > 80) n = 80;
    if (!n) poner_sprite(n++, -128, 0, 0, 0);
    T.sat[(n - 1) * 4 + 1] &= 0xFF00;           // el último acaba la lista
    T.sat_pend = (uint8_t)j;
    T.sat_n_pend = (uint8_t)n;
    T.boca_pend = p->boca;
    T.vacia_pend = p->vacia;
    T.paso_pend = T.paso;
    ++T.paso;
    T.lleno = 0;
    __asm__ volatile("" : : : "memory");
    T.pend = 1;                                 // desde aquí es del vblank
    T.pant[0].sucia = T.pant[1].sucia = 1;      // el paso siguiente en cada pantalla la redibuja
    p->nr = 0;                                  // lo tapado en el paso que se acaba ya está aplicado
    for (uint8_t i = 0; i < p->ndyn; ++i) p->dyn[i].c0 = 0;
    for (uint8_t i = 0; i < p->nper; ++i) p->per[i].c0 = 0;
}

// ---- en cada imagen (vblank) ------------------------------------------------------------------------------------

#define PALABRAS_LINEA 95                       // DMA a la VRAM por línea del vblank (H40: 205 bytes)

static void movil_meta(Movil* m, int16_t meta) {
    m->meta = meta;                             // en unas 4 imágenes (lo que dura un paso): velocidad casi constante
    m->vel = (int16_t)((meta - m->pos) / 4);
    if (!m->vel) m->pos = meta;
}
static void movil_avanza(Movil* m) {
    if (m->pos == m->meta) return;
    m->pos = (int16_t)(m->pos + m->vel);
    if (m->vel > 0 ? m->pos > m->meta : m->pos < m->meta) m->pos = m->meta;
}

// Las dos ranuras de las casillas: por columnas, las últimas h líneas de la persiana y ruido debajo.
static void ranuras_imagen(void) {
    int h = movil_pos(M_CASILLAS);
    ++T.vez;
    for (int v = 0; v < 2; ++v) {
        const uint8_t* pe = tienda_persiana + (28 - h) * 4;
        const uint8_t* ru = tienda_persiana + 448 * (1 + ((T.vez + v) & 3)) + h * 4;
        uint16_t vr = (uint16_t)((RANURA0 + 16 * v) * 32);
        for (int c = 0; c < 4; ++c, pe += 112, ru += 112, vr += 128) {
            if (h) vdp_dma(CMD_VRAM_DMA(vr), pe, (uint16_t)(h * 2));
            if (h < 28) vdp_dma(CMD_VRAM_DMA(vr + h * 4), ru, (uint16_t)((28 - h) * 2));
        }
    }
}

// Líneas que quedan de vblank (de menos si acaso: el contador V de NTSC cuenta dos veces de $E5 a $EA).
static inline int lineas_quedan(void) {
    uint8_t v = *(volatile uint8_t*)0xC00008;
    return v < 224 ? 0 : 256 - v;
}

// Las celdas que han cambiado en las casillas: un solo DMA por casilla, de la primera que cambia a la última (cada
// casilla entera en un vblank: no se ve a medias). Los registros del VDP se escriben aquí mismo: con vdp_dma por
// cada tramo, prepararlos costaba más que copiar (casi 2 líneas por tramo y solo daba tiempo a media docena).
_Static_assert(CASILLA0 * 32 >= 0x8000 && RANURA0 * 32 <= 0xC000, "la segunda palabra de la orden de DMA es fija");
static void casillas_imagen(int apagada) {
    T.cas_hay = 0;
#ifdef MUSICA
    if (!MUSICA_SEGURO) musica_vedar();         // (el veto se quita con MUSICA_SOLTAR, al final de tienda_imagen)
#endif
    volatile uint16_t* const orden = (volatile uint16_t*)&VDP_CTRL32;
    volatile uint16_t segunda = 0x0082;         // DMA a $8000-$BFFF; la última palabra de la orden sale de la RAM
    uint16_t* falta = T.cas_falta;
    const uint16_t* de = T.cas_gid;
    uint16_t vram = CASILLA0 * 32;
    for (int k = CASILLAS; k; --k, ++falta, ++de, vram += 16 * 32) {
        const uint16_t m = *falta;
        if (!m) continue;
        if (!apagada && lineas_quedan() < 5) { T.cas_hay = 1; return; }
        uint16_t i = 0, j = 15, t = m;
        if (!(uint8_t)t) { t >>= 8; i = 8; }
        for (; !(t & 1); t >>= 1) ++i;
        t = m;
        if (!(t & 0xFF00)) { t = (uint16_t)(t << 8); j = 7; }
        for (; !(t & 0x8000); t = (uint16_t)(t << 1)) --j;
        const uint16_t n = (uint16_t)((j - i + 1) << 4);       // palabras
        const uint16_t salto = (uint16_t)(i << 5), vr = (uint16_t)(vram + salto);
        const uint8_t* src = tienda_spr_celdas + (uint32_t)tienda_gid[*de].celda * 32 + salto;
        if (((uint32_t)src ^ ((uint32_t)src + 2 * n - 1)) >> 17) dma(vr, src, n);  // cruza 128 KB
        else {
            const uint32_t o = (uint32_t)src >> 1;
            *orden = (uint16_t)(0x9300 | (uint8_t)n);
            *orden = (uint16_t)(0x9400 | (n >> 8));
            *orden = (uint16_t)(0x9500 | (uint8_t)o);
            *orden = (uint16_t)(0x9600 | (uint8_t)((uint16_t)o >> 8));
            *orden = (uint16_t)(0x9700 | ((uint16_t)(o >> 16) & 0x7F));
            *orden = (uint16_t)(0x4000 | (vr & 0x3FFF));
            *orden = segunda;
        }
        *falta = 0;
    }
}

// La tabla del paso publicado, con todos sus patrones ya en la VRAM.
static void ensenar(void) {
    vdp_dma(CMD_VRAM_DMA(BASE_SAT), T.sat, (uint16_t)(T.sat_n_pend * 4));
    if (T.vacia_pend != T.vacia_vis) {
        for (int r = 0; r < 25; ++r)
            if (T.vacia_pend) vram_cero((uint16_t)(VRAM_PLANE_B + r * 128), 20);
            else fondo_fila(r);
        if (!T.vacia_pend && VAR16(0x428)) parche(3, 0);
        T.vacia_vis = T.vacia_pend;
        T.boca_vis = 0;
    }
    if (!T.vacia_vis && T.boca_pend != T.boca_vis) {
        if (T.boca_vis) parche(T.boca_vis - 1, 1);
        if (T.boca_pend) parche(T.boca_pend - 1, 0);
        T.boca_vis = T.boca_pend;
    }
    for (int m = 0; m < N_MOVILES; ++m) movil_meta(&T.movil[m], T.meta_pend[m]);
    T.sat_vis = T.sat_pend;
    T.paso_vis = T.paso_pend;
    T.pend = 0;
}

// ¿Están ya en la VRAM todos los patrones de la tabla publicada?
static inline int tabla_lista(void) {
    return T.pend && !T.cas_hay && (int8_t)(T.icola - T.cola_pend) >= 0;
}

// Primero lo que se ve en esta imagen, con el vblank entero por delante: el cambio de tabla (si sus patrones llegaron
// en los de antes) y las persianas. Luego, en las líneas que queden, casillas, letras y patrones de la tabla
// siguiente (un DMA fuera del vblank va diez veces más lento), y si con eso está completa y sobra vblank, se enseña ya.
void tienda_imagen(void) {
    int apagada = !T.encendida;
    for (int m = 0; m < N_MOVILES; ++m) movil_avanza(&T.movil[m]);
    if (tabla_lista() && (apagada || lineas_quedan() > 20)) {
        ensenar();
        if (apagada) {
            T.encendida = 1;
            vdp_reg(0x01, reg1(1));
        }
    }
    mover_hojas(T.sat_vis);
    if (T.ranuras[T.sat_vis]) ranuras_imagen();
    if (T.cas_hay) casillas_imagen(apagada);
    if (T.texto_pend) {
        T.texto_pend = 0;
        for (int b = 0; b < (TEXTO_N + 7) / 8; ++b) {
            uint8_t m = T.texto_sucio[b];
            if (!m) continue;
            for (int i = 0; i < 8 && (apagada || lineas_quedan() > 3); ++i) {
                if (!(m & (1 << i))) continue;
                int c = b * 8 + i;
                if (c < TEXTO_N) dma((uint16_t)((T.texto0 + c) * 32), &T.texto[c * 8], 16);
                m &= (uint8_t)~(1 << i);
            }
            T.texto_sucio[b] = m;
            if (m) { T.texto_pend = 1; break; }
        }
    }
    while (T.icola != *(volatile uint8_t*)&T.ncola) {
        Copia* q = &T.cola[T.icola & (NCOLA - 1)];
        int n = apagada ? q->palabras : (lineas_quedan() - 2) * PALABRAS_LINEA;
        if (n < 16) break;
        if (n > q->palabras) n = q->palabras;
        if (((uint32_t)q->src ^ ((uint32_t)q->src + 2 * n - 1)) >> 17) dma(q->vram, q->src, (uint32_t)n);
        else vdp_dma(CMD_VRAM_DMA(q->vram), q->src, (uint16_t)n);
        q->vram = (uint16_t)(q->vram + 2 * n);  // (lo que no quepa, en la imagen siguiente)
        q->src += 2 * n;
        q->palabras = (uint16_t)(q->palabras - n);
        if (q->palabras) break;
        ++T.icola;
    }
    // (sin encender la pantalla ni rehacer el plano del final aquí: eso, solo con el vblank entero)
    if (!apagada && tabla_lista() && T.vacia_pend == T.vacia_vis && lineas_quedan() > 8) {
        ensenar();
        mover_hojas(T.sat_vis);                 // las y de las persianas en la tabla nueva
    }
    MUSICA_SOLTAR();
}
