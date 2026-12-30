// SPDX-License-Identifier: GPL-3.0-or-later
// VDP de la Mega Drive para el banco (modo consola): puertos de control y datos, DMA (68000 -> VDP, relleno, copia)
// y un dibujante de la imagen (planos A y B, ventana, sprites, prioridades) para comparar capturas con el Amiga.
// No pretende ser exacto al ciclo: el DMA es instantáneo y la imagen se dibuja entera con el estado del final del
// fotograma (sin cambios a media pantalla salvo el scroll por línea o por columna que se lee de sus tablas).
// Se incluye desde banco.c (usa mem[] y vdp_regs[]).

static uint8_t vram[0x10000];
static uint16_t cram[64];
static uint16_t vsram[40];
static int vdp_pend;           // primera palabra de una orden de dirección ya escrita
static uint16_t vdp_cmd1;
static uint32_t vdp_addr;
static int vdp_code;           // CD3-CD0
static int vdp_fill_pend;      // relleno por DMA esperando la palabra de datos
static uint32_t vdp_dma_words; // palabras transferidas por DMA (estadística por fotograma)
// Ciclos de la CPU que se pierden con el VDP (los suma el bucle de la imagen): el DMA para la CPU (H40: unas 205
// palabras... 102 palabras por línea en el vblank, 9 en la imagen) y, en la imagen, cada escritura de datos espera
// su hueco (18 por línea).
static int vdp_coste;
static void vdp_cobrar(int c) {
    vdp_coste += c;
    if (perfil_drv && game_started && frame_no >= perfil_f0 && frame_no <= perfil_f1)
        perfil_drv[(cur_ppc() & 0x3FFFFF) >> 1] += (uint32_t)c;
}
static inline void vdp_cobrar_dma(uint32_t palabras) {
    vdp_cobrar((int)(palabras * (vdp_vblank ? 488u / 102u : 488u / 9u)));
}

// --vigilar-vram LO HI: quién escribe en esa parte de la VRAM (las 40 primeras escrituras)
static uint32_t vram_watch_lo = 1, vram_watch_hi = 0;
static int vram_watch_n;

// Lectura del puerto de datos: solo la VRAM (código 0), lo que usa el controlador para comprobar el plano A.
static uint16_t md_vdp_read_data(void) {
    vdp_pend = 0;
    uint16_t v = 0;
    if ((vdp_code & 0xF) == 0) v = (uint16_t)(vram[vdp_addr & 0xFFFE] << 8 | vram[(vdp_addr & 0xFFFE) | 1]);
    vdp_addr = (vdp_addr + vdp_regs[15]) & 0xFFFF;
    return v;
}

static void vdp_put(uint16_t v) {
    switch (vdp_code & 0xF) {
        case 1:
            if ((vdp_addr & 0xFFFE) >= vram_watch_lo && (vdp_addr & 0xFFFE) < vram_watch_hi && vram_watch_n < 40) {
                ++vram_watch_n;
                printf("vram %04X <- %04X pc=%06X frame %u dma=%d\n", vdp_addr & 0xFFFE, v, cur_ppc(), frame_no,
                       (vdp_code & 0x20) != 0);
            }
            vram[vdp_addr & 0xFFFE] = (uint8_t)(v >> 8); vram[(vdp_addr & 0xFFFE) | 1] = (uint8_t)v; break;
        case 3: cram[(vdp_addr >> 1) & 63] = v & 0x0EEE; break;
        case 5: if (((vdp_addr >> 1) & 63) < 40) vsram[(vdp_addr >> 1) & 63] = v & 0x07FF; break;
        default: break;
    }
    vdp_addr = (vdp_addr + vdp_regs[15]) & 0xFFFF;
}

static uint32_t dma_len(void) {
    uint32_t n = (uint32_t)vdp_regs[19] | (uint32_t)vdp_regs[20] << 8;
    return n ? n : 0x10000;
}

static void vdp_dma(void) {
    if (!(vdp_regs[1] & 0x10)) return;          // DMA apagado
    int mode = vdp_regs[23] >> 6;
    uint32_t n = dma_len();
    if (mode <= 1) {                            // 68000 -> VDP
        uint32_t src = ((uint32_t)(vdp_regs[23] & 0x7F) << 17 | (uint32_t)vdp_regs[22] << 9 | (uint32_t)vdp_regs[21] << 1);
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t a = (src & 0xFE0000) | ((src + i * 2) & 0x1FFFF);   // la fuente da la vuelta en 128 KB
            vdp_put((uint16_t)(mem[a & 0xFFFFFF] << 8 | mem[(a + 1) & 0xFFFFFF]));
        }
        vdp_dma_words += n;
        vdp_cobrar_dma(n);
    } else if (mode == 2) {
        vdp_fill_pend = 1;                      // relleno: espera la palabra de datos
    } else {                                    // copia VRAM -> VRAM (bytes)
        uint32_t src = (uint32_t)vdp_regs[21] | (uint32_t)vdp_regs[22] << 8;
        for (uint32_t i = 0; i < n; ++i) {
            vram[vdp_addr & 0xFFFF] = vram[(src + i) & 0xFFFF];
            vdp_addr = (vdp_addr + vdp_regs[15]) & 0xFFFF;
        }
        vdp_dma_words += n / 2;
    }
}

