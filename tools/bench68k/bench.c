// SPDX-License-Identifier: GPL-3.0-or-later
// Banco de lógica de Xenon 2: el código 68000 del juego corriendo en el núcleo Musashi con un Amiga mínimo
// (VBL, posición del haz, mando, teclado por la CIA-A, blitter siempre libre) y el cargador de disco sustituido.
//
// Dos modos:
//   amiga  la imagen original game_0400.bin en $400, los módulos de nivel donde los carga el juego ($54E00).
//   md     una imagen reubicada con la distribución de memoria de la Mega Drive: ROM de solo lectura en
//          $000000-$3FFFFF, RAM en $FF0000-$FFFFFF. Toda escritura en ROM, toda lectura de una zona "envenenada"
//          (memoria que el juego usaba como RAM y que se ha movido) y todo acceso fuera de mapa se registra.
// El hardware del Amiga se sigue atendiendo en $DFFxxx/$BFxxxx en los dos modos: el banco compara la lógica,
// no el vídeo ni el sonido.
//
// Uso: banco --modo amiga|md --assets DIR [--rom FICHERO] [--mapa FICHERO] [--guion FICHERO] [--frames N]
//            [--registrar-pcs F0 F1 FICHERO]  (frame, línea*1000+ciclo, pc de cada instrucción)
//            [--volcar FRAME:FICHERO]... [--volcar-cada N:PREFIJO] [--volcar-pasos K:PREFIJO] [--registro FICHERO] [--accesos FICHERO]
//            [--vigilar LO HI]
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "m68k.h"

enum { MEMSZ = 0x1000000 };
static uint8_t mem[MEMSZ];
static uint8_t flags[MEMSZ]; // modo md: F_R lectura válida, F_W escritura válida
enum { F_R = 1, F_W = 2, F_S = 4 }; // F_S: pantalla del Amiga (permitida en el banco, se apunta quién la toca)
static int md_mode;
// Mapa de accesos de la vista Amiga (modo amiga): bit 0 escrito, 1 leído como dato, 2 leído relativo al PC,
// 3 ejecutado (palabras de instrucción), 4 cargado del disco.
static uint8_t acc[0x80000];
enum { A_W = 1, A_R = 2, A_P = 4, A_X = 8, A_L = 16, A_PTR = 32, A_I = 64 }; // A_I: aquí empezó una instrucción ejecutada
// A_PTR: una lectura larga empezó aquí, devolvió el valor original de la imagen y parece una dirección ($400-$80000).
static uint8_t orig[0x80000]; // contenido de la imagen tal como se cargó (juego y último módulo)
static uint32_t ptr_pc[0x80000];            // instrucción que leyó el puntero (vista Amiga, residente)
static uint32_t* mod_ptr_pc[8];             // lo mismo por módulo
static int acc_on;
// El mismo mapa para la zona de módulos ($54E00-$7FFFF), uno por módulo (sector de inicio en el disco 2).
enum { MOD_BASE = 0x54E00, MOD_LEN = 0x80000 - 0x54E00, MAX_MODS = 8 };
static uint32_t mod_sector[MAX_MODS];
static uint8_t* mod_acc[MAX_MODS];
static int nmods, cur_mod = -1;
static inline void acc_mark(uint32_t a, uint8_t bit) {
    acc[a] |= bit;
    if (cur_mod >= 0 && a >= MOD_BASE) mod_acc[cur_mod][a - MOD_BASE] |= bit;
}
// Rangos de datos por instrucción (modo amiga, con --accesos): para cada (módulo activo, pc, lectura/escritura) la
// primera y la última dirección tocadas. Sirve para ampliar las islas de variables a las tablas enteras.
typedef struct { uint32_t key_pc; int16_t mod; char kind; uint32_t lo, hi; } PcRange;
enum { PCR_SIZE = 1 << 16 };
static PcRange pcr[PCR_SIZE];
static int npcr;
static void pcr_note(uint32_t a, char kind) {
    uint32_t pc = m68k_get_reg(NULL, M68K_REG_PPC) & 0xFFFFFF;
    // R/W: el módulo de la dirección tocada; C y M: el módulo de la instrucción que lee
    int16_t mod = (int16_t)((kind == 'C' || kind == 'M' ? pc : a) >= MOD_BASE ? cur_mod : -1);
    uint32_t h = (pc * 2654435761u ^ (uint32_t)(mod + 1) * 40503u ^ (uint32_t)kind) & (PCR_SIZE - 1);
    for (;;) {
        PcRange* e = &pcr[h];
        if (!e->kind) {
            if (npcr >= PCR_SIZE - 16) return;
            *e = (PcRange){pc, mod, kind, a, a};
            ++npcr;
            return;
        }
        if (e->key_pc == pc && e->mod == mod && e->kind == kind) {
            if (a < e->lo) e->lo = a;
            if (a > e->hi) e->hi = a;
            return;
        }
        h = (h + 1) & (PCR_SIZE - 1);
    }
}
// Lectura como dato de un byte que ya se ha ejecutado como instrucción (tablas que se salen por delante y leen código):
// esos bytes tienen que seguir siendo los originales aunque la instrucción se reubique. Rango "C" por instrucción.
static void code_read_note(uint32_t a) {
    if (a < 0x400 || a >= 0x80000) return;
    int x = (a >= MOD_BASE && cur_mod >= 0) ? (mod_acc[cur_mod][a - MOD_BASE] & A_X) : (acc[a] & A_X);
    if (x) pcr_note(a, 'C');
}
// Vigilancia: qué instrucciones leen/escriben en [watch_lo, watch_hi) (dirección de la vista Amiga).
typedef struct { uint32_t pc, lo, hi, n; char kind; uint32_t f0, f1; } Watch;
static uint32_t frame_no;
static Watch watches[4096];
static int nwatch;
static uint32_t watch_lo = 1, watch_hi = 0;
static void watch_note(uint32_t a, char kind) {
    uint32_t pc = m68k_get_reg(NULL, M68K_REG_PPC);
    for (int i = 0; i < nwatch; ++i)
        if (watches[i].pc == pc && watches[i].kind == kind) {
            if (a < watches[i].lo) watches[i].lo = a;
            if (a > watches[i].hi) watches[i].hi = a;
            ++watches[i].n;
            watches[i].f1 = frame_no;
            return;
        }
    if (nwatch < 4096) watches[nwatch++] = (Watch){pc, a, a, 1, kind, frame_no, frame_no};
}

// --------------------------------------------------------------------------------------------------------------
// Errores de acceso (modo md) y avisos

typedef struct {
    uint32_t pc, addr;
    char kind;
    uint32_t count, first_frame;
} AccErr;
enum { MAX_ERR = 8192 };
static AccErr errs[MAX_ERR];
static int nerrs;
static uint64_t total_errs;

static uint32_t cur_ppc(void) { return m68k_get_reg(NULL, M68K_REG_PPC); }

typedef struct { uint32_t pc, lo, hi, n; char kind; } ScrAcc;
static ScrAcc scr[4096];
static int nscr;
static void note_screen(char kind, uint32_t addr) {
    uint32_t pc = cur_ppc();
    for (int i = 0; i < nscr; ++i)
        if (scr[i].pc == pc && scr[i].kind == kind) {
            if (addr < scr[i].lo) scr[i].lo = addr;
            if (addr > scr[i].hi) scr[i].hi = addr;
            ++scr[i].n;
            return;
        }
    if (nscr < 4096) scr[nscr++] = (ScrAcc){pc, addr, addr, 1, kind};
}

static uint64_t max_errs = 200000;
static void note_err(char kind, uint32_t addr) {
    uint32_t pc = cur_ppc();
    ++total_errs;
    if (total_errs > max_errs) { m68k_end_timeslice(); return; }
    for (int i = 0; i < nerrs; ++i)
        if (errs[i].pc == pc && errs[i].addr == addr && errs[i].kind == kind) {
            ++errs[i].count;
            return;
        }
    if (nerrs < MAX_ERR)
        errs[nerrs++] = (AccErr){pc, addr, kind, 1, frame_no};
}

// --------------------------------------------------------------------------------------------------------------
// Amiga mínimo

enum {
    DMACONR = 0x002, VPOSR = 0x004, VHPOSR = 0x006, JOY0DAT = 0x00A, JOY1DAT = 0x00C, CLXDAT = 0x00E,
    ADKCONR = 0x010, POTGOR = 0x016, SERDATR = 0x018, INTENAR = 0x01C, INTREQR = 0x01E,
    DMACON = 0x096, INTENA = 0x09A, INTREQ = 0x09C, ADKCON = 0x09E
};
enum { LINES = 313, CYC_LINE = 454 }; // PAL: 227 ciclos de color por línea = 454 ciclos de CPU

static uint16_t intena, intreq, dmacon, adkcon, joy1dat;
static int fire1;
static int cur_line;
static int line_used;      // ciclos efectivos ya hechos en la línea antes de la llamada actual a m68k_execute
static int refund_line;    // ciclos devueltos (trampolines del modo md) dentro de la llamada actual
static uint64_t unk_hw_reads, unk_hw_writes;

// CIA-A: solo lo que usa el juego (puerto A, SDR del teclado, ICR, CRA).
static uint8_t cia_icr_data, cia_icr_mask, cia_sdr, cia_cra;
static int kb_wait_hs, kb_hs_seen, kb_wait_lines, kb_cooldown;
static uint8_t key_queue[64];
static int kq_head, kq_tail;

static void update_irq(void) {
    int level = 0;
    if (intena & 0x4000) {
        uint16_t p = intena & intreq & 0x3FFF;
        if (p & 0x2000) level = 6;
        else if (p & 0x1800) level = 5;
        else if (p & 0x0780) level = 4;
        else if (p & 0x0070) level = 3;
        else if (p & 0x0008) level = 2;
        else if (p & 0x0007) level = 1;
    }
    m68k_set_irq(level);
}

static void sync_cia_irq(void) {
    if (cia_icr_data & cia_icr_mask & 0x1F) {
        intreq |= 0x0008;
        update_irq();
    }
}

static int beam_line(int* h) {
    int c = line_used + m68k_cycles_run() - refund_line;
    int hp = c / 2;
    if (hp > 226) hp = 226;
    *h = hp;
    return cur_line;
}

static uint16_t custom_read(uint32_t off) {
    off &= 0x1FE;
    int h, l;
    switch (off) {
        case DMACONR: return dmacon & ~0x6000; // BBUSY y BZERO a 0: el blitter siempre ha terminado
        case VPOSR: l = beam_line(&h); return (uint16_t)(0x8000 | ((l >> 8) & 1));
        case VHPOSR: l = beam_line(&h); return (uint16_t)(((l & 0xFF) << 8) | (h & 0xFF));
        case JOY0DAT: return 0;
        case JOY1DAT: return joy1dat;
        case CLXDAT: return 0x8000;
        case ADKCONR: return adkcon;
        case POTGOR: return 0xFF00;
        case SERDATR: return 0x3000;
        case INTENAR: return intena;
        case INTREQR: return intreq;
        default: ++unk_hw_reads; return 0;
    }
}

static void setclr(uint16_t* r, uint16_t v) {
    if (v & 0x8000) *r |= v & 0x7FFF;
    else *r &= ~v;
}

// Registro de blits (--blits FICHERO): una línea por escritura en BLTSIZE con los registros del blitter.
static FILE* blit_f;
static uint16_t bltreg[0x80];  // $040-$07E por palabras
static uint64_t steps;
static uint32_t paso_hist[10], paso_ult_imagen;   // imágenes entre dos pasos de lógica
static void blit_log(void) {
    uint32_t pc = m68k_get_reg(NULL, M68K_REG_PPC) & 0xFFFFFF;
    uint32_t sp = m68k_get_reg(NULL, M68K_REG_A7);
    uint32_t ret = 0;
    if (sp + 4 <= MEMSZ) ret = (uint32_t)(mem[sp] << 24 | mem[sp + 1] << 16 | mem[sp + 2] << 8 | mem[sp + 3]) & 0xFFFFFF;
#define BR(o) bltreg[((o) - 0x40) / 2]
#define BP(o) ((uint32_t)(BR(o) << 16 | BR((o) + 2)) & 0xFFFFFF)
    fprintf(blit_f, "%u %llu %06X %06X c0=%04X c1=%04X a=%06X b=%06X c=%06X d=%06X am=%d bm=%d cm=%d dm=%d fw=%04X lw=%04X ad=%04X sz=%04X\n",
            frame_no, (unsigned long long)steps, pc, ret, BR(0x40), BR(0x42), BP(0x50), BP(0x4C), BP(0x48), BP(0x54),
            (int16_t)BR(0x64), (int16_t)BR(0x62), (int16_t)BR(0x60), (int16_t)BR(0x66), BR(0x44), BR(0x46), BR(0x74), BR(0x58));
#undef BR
#undef BP
}

