// SPDX-License-Identifier: GPL-3.0-or-later
// Efectos de sonido con la música grabada (MUSICA): en vez de las muestras de Paula, el FM del YM2612 y el ruido del
// PSG. md/gen/efectos.py hace al construir la ROM un guion por efecto (por cada VBL del juego: frecuencia y nivel del
// canal FM, periodo y nivel del ruido) imitando lo que el controlador de efectos del juego haría con Paula; aquí se
// siguen los guiones.
//
// - Órdenes: los enganches de la VBL del juego en $2170 y $2186 (enganches.s) apuntan lo que lee de $414 (AUD2) y
//   $418 (AUD1). AUD1 va al canal FM 1 y AUD2 al 2. El efecto se corta cuando el registro del controlador del juego
//   para ese canal se apaga (fin, otra orden, o effects_off al reaparecer la nave). La tienda trae su copia del
//   controlador con los mismos efectos sintéticos ($00-$16): valen los mismos guiones, que acaban solos o con otra
//   orden; sus muestras ($80-$83, siempre en AUD0) van al DAC en lugar de la música (musica.c), que ahí no suena.
// - FM: el Z80 tiene el YM2612 (las muestras de la música van a su DAC), así que el 68000 deja las escrituras en una
//   cola de su RAM (FMCOLA, musica.s80) en la misma petición del bus que musica_imagen, una vez por imagen.
// - Ruido: el PSG lo escribe el 68000 directamente. El canal de ruido con la tasa del tono 3 (que así queda mudo), para
//   poder llevarla como la tasa de Paula. Uno solo: lo tiene el último efecto que lo pide.
#ifdef MUSICA
#include <stdint.h>
#include "juego.h"

#define Z80_RAM ((volatile uint8_t*)0xA00000)
#define PSG (*(volatile uint8_t*)0xC00011)
#define FMCOLA 0x0E00               // musica.s80: 128 entradas (registro de la parte I, valor); registro 0 = libre
#define MAX_ESC 40                  // escrituras al FM por imagen como mucho (en la pila de musica_imagen)

typedef struct {
    const uint8_t* guion;           // 0: imagen siguiente del guion (0 = callado)
    const uint8_t* fin;             // 4
    const uint8_t* bucle;           // 8: (0 = sin bucle)
    uint16_t fm;                    // 12: lo último escrito en $A4/$A0 ($FFFF = nada)
    uint8_t inst;                   // 14: instrumento cargado en el canal ($FF = ninguno)
    uint8_t tl;                     // 15: lo último escrito en el TL de la portadora ($FF = nada)
    uint8_t reg_tl;                 // 16: registro del TL de la portadora (sin el canal)
    uint8_t pulsar;                 // 17: la tecla se pulsa tras escribir la primera imagen
    uint8_t libre[2];
} Voz;
typedef struct {
    Voz voz[2];                     // 0: AUD1 (FM 1), AUD2 (FM 2)
    int16_t orden[2];               // 40: lo leído de $418 y $414 en la VBL del juego (enganches.s), -1 = nada
    uint8_t escribe;                // 44: entrada siguiente de FMCOLA
    uint8_t ruido;                  // 45: voz con el ruido del PSG (1 = AUD1, 2 = AUD2, 0 = nadie)
    uint16_t ruido_n;               // 46: periodo del tono 3 escrito
    uint8_t ruido_at;               // 48: atenuación del ruido escrita
    uint8_t listo;                  // 49
    uint16_t perdidas;              // 50: imágenes en que la cola no tenía sitio (para el depurador)
    uint8_t* esc;                   // 52: escrituras de esta imagen (registro, valor), en la pila de musica_imagen
    uint8_t n_esc;                  // 56
    uint8_t prueba_sig;             // 57: (EFECTOS_PRUEBA) efecto siguiente
    uint16_t prueba_imagen;         // 58
    uint8_t callar_todo;            // 60: la tienda ha parado su sonido
} Efectos;
// En los huecos de HW_BASE que la Paula imitada de sonido.c no usa con la música grabada (musica.c usa $1A0-$1AF). La
// RAM del controlador está llena: nada en .bss.
#define EF (*(Efectos*)(HW_BASE + 0x1B0))
_Static_assert(sizeof(Voz) == 20 && sizeof(Efectos) <= 0x50, "cabe en HW_BASE+$1B0-$1FF");
_Static_assert(__builtin_offsetof(Efectos, orden) == 40, "enganches.s: eng_efecto_* escriben HW_BASE+$1D8/$1DA");

extern const uint8_t efectos_instrumentos[];        // tablas.s (gen/efectos.py): 32 bytes cada uno
extern const uint8_t* const efectos_guiones[];      // por orden ($00-$91), 0 = ninguno
#define N_ORDENES 0x92

void musica_muestra(uint8_t n);     // musica.c
void musica_callar(void);