static void vdp_ctrl_write(uint16_t v) {
    if (!vdp_pend) {
        if ((v & 0xC000) == 0x8000) {           // registro
            vdp_regs[(v >> 8) & 0x1F] = (uint8_t)v;
            return;
        }
        vdp_cmd1 = v;
        vdp_pend = 1;
        vdp_code = (vdp_code & 0x3C) | (v >> 14);
        vdp_addr = (vdp_addr & 0xC000) | (v & 0x3FFF);
        return;
    }
    vdp_pend = 0;
    vdp_code = (vdp_code & 3) | ((v >> 2) & 0x3C);
    vdp_addr = (vdp_addr & 0x3FFF) | ((uint32_t)(v & 3) << 14);
    if (vdp_code & 0x20) vdp_dma();
}

static void vdp_data_write(uint16_t v) {
    vdp_pend = 0;
    if (vdp_fill_pend) {
        vdp_fill_pend = 0;
        uint32_t n = dma_len();
        vdp_put(v);
        for (uint32_t i = 1; i < n; ++i) {
            vram[(vdp_addr ^ 1) & 0xFFFF] = (uint8_t)(v >> 8);
            vdp_addr = (vdp_addr + vdp_regs[15]) & 0xFFFF;
        }
        vdp_dma_words += n / 2;
        vdp_cobrar_dma(n / 2);
        return;
    }
    if (!vdp_vblank) vdp_cobrar(488 / 18 - 8);   // (8: lo que ya cuesta el move a la memoria)
    vdp_put(v);
}

// ---- dibujante -------------------------------------------------------------------------------------------------

static int vdp_plane_w(void) { static const int w[4] = {32, 64, 32, 128}; return w[vdp_regs[16] & 3]; }
static int vdp_plane_h(void) { static const int h[4] = {32, 64, 32, 128}; return h[(vdp_regs[16] >> 4) & 3]; }

// Píxel de una celda: índice 0-15 del patrón t (con volteos) en (px, py) dentro de 8x8.
static inline int cell_pix(uint16_t ent, int px, int py) {
    int t = ent & 0x7FF;
    if (ent & 0x0800) px = 7 - px;
    if (ent & 0x1000) py = 7 - py;
    uint8_t b = vram[(t * 32 + py * 4 + (px >> 1)) & 0xFFFF];
    return (px & 1) ? (b & 15) : (b >> 4);
}

static inline uint16_t nt_entry(uint32_t base, int cx, int cy) {
    int w = vdp_plane_w(), h = vdp_plane_h();
    cx &= w - 1;
    cy &= h - 1;
    uint32_t a = (base + (uint32_t)(cy * w + cx) * 2) & 0xFFFF;
    return (uint16_t)(vram[a] << 8 | vram[a + 1]);
}

// Una línea de un plano de scroll: col[x] = (prioridad << 7) | (paleta << 4) | índice, o 0 si transparente.
static void plane_line(int y, int planeb, uint8_t* out, int width) {
    uint32_t base = planeb ? (uint32_t)(vdp_regs[4] & 7) << 13 : (uint32_t)(vdp_regs[2] & 0x38) << 10;
    uint32_t hs = (uint32_t)(vdp_regs[13] & 0x3F) << 10;
    int hmode = vdp_regs[11] & 3;
    int hl = hmode == 0 ? 0 : hmode == 2 ? (y & ~7) : y;
    uint32_t ha = (hs + (uint32_t)hl * 4 + (planeb ? 2 : 0)) & 0xFFFF;
    int hscroll = (int16_t)(vram[ha] << 8 | vram[ha + 1]) & 0x3FF;
    int vmode = (vdp_regs[11] >> 2) & 1;
    int pw = vdp_plane_w() * 8, ph = vdp_plane_h() * 8;
    for (int x = 0; x < width; ++x) {
        int vs = vmode ? vsram[((x >> 4) * 2 + planeb) % 40] : vsram[planeb];
        int sx = (x - hscroll) & (pw - 1);
        int sy = (y + vs) & (ph - 1);
        uint16_t e = nt_entry(base, sx >> 3, sy >> 3);
        int c = cell_pix(e, sx & 7, sy & 7);
        out[x] = c ? (uint8_t)(((e >> 15) << 7) | (((e >> 13) & 3) << 4) | c) : 0;
    }
}

// ¿La línea y, columna x, es de la ventana?
static int in_window(int x, int y) {
    int wv = vdp_regs[18], wh = vdp_regs[17];
    int vy = (wv & 0x1F) * 8, hx = (wh & 0x1F) * 16;
    int iny = (wv & 0x80) ? y >= vy : y < vy;
    int inx = (wh & 0x80) ? x >= hx : x < hx;
    if ((wv & 0x1F) == 0 && !(wv & 0x80)) iny = 0;
    if ((wh & 0x1F) == 0 && !(wh & 0x80)) inx = 0;
    return iny || inx;
}