// Blitter emulado (--capturar): solo hace falta para las imágenes de referencia; la lógica no lee lo que dibuja.
static int blit_on;
static uint16_t colors[32], bplmod[2];
static uint32_t cop1lc;
static uint64_t blit_fill_warn;
static inline uint32_t chip(uint32_t a) { return md_mode ? (a & 0xFFFFFE) : (a & 0x7FFFE); }
// Sombra de las pantallas (modo amiga con blitter, para capturar): la CPU lee y escribe la sombra, que no recibe lo
// que pinta el blitter; la memoria normal es la imagen. Así el juego ve lo mismo que en las partidas sin capturas: las
// estrellas ($233A) miran si el píxel está a 0 antes de pintarse, y con lo que pinta el blitter cambiaban los ciclos
// del paso y la partida se separaba. En la imagen, cada estrella se pinta solo si el píxel de verdad está a 0.
enum { SOMBRA_LO = 0x44000, SOMBRA_HI = 0x54E00 };
static uint8_t sombra_pant[SOMBRA_HI - SOMBRA_LO];
static int estrella_ok;
static inline int en_sombra(uint32_t a) { return blit_on && !md_mode && a >= SOMBRA_LO && a < SOMBRA_HI; }
static inline int estrella_lee(uint32_t pc) { return pc == 0x2354 || pc == 0x237A || pc == 0x23A2 || pc == 0x23CC; }
static inline int estrella_pinta(uint32_t pc) {
    return pc == 0x2366 || pc == 0x238C || pc == 0x238E || pc == 0x23B4 || pc == 0x23B8 || pc == 0x23DE ||
           pc == 0x23E0 || pc == 0x23E4;
}
static inline uint16_t mrd16(uint32_t a) { a = chip(a); return (uint16_t)(mem[a] << 8 | mem[a + 1]); }
static inline void mwr16(uint32_t a, uint16_t v) { a = chip(a); mem[a] = (uint8_t)(v >> 8); mem[a + 1] = (uint8_t)v; }
static void blit_run(void) {
#define BR(o) bltreg[((o) - 0x40) / 2]
    uint16_t con0 = BR(0x40), con1 = BR(0x42), sz = BR(0x58);
    if (con1 & 1) return;               // modo línea: el juego no lo usa
    if (con1 & 0x18) ++blit_fill_warn;  // relleno: no emulado
    int h = sz >> 6, w = sz & 63;
    if (!h) h = 1024;
    if (!w) w = 64;
    int ash = con0 >> 12, bsh = con1 >> 12, desc = (con1 >> 1) & 1;
    uint32_t pa = (uint32_t)(BR(0x50) << 16 | BR(0x52)), pb = (uint32_t)(BR(0x4C) << 16 | BR(0x4E));
    uint32_t pc = (uint32_t)(BR(0x48) << 16 | BR(0x4A)), pd = (uint32_t)(BR(0x54) << 16 | BR(0x56));
    int16_t ma = (int16_t)BR(0x64), mb = (int16_t)BR(0x62), mc = (int16_t)BR(0x60), md = (int16_t)BR(0x66);
    uint16_t fwm = BR(0x44), lwm = BR(0x46), adat = BR(0x74), bdat = BR(0x72), cdat = BR(0x70);
    int step = desc ? -2 : 2;
    uint8_t mt = (uint8_t)con0;
    uint16_t olda = 0, oldb = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint16_t a = (con0 & 0x800) ? mrd16(pa) : adat;
            if (con0 & 0x800) pa += step;
            uint16_t b = bdat;
            if (con0 & 0x400) { b = mrd16(pb); pb += step; }
            uint16_t c = cdat;
            if (con0 & 0x200) { c = mrd16(pc); pc += step; }
            uint16_t am = a;
            if (x == 0) am &= fwm;
            if (x == w - 1) am &= lwm;
            uint16_t as, bs;
            if (!desc) {
                as = (uint16_t)((((uint32_t)olda << 16) | am) >> ash);
                bs = (uint16_t)((((uint32_t)oldb << 16) | b) >> bsh);
            } else {
                as = (uint16_t)((((uint32_t)am << 16) | olda) >> (16 - ash));
                bs = (uint16_t)((((uint32_t)b << 16) | oldb) >> (16 - bsh));
            }
            olda = am;
            oldb = b;
            uint16_t d = 0;
            for (int i = 0; i < 8; ++i)
                if (mt & (1 << i)) d |= (uint16_t)((i & 4 ? as : ~as) & (i & 2 ? bs : ~bs) & (i & 1 ? c : ~c));
            if (con0 & 0x100) { mwr16(pd, d); pd += step; }
        }
        if (con0 & 0x800) pa += desc ? -ma : ma;
        if (con0 & 0x400) pb += desc ? -mb : mb;
        if (con0 & 0x200) pc += desc ? -mc : mc;
        if (con0 & 0x100) pd += desc ? -md : md;
    }
    BR(0x50) = (uint16_t)(pa >> 16); BR(0x52) = (uint16_t)pa;
    BR(0x4C) = (uint16_t)(pb >> 16); BR(0x4E) = (uint16_t)pb;
    BR(0x48) = (uint16_t)(pc >> 16); BR(0x4A) = (uint16_t)pc;
    BR(0x54) = (uint16_t)(pd >> 16); BR(0x56) = (uint16_t)pd;
#undef BR
}

// Imagen que muestra el Amiga: la lista del copper activa da los punteros de plano; 4 planos, 320x200.
static void capture_ppm(const char* path) {
    uint32_t bpl[4] = {0}, cl = cop1lc & 0x7FFFE;
    uint16_t col[32];
    memcpy(col, colors, sizeof col);
    for (int i = 0; i < 400 && cl < 0x7FFFC; ++i, cl += 4) {
        uint16_t r = mrd16(cl), v = mrd16(cl + 2);
        if (r == 0xFFFF && v == 0xFFFE) break;
        if (r & 1) continue;  // WAIT/SKIP
        r &= 0x1FE;
        if (r >= 0xE0 && r < 0xF0) {
            int p = (r - 0xE0) / 4;
            if (r & 2) bpl[p] = (bpl[p] & 0xFFFF0000u) | v;
            else bpl[p] = (bpl[p] & 0xFFFFu) | ((uint32_t)v << 16);
        } else if (r >= 0x180 && r < 0x1C0) col[(r - 0x180) / 2] = v;
        else if (r == 0x108) bplmod[0] = v;
        else if (r == 0x10A) bplmod[1] = v;
    }
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n320 200\n255\n");
    static uint8_t row[320 * 3];
    for (int y = 0; y < 200; ++y) {
        for (int x = 0; x < 320; ++x) {
            int ci = 0;
            for (int p = 0; p < 4; ++p) {
                int mod = (int16_t)bplmod[p & 1];
                uint32_t a = (bpl[p] + (uint32_t)(y * (40 + mod)) + (uint32_t)(x >> 3)) & 0x7FFFF;
                if (mem[a] & (0x80 >> (x & 7))) ci |= 1 << p;
            }
            uint16_t c = col[ci];
            row[x * 3] = (uint8_t)(((c >> 8) & 15) * 17);
            row[x * 3 + 1] = (uint8_t)(((c >> 4) & 15) * 17);
            row[x * 3 + 2] = (uint8_t)((c & 15) * 17);
        }
        fwrite(row, 1, sizeof row, f);
    }
    fclose(f);
}

// --paula FICHERO: escrituras a los registros de audio (DMACON, ADKCON, AUD0-3) con la imagen y la línea, para el
// modelo de Paula de referencia (md/gen/paula.py).
static FILE* paula_f;
static void custom_write(uint32_t off, uint16_t v) {
    off &= 0x1FE;
    if (paula_f && (off == 0x096 || off == 0x09E || (off >= 0x0A0 && off < 0x0E0)))
        fprintf(paula_f, "%u %d %03X %04X\n", frame_no, cur_line, off, v);
    if (off >= 0x40 && off < 0x80) {
        bltreg[(off - 0x40) / 2] = v;
        if (off == 0x58 && blit_f) blit_log();
        if (off == 0x58 && blit_on) blit_run();
    }
    if (off >= 0x180 && off < 0x1C0) colors[(off - 0x180) / 2] = v;
    if (off == 0x080) cop1lc = (cop1lc & 0xFFFF) | ((uint32_t)v << 16);
    if (off == 0x082) cop1lc = (cop1lc & 0xFFFF0000u) | v;
    if (off == 0x108) bplmod[0] = v;
    if (off == 0x10A) bplmod[1] = v;
    switch (off) {
        case DMACON: setclr(&dmacon, v); dmacon &= 0x07FF; break;
        case INTENA: setclr(&intena, v); intena &= 0x7FFF; update_irq(); break;
        case INTREQ: setclr(&intreq, v); intreq &= 0x7FFF; sync_cia_irq(); update_irq(); break;
        case ADKCON: setclr(&adkcon, v); adkcon &= 0x7FFF; break;
        default: break; // vídeo, copper, blitter, audio: sin efecto en la lógica
    }
}

static uint8_t cia_read(uint32_t addr) {
    int r = (addr >> 8) & 15;
    if ((addr & 1) && !(addr & 0x1000)) { // CIA-A
        switch (r) {
            case 0: return (uint8_t)(0x7F | (fire1 ? 0 : 0x80)) & ~0x01; // PRA: botón del puerto 2 en el bit 7
            case 12: return cia_sdr;
            case 13: {
                uint8_t v = cia_icr_data;
                if (v & cia_icr_mask & 0x1F) v |= 0x80;
                cia_icr_data = 0;
                return v;
            }
            case 14: return cia_cra;
            default: ++unk_hw_reads; return 0xFF;
        }
    }
    if (!(addr & 1) && !(addr & 0x2000)) { // CIA-B
        if (r == 13) return 0;
        ++unk_hw_reads;
        return 0xFF;
    }
    ++unk_hw_reads;
    return 0xFF;
}

static void cia_write(uint32_t addr, uint8_t v) {
    int r = (addr >> 8) & 15;
    if ((addr & 1) && !(addr & 0x1000)) {
        if (r == 13) {
            if (v & 0x80) cia_icr_mask |= v & 0x1F;
            else cia_icr_mask &= ~v;
            sync_cia_irq();
        } else if (r == 14) {
            int before = cia_cra & 0x40;
            cia_cra = v;
            if (before && !(v & 0x40) && kb_wait_hs) kb_hs_seen = 1; // acuse del teclado: SPMODE alto y luego bajo
        }
    }
}

static void key_event(uint8_t code, int released) {
    int next = (kq_tail + 1) & 63;
    if (next == kq_head) return;
    key_queue[kq_tail] = (uint8_t)((code & 0x7F) | (released ? 0x80 : 0));
    kq_tail = next;
}

static void keyboard_step(void) {
    if (kb_cooldown > 0) { --kb_cooldown; return; }
    if (kb_wait_hs) {
        if (kb_hs_seen || ++kb_wait_lines > LINES * 10) { kb_wait_hs = 0; kb_hs_seen = 0; kb_cooldown = 2; }
        return;
    }
    if (kq_head == kq_tail) return;
    uint8_t code = key_queue[kq_head];
    kq_head = (kq_head + 1) & 63;
    cia_sdr = (uint8_t)~((code << 1) | (code >> 7));
    cia_icr_data |= 0x08;
    kb_wait_hs = 1;
    kb_wait_lines = 0;
    sync_cia_irq();
}

