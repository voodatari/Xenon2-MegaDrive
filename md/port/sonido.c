// SPDX-License-Identifier: GPL-3.0-or-later
// Sonido de Xenon 2 en la Mega Drive: el 68000 imita los 4 canales de Paula y los mezcla en mono; el Z80 (dac.s80)
// saca la mezcla al DAC del YM2612 a ritmo fijo (temporizador A, ~10,6 kHz). Ideas tomadas del reproductor de MOD
// de Titan (mezcla en el 68000, anillo en la RAM del Z80, el Z80 solo marca el ritmo); el código es propio.
//
// Lo que el juego hace con Paula (conocimiento/re-notes/audio-notes.md) y cómo se imita:
// - escribe LC/LEN/PER/VOL en los registros (aquí, RAM en HW_BASE) y enciende el canal con DMACON: los enganches de
//   las escrituras a DMACON (sonido_dmacon) guardan el LC/LEN de ese momento, porque en los efectos el juego ya ha
//   puesto el LC/LEN del bucle de silencio antes de acabar la VBL;
// - al final de cada imagen (sonido_imagen) se aplican encendidos y apagados y se leen periodo y volumen;
// - al acabar cada vuelta del búfer el canal sigue con el LC/LEN que haya en los registros (como Paula).
// El modelo de todo esto, con la misma aritmética, está en herramientas/sonido/mezcla.py.
//
// Mezcla: por tramos de hasta 64 muestras, dos canales a la vez (sonido_mezcla.s): la pareja 0+3 deja su suma en un
// búfer y la 1+2 le suma la suya, recorta a 8 bits y deja los bytes del DAC, que se copian al anillo del Z80.
//
// Cuándo: cada imagen trae su cuota de muestras, lo que el Z80 ha leído desde la imagen anterior más una corrección
// hacia 1,5 cuotas en el anillo (212,39 en PAL según la cuenta del temporizador A; en BlastEm sale un 1,3 % menos y
// una imagen tardía lee más), que se mezcla con el estado de Paula de esa imagen. Se mezcla mientras el juego espera la imagen
// siguiente (enganche del bucle de espera $2034, sonido_ocio), por tramos; lo que quede se termina en la siguiente
// interrupción de imagen, antes de leer los registros nuevos. Mezclarlo todo en la interrupción hacía que el juego
// perdiera el momento de cambiar de pantalla (el vblank) y el paso se iba a 4 imágenes. El Z80 va 1,5 cuotas por
// detrás (unos 30 ms), así que una cuota terminada en la interrupción siguiente llega a tiempo.
//
// Memoria: la RAM del controlador está llena. El estado de los canales va en registros del Amiga que el juego no
// lee ni escribe nunca (medido con banco.exe --vigilar en 9 partidas): HW_BASE+$1A0-$1FF (COLOR16-31 y los de ECS),
// HW_BASE+$10C-$143 y HW_BASE+$DA-$FF. El búfer de los tramos es fijo (sonido_buf, 128 bytes): sonido_ocio corre en
// la pila del juego, que no se sabe cuánto sitio deja.
#include <stdint.h>
#include "juego.h"
#include "escena.h"

#define HW16(o) (*(volatile uint16_t*)(HW_BASE + (o)))
#define Z80_RAM ((volatile uint8_t*)0xA00000)
#define Z80_BUS (*(volatile uint16_t*)0xA11100)
#define Z80_RESET (*(volatile uint16_t*)0xA11200)
#define PSG (*(volatile uint8_t*)0xC00011)

#define POSB 0x0FF0                 // posición de lectura del Z80 / 4 (dac.s80)
#define ANILLO 0x1000               // 1024 muestras
#define ANILLO_N 1024
#define TRAMO 64                    // muestras por tramo de mezcla
#define TRAMO_OCIO 32               // en la espera del juego (lo que puede retrasar el cambio de pantalla)
#ifndef TA_N
#define TA_N 5                      // dac.s80: TA = 1024 - TA_N (construir.py --ta)
#endif
#define RELOJ_PAULA 3546895ULL      // ciclos de color por segundo (PAL)
// paso 16.16 = K / periodo; K = reloj de Paula * 65536 / frecuencia del DAC (reloj maestro / 7 / 144 / N: el temporizador A avanza una vez por muestra FM)
#define K_DE(maestro) ((uint32_t)(RELOJ_PAULA * 65536 * TA_N * 7 * 144 / (maestro)))
#define K_PAL K_DE(53203424ULL)
#define K_NTSC K_DE(53693175ULL)
#define BLOQUE 16                   // bytes por petición del bus del Z80 (menos de un periodo de muestra)
// cuota por imagen, 16.16: líneas * 3420 ciclos maestros / (1008 * TA_N) ciclos maestros por muestra
#define CUOTA_DE(lineas) ((uint32_t)(3420ULL * (lineas) * 65536 / (1008 * TA_N)))