static void window_line(int y, uint8_t* out, int width) {
    uint32_t base = (uint32_t)(vdp_regs[3] & 0x3C) << 10;   // H40: bit 1 ignorado
    int w = (vdp_regs[12] & 1) ? 64 : 32;
    for (int x = 0; x < width; ++x) {
        uint32_t a = (base + (uint32_t)((y >> 3) * w + (x >> 3)) * 2) & 0xFFFF;
        uint16_t e = (uint16_t)(vram[a] << 8 | vram[a + 1]);
        int c = cell_pix(e, x & 7, y & 7);
        out[x] = c ? (uint8_t)(((e >> 15) << 7) | (((e >> 13) & 3) << 4) | c) : 0;
    }
}

// Sprites de una línea en orden de la lista enlazada (el primero tapa a los siguientes). Máximo 20 por línea y
// 320 píxeles por línea en H40 (el resto se pierde, como en el VDP). Un sprite con x = 0 tapa a los siguientes de la
// línea si antes hay otro en ella con otra x.
static int spr_lost;
static void sprite_line(int y, uint8_t* out, int width) {
    memset(out, 0, (size_t)width);
    uint32_t sat = (uint32_t)(vdp_regs[5] & 0x7E) << 9;
    int link = 0, count = 0, pix = 0, otro = 0;
    for (int n = 0; n < 80; ++n) {
        uint32_t a = (sat + (uint32_t)link * 8) & 0xFFFF;
        int sy = ((vram[a] << 8 | vram[a + 1]) & 0x3FF) - 128;
        int sz = vram[a + 2];
        int hsz = ((sz >> 2) & 3) + 1, vsz = (sz & 3) + 1;
        int nl = vram[a + 3] & 0x7F;
        uint16_t e = (uint16_t)(vram[a + 4] << 8 | vram[a + 5]);
        int sx = ((vram[a + 6] << 8 | vram[a + 7]) & 0x1FF) - 128;
        if (y >= sy && y < sy + vsz * 8) {
            if (++count > 20) { ++spr_lost; break; }
            if (sx != -128) otro = 1;
            else if (otro) break;
            int ry = y - sy;
            if (e & 0x1000) ry = vsz * 8 - 1 - ry;
            for (int px = 0; px < hsz * 8; ++px) {
                if (++pix > 320) break;
                int x = sx + px;
                if (x < 0 || x >= width) continue;
                int rx = (e & 0x0800) ? hsz * 8 - 1 - px : px;
                int t = (e & 0x7FF) + (rx >> 3) * vsz + (ry >> 3);
                uint8_t b = vram[(t * 32 + (ry & 7) * 4 + ((rx & 7) >> 1)) & 0xFFFF];
                int c = (rx & 1) ? (b & 15) : (b >> 4);
                if (c && !out[x]) out[x] = (uint8_t)(((e >> 15) << 7) | (((e >> 13) & 3) << 4) | c);
            }
        }
        link = nl;
        if (!link) break;
    }
}

// Captura de la imagen del VDP (320 x 240 en V30, 320 x 224 en V28) en PPM.
static void vdp_capture_ppm(const char* path) {
    int width = (vdp_regs[12] & 1) ? 320 : 256;
    int height = (vdp_regs[1] & 0x08) ? 240 : 224;
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", width, height);
    static uint8_t la[320], lb[320], ls[320], lw[320], row[320 * 3];
    int bd = vdp_regs[7] & 63;
    for (int y = 0; y < height; ++y) {
        plane_line(y, 0, la, width);
        plane_line(y, 1, lb, width);
        window_line(y, lw, width);
        sprite_line(y, ls, width);
        for (int x = 0; x < width; ++x) {
            uint8_t a = in_window(x, y) ? lw[x] : la[x];
            uint8_t b = lb[x], s = ls[x];
            uint8_t pick = 0;
            // prioridad: S alta, A alta, B alta, S baja, A baja, B baja
            if (s && (s & 0x80)) pick = s;
            else if (a && (a & 0x80)) pick = a;
            else if (b && (b & 0x80)) pick = b;
            else if (s) pick = s;
            else if (a) pick = a;
            else if (b) pick = b;
            int ci = pick ? (((pick >> 4) & 3) * 16 + (pick & 15)) : bd;
            if (!(vdp_regs[1] & 0x40)) ci = bd;   // pantalla apagada: solo el color de fondo
            uint16_t c = cram[ci];
            row[x * 3] = (uint8_t)(((c >> 1) & 7) * 36);
            row[x * 3 + 1] = (uint8_t)(((c >> 5) & 7) * 36);
            row[x * 3 + 2] = (uint8_t)(((c >> 9) & 7) * 36);
        }
        fwrite(row, 1, (size_t)width * 3, f);
    }
    fclose(f);
}