// --------------------------------------------------------------------------------------------------------------
// Bus

static inline int is_hw(uint32_t a) { return (a & 0xFFF000) == 0xDFF000 || (a & 0xFF0000) == 0xBF0000; }

static inline uint32_t map_addr(uint32_t a) {
    a &= 0xFFFFFF;
    if (!md_mode && a < 0x200000) return a & 0x7FFFF; // 512 KB de chip con sus espejos
    return a;
}

// Modo md: instrucciones cuyas lecturas de datos ven la memoria del Amiga original (orden "original PC" del mapa).
// Son las que leen código como dato por un fallo del juego (la tabla de velocidades de las estrellas, $22EE): el código
// reubicado ya no tiene esos bytes. Solo el banco hace esto; en la consola esas rutinas se reescriben.
static uint32_t orig_pcs[64];
static uint8_t orig_map[64];   // 1: la instrucción recorre el mapa de trabajo y puede pasarse de su final
static int norig_pcs, cur_orig;
static int traducir(uint32_t a, uint32_t* out);
static int is_orig_pc(void) {
    uint32_t pc = m68k_get_reg(NULL, M68K_REG_PPC) & 0xFFFFFF;
    for (int i = 0; i < norig_pcs; ++i)
        if (orig_pcs[i] == pc) { cur_orig = i; return 1; }
    return 0;
}
static uint32_t map_md, map_lo_amiga;   // el tramo del mapa de trabajo (el que acaba en $80000): RAM y Amiga
static uint8_t amiga_view(uint32_t a) {
    uint32_t t;
    a &= 0xFFFFFF;
    // pasado el final del mapa, el Amiga sigue por $80000 = $00000 (espejo de los 512 KB de chip)
    // una instrucción que recorre el mapa: la dirección del Amiga es la del mapa más el mismo desplazamiento, con los
    // 512 KB de chip repetidos (pasado $80000 se vuelve a $00000; antes del mapa, el final del módulo)
    if (orig_map[cur_orig] && map_md) a = (map_lo_amiga + ((a - map_md) & 0xFFFFFF)) & 0x7FFFF;
    if (a < 0x80000 && traducir(a, &t) && t >= 0xFF0000) return mem[t];   // lo que está en la RAM: valor vivo
    if (a < 0x80000) return orig[a];                                         // lo demás: los bytes originales
    return mem[a];
}

// Inventario de accesos al hardware (--hw FICHERO): instrucción, registro, lectura/escritura, tamaño.
typedef struct { uint32_t pc, reg; int sector; char kind; uint8_t size; uint32_t n; } HwUse;
static HwUse hwu[4096];
static int nhwu;
static int hw_on;
static uint32_t cur_sector_loaded;
static void hw_note(uint32_t a, char kind, int size) {
    if (!hw_on) return;
    uint32_t pc = m68k_get_reg(NULL, M68K_REG_PPC) & 0xFFFFFF;
    int sec = pc >= 0x54E00 && pc < 0x80000 ? (int)cur_sector_loaded : -1;
    a &= 0xFFFFFF;
    for (int i = 0; i < nhwu; ++i)
        if (hwu[i].pc == pc && hwu[i].reg == a && hwu[i].kind == kind && hwu[i].sector == sec) { ++hwu[i].n; return; }
    if (nhwu < 4096) hwu[nhwu++] = (HwUse){pc, a, sec, kind, (uint8_t)size, 1};
}

// --------------------------------------------------------------------------------------------------------------
// Modo consola (--consola): la ROM completa de la Mega Drive (controlador + juego) con una Mega Drive mínima: VDP
// (registros, estado, interrupción de imagen; lo que se escribe en la VRAM se ignora), mando de 3 botones en el puerto 1,
// versión del hardware (PAL), Z80 y TMSS sin efecto. El hardware del Amiga no existe: tocarlo es un error.
static int consola;
static uint8_t vdp_regs[32];
static int vdp_vblank, vint_pending;
static uint8_t md_pad;          // U D L R B C A S (1 = pulsado)
static uint8_t pad_th = 0x40;
static uint64_t md_io_unknown;
// Las imágenes del banco empiezan en el vblank (línea 0 = interrupción de imagen, como la VBL del Amiga en el modo
// amiga); el vblank de PAL V30 dura 313 - 240 = 73 líneas.
static int MD_LINES = 313, MD_VBLANK_LINES = 73;   // --ntsc: 262 y 38 (V28: 224 activas)
static int md_ntsc;
enum { GANCHO_MAX = 0x400000 };
static uint16_t gancho_coste[GANCHO_MAX / 2];   // --ganchos: ciclos de la instrucción original en cada enganche
static uint32_t md_vec4 = 0xFFFFFFFF, md_vec6 = 0xFFFFFFFF;   // manejadores de interrupción de la ROM
// Tiempo del controlador por imagen (lo que el banco no le cobra al juego), para ver si cabe en la consola.
static int64_t drv_frame, drv_max, drv_total;
static uint32_t drv_max_frame, drv_frames, drv_largas;
static int drv_prev, drv_last;
static uint32_t drv_ultpc, *perfil_drv;   // --perfil-drv: ciclos del controlador por instrucción
static uint32_t perfil_f0, perfil_f1 = 0xFFFFFFFF;   // --perfil-imagenes A:B: solo esas imágenes
static const char* perfil_drv_fich;
static int perfil_juego;
static int cobrar_drv;
static FILE* paso_log;           // --pasos FICH: por paso, imágenes, ciclos del controlador y de espera del juego
static uint32_t paso_espera, paso_drv, paso_vdp, paso_cobro;   // paso_cobro: lo cobrado por $A1FF08
// --partes RANGOS SALIDA: ciclos de cada paso repartidos por zonas del código. RANGOS: líneas "r INI FIN N" (N < 32) y
// "c PC" (cuenta las veces que se pasa por PC, hasta 8). SALIDA, por paso: imagen, imágenes, controlador, espera, vdp,
// cobrado, 32 zonas, 8 cuentas, objetos de las 5 listas, $41C y $410 (measurements/measure.py).
static uint8_t* parte_de; static uint32_t parte_c[64]; static uint32_t cuenta_pc[16], cuenta_n[16]; static int ncuenta;
static FILE* parte_f;
static uint32_t ocio_lo = 1, ocio_hi = 0;   // eng_ocio_c (hooks.txt): espera del juego dentro del controlador
static int ocio_prev;
static int espera_last, espera_prev;   // --cobrar-drv: el tiempo del controlador se le quita al juego (como en la consola)  // la instrucción anterior era del controlador; ciclos al empezarla
static int game_started;        // la primera imagen que cuenta empieza cuando el juego ejecuta su entrada ($400)
static int consola_boot_done, boot_spill;
static const char* vram_dump;   // --volcar-vram: VRAM, CRAM, VSRAM y registros del VDP al terminar
static FILE* tr_f;              // --traza-ram: un trozo de la RAM de la consola en cada imagen
static uint32_t tr_de, tr_n;
static int tr_cuando = -1, tr_ultimo = -1;
static const char* ram_dump;    // --volcar-ram: los 64 KB de RAM de la consola ($FF0000-$FFFFFF) al terminar
static int md_cyc_line = 488;   // --ciclos N: otros ciclos por línea (454 = los del Amiga, para comparar la lógica)
static uint32_t drv_lo = 0x160000;   // código del controlador: sus lecturas no se comprueban (copias iniciales, cargas)
static inline int drv_pc(void) {
    uint32_t pc = m68k_get_reg(NULL, M68K_REG_PPC) & 0xFFFFFF;
    return pc < 0x400 || (pc >= drv_lo && pc < 0x400000);
}
#include "vdp_md.c"
// Z80 (consola): su RAM de 8 KB y lo que hace el programa de md/port/dac.s80, sin emularlo: una muestra del anillo
// ($1000-$13FF) al DAC por cada desbordamiento del temporizador A del YM2612 (reloj maestro / 7 / 144 / N = 3420 /
// (1008 N) muestras por línea, en PAL y en NTSC; sonido.c deja N en $0FF1), $80 en su sitio y la posición / 4 en $0FF0. Corre desde que el 68000 lo saca
// de reset con el programa cargado. --sonido F.wav guarda lo que sale (8 bits sin signo).
static uint8_t z80_ram[0x2000];
static int z80_reset_alto, z80_corre;
static uint32_t z80_acum, z80_lee, z80_periodo = 5040;     // 1008 * 5
static uint8_t* sonido_buf;
static size_t sonido_n, sonido_cap;
static const char* sonido_wav;
static uint32_t pila_dir, pila_tam;     // --pila: zona de pila (la pone a cero el arranque) para medir su uso
static void z80_linea(void) {
    if (!z80_corre) return;
    z80_acum += 3420;
    while (z80_acum >= z80_periodo) {
        z80_acum -= z80_periodo;
        uint8_t b = z80_ram[0x1000 + z80_lee];
        z80_ram[0x1000 + z80_lee] = 0x80;
        z80_lee = (z80_lee + 1) & 1023;
        z80_ram[0x0FF0] = (uint8_t)(z80_lee >> 2);
        if (sonido_wav) {
            if (sonido_n == sonido_cap) {
                sonido_cap = sonido_cap ? 2 * sonido_cap : 1 << 20;
                sonido_buf = realloc(sonido_buf, sonido_cap);
            }
            sonido_buf[sonido_n++] = b;
        }
    }
}
static void z80_reset(uint8_t v) {
    int alto = v & 1;
    if (alto && !z80_reset_alto) {                  // sale de reset: el programa empieza (si es el de dac.s80)
        z80_corre = z80_ram[0] == 0xF3;
        z80_periodo = 1008u * (z80_ram[0x0FF1] ? z80_ram[0x0FF1] : 5);
        z80_lee = 0;
        z80_acum = 0;
    }
    if (!alto) z80_corre = 0;
    z80_reset_alto = alto;
}
static void sonido_guardar(void) {
    if (!sonido_wav) return;
    FILE* f = fopen(sonido_wav, "wb");
    if (!f) return;
    uint32_t hz = (uint32_t)((md_ntsc ? 53693175.0 : 53203424.0) / z80_periodo + 0.5), n = (uint32_t)sonido_n;
    uint8_t h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0};
    uint32_t v[] = {hz, hz};
    memcpy(h + 24, &v[0], 4);
    memcpy(h + 28, &v[1], 4);
    h[32] = 1; h[34] = 8;
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &n, 4);
    uint32_t riff = 36 + n;
    memcpy(h + 4, &riff, 4);
    fwrite(h, 1, 44, f);
    fwrite(sonido_buf, 1, sonido_n, f);
    fclose(f);
}
static uint8_t md_io_read8(uint32_t a) {
    if (a == 0xA10001) return md_ntsc ? 0xA0 : 0xE0;     // extranjera, PAL (o NTSC), sin unidad de expansión
    if (a == 0xA10003) {
        uint8_t p = md_pad;
        if (pad_th) return (uint8_t)(0x40 | (~((p & 0x0F) | ((p & 0x10) ? 0x10 : 0) | ((p & 0x20) ? 0x20 : 0)) & 0x3F));
        return (uint8_t)(~(((p >> 6) & 1) << 4 | ((p >> 7) & 1) << 5 | (p & 0x03)) & 0x33);
    }
    if (a >= 0xA10004 && a < 0xA10020) return 0xFF;
    if (a == 0xA11100 || a == 0xA11101) return 0x00;      // bus del Z80 concedido
    if (a >= 0xA00000 && a < 0xA04000) return z80_ram[a & 0x1FFF];
    if (a >= 0xA00000 && a < 0xA10000) return 0;
    if ((a & 0xFFFFE0) == 0xC00000) {
        uint32_t r = a & 0x1F;
        if (r >= 4 && r < 8) {
            vdp_pend = 0;
            uint16_t st = (uint16_t)(0x3400 | (vdp_vblank ? 0x0008 : 0) | 0x0001);
            return (r & 1) ? (uint8_t)st : (uint8_t)(st >> 8);
        }
        if (r >= 8 && r < 0x10) {
            // contador V de PAL V30 (la imagen del banco empieza en el vblank): 240-266, salta a $1D2-$1FF, 0-239
            // NTSC V28: 224-234, salta a $E5-$FF, 0-223
            int k = cur_line;
            uint8_t v = md_ntsc ? (uint8_t)(k < 11 ? 0xE0 + k : k < 38 ? 0xE5 + (k - 11) : k - 38)
                                : (uint8_t)(k < 27 ? 0xF0 + k : k < 73 ? 0xD2 + (k - 27) : k - 73);
            return (r & 1) ? 0 : v;
        }
        return 0;
    }
    ++md_io_unknown;
    note_err('H', a);
    return 0;
}
// Puerto de depuración (solo lo usa el controlador compilado con DEPURAR): 8 bytes en $A1FF00-$A1FF07 = una línea
// de --claves; una palabra en $A1FF08 = ciclos que se cobran al juego (lo que costaba el código del juego que el
// controlador hace por él: sin cobrar el controlador, el juego sigue al ciclo con el original).
static FILE* claves_f;
static uint8_t claves_buf[8], cobro_alto;
static uint32_t vista_hist[10];   // $A1FF0A: imágenes que se ha visto cada escena (el controlador lo dice al cambiar)
static void md_io_write8(uint32_t a, uint8_t v) {
    if (a == 0xA1FF0A) { if (game_started) ++vista_hist[v < 9 ? v : 9]; return; }
    if (a == 0xA1FF08) { cobro_alto = v; return; }
    if (a == 0xA1FF09) {
        // y se corta el tramo: si no, el juego seguiría por delante de las interrupciones que caen en ese tiempo
        if (!cobrar_drv) { refund_line -= cobro_alto << 8 | v; m68k_end_timeslice(); }
        paso_cobro += (uint32_t)(cobro_alto << 8 | v);
        return;
    }
    if (a >= 0xA1FF00 && a < 0xA1FF08) {
        claves_buf[a & 7] = v;
        if ((a & 7) == 7 && claves_f)
            fprintf(claves_f, "%02X%02X%02X%02X %02X%02X%02X%02X\n", claves_buf[0], claves_buf[1], claves_buf[2],
                    claves_buf[3], claves_buf[4], claves_buf[5], claves_buf[6], claves_buf[7]);
        return;
    }
    if (a == 0xA10003) { pad_th = v & 0x40; return; }
    if (a >= 0xA10000 && a < 0xA10020) return;
    if (a == 0xA11200) { z80_reset(v); return; }
    if (a >= 0xA11100 && a < 0xA11202) return;
    if (a >= 0xA14000 && a < 0xA14004) return;
    if (a >= 0xA00000 && a < 0xA04000) { z80_ram[a & 0x1FFF] = v; return; }
    if (a >= 0xA00000 && a < 0xA10000) return;
    if ((a & 0xFFFFE0) == 0xC00000) return;               // VDP: lo hace la palabra
    ++md_io_unknown;
    note_err('H', a);
}
static void md_vdp_write16(uint32_t a, uint16_t v) {
    uint32_t r = a & 0x1F;
    if (r < 4) vdp_data_write(v);
    else if (r < 8) vdp_ctrl_write(v);
}
static inline int md_io(uint32_t a) { return a >= 0xA00000 && a < 0xE00000; }
static int md_int_ack(int level) {
    if (consola && level == 6) { vint_pending = 0; m68k_set_irq(0); }
    return M68K_INT_ACK_AUTOVECTOR;
}