typedef struct {
    const int8_t* ptr;              // 0: principio de la vuelta (dirección de la ROM)
    uint32_t pos;                   // 4: posición 16.16 desde ptr
    uint32_t paso;                  // 8: 16.16 por muestra de salida (0 = callado)
    const int8_t* vol;              // 12: tabla de volumen (sonido_vol + 256 * volumen)
    uint16_t tam;                   // 16: bytes de la vuelta
    uint16_t per;                   // 18: periodo con que se calculó paso
    uint8_t act;                    // 20: DMA del canal encendido
    uint8_t v;                      // 21: volumen 0-64
    uint16_t libre;
} Canal;
typedef struct {
    uint32_t lc;                    // LC y LEN en el momento del encendido
    uint16_t len;
    uint8_t que;                    // 1 = encender, 2 = apagar (lo último que pasó en la VBL)
    uint8_t libre;
} Pendiente;
typedef struct {
    uint32_t k;                     // paso 16.16 = k / periodo (según la frecuencia del Z80 en esta consola)
    uint32_t modulo;                // dirección en la ROM del módulo cargado en $54E00 (0 = ninguno)
    uint16_t escribe;               // siguiente posición del anillo que escribe el 68000
    uint16_t dma;                   // bits 0-3 de DMACON como los ve el juego
    uint8_t listo;
    uint8_t ocupado;                // sonido_ocio está mezclando (la interrupción no toca el búfer)
    uint8_t tarde;                  // la interrupción de imagen ha llegado mientras: el cierre lo hace sonido_ocio
    uint8_t pal;
    uint16_t quedan;                // 16: muestras de la cuota de esta imagen sin mezclar (enganches.s lo mira)
    uint16_t fraccion;              // parte fraccionaria de las cuotas
    uint8_t partida;                // 20: el juego está en una partida (lo pone enganches.s en cada espera)
    uint16_t lee_ant;               // 22: lo que había leído el Z80 en el cierre anterior
} Estado;
_Static_assert(sizeof(Canal) == 24 && sizeof(Pendiente) == 8 && sizeof(Estado) <= 24, "caben en los huecos de HW_BASE");
_Static_assert(__builtin_offsetof(Estado, quedan) == 16 && __builtin_offsetof(Estado, partida) == 20,
               "enganches.s: eng_ocio_c mira HW_BASE+$13C y escribe HW_BASE+$140");
#define CANAL ((Canal*)(HW_BASE + 0x1A0))
#define SILENCIO ((Canal*)(HW_BASE + 0xDA))     // el que ocupa el sitio de un canal apagado: lee un cero fijo
#define PEND ((Pendiente*)(HW_BASE + 0x10C))
#define E (*(Estado*)(HW_BASE + 0x12C))

extern const int8_t sonido_vol[65 * 256];       // tablas.s: ((muestra * v) >> 6) + 128, v = 0..64, por byte sin signo
extern const uint8_t sonido_recorte[1024];      // tablas.s: suma -512..511 -> DAC (la mitad, recortada, + $80)
extern const uint8_t z80_programa[], z80_programa_fin[];
extern const struct { uint16_t sector; uint16_t alto, bajo; } sonido_modulos[];   // tablas.s
// sonido_mezcla.s
void mezclar_par(Canal* a, Canal* b, int16_t* buf, uint8_t* bytes, int n, int modo, const uint8_t* recorte);
void sonido_copiar(const uint8_t* bytes, int n, volatile uint8_t* destino);
static const int8_t cero[2] = {0, 0};
static int16_t sonido_buf[TRAMO];   // la segunda pasada deja el byte i encima de la palabra i ya leída

static inline uint16_t sr_cortar(void) {
    uint16_t sr;
    __asm__ volatile("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr) : : "cc", "memory");
    return sr;
}
static inline void sr_poner(uint16_t sr) { __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "cc", "memory"); }

static inline void z80_pedir(void) {
    Z80_BUS = 0x0100;
    while (Z80_BUS & 0x0100) {}
}
static inline void z80_soltar(void) { Z80_BUS = 0; }