// El controlador de la tienda (enganches.s): su rutina de órdenes ($647A6; las de $414 y $418 ya las apuntan los
// enganches de la VBL) y la de parar ($6478A).
void tienda_orden(uint32_t d0) {
    if ((d0 & 0xFF) >= 0x80 && (d0 & 0x7F) < 4) musica_muestra((uint8_t)(d0 & 3));
}
void tienda_callar(void) {
    EF.callar_todo = 1;
    musica_callar();
}

static void fm(uint8_t reg, uint8_t val) {
    uint8_t n = EF.n_esc;
    if (n < MAX_ESC) {
        EF.esc[2 * n] = reg;
        EF.esc[2 * n + 1] = val;
        EF.n_esc = (uint8_t)(n + 1);
    }
}

static void psg_ruido(uint8_t at, uint16_t n) {
    if (n != EF.ruido_n) {
        EF.ruido_n = n;
        PSG = (uint8_t)(0xC0 | (n & 15));           // periodo del tono 3
        PSG = (uint8_t)((n >> 4) & 0x3F);
    }
    if (at != EF.ruido_at) {
        EF.ruido_at = at;
        PSG = (uint8_t)(0xF0 | at);
    }
}

static void callar(int c) {
    Voz* v = &EF.voz[c];
    if (v->guion) fm(0x28, (uint8_t)c);             // tecla suelta
    v->guion = 0;
    if (EF.ruido == c + 1) {
        psg_ruido(15, EF.ruido_n);
        EF.ruido = 0;
    }
}

static void empezar(int c, uint8_t orden) {
    if (orden >= N_ORDENES) return;
    const uint8_t* g = efectos_guiones[orden];
    if (!g) return;
    Voz* v = &EF.voz[c];
    uint16_t n = (uint16_t)(g[0] << 8 | g[1]), b = (uint16_t)(g[2] << 8 | g[3]);
    uint8_t inst = g[5];
    fm(0x28, (uint8_t)c);                           // tecla suelta (vuelve a empezar)
    if (inst != v->inst) {                          // otro instrumento: los registros que cambian (efectos_iniciar
        const uint8_t* p = efectos_instrumentos + 32 * inst;     // dejó uno entero)
        const uint8_t* a = efectos_instrumentos + 32 * v->inst;
        for (uint8_t k = 0; k < 30; ++k)
            if (p[k] != a[k]) fm((uint8_t)((k < 28 ? 0x30 + 4 * k : 0xB0 + 4 * (k - 28)) + c), p[k]);
        v->inst = inst;
        v->reg_tl = p[30];
    }
    v->guion = g + 6;
    v->fin = g + 6 + 6 * n;
    v->bucle = b == 0xFFFF ? 0 : g + 6 + 6 * b;
    v->fm = 0xFFFF;
    v->tl = 0xFF;
    v->pulsar = 1;
    if (EF.ruido == c + 1) EF.ruido = 0;            // el ruido lo vuelve a pedir su primera imagen
}

// Una imagen del guion de la voz c.
static void avanzar(int c, uint8_t nueva) {
    Voz* v = &EF.voz[c];
    if (!v->guion) return;
    if (v->guion == v->fin) {
        if (!v->bucle) {
            callar(c);
            return;
        }
        v->guion = v->bucle;
    }
    const uint8_t* e = v->guion;
    uint16_t f = (uint16_t)(e[0] << 8 | e[1]);
    uint8_t tl = e[2], at = e[3];
    uint16_t n = (uint16_t)(e[4] << 8 | e[5]);
    v->guion = e + 6;
    if (f && f != v->fm) {
        fm((uint8_t)(0xA4 + c), (uint8_t)(f >> 8));
        fm((uint8_t)(0xA0 + c), (uint8_t)f);
        v->fm = f;
    }
    if (tl != v->tl) {
        fm((uint8_t)(v->reg_tl + c), tl);
        v->tl = tl;
    }
    if (v->pulsar) {
        fm(0x28, (uint8_t)(0xF0 | c));
        v->pulsar = 0;
    }
    // el ruido: lo toma la voz que lo pide si está libre, si ya es suyo o si su efecto acaba de empezar
    if (at < 15) {
        if (!EF.ruido || EF.ruido == c + 1 || nueva) {
            EF.ruido = (uint8_t)(c + 1);
            psg_ruido(at, n);
        }
    } else if (EF.ruido == c + 1) {
        psg_ruido(15, EF.ruido_n);
        EF.ruido = 0;
    }
}