static uint8_t rd8(uint32_t a0) {
    uint32_t a = map_addr(a0);
    if (consola && md_io(a)) return md_io_read8(a);
    // lectura que depende del espejo de los 512 KB de chip (un puntero que se pasa de $80000): rango "M"
    if (acc_on && !md_mode && (a0 & 0xFFFFFF) >= 0x80000 && (a0 & 0xFFFFFF) < 0x200000) pcr_note(a, 'M');
    if (md_mode && norig_pcs && a >= 0x400 && is_orig_pc()) return amiga_view(a);   // (no los vectores)
    if (md_mode && !consola && a < 0x400) a += 0xFF8000; // vectores de excepción: los que el juego escribió en la RAM sombra
    if (md_mode && !(flags[a] & F_R)) {
        if (consola && drv_pc()) return mem[a];
        if (is_hw(a)) goto hw;
        note_err('R', a);
    } else if (md_mode && (flags[a] & F_S)) {
        note_screen('R', a);
    } else if (!md_mode && a >= 0x80000) {
        if (is_hw(a)) goto hw;
        note_err('R', a);
    }
    if (acc_on && !md_mode) acc_mark(a, A_R);
    if (a >= watch_lo && a < watch_hi) watch_note(a, 'R');
    if (acc_on && !md_mode && a >= 0x400 && a < 0x80000) { pcr_note(a, 'R'); code_read_note(a); }
    if (en_sombra(a)) {
        uint32_t pc = m68k_get_reg(NULL, M68K_REG_PPC);
        if (estrella_lee(pc) && !(a & 1)) {     // primera lectura de una estrella: ¿está a 0 el píxel de verdad?
            uint32_t a2 = m68k_get_reg(NULL, M68K_REG_A2) & 0x7FFFE;
            uint16_t d0 = (uint16_t)m68k_get_reg(NULL, M68K_REG_D0), o = 0;
            for (int p = 0; p < 4; ++p) o |= mrd16(a2 + 40 * p);
            estrella_ok = !(o & d0);
        }
        return sombra_pant[a - SOMBRA_LO];
    }
    return mem[a];
hw:
    hw_note(a, 'R', 1);
    if ((a & 0xFF0000) == 0xBF0000) return cia_read(a);
    {
        uint16_t w = custom_read(a);
        return (a & 1) ? (uint8_t)w : (uint8_t)(w >> 8);
    }
}

static void wr8(uint32_t a0, uint8_t v) {
    uint32_t a = map_addr(a0);
    if (consola && md_io(a)) { md_io_write8(a, v); return; }
    if (md_mode && !(flags[a] & F_W)) {
        if (is_hw(a)) goto hw;
        note_err('W', a);
        return; // la ROM no cambia
    } else if (md_mode && (flags[a] & F_S)) {
        note_screen('W', a);
    } else if (!md_mode && a >= 0x80000) {
        if (is_hw(a)) goto hw;
        note_err('W', a);
        return;
    }
    if (acc_on && !md_mode) acc_mark(a, A_W);
    if (a >= watch_lo && a < watch_hi) watch_note(a, 'W');
    if (acc_on && !md_mode && a >= 0x400 && a < 0x80000) pcr_note(a, 'W');
    if (en_sombra(a)) {
        sombra_pant[a - SOMBRA_LO] = v;
        if (estrella_pinta(m68k_get_reg(NULL, M68K_REG_PPC))) {
            if (estrella_ok) mem[a] |= v;
            return;
        }
    }
    mem[a] = v;
    return;
hw:
    hw_note(a, 'W', 1);
    if ((a & 0xFF0000) == 0xBF0000) cia_write(a, v);
    else custom_write(a, (uint16_t)((v << 8) | v));
}

unsigned int m68k_read_memory_8(unsigned int a) { return rd8(a); }
unsigned int m68k_read_memory_16(unsigned int a) {
    uint32_t m = map_addr(a);
    if (consola && (m & 0xFFFFFC) == 0xC00000) return md_vdp_read_data();
    if (consola && md_io(m)) return (uint16_t)(md_io_read8(m) << 8 | md_io_read8(m + 1));
    if ((m & 0xFFF000) == 0xDFF000) { hw_note(m, 'R', 2); return custom_read(m); }
    return (rd8(a) << 8) | rd8(a + 1);
}
static void ptr_check(uint32_t a, uint32_t v) {
    if (!acc_on || md_mode) return;
    uint32_t m = map_addr(a);
    if (m + 3 >= 0x80000) return;
    uint32_t t = v & 0xFFFFFF;
    if (t < 0x400 || t > 0x80000) return;
    uint32_t o = ((uint32_t)orig[m] << 24) | (orig[m + 1] << 16) | (orig[m + 2] << 8) | orig[m + 3];
    if (o == v) {
        acc_mark(m, A_PTR);
        uint32_t pc = m68k_get_reg(NULL, M68K_REG_PPC);
        if (m >= MOD_BASE && cur_mod >= 0) mod_ptr_pc[cur_mod][m - MOD_BASE] = pc;
        else ptr_pc[m] = pc;
    }
}
unsigned int m68k_read_memory_32(unsigned int a) {
    uint32_t v = (m68k_read_memory_16(a) << 16) | m68k_read_memory_16(a + 2);
    ptr_check(a, v);
    return v;
}
void m68k_write_memory_8(unsigned int a, unsigned int v) { wr8(a, (uint8_t)v); }
void m68k_write_memory_16(unsigned int a, unsigned int v) {
    uint32_t m = map_addr(a);
    if (consola && md_io(m)) {
        if ((m & 0xFFFFE0) == 0xC00000) md_vdp_write16(m, (uint16_t)v);
        else { md_io_write8(m, (uint8_t)(v >> 8)); md_io_write8(m + 1, (uint8_t)v); }
        return;
    }
    if ((m & 0xFFF000) == 0xDFF000) { hw_note(m, 'W', 2); custom_write(m, (uint16_t)v); return; }
    wr8(a, (uint8_t)(v >> 8));
    wr8(a + 1, (uint8_t)v);
}
void m68k_write_memory_32(unsigned int a, unsigned int v) {
    m68k_write_memory_16(a, v >> 16);
    m68k_write_memory_16(a + 2, v & 0xFFFF);
}
static uint8_t rd_prog8(uint32_t a0, uint8_t bit) {
    uint32_t a = map_addr(a0);
    if (md_mode && bit == A_P && norig_pcs && is_orig_pc()) return amiga_view(a);
    if (md_mode ? !(flags[a] & F_R) : a >= 0x80000) note_err(bit == A_X ? 'X' : 'P', a);
    else if (acc_on && !md_mode) {
        if (bit == A_P) code_read_note(a);
        acc_mark(a, bit);
    }
    return mem[a];
}
unsigned int m68k_read_immediate_16(unsigned int a) { return (rd_prog8(a, A_X) << 8) | rd_prog8(a + 1, A_X); }
unsigned int m68k_read_immediate_32(unsigned int a) {
    return (m68k_read_immediate_16(a) << 16) | m68k_read_immediate_16(a + 2);
}
unsigned int m68k_read_pcrelative_8(unsigned int a) { return rd_prog8(a, A_P); }
unsigned int m68k_read_pcrelative_16(unsigned int a) { return (rd_prog8(a, A_P) << 8) | rd_prog8(a + 1, A_P); }
unsigned int m68k_read_pcrelative_32(unsigned int a) {
    uint32_t v = (m68k_read_pcrelative_16(a) << 16) | m68k_read_pcrelative_16(a + 2);
    ptr_check(a, v);
    return v;
}
unsigned int m68k_read_disassembler_8(unsigned int a) { return mem[map_addr(a)]; }
unsigned int m68k_read_disassembler_16(unsigned int a) { return (mem[map_addr(a)] << 8) | mem[map_addr(a + 1)]; }
unsigned int m68k_read_disassembler_32(unsigned int a) {
    return (m68k_read_disassembler_16(a) << 16) | m68k_read_disassembler_16(a + 2);
}

// Acceso directo sin registro (cargas, guiones, volcados).
static uint32_t peek(uint32_t a, int size) {
    uint32_t v = 0;
    for (int i = 0; i < size; ++i) v = (v << 8) | mem[map_addr(a + i)];
    return v;
}
static void poke(uint32_t a, uint32_t v, int size) {
    for (int i = size - 1; i >= 0; --i, v >>= 8) mem[map_addr(a + i)] = (uint8_t)v;
}

// --------------------------------------------------------------------------------------------------------------
// Mapa de traducción (direcciones del Amiga -> direcciones de la imagen md) y trampolines