#ifdef MUSICA
void musica_iniciar(void);          // musica.c: la música grabada ocupa el Z80 (sin Paula imitada)
void musica_imagen(void);
#endif

void sonido_iniciar(int pal) {
#ifdef MUSICA
    (void)pal;
    musica_iniciar();
    return;
#endif
    PSG = 0x9F; PSG = 0xBF; PSG = 0xDF; PSG = 0xFF;   // PSG callado
    for (int c = 0; c < 4; ++c) {
        CANAL[c] = (Canal){0};
        PEND[c] = (Pendiente){0};
    }
    *SILENCIO = (Canal){.ptr = cero, .vol = sonido_vol};
    E = (Estado){0};
    E.k = pal ? K_PAL : K_NTSC;
    E.pal = (uint8_t)pal;
    E.escribe = (uint16_t)((pal ? CUOTA_DE(313) : CUOTA_DE(262)) * 3 / 2 >> 16);   // el Z80 empieza 1,5 cuotas detrás
    // La RAM del Z80 solo se puede escribir con el bus pedido y el Z80 fuera de reset (con reset, la consola y casi
    // todos los emuladores pierden las escrituras; BlastEm no). Se carga así y luego se le da un reset para que empiece
    // en 0: reset puesto con el bus aún pedido, bus soltado, reset quitado.
    Z80_RESET = 0x0100;
    z80_pedir();
    const uint8_t* p = z80_programa;
    volatile uint8_t* d = Z80_RAM;
    while (p < z80_programa_fin) *d++ = *p++;
    for (int i = 0; i < ANILLO_N; ++i) Z80_RAM[ANILLO + i] = 0x80;
    Z80_RAM[POSB] = 0;
    Z80_RAM[POSB + 1] = TA_N;                           // (para el banco de pruebas: la tasa)
    Z80_RESET = 0;
    z80_soltar();
    for (volatile int i = 0; i < 64; ++i) {}          // el reset del Z80 tiene que durar un poco
    Z80_RESET = 0x0100;
    E.listo = 1;
}

// Módulo cargado en $54E00 (para las muestras de la tienda y el final, que trae el módulo 6).
void sonido_carga(uint32_t sector) {
#ifdef MUSICA
    return;
#endif
    E.modulo = 0;
    for (int i = 0; sonido_modulos[i].sector != 0xFFFF; ++i)
        if (sonido_modulos[i].sector == sector)
            E.modulo = ((uint32_t)sonido_modulos[i].alto << 16) | sonido_modulos[i].bajo;
}

static const int8_t* rom(uint32_t lc) {
    lc &= 0x7FFFE;
    if (lc < 0x54E00) return (const int8_t*)lc;       // la imagen del juego está en la ROM en su dirección
    return E.modulo ? (const int8_t*)(E.modulo + lc - 0x54E00) : 0;
}

// bytes de una vuelta: los índices del bucle son de 16 bits con signo (las del juego tienen como mucho 15 KB)
static uint16_t tam_vuelta(uint16_t len) { return (len == 0 || len >= 0x4000) ? 0x7FFE : (uint16_t)(len * 2); }

// Escritura del juego a DMACON (enganches de enganches.s, con las interrupciones cortadas: el juego también las hace
// fuera de la VBL, al parar la música).
void sonido_dmacon(uint32_t v) {
#ifdef MUSICA
    return;
#endif
    uint16_t bits = v & 0xF;
    for (int c = 0; c < 4; ++c) {
        if (!(bits & (1 << c))) continue;
        if (v & 0x8000) {
            if (!(E.dma & (1 << c))) {                  // encendido: Paula toma LC/LEN ahora
                PEND[c].lc = ((uint32_t)HW16(0xA0 + 16 * c) << 16) | HW16(0xA2 + 16 * c);
                PEND[c].len = HW16(0xA4 + 16 * c);
                PEND[c].que = 1;
            }
        } else {
            PEND[c].que = 2;
        }
    }
    if (v & 0x8000) E.dma |= bits; else E.dma &= ~bits;
}