// (musica_iniciar, con el bus del Z80 pedido y antes de que el Z80 empiece) La cola, con las teclas sueltas y el
// instrumento 0 entero en los canales 1 y 2: luego, al cambiar de instrumento, basta con los registros que cambian.
void efectos_iniciar(void) {
    volatile uint8_t* q = Z80_RAM + FMCOLA;
    for (int i = 0; i < 256; ++i) q[i] = 0;
    uint8_t e = 0;
    for (uint8_t c = 0; c < 2; ++c) {
        q[e] = 0x28; q[e + 1] = c; e += 2;
        const uint8_t* p = efectos_instrumentos;
        for (uint8_t k = 0; k < 30; ++k, e += 2) {
            q[e] = (uint8_t)((k < 28 ? 0x30 + 4 * k : 0xB0 + 4 * (k - 28)) + c);
            q[e + 1] = p[k];
        }
        EF.voz[c] = (Voz){0};
        EF.voz[c].inst = 0;
        EF.voz[c].reg_tl = p[30];
        EF.orden[c] = -1;
    }
    EF.escribe = e;
    EF.ruido = 0;
    EF.ruido_n = 0xFFFF;
    EF.ruido_at = 15;
    EF.n_esc = 0;
    EF.callar_todo = 0;
    EF.prueba_sig = 0;
    EF.prueba_imagen = 0;
    PSG = 0x9F; PSG = 0xBF; PSG = 0xDF; PSG = 0xFF;   // PSG callado
    PSG = 0xE7;                                       // ruido blanco a la tasa del tono 3
    EF.listo = 1;
}

#ifdef EFECTOS_PRUEBA
// Banco de pruebas: los 41 efectos uno tras otro por AUD2, cada 120 imágenes, con la VBL de 50 Hz del juego.
static const uint8_t prueba_lista[] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11,
    0x12, 0x13, 0x14, 0x15, 0x16, 0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x8B, 0x8C,
    0x8D, 0x8E, 0x8F, 0x90, 0x91};
#endif

// Antes de que musica_imagen pida el bus: las escrituras al FM de esta imagen, en buf (2 * MAX_ESC bytes); devuelve
// cuántas. vbl = la VBL del juego ha ido en esta imagen.
uint8_t efectos_preparar(uint8_t vbl, uint8_t* buf) {
    if (!EF.listo) return 0;
    EF.esc = buf;
    EF.n_esc = 0;
#ifdef EFECTOS_PRUEBA
    uint16_t im = ++EF.prueba_imagen;
    vbl = (im % 6) != 0;
    if (im >= 240 && im % 120 == 0 && EF.prueba_sig < sizeof prueba_lista)
        EF.orden[1] = prueba_lista[EF.prueba_sig++];
    if (im % 120 == 100) callar(1);
    uint8_t juego = 1;
#else
    // qué controlador manda: $2094 apunta a la rutina de órdenes del juego o a la de la tienda
    uint32_t despacho = *(volatile uint32_t*)EF_DESPACHO & 0xFFFFFF;
    uint8_t juego = despacho == EF_ORDEN_JUEGO, tienda = despacho == TIENDA_ROM + 0x647A6 - 0x54E00;
    if (EF.callar_todo) {
        EF.callar_todo = 0;
        callar(0);
        callar(1);
    }
#endif
    if (vbl) for (int c = 0; c < 2; ++c) {
        int16_t o = EF.orden[c];
        EF.orden[c] = -1;
        uint8_t nueva = 0;
        if (o >= 0 && juego) {
            empezar(c, (uint8_t)o);
            nueva = 1;
        }
#ifndef EFECTOS_PRUEBA
        else if (tienda) {
            if (o >= 0 && o < 0x17) {
                empezar(c, (uint8_t)o);
                nueva = 1;
            }
        }
        // el controlador del juego ha acabado con el efecto (registro de AUD1/AUD2 de 36 bytes, +26: activo)
        else if (EF.voz[c].guion && (!juego || !*(volatile uint8_t*)(EF_REGISTROS + 36 * (c + 1) + 26)))
            callar(c);
#endif
        avanzar(c, nueva);
    }
    return EF.n_esc;
}

// Con el bus del Z80 pedido (musica_imagen): las escrituras a la cola, si cabe la última (el Z80 las hace en orden,
// así que entonces caben todas). Si no, se pierden (en la cola caben 128: no pasa con menos de 40 por imagen).
void efectos_cola(const uint8_t* s, uint8_t n) {
    if (!n) return;
    uint8_t e = EF.escribe;
    uint8_t ult = (uint8_t)(e + 2 * (n - 1));
    if (Z80_RAM[FMCOLA + ult]) {
        ++EF.perdidas;
        return;
    }
    volatile uint8_t* q = Z80_RAM + FMCOLA;
    for (uint8_t i = 0; i < n; ++i) {
        q[(uint8_t)(e + 1)] = s[1];                 // valor, y luego el registro (que es lo que mira el Z80)
        q[e] = s[0];
        s += 2;
        e = (uint8_t)(e + 2);
    }
    EF.escribe = e;
}
#endif