typedef struct { uint32_t lo, hi, dst; } Tramo;
static Tramo tramos[4096];
static int ntramos;
static uint8_t trampolin[MEMSZ / 2]; // ciclos a devolver al ejecutar en esta dirección (palabra)
static uint32_t loader_pc = 0x921A, main_loop_pc = 0x78CE;

// Tramos del módulo cargado (órdenes "carga SECTOR vista LO HI DST"): se cambian en cada carga de módulo y se miran
// después de los fijos.
static Tramo vistas[512];
static int nvistas;

static int traducir(uint32_t a, uint32_t* out) {
    if (!md_mode) { *out = a; return 1; }
    for (int i = 0; i < ntramos; ++i)
        if (a >= tramos[i].lo && a < tramos[i].hi) { *out = tramos[i].dst + (a - tramos[i].lo); return 1; }
    for (int i = 0; i < nvistas; ++i)
        if (a >= vistas[i].lo && a < vistas[i].hi) { *out = vistas[i].dst + (a - vistas[i].lo); return 1; }
    return 0;
}

// Cargas de disco en modo md: el fichero de mapa dice qué hacer con cada sector de inicio.
//   bloque SRC DST LEN  copiar LEN bytes de la imagen (ROM) a la RAM
//   vista LO HI DST     desde esta carga, las direcciones del Amiga [LO,HI) se ven en DST (volcados y guiones)
//   disco               copiar los sectores pedidos a a0 (que debe ser RAM)
//   nada
typedef struct { uint32_t sector; char accion[16]; uint32_t a, b, c; } Carga;
static Carga cargas[512];
static int ncargas;

static uint8_t* disc2;
static size_t disc2_len;
static uint32_t loads_done;

static void do_rts(void) {
    uint32_t sp = m68k_get_reg(NULL, M68K_REG_A7);
    uint32_t ret = peek(sp, 4);
    m68k_set_reg(M68K_REG_A7, sp + 4);
    m68k_set_reg(M68K_REG_PC, ret & 0xFFFFFF);
}

static FILE* reg_f;

static void disk_load(void) {
    uint32_t dest = m68k_get_reg(NULL, M68K_REG_A0) & 0xFFFFFF;
    uint32_t sector = m68k_get_reg(NULL, M68K_REG_D0) & 0xFFFF;
    uint32_t count = m68k_get_reg(NULL, M68K_REG_D1) & 0xFFFF;
    uint32_t sr = m68k_get_reg(NULL, M68K_REG_SR);
    ++loads_done;
    if (reg_f) fprintf(reg_f, "carga frame=%u sector=%u n=%u destino=%06X\n", frame_no, sector, count, dest);
    if (count == 0 || (size_t)(sector + count) * 512 > disc2_len) {
        m68k_set_reg(M68K_REG_D0, 0xFFFFFFFF);
        m68k_set_reg(M68K_REG_SR, (sr & ~0x1F) | 0x08);
        do_rts();
        return;
    }
    if (dest == MOD_BASE) cur_sector_loaded = sector;
    if (!md_mode) {
        if (dest == MOD_BASE && acc_on) {
            cur_mod = -1;
            for (int i = 0; i < nmods; ++i)
                if (mod_sector[i] == sector) cur_mod = i;
            if (cur_mod < 0 && nmods < MAX_MODS) {
                cur_mod = nmods++;
                mod_sector[cur_mod] = sector;
                mod_acc[cur_mod] = (uint8_t*)calloc(MOD_LEN, 1);
                mod_ptr_pc[cur_mod] = (uint32_t*)calloc(MOD_LEN, 4);
            }
        }
        for (uint32_t i = 0; i < count * 512; ++i) {
            mem[map_addr(dest + i)] = disc2[sector * 512 + i];
            if (en_sombra(map_addr(dest + i))) sombra_pant[map_addr(dest + i) - SOMBRA_LO] = disc2[sector * 512 + i];
            if (map_addr(dest + i) < 0x80000) orig[map_addr(dest + i)] = disc2[sector * 512 + i];
            if (acc_on) acc_mark(map_addr(dest + i), A_L);
        }
        uint32_t last_track = (sector + count - 1) / 11;
        for (uint32_t i = 0; i < 11 * 512; ++i) {
            mem[map_addr(0x44000 + i)] = disc2[last_track * 11 * 512 + i];
            if (en_sombra(map_addr(0x44000 + i))) sombra_pant[map_addr(0x44000 + i) - SOMBRA_LO] = disc2[last_track * 11 * 512 + i];
        }
    } else {
        int hecho = 0;
        for (int i = 0; i < ncargas; ++i)
            if (cargas[i].sector == sector && !strcmp(cargas[i].accion, "vista")) {
                nvistas = 0;
                for (uint32_t k = 0; k < count * 512 && MOD_BASE + k < 0x80000; ++k) orig[MOD_BASE + k] = disc2[sector * 512 + k];
                break;
            }
        for (int i = 0; i < ncargas; ++i) {
            if (cargas[i].sector != sector) continue;
            if (!strcmp(cargas[i].accion, "vista")) {
                if (nvistas < 512) vistas[nvistas++] = (Tramo){cargas[i].a, cargas[i].b, cargas[i].c};
            } else if (!strcmp(cargas[i].accion, "bloque")) {
                for (uint32_t k = 0; k < cargas[i].c; ++k) mem[cargas[i].b + k] = mem[cargas[i].a + k];
            } else if (!strcmp(cargas[i].accion, "disco")) {
                for (uint32_t k = 0; k < count * 512; ++k) {
                    if (!(flags[(dest + k) & 0xFFFFFF] & F_W)) { note_err('L', dest + k); break; }
                    mem[(dest + k) & 0xFFFFFF] = disc2[sector * 512 + k];
                }
            }
            hecho = 1;
        }
        if (!hecho) {
            fprintf(stderr, "md: carga sin regla sector=%u n=%u destino=%06X (frame %u)\n", sector, count, dest, frame_no);
            note_err('L', dest);
        }
    }
    m68k_set_reg(M68K_REG_A0, dest + count * 512);
    m68k_set_reg(M68K_REG_D0, 0);
    m68k_set_reg(M68K_REG_SR, (sr & ~0x1F) | 0x04);
    do_rts();
}

static void md_load_note(void) {
    uint32_t sector = m68k_get_reg(NULL, M68K_REG_D0) & 0xFFFF;
    uint32_t count = m68k_get_reg(NULL, M68K_REG_D1) & 0xFFFF;
    uint32_t dest = m68k_get_reg(NULL, M68K_REG_A0) & 0xFFFFFF;
    ++loads_done;
    if (reg_f) fprintf(reg_f, "carga frame=%u sector=%u n=%u destino=%06X\n", frame_no, sector, count, dest);
    if (dest == MOD_BASE) cur_sector_loaded = sector;
    for (int i = 0; i < ncargas; ++i)
        if (cargas[i].sector == sector && !strcmp(cargas[i].accion, "vista")) {
            nvistas = 0;
            for (uint32_t k = 0; k < count * 512 && MOD_BASE + k < 0x80000; ++k) orig[MOD_BASE + k] = disc2[sector * 512 + k];
            break;
        }
    for (int i = 0; i < ncargas; ++i)
        if (cargas[i].sector == sector && !strcmp(cargas[i].accion, "vista") && nvistas < 512)
            vistas[nvistas++] = (Tramo){cargas[i].a, cargas[i].b, cargas[i].c};
}

static uint32_t dump_every;
static const char* dump_prefix;
static void dump_view(const char* path);
static uint32_t trace_pc[16], trace_left[16];
static int ntrace;
static void trace_regs(uint32_t pc) {
    printf("traza f=%u pc=%06X sr=%04X", frame_no, pc, m68k_get_reg(NULL, M68K_REG_SR));
    for (int r = 0; r < 8; ++r) printf(" d%d=%08X", r, m68k_get_reg(NULL, (m68k_register_t)(M68K_REG_D0 + r)));
    for (int r = 0; r < 8; ++r) printf(" a%d=%08X", r, m68k_get_reg(NULL, (m68k_register_t)(M68K_REG_A0 + r)));
    uint32_t sp = m68k_get_reg(NULL, M68K_REG_A7);
    printf(" pila=%08X %08X\n", peek(sp, 4), peek(sp + 4, 4));
}
static uint32_t amiga_vector(uint32_t v) {   // vector de interrupción del juego en su vista Amiga (la sombra)
    uint32_t t;
    if (!traducir(v, &t)) return 0xFFFFFFFF;
    return ((uint32_t)mem[t] << 24 | (uint32_t)mem[t + 1] << 16 | (uint32_t)mem[t + 2] << 8 | mem[t + 3]) & 0xFFFFFF;
}
static uint32_t peek_game(uint32_t a, int size);
static FILE* tlog;
static uint32_t tlog_f0, tlog_f1;
static int tlog_line(void);
static void instr_hook(unsigned int pc) {
    pc &= 0xFFFFFF;
    if (consola) {
        // el tiempo del controlador no se le quita al juego: así el juego tiene los mismos ciclos que en el Amiga
        // (en la consola real sobra: 488 ciclos por línea frente a 454)
        int now = m68k_cycles_run();
        // el jmp del cargador ($921A) también: en el modo amiga la carga no cuesta tiempo
        int es_drv = pc < 0x400 || (pc >= drv_lo && pc < 0x400000) || pc == loader_pc;
        // Instrucciones del juego cambiadas por un enganche o un TRAP (hooks.txt de build_rom.py): el juego paga lo
        // que costaba la instrucción original; el salto y el código del controlador no cuentan
        if (!es_drv && pc < GANCHO_MAX && gancho_coste[pc >> 1]) {
            es_drv = 1;
            refund_line -= gancho_coste[pc >> 1];
            // un cobro de más de una línea (la espera de Paula): se corta el tramo para que lo que sigue corra en su línea
            if (gancho_coste[pc >> 1] > (uint32_t)md_cyc_line) m68k_end_timeslice();
        }
        // el salto a una interrupción del controlador (44 ciclos, cobrados a la instrucción del juego que se
        // interrumpe) también es del controlador: el juego paga esos 44 al entrar en su manejador
        if (!drv_prev && es_drv && (pc == md_vec6 || pc == md_vec4)) refund_line += 44;
        if (drv_prev) {
            refund_line += now - drv_last;
            if (perfil_drv && drv_ultpc < 0x400000 && game_started && frame_no >= perfil_f0 && frame_no <= perfil_f1) perfil_drv[drv_ultpc >> 1] += now - drv_last;
            // el controlador entra en la VBL o en el teclado del juego: lo que costaría la excepción en el Amiga
            if (!es_drv && (pc == amiga_vector(0x6C) || pc == amiga_vector(0x68))) refund_line -= 44;
        } else if (perfil_juego && perfil_drv && drv_ultpc < 0x400000 && game_started && frame_no >= perfil_f0 && frame_no <= perfil_f1)
            perfil_drv[drv_ultpc >> 1] += now - drv_last;   // --perfil-juego: también las del juego
        // espera del juego ($2034-$205D: cuenta de VBL y haz): lo que le sobra de cada paso
        if ((paso_log || parte_f) && game_started) {
            int d = now >= espera_last ? now - espera_last : now;
            if (parte_f) { if (drv_ultpc < 0x400000) parte_c[parte_de[drv_ultpc >> 1]] += (uint32_t)d;
                for (int q = 0; q < ncuenta; ++q) if (pc == cuenta_pc[q]) ++cuenta_n[q]; }
            if (espera_prev) paso_espera += (uint32_t)d;
            // (la espera que pasa por el controlador, $212 y eng_ocio_c, y el salto enganchado de $2034 no son trabajo)
            if (drv_prev && !espera_prev && !ocio_prev) paso_drv += (uint32_t)d;
            espera_prev = pc >= 0x2034 && pc < 0x205E;
            ocio_prev = (pc >= 0x212 && pc < 0x218) || (pc >= ocio_lo && pc < ocio_hi);
            espera_last = now;
        }
        drv_last = now;
        drv_prev = es_drv;
        drv_ultpc = pc;
    }
    if (tlog && frame_no >= tlog_f0 && frame_no <= tlog_f1) fprintf(tlog, "%u %d %06X\n", frame_no, tlog_line(), pc);
    for (int i = 0; i < ntrace; ++i)
        if (trace_pc[i] == pc && trace_left[i]) { --trace_left[i]; trace_regs(pc); }
    if (acc_on && !md_mode && map_addr(pc) < 0x80000) acc_mark(map_addr(pc), A_I);
    if (consola && !consola_boot_done && pc == 0x400) { consola_boot_done = 1; m68k_end_timeslice(); }
    if (pc == loader_pc) {
        if (consola) md_load_note();   // el controlador hace la carga; el banco solo cambia sus vistas del módulo
        else { disk_load(); return; }
    }
    if (pc == main_loop_pc) {
        if (dump_every && steps % dump_every == 0) {
            char path[1100];
            snprintf(path, sizeof path, "%s_%05llu.bin", dump_prefix, (unsigned long long)steps);
            dump_view(path);
        }
        ++steps;
        if (game_started) {
            uint32_t d = frame_no - paso_ult_imagen;
            if (paso_log) fprintf(paso_log, "%u %u %u %u %u %u %u %u\n", frame_no, d, paso_drv, paso_espera, paso_vdp, paso_cobro,
                                   (unsigned)peek_game(0xCCE, 2) / 40, (unsigned)peek_game(0xCD6, 2));   // (y la posición del mapa)
            if (parte_f) {
                fprintf(parte_f, "%u %u %u %u %u %u", frame_no, d, paso_drv, paso_espera, paso_vdp, paso_cobro);
                for (int q = 0; q < 32; ++q) { fprintf(parte_f, " %u", parte_c[q]); parte_c[q] = 0; }
                for (int q = 0; q < 8; ++q) { fprintf(parte_f, " %u", cuenta_n[q]); cuenta_n[q] = 0; }
                static const uint32_t cab[5] = {0xA88, 0xAEA, 0xB4C, 0xBAE, 0xC10};
                for (int q = 0; q < 5; ++q) { uint32_t o = peek_game(cab[q], 4) & 0xFFFFFF; int k = 0;
                    while (o && k < 300 && peek(o, 2)) { ++k; o = peek(o + 0x12, 4) & 0xFFFFFF; } fprintf(parte_f, " %d", k); }
                // reloj del juego ($41C, +2 por VBL) y lo que pide un paso ($410): para contar las imágenes perdidas
                fprintf(parte_f, " %u %u\n", peek_game(0x41C, 2), peek_game(0x410, 2));
            }
            paso_drv = paso_espera = paso_vdp = paso_cobro = 0;
            ++paso_hist[d < 9 ? d : 9];
            paso_ult_imagen = frame_no;
        }
    }
    if (md_mode && trampolin[pc >> 1]) refund_line += trampolin[pc >> 1];
}