static void confirmar(void) {
    for (int c = 0; c < 4; ++c) {
        Canal* x = &CANAL[c];
        Pendiente* p = &PEND[c];
        uint8_t que = p->que;           // dentro de la interrupción de imagen: el juego no puede escribir a la vez
        uint32_t lc = p->lc;
        uint16_t len = p->len;
        p->que = 0;
        if (que == 1) {
            x->ptr = rom(lc);
            x->tam = tam_vuelta(len);
            x->pos = 0;
            x->act = x->ptr != 0;
        } else if (que == 2) {
            x->act = 0;
        }
        uint16_t per = HW16(0xA6 + 16 * c);
        if (per != x->per) {
            x->per = per;
            x->paso = per ? E.k / (per < 124 ? 124 : per) : 0;
        }
        uint16_t v = HW16(0xA8 + 16 * c) & 0x7F;
        if (v > 64) v = 64;
        x->v = (uint8_t)v;
        x->vol = sonido_vol + (v << 8);
    }
}

static Canal* voz(int c) {
    Canal* x = &CANAL[c];
    return (x->act && x->paso) ? x : SILENCIO;
}

// r * paso con dos mulu.w (r <= TRAMO): gcc llamaría a __mulsi3
static inline uint32_t por_r(uint16_t r, uint32_t paso) {
    uint32_t alto = paso >> 16, bajo = paso & 0xFFFF;
    __asm__("mulu.w %1,%0" : "+d"(alto) : "d"(r));
    __asm__("mulu.w %1,%0" : "+d"(bajo) : "d"(r));
    return (alto << 16) + bajo;
}

// muestras de salida hasta que acaba la vuelta del canal (como mucho r)
static int hasta_fin(Canal* x, int r) {
    if (x == SILENCIO) return r;
    uint32_t fin = (uint32_t)x->tam << 16;
    if (x->pos + por_r((uint16_t)r, x->paso) < fin) return r;     // casi siempre: sin división
    uint32_t q = (fin - x->pos + x->paso - 1) / x->paso;
    return q < (uint32_t)r ? (int)q : r;
}

// Vuelta toda a cero (el bucle de silencio $2ABA0 que el juego pone tras cada nota, o el final de una muestra): el
// canal se calla hasta que el juego lo vuelva a encender; Paula daría los mismos ceros.
static int a_cero(const int8_t* p, uint16_t tam) {
    if (tam > 256) return 0;
    const uint16_t* w = (const uint16_t*)p;
    for (uint16_t i = 0; i < tam; i += 2)
        if (*w++) return 0;
    return 1;
}

// fin de la vuelta: el canal sigue con el LC/LEN que haya en los registros (como Paula)
static void recargar(int c) {
    Canal* x = &CANAL[c];
    if (!x->act) return;
    while ((x->pos >> 16) >= x->tam) {
        x->pos -= (uint32_t)x->tam << 16;
        const int8_t* p = rom(((uint32_t)HW16(0xA0 + 16 * c) << 16) | HW16(0xA2 + 16 * c));
        x->tam = tam_vuelta(HW16(0xA4 + 16 * c));
        if (!p || a_cero(p, x->tam)) { x->act = 0; return; }
        x->ptr = p;
    }
}

// La pareja ca + cb en [0, m): sal 0 = suma a buf, 1 = su suma a bytes, 2 = buf + su suma a bytes
static void pasada(int ca, int cb, int16_t* buf, uint8_t* bytes, int m, int sal) {
    int k = 0;
    while (k < m) {
        Canal* a = voz(ca);
        Canal* b = voz(cb);
        int r = hasta_fin(b, hasta_fin(a, m - k));
        uint8_t va = a == SILENCIO ? b->v : a->v, vb = b == SILENCIO ? a->v : b->v;
        int vol = (va == 64 && vb == 64) ? 1 : (va == 32 && vb == 32) ? 2 : 0;
        mezclar_par(a, b, buf + k, bytes + k, r, vol | sal << 2, sonido_recorte + 512);
        k += r;
        recargar(ca);
        recargar(cb);
    }
}