// --------------------------------------------------------------------------------------------------------------
// Guion de entrada (formato de tests/replays del port de PC)

typedef struct { uint32_t start, dur; char type; uint8_t dirs; uint32_t a, b, v; int size; } Ev;
static Ev evs[20000];
static int nevs;
static uint32_t total_frames = 3000;

static int parse_size(const char* s, uint32_t* v) {
    const char* dot = strchr(s, '.');
    *v = (uint32_t)strtoul(s[0] == '$' ? s + 1 : s, NULL, 16);
    if (!dot) return 2;
    return dot[1] == 'b' ? 1 : dot[1] == 'l' ? 4 : 2;
}

static void load_script(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) { fprintf(stderr, "no puedo abrir %s\n", path); exit(1); }
    char line[512];
    uint32_t prev = 0;
    while (fgets(line, sizeof line, f)) {
        char* h = strchr(line, '#');
        if (h) *h = 0;
        char* tok[16];
        int n = 0;
        for (char* t = strtok(line, " \t\r\n"); t && n < 16; t = strtok(NULL, " \t\r\n")) tok[n++] = t;
        if (!n) continue;
        if (!strcmp(tok[0], "frames")) { total_frames = (uint32_t)atoi(tok[1]); continue; }
        uint32_t fr = tok[0][0] == '+' ? prev + (uint32_t)atoi(tok[0] + 1) : (uint32_t)atoi(tok[0]);
        prev = fr;
        uint32_t every = 0, until = 0;
        for (int i = 0; i + 3 < n; ++i)
            if (!strcmp(tok[i], "every") && !strcmp(tok[i + 2], "until")) {
                every = (uint32_t)atoi(tok[i + 1]);
                until = (uint32_t)atoi(tok[i + 3]);
                n = i;
                break;
            }
        Ev e = {0};
        e.start = fr;
        if (!strcmp(tok[1], "fire")) { e.type = 'j'; e.dirs = 16; e.dur = n > 2 ? (uint32_t)atoi(tok[2]) : 3; }
        else if (!strcmp(tok[1], "joy")) {
            e.type = 'j';
            for (const char* c = tok[2]; *c; ++c)
                e.dirs |= *c == 'U' ? 1 : *c == 'D' ? 2 : *c == 'L' ? 4 : *c == 'R' ? 8 : *c == 'F' ? 16 : 0;
            e.dur = n > 3 ? (uint32_t)atoi(tok[3]) : 1;
        } else if (!strcmp(tok[1], "key")) { e.type = 'k'; e.a = (uint32_t)strtoul(tok[2], NULL, 16); e.dur = 1; }
        else if (!strcmp(tok[1], "poke")) {
            e.type = 'p';
            e.a = (uint32_t)strtoul(tok[2][0] == '$' ? tok[2] + 1 : tok[2], NULL, 16);
            e.size = parse_size(tok[3], &e.v);
            e.dur = n > 4 ? (uint32_t)atoi(tok[4]) : 1;
        } else if (!strcmp(tok[1], "pokeobj")) {
            e.type = 'o';
            e.a = (uint32_t)strtoul(tok[2][0] == '$' ? tok[2] + 1 : tok[2], NULL, 16);
            e.b = (uint32_t)strtoul(tok[3][0] == '$' ? tok[3] + 1 : tok[3], NULL, 16);
            e.size = parse_size(tok[4], &e.v);
            e.dur = n > 5 ? (uint32_t)atoi(tok[5]) : 1;
        } else { fprintf(stderr, "linea de guion desconocida: %s\n", tok[1]); continue; }
        if (every) {
            for (uint32_t s = fr; s <= until && nevs < 20000; s += every) { e.start = s; evs[nevs++] = e; }
        } else if (nevs < 20000) evs[nevs++] = e;
    }
    fclose(f);
}

static void poke_game(uint32_t a, uint32_t v, int size) {
    uint32_t t;
    if (!traducir(a, &t)) { fprintf(stderr, "poke a %06X sin traducción\n", a); return; }
    poke(t, v, size);
}

static uint32_t peek_game(uint32_t a, int size) {
    uint32_t t;
    if (!traducir(a, &t)) return 0;
    return peek(t, size);
}

static void apply_frame_input(uint32_t f) {
    uint8_t dirs = 0;
    for (int i = 0; i < nevs; ++i) {
        Ev* e = &evs[i];
        if (e->type == 'k') {
            if (consola) continue;
            if (f == e->start) key_event((uint8_t)e->a, 0);
            if (f == e->start + 2) key_event((uint8_t)e->a, 1);
            continue;
        }
        if (f < e->start || f >= e->start + e->dur) continue;
        if (e->type == 'j') dirs |= e->dirs;
        else if (e->type == 'p') poke_game(e->a, e->v, e->size);
        else if (e->type == 'o') {
            // la lista de objetos golpeables: cabeza $B4C, siguiente en +$12, tipo 0 = fin
            uint32_t o = peek_game(0xB4C, 4) & 0xFFFFFF;
            // el puntero a los gráficos que se busca, tal como queda en la imagen en curso (en modo md, reubicado)
            uint32_t want = e->a;
            if (md_mode && !traducir(e->a, &want)) want = e->a;
            for (int guard = 0; o && guard < 200; ++guard) {
                uint32_t t = o;   // los punteros ya son de la imagen en curso
                if (peek(t, 2) == 0) break;
                if ((peek(t + 0xA, 4) & 0xFFFFFF) == want) poke(t + e->b, e->v, e->size);
                o = peek(t + 0x12, 4) & 0xFFFFFF;
            }
        }
    }
    if (consola) {
        // mando: U D L R B (disparo); teclas del guion: P = START, ESPACIO = A, ESC = C (lo que hace el controlador)
        uint8_t p = (uint8_t)(dirs & 0x1F);
        for (int i = 0; i < nevs; ++i) {
            Ev* e = &evs[i];
            if (e->type != 'k' || f < e->start || f >= e->start + 2) continue;
            if (e->a == 0x19) p |= 0x80;
            else if (e->a == 0x40) p |= 0x40;
            else if (e->a == 0x45) p |= 0x20;
        }
        md_pad = p;
    }
    int up = dirs & 1, down = (dirs >> 1) & 1, left = (dirs >> 2) & 1, right = (dirs >> 3) & 1;
    uint16_t v = 0;
    if (right) v |= 0x0002;
    if (left) v |= 0x0200;
    if (right != down) v |= 0x0001;
    if (left != up) v |= 0x0100;
    joy1dat = v;
    fire1 = (dirs >> 4) & 1;
}

// --------------------------------------------------------------------------------------------------------------
// Ejecución

static int cpu_debt;

static int line_debt0;   // exceso de la línea anterior (la línea empezó ya con estos ciclos hechos)
static int tlog_line(void) { return cur_line * 1000 + line_debt0 + line_used + m68k_cycles_run() - refund_line; }
static void run_frame_md(void) {
    for (cur_line = 0; cur_line < MD_LINES; ++cur_line) {
        vdp_vblank = cur_line < MD_VBLANK_LINES;
        if (cur_line == 0 && (vdp_regs[1] & 0x20)) { vint_pending = 1; m68k_set_irq(6); }
        // interrupción de línea: al final de la línea activa reg10 (una por imagen si reg10 >= 120)
        if ((vdp_regs[0] & 0x10) && cur_line == MD_VBLANK_LINES + vdp_regs[10] + 1) m68k_set_irq(4);
        if (!game_started && consola_boot_done) { cur_line = MD_LINES; break; }
        z80_linea();
        int budget = md_cyc_line - cpu_debt;
        line_debt0 = cpu_debt;
        line_used = 0;
        while (line_used < budget && !(consola_boot_done && !game_started)) {
            refund_line = 0;
            drv_last = 0;
            int n = m68k_execute(budget - line_used);
            if (consola_boot_done && !game_started) boot_spill = n - drv_last;   // ya hecho de la primera imagen
            if (drv_prev) refund_line += n - drv_last;   // la instrucción con la que acabó el tramo
            line_used += n - (cobrar_drv ? 0 : refund_line);
            if (cobrar_drv) line_used += vdp_coste;
            paso_vdp += (uint32_t)vdp_coste;
            drv_frame += refund_line + vdp_coste;
            vdp_coste = 0;
        }
        refund_line = 0;
        cpu_debt = line_used - budget;
    }
    if (game_started) {
        drv_total += drv_frame;
        if (drv_frame > drv_max) { drv_max = drv_frame; drv_max_frame = frame_no; }
        if (drv_frame > 20000) ++drv_largas;
        ++drv_frames;
    }
    drv_frame = 0;
    ++frame_no;
}

static void run_frame(void) {
    if (consola) { run_frame_md(); return; }
    for (cur_line = 0; cur_line < LINES; ++cur_line) {
        if (cur_line == 0) { intreq |= 0x0020; update_irq(); }
        keyboard_step();
        int budget = CYC_LINE - cpu_debt;
        line_debt0 = cpu_debt;
        line_used = 0;
        while (line_used < budget) {
            refund_line = 0;
            int n = m68k_execute(budget - line_used);
            line_used += n - refund_line;
        }
        refund_line = 0;
        cpu_debt = line_used - budget;
    }
    ++frame_no;
}

// Volcado de la vista "Amiga": 512 KB con lo que el juego ve en cada dirección original (traducida en modo md).
static void dump_view(const char* path) {
    FILE* f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "no puedo escribir %s\n", path); return; }
    static uint8_t buf[0x80000];
    for (uint32_t a = 0; a < 0x80000; ++a) {
        uint32_t t;
        buf[a] = traducir(a, &t) ? mem[t] : 0xEE;
    }
    fwrite(buf, 1, sizeof buf, f);
    fclose(f);
}

static uint8_t* read_all(const char* path, size_t* len) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* p = (uint8_t*)malloc((size_t)n + 1);
    if (fread(p, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(p); return NULL; }
    fclose(f);
    *len = (size_t)n;
    return p;
}

// Fichero de mapa del modo md, una orden por línea:
//   leer LO HI        rango legible (ROM)
//   escribir LO HI    rango legible y escribible (RAM)
//   veneno LO HI      rango ilegible (memoria del Amiga movida a otro sitio)
//   tramo LO HI DST   traducción de direcciones del Amiga [LO,HI) -> DST (pokes y volcados)
//   original PC [mapa]  las lecturas de datos de esa instrucción ven la memoria del Amiga original ("mapa": recorre
//                     el mapa de trabajo y lo que hay pasado su final es, en el Amiga, $00000 y siguientes)
//   trampolin PC CICLOS
//   carga SECTOR ACCION [A B C]   (ver Carga)
//   init SRC DST LEN   copiar al arrancar (ROM -> RAM)
//   cero LO HI
//   inicio PC SSP
static uint32_t start_pc = 0x400, start_ssp = 0x435FC;

static void load_map(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) { fprintf(stderr, "no puedo abrir %s\n", path); exit(1); }
    char line[256], w[32], acc[32];
    unsigned long a, b, c;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        if (sscanf(line, "%31s", w) != 1) continue;
        if (!strcmp(w, "leer") && sscanf(line, "%*s %lx %lx", &a, &b) == 2) {
            for (unsigned long i = a; i < b; ++i) flags[i] = F_R;
        } else if (!strcmp(w, "escribir") && sscanf(line, "%*s %lx %lx", &a, &b) == 2) {
            for (unsigned long i = a; i < b; ++i) flags[i] = F_R | F_W;
        } else if (!strcmp(w, "pantalla") && sscanf(line, "%*s %lx %lx", &a, &b) == 2) {
            for (unsigned long i = a; i < b; ++i) flags[i] = F_R | F_W | F_S;
        } else if (!strcmp(w, "veneno") && sscanf(line, "%*s %lx %lx", &a, &b) == 2) {
            for (unsigned long i = a; i < b; ++i) flags[i] = 0;
        } else if (!strcmp(w, "tramo") && sscanf(line, "%*s %lx %lx %lx", &a, &b, &c) == 3) {
            if (ntramos < 4096) tramos[ntramos++] = (Tramo){(uint32_t)a, (uint32_t)b, (uint32_t)c};
            if (b == 0x80000) { map_md = (uint32_t)c; map_lo_amiga = (uint32_t)a; }
        } else if (!strcmp(w, "original") && sscanf(line, "%*s %lx", &a) == 1) {
            if (norig_pcs < 64) {
                orig_map[norig_pcs] = strstr(line, "mapa") != NULL;
                orig_pcs[norig_pcs++] = (uint32_t)a;
            }
        } else if (!strcmp(w, "trampolin") && sscanf(line, "%*s %lx %lu", &a, &b) == 2) {
            trampolin[a >> 1] = (uint8_t)b;
        } else if (!strcmp(w, "carga") && sscanf(line, "%*s %lu %31s", &a, acc) == 2) {
            if (ncargas < 512) {
                Carga* cg = &cargas[ncargas++];
                memset(cg, 0, sizeof *cg);
                cg->sector = (uint32_t)a;
                snprintf(cg->accion, sizeof cg->accion, "%s", acc);
                unsigned long x = 0, y = 0, z = 0;
                if (sscanf(line, "%*s %*s %*s %lx %lx %lx", &x, &y, &z) == 3) { cg->a = (uint32_t)x; cg->b = (uint32_t)y; cg->c = (uint32_t)z; }
            }
        } else if (!consola && !strcmp(w, "init") && sscanf(line, "%*s %lx %lx %lx", &a, &b, &c) == 3) {
            for (unsigned long k = 0; k < c; ++k) mem[b + k] = mem[a + k];
        } else if (!strcmp(w, "cero") && sscanf(line, "%*s %lx %lx", &a, &b) == 2) {
            for (unsigned long k = a; k < b; ++k) mem[k] = 0;
        } else if (!strcmp(w, "inicio") && sscanf(line, "%*s %lx %lx", &a, &b) == 2) {
            start_pc = (uint32_t)a;
            start_ssp = (uint32_t)b;
        }
    }
    fclose(f);
}