// n muestras (con el estado de los canales que haya) al anillo
static void mezclar(int n) {
    while (n > 0) {
        int m = n < TRAMO ? n : TRAMO;
        int16_t* buf = sonido_buf;
        uint8_t* bytes = (uint8_t*)buf;
        int p1 = voz(0) != SILENCIO || voz(3) != SILENCIO;
        int p2 = voz(1) != SILENCIO || voz(2) != SILENCIO;
        if (p1 && p2) {
            pasada(0, 3, buf, bytes, m, 0);
            pasada(1, 2, buf, bytes, m, 2);
        } else if (p1 || p2) {
            pasada(p1 ? 0 : 1, p1 ? 3 : 2, buf, bytes, m, 1);
        } else {                                        // silencio: el Z80 deja $80 en cada byte que lee
            E.escribe = (uint16_t)((E.escribe + m) & (ANILLO_N - 1));
            n -= m;
            continue;
        }
        // al anillo, con el bus pedido menos de un periodo de muestra del Z80 cada vez: no pierde ninguna. Sin
        // interrupciones mientras tanto: la de imagen, larga, dejaría parado al Z80 (pierde muestras)
        const uint8_t* s = bytes;
        int resto = m;
        while (resto > 0) {
            uint16_t w = E.escribe;
            int b = resto < BLOQUE ? resto : BLOQUE;
            if (b > ANILLO_N - w) b = ANILLO_N - w;
            uint16_t sr = sr_cortar();
            z80_pedir();
            sonido_copiar(s, b, Z80_RAM + ANILLO + w);
            z80_soltar();
            sr_poner(sr);
            E.escribe = (uint16_t)((w + b) & (ANILLO_N - 1));
            s += b;
            resto -= b;
        }
        n -= m;
    }
}

// Cierre de una imagen: lo que falte de su cuota, los registros nuevos de Paula y la cuota de la imagen que empieza.
static void cerrar(void) {
    if (E.quedan) mezclar(E.quedan);
    E.quedan = 0;
    uint32_t cuota = E.pal ? CUOTA_DE(313) : CUOTA_DE(262);
    z80_pedir();
    uint16_t lee = (uint16_t)(Z80_RAM[POSB] * 4);
    z80_soltar();
    // lo escrito que el Z80 aún no ha leído: se lleva hacia 1,5 cuotas. Si se sale de 1/4 a 3,5 cuotas (al cargar,
    // tras imágenes sin interrupción) se vuelve a empezar 1,5 cuotas por delante.
    int16_t c = (int16_t)(cuota >> 16);
    int16_t objetivo = (int16_t)(cuota * 3 / 2 >> 16);
    int16_t lleno = (int16_t)((E.escribe - lee) & (ANILLO_N - 1));
    int16_t leido = (int16_t)((lee - E.lee_ant) & (ANILLO_N - 1));
    E.lee_ant = lee;
    if (lleno < c / 4 || lleno > 7 * c / 2) {
        E.escribe = (uint16_t)((lee + objetivo) & (ANILLO_N - 1));
        lleno = objetivo;
        leido = c;
    }
    uint16_t sr = sr_cortar();                          // sonido_dmacon puede llegar desde la interrupción del juego
    confirmar();
    sr_poner(sr);
    // la cuota de la imagen que empieza: lo que ha leído el Z80 desde el cierre anterior, más 1/8 de lo que falta (o
    // sobra) hasta el objetivo. Sigue así al reloj del Z80 de verdad (en BlastEm, un 1,3 % más lento que la cuenta) y
    // a las imágenes sin interrupción, sin saltos. Una imagen tardía no se arrastra: la siguiente lee menos.
    int32_t f = (int32_t)E.fraccion + ((int32_t)leido << 16) + (int32_t)(objetivo - lleno) * 8192;
    if (f < 0) f = 0;
    if (f > 5 * (int32_t)cuota / 2) f = 5 * (int32_t)cuota / 2;
    E.quedan = (uint16_t)(f >> 16);
    E.fraccion = (uint16_t)f;
    if (E.partida) {                                    // en partida no hay tiempo (medido): silencio
        E.escribe = (uint16_t)((E.escribe + E.quedan) & (ANILLO_N - 1));
        E.quedan = 0;
    }
}

// Al final de la interrupción de imagen.
void sonido_imagen(void) {
#ifdef MUSICA
    musica_imagen();
    return;
#endif
#ifdef SIN_SONIDO
    return;
#endif
    if (!E.listo) return;
    if (E.ocupado) {                                    // a medio tramo de sonido_ocio: que cierre él
        E.tarde = 1;
        return;
    }
    cerrar();
}

// Desde el bucle de espera del juego ($2034, enganches.s), con las interrupciones abiertas, si queda cuota.
void sonido_ocio(void) {
    E.ocupado = 1;
    int m = E.quedan < TRAMO_OCIO ? E.quedan : TRAMO_OCIO;
    mezclar(m);
    E.quedan = (uint16_t)(E.quedan - m);
    for (;;) {
        uint16_t sr = sr_cortar();
        if (!E.tarde) {
            E.ocupado = 0;
            sr_poner(sr);
            return;
        }
        E.tarde = 0;
        sr_poner(sr);
        cerrar();
    }
}