int main(int argc, char** argv) {
    const char *assets = NULL, *rom = NULL, *mapa = NULL, *guion = NULL, *registro = NULL, *accesos = NULL;
    uint32_t vol_frame[64];
    const char* vol_file[64];
    int nvol = 0;
    uint32_t vol_every = 0;
    const char* hw_file = NULL;
    uint32_t cap_frame[256], cap_every = 0;
    const char* cap_file[256];
    const char* cap_prefix = NULL;
    int ncap = 0;
    const char* vol_prefix = NULL;
    int64_t frames_arg = -1;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--modo") && i + 1 < argc) md_mode = !strcmp(argv[++i], "md");
        else if (!strcmp(argv[i], "--consola")) { consola = 1; md_mode = 1; }
        else if (!strcmp(argv[i], "--ciclos") && i + 1 < argc) md_cyc_line = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--ntsc")) { md_ntsc = 1; MD_LINES = 262; MD_VBLANK_LINES = 38; }
        else if (!strcmp(argv[i], "--assets") && i + 1 < argc) assets = argv[++i];
        else if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
        else if (!strcmp(argv[i], "--mapa") && i + 1 < argc) mapa = argv[++i];
        else if (!strcmp(argv[i], "--guion") && i + 1 < argc) guion = argv[++i];
        else if (!strcmp(argv[i], "--registro") && i + 1 < argc) registro = argv[++i];
        else if (!strcmp(argv[i], "--accesos") && i + 1 < argc) { accesos = argv[++i]; acc_on = 1; }
        else if (!strcmp(argv[i], "--traza") && i + 2 < argc && ntrace < 16) {
            trace_pc[ntrace] = (uint32_t)strtoul(argv[i + 1], NULL, 16);
            trace_left[ntrace++] = (uint32_t)atoi(argv[i + 2]);
            i += 2;
        }
        else if (!strcmp(argv[i], "--volcar-vram") && i + 1 < argc) vram_dump = argv[++i];
        else if (!strcmp(argv[i], "--volcar-ram") && i + 1 < argc) ram_dump = argv[++i];
        else if (!strcmp(argv[i], "--traza-ram") && i + 1 < argc) {   // DESDE:LARGO (hex, en $FF0000):FICHERO
            unsigned de = 0, n = 0; int k = 0;
            if (sscanf(argv[++i], "%x:%x:%n", &de, &n, &k) == 2 && k && de + n <= 0x10000) {
                tr_de = de; tr_n = n; tr_f = fopen(argv[i] + k, "wb");
            }
        }
        else if (!strcmp(argv[i], "--traza-cuando") && i + 1 < argc)   // --traza-ram: solo si esta palabra cambia
            tr_cuando = (int)strtoul(argv[++i], NULL, 16);
        else if (!strcmp(argv[i], "--cobrar-drv")) cobrar_drv = 1;
        else if (!strcmp(argv[i], "--perfil-juego")) perfil_juego = 1;
        else if (!strcmp(argv[i], "--partes") && i + 2 < argc) {
            const char* rn = argv[++i]; FILE* pf = fopen(rn, "r"); parte_de = calloc(0x200000, 1); char l[200]; uint32_t a, b, c;
            if (!pf) { fprintf(stderr, "no puedo abrir %s\n", rn); return 2; }
            while (fgets(l, sizeof l, pf)) { if (sscanf(l, "r %x %x %u", &a, &b, &c) == 3) for (uint32_t k = a; k < b; k += 2) parte_de[k >> 1] = (uint8_t)c;
                else if (sscanf(l, "c %x", &a) == 1 && ncuenta < 8) cuenta_pc[ncuenta++] = a; }
            fclose(pf); parte_f = fopen(argv[++i], "w");
            if (!parte_f) { fprintf(stderr, "no puedo escribir %s\n", argv[i]); return 2; }
        }
        else if (!strcmp(argv[i], "--pasos") && i + 1 < argc) paso_log = fopen(argv[++i], "w");
        else if (!strcmp(argv[i], "--claves") && i + 1 < argc) claves_f = fopen(argv[++i], "w");
        else if (!strcmp(argv[i], "--perfil-drv") && i + 1 < argc) {
            perfil_drv_fich = argv[++i];
            perfil_drv = calloc(0x200000, 4);
        }
        else if (!strcmp(argv[i], "--perfil-imagenes") && i + 1 < argc) {
            perfil_f0 = (uint32_t)strtoul(argv[++i], NULL, 10);
            const char* c = strchr(argv[i], ':');
            if (c) perfil_f1 = (uint32_t)strtoul(c + 1, NULL, 10);
        }
        else if (!strcmp(argv[i], "--vigilar-vram") && i + 2 < argc) {
            vram_watch_lo = (uint32_t)strtoul(argv[i + 1], NULL, 16);
            vram_watch_hi = (uint32_t)strtoul(argv[i + 2], NULL, 16);
            i += 2;
        }
        else if (!strcmp(argv[i], "--ganchos") && i + 1 < argc) {
            FILE* g = fopen(argv[++i], "r");
            if (!g) { fprintf(stderr, "no puedo leer %s\n", argv[i]); return 1; }
            // líneas "dirección coste" y una "controlador DIR" (dónde empieza su código en la ROM)
            char lin[128];
            while (fgets(lin, sizeof lin, g)) {
                unsigned a; int c;
                if (!strncmp(lin, "controlador ", 12)) { if (sscanf(lin + 12, "%x", &a) == 1) drv_lo = a; }
                else if (!strncmp(lin, "ocio ", 5)) { unsigned b; if (sscanf(lin + 5, "%x %x", &a, &b) == 2) { ocio_lo = a; ocio_hi = b; } }
                else if (sscanf(lin, "%x %d", &a, &c) == 2 && a < GANCHO_MAX) gancho_coste[a >> 1] = (uint16_t)c;
            }
            fclose(g);
        }
        else if (!strcmp(argv[i], "--vigilar") && i + 2 < argc) {
            watch_lo = (uint32_t)strtoul(argv[i + 1], NULL, 16);
            watch_hi = (uint32_t)strtoul(argv[i + 2], NULL, 16);
            i += 2;
        }
        else if (!strcmp(argv[i], "--blits") && i + 1 < argc) blit_f = fopen(argv[++i], "w");
        else if (!strcmp(argv[i], "--hw") && i + 1 < argc) { hw_file = argv[++i]; hw_on = 1; }
        else if (!strcmp(argv[i], "--paula") && i + 1 < argc) paula_f = fopen(argv[++i], "w");
        else if (!strcmp(argv[i], "--sonido") && i + 1 < argc) sonido_wav = argv[++i];
        else if (!strcmp(argv[i], "--pila") && i + 2 < argc) {
            pila_dir = (uint32_t)strtoul(argv[++i], 0, 16);
            pila_tam = (uint32_t)strtoul(argv[++i], 0, 0);
        }
        else if (!strcmp(argv[i], "--capturar") && i + 1 < argc && ncap < 256) {
            char* sp = argv[++i];
            char* colon = strchr(sp, ':');
            if (!colon) continue;
            *colon = 0;
            cap_frame[ncap] = (uint32_t)atoi(sp);
            cap_file[ncap++] = colon + 1;
            blit_on = 1;
        }
        else if (!strcmp(argv[i], "--capturar-cada") && i + 1 < argc) {
            char* sp = argv[++i];
            char* colon = strchr(sp, ':');
            if (!colon) continue;
            *colon = 0;
            cap_every = (uint32_t)atoi(sp);
            cap_prefix = colon + 1;
            blit_on = 1;
        }
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames_arg = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--volcar-pasos") && i + 1 < argc) {
            char* sp = argv[++i];
            char* colon = strchr(sp, ':');
            if (!colon) continue;
            *colon = 0;
            dump_every = (uint32_t)atoi(sp);
            dump_prefix = colon + 1;
        }
        else if (!strcmp(argv[i], "--registrar-pcs") && i + 3 < argc) {
            tlog_f0 = (uint32_t)atoi(argv[++i]);
            tlog_f1 = (uint32_t)atoi(argv[++i]);
            tlog = fopen(argv[++i], "w");
        }
        else if (!strcmp(argv[i], "--volcar-cada") && i + 1 < argc) {
            char* sp = argv[++i];
            char* colon = strchr(sp, ':');
            if (!colon) continue;
            *colon = 0;
            vol_every = (uint32_t)atoi(sp);
            vol_prefix = colon + 1;
        }
        else if (!strcmp(argv[i], "--volcar") && i + 1 < argc && nvol < 64) {
            char* s = argv[++i];
            char* colon = strchr(s, ':');
            if (!colon) continue;
            *colon = 0;
            vol_frame[nvol] = (uint32_t)atoi(s);
            vol_file[nvol++] = colon + 1;
        } else { fprintf(stderr, "argumento desconocido: %s\n", argv[i]); return 2; }
    }
    if (!assets) { fprintf(stderr, "falta --assets\n"); return 2; }
    char path[1024];
    snprintf(path, sizeof path, "%s/disc2.bin", assets);
    disc2 = read_all(path, &disc2_len);
    if (!disc2) { fprintf(stderr, "no puedo leer %s\n", path); return 1; }
    if (!md_mode) {
        size_t n;
        snprintf(path, sizeof path, "%s/game_0400.bin", assets);
        uint8_t* g = read_all(path, &n);
        if (!g || n != 0x3FC00) { fprintf(stderr, "no puedo leer %s (o no mide $3FC00)\n", path); return 1; }
        memcpy(mem + 0x400, g, n);
        memcpy(orig + 0x400, g, n);
        free(g);
    } else {
        if (!rom || !mapa) { fprintf(stderr, "el modo md necesita --rom y --mapa\n"); return 2; }
        size_t n;
        uint8_t* r = read_all(rom, &n);
        if (!r || n > 0x400000) { fprintf(stderr, "no puedo leer %s (o pasa de 4 MB)\n", rom); return 1; }
        memcpy(mem, r, n);
        free(r);
        if (consola) {
            for (size_t k = 0; k < n; ++k) flags[k] = F_R;
        }
        load_map(mapa);
        if (consola)
            for (uint32_t k = 0xFF0000; k < 0x1000000; ++k) flags[k] = F_R | F_W;
        snprintf(path, sizeof path, "%s/game_0400.bin", assets);
        uint8_t* g = read_all(path, &n);
        if (g && n == 0x3FC00) memcpy(orig + 0x400, g, n);
        free(g);
    }
    if (registro) reg_f = fopen(registro, "w");
    if (guion) load_script(guion);
    if (frames_arg >= 0) total_frames = (uint32_t)frames_arg;

    m68k_init();
    m68k_set_cpu_type(M68K_CPU_TYPE_68000);
    m68k_set_instr_hook_callback(instr_hook);
    m68k_set_int_ack_callback(md_int_ack);
    if (consola) {
        md_vec4 = ((uint32_t)mem[0x70] << 24 | (uint32_t)mem[0x71] << 16 | (uint32_t)mem[0x72] << 8 | mem[0x73]) & 0xFFFFFF;
        md_vec6 = ((uint32_t)mem[0x78] << 24 | (uint32_t)mem[0x79] << 16 | (uint32_t)mem[0x7A] << 8 | mem[0x7B]) & 0xFFFFFF;
    }
    m68k_pulse_reset();
    if (!consola) {
        m68k_set_reg(M68K_REG_SR, 0x2700);
        m68k_set_reg(M68K_REG_A7, start_ssp);
        m68k_set_reg(M68K_REG_SP, start_ssp);
        m68k_set_reg(M68K_REG_PC, start_pc);
    }
    total_errs = 0; nerrs = 0; // las lecturas del reinicio (vectores en 0-7) no cuentan

    if (consola) {
        // arranque del controlador: no cuenta; la imagen 0 empieza en la primera instrucción del juego
        for (int k = 0; k < 600 && !consola_boot_done; ++k) run_frame_md();
        if (!consola_boot_done) { printf("el controlador no llega a la entrada del juego\n"); return 1; }
        game_started = 1;
        frame_no = 0;
        cpu_debt = boot_spill;
    }
    for (uint32_t f = 0; f < total_frames; ++f) {
        if (total_errs > max_errs) { printf("parado en el frame %u: demasiados errores\n", f); total_frames = f; break; }
        apply_frame_input(f);
        run_frame();
        if (reg_f)
            fprintf(reg_f, "f %u pasos %llu pc %06X nivel %u\n", f, (unsigned long long)steps,
                    m68k_get_reg(NULL, M68K_REG_PC), peek_game(0xE04, 2));
        for (int i = 0; i < nvol; ++i)
            if (vol_frame[i] == f) dump_view(vol_file[i]);
        for (int i = 0; i < ncap; ++i)
            if (cap_frame[i] == f) { if (consola) vdp_capture_ppm(cap_file[i]); else capture_ppm(cap_file[i]); }
        if (tr_f) {
            if (tr_cuando < 0) fwrite(mem + (consola ? 0xFF0000 : 0) + tr_de, 1, tr_n, tr_f);   // (Amiga: desde $0)
            else {                                  // con el número de imagen delante
                const uint8_t* m = mem + (consola ? 0xFF0000 : 0) + tr_cuando;
                int v = m[0] << 8 | m[1];
                if (v != tr_ultimo) {
                    tr_ultimo = v;
                    fwrite(&f, 4, 1, tr_f);
                    fwrite(mem + (consola ? 0xFF0000 : 0) + tr_de, 1, tr_n, tr_f);   // (Amiga: desde $0)
                }
            }
        }
        if (cap_every && f > 0 && f % cap_every == 0) {
            char path[1100];
            snprintf(path, sizeof path, "%s_%05u.ppm", cap_prefix, f);
            if (consola) vdp_capture_ppm(path); else capture_ppm(path);
        }
        if (vol_every && f > 0 && f % vol_every == 0) {
            char path[1100];
            snprintf(path, sizeof path, "%s_%u.bin", vol_prefix, f);
            dump_view(path);
        }
    }
    if (tr_f) fclose(tr_f);
    if (ram_dump) {
        FILE* rf = fopen(ram_dump, "wb");
        if (rf) { fwrite(mem + 0xFF0000, 1, 0x10000, rf); fclose(rf); }
    }
    if (vram_dump) {
        FILE* vf = fopen(vram_dump, "wb");
        if (vf) {
            fwrite(vram, 1, sizeof vram, vf);
            for (int k = 0; k < 64; ++k) { fputc(cram[k] >> 8, vf); fputc(cram[k] & 255, vf); }
            for (int k = 0; k < 40; ++k) { fputc(vsram[k] >> 8, vf); fputc(vsram[k] & 255, vf); }
            fwrite(vdp_regs, 1, 32, vf);
            fclose(vf);
        }
    }
    if (perfil_drv) {
        FILE* pf = fopen(perfil_drv_fich, "w");
        if (pf) {
            for (uint32_t k = 0; k < 0x200000; ++k)
                if (perfil_drv[k]) fprintf(pf, "%06X %u\n", k * 2, perfil_drv[k]);
            fclose(pf);
        }
    }
    printf("imágenes por paso:");
    for (int k = 0; k < 10; ++k)
        if (paso_hist[k]) printf(" %d%s:%u", k, k == 9 ? "+" : "", paso_hist[k]);
    printf("\n");
    if (consola && drv_frames)
        printf("controlador: ciclos por imagen máx %lld (imagen %u), media %lld, imágenes de más de 20000: %u\n",
               (long long)drv_max, drv_max_frame, (long long)(drv_total / drv_frames), drv_largas);
    if (vista_hist[0] + vista_hist[1] + vista_hist[2] + vista_hist[3] + vista_hist[4] + vista_hist[9]) {
        printf("imágenes por escena vista:");
        for (int i = 0; i < 10; ++i) if (vista_hist[i]) printf(" %d%s:%u", i, i == 9 ? "+" : "", vista_hist[i]);
        printf("\n");
    }
    printf("frames %u, pasos de lógica %llu, cargas %u, errores de acceso %llu (%d distintos), hw desconocido L%llu E%llu\n",
           total_frames, (unsigned long long)steps, loads_done, (unsigned long long)total_errs, nerrs,
           (unsigned long long)unk_hw_reads, (unsigned long long)unk_hw_writes);
    for (int i = 0; i < nerrs && i < 200; ++i)
        printf("  %c pc=%06X dir=%06X veces=%u desde frame %u\n", errs[i].kind, errs[i].pc, errs[i].addr, errs[i].count,
               errs[i].first_frame);
    if (nscr) {
        printf("accesos a las pantallas del Amiga (%d instrucciones):\n", nscr);
        for (int i = 0; i < nscr; ++i)
            printf("  pantalla %c pc=%06X %06X-%06X veces=%u\n", scr[i].kind, scr[i].pc, scr[i].lo, scr[i].hi, scr[i].n);
    }
    for (int i = 0; i < nwatch; ++i)
        printf("  vigilar %c pc=%06X %06X-%06X veces=%u frames %u-%u\n", watches[i].kind, watches[i].pc, watches[i].lo,
               watches[i].hi, watches[i].n, watches[i].f0, watches[i].f1);
    if (reg_f) fclose(reg_f);
    if (paula_f) fclose(paula_f);
    sonido_guardar();
    if (pila_tam) {
        uint32_t u = 0;
        while (u < pila_tam && peek(pila_dir + u, 1) == 0) ++u;
        printf("pila: %u de %u bytes usados (lo que no quedó a cero)\n", pila_tam - u, pila_tam);
    }
    if (hw_file) {
        FILE* hf = fopen(hw_file, "w");
        if (hf) {
            for (int i = 0; i < nhwu; ++i)
                fprintf(hf, "%c %06X %d %06X %u %u\n", hwu[i].kind, hwu[i].pc, hwu[i].sector, hwu[i].reg, hwu[i].size, hwu[i].n);
            fclose(hf);
        }
    }
    if (accesos) {
        FILE* f = fopen(accesos, "wb");
        if (f) { fwrite(acc, 1, sizeof acc, f); fclose(f); }
        {
            char pr[1100];
            snprintf(pr, sizeof pr, "%s.ranges", accesos);
            FILE* fr = fopen(pr, "w");
            if (fr) {
                for (int i = 0; i < PCR_SIZE; ++i)
                    if (pcr[i].kind)
                        fprintf(fr, "%d %06X %c %06X %06X\n", pcr[i].mod < 0 ? -1 : (int)mod_sector[pcr[i].mod], pcr[i].key_pc,
                                pcr[i].kind, pcr[i].lo, pcr[i].hi);
                fclose(fr);
            }
        }
        {
            char pp[1100];
            snprintf(pp, sizeof pp, "%s.pc", accesos);
            f = fopen(pp, "wb");
            if (f) { fwrite(ptr_pc, 4, 0x80000, f); fclose(f); }
        }
        for (int i = 0; i < nmods; ++i) {
            char mp[1100];
            snprintf(mp, sizeof mp, "%s.m%u", accesos, mod_sector[i]);
            f = fopen(mp, "wb");
            if (f) { fwrite(mod_acc[i], 1, MOD_LEN, f); fclose(f); }
            snprintf(mp, sizeof mp, "%s.m%u.pc", accesos, mod_sector[i]);
            f = fopen(mp, "wb");
            if (f) { fwrite(mod_ptr_pc[i], 4, MOD_LEN, f); fclose(f); }
        }
    }
    return 0;
}
