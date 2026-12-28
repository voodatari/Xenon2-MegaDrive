// SPDX-License-Identifier: GPL-3.0-or-later
// mp3_dac: la música del jugador (su MP3) al formato que el Z80 de la Mega Drive saca por el DAC del YM2612:
// mono, 8 bits sin signo, a la frecuencia del temporizador A, con un bucle que cierra sin salto.
//
//   mp3_dac ENTRADA.mp3 SALIDA.bin --tasa HZ --hasta N --vuelta N [--base 44100] [--pico DB] [--forma 0|1|2]
//           [--alinear N] [--wav PRUEBA.wav] [--wav-bucle BUCLE.wav]
//
// --hasta y --vuelta son posiciones de la grabación (en muestras a --base Hz, como en music/ost.txt del port de PC):
// al llegar a --hasta la música sigue en --vuelta. SALIDA.bin va desde el principio de la grabación hasta el punto del
// bucle; su longitud y la posición de --vuelta en la salida son múltiplos de --alinear (256: el Z80 solo mira si ha
// llegado al final del bucle al cambiar de página de 256 bytes): para eso la tasa se ajusta unas partes por millón y
// el principio del bucle se mueve menos de --alinear muestras. Imprime una línea JSON con lo que necesita construir.py.
//
// Calidad: filtro sinc con ventana de Kaiser (128 coeficientes, unos 70 dB de rechazo, corte al 94 % de la mitad de la
// tasa nueva), volumen al pico (--pico, en dB bajo el máximo), dither triangular de 1 bit y conformado del ruido
// (--forma: 0 nada, 1 primer orden, 2 segundo orden), que lo lleva a los agudos, donde el filtro de salida de la
// consola lo quita. El bucle se calcula con la grabación que sigue en --vuelta tras --hasta: el filtro ve lo mismo
// que oirá el jugador.
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_STDIO
#include "third_party/minimp3/minimp3_ex.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define H 64          // medio filtro, en muestras de la entrada
#define FASES 1024    // subdivisiones de una muestra de la entrada en la tabla del filtro
#define BETA 7.0
#define PI 3.14159265358979323846

static float* mono;   // la grabación en mono, -1..1
static long n_mono, hasta, vuelta;

static double bessel_i0(double x) {
    double s = 1, t = 1;
    for (int k = 1; k < 60; ++k) {
        t *= (x / (2 * k)) * (x / (2 * k));
        s += t;
        if (t < 1e-12 * s) break;
    }
    return s;
}

// muestra n de la grabación "en bucle": tras hasta sigue en vuelta
static inline float x_de(long n) {
    if (n < 0) return 0;
    if (n >= hasta) n = vuelta + (n - hasta) % (hasta - vuelta);
    return n < n_mono ? mono[n] : 0;
}

static void wav(const char* nombre, const uint8_t* a, long na, const uint8_t* b, long nb, uint32_t tasa) {
    FILE* f = fopen(nombre, "wb");
    if (!f) { fprintf(stderr, "no puedo escribir %s\n", nombre); exit(1); }
    uint32_t datos = (uint32_t)(na + nb);
    uint8_t c[44];
    memcpy(c, "RIFF", 4);
    uint32_t v[] = {36 + datos};
    memcpy(c + 4, v, 4);
    memcpy(c + 8, "WAVEfmt ", 8);
    uint32_t fmt[] = {16, 0x00010001u, tasa, tasa, 0x00080001u};   // PCM, mono, 8 bits
    memcpy(c + 16, fmt, 20);
    memcpy(c + 36, "data", 4);
    memcpy(c + 40, &datos, 4);
    fwrite(c, 1, 44, f);
    fwrite(a, 1, (size_t)na, f);
    if (nb) fwrite(b, 1, (size_t)nb, f);
    fclose(f);
}

int main(int argc, char** argv) {
    const char *ent = 0, *sal = 0, *wav1 = 0, *wav2 = 0;
    double tasa = 0, base = 44100, pico_db = 0.3;
    int forma = 1;
    long alinear = 256;
    hasta = vuelta = -1;
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        const char* v = i + 1 < argc ? argv[i + 1] : 0;
        if (!strcmp(a, "--tasa") && v) tasa = atof(argv[++i]);
        else if (!strcmp(a, "--hasta") && v) hasta = atol(argv[++i]);
        else if (!strcmp(a, "--vuelta") && v) vuelta = atol(argv[++i]);
        else if (!strcmp(a, "--base") && v) base = atof(argv[++i]);
        else if (!strcmp(a, "--pico") && v) pico_db = atof(argv[++i]);
        else if (!strcmp(a, "--forma") && v) forma = atoi(argv[++i]);
        else if (!strcmp(a, "--alinear") && v) alinear = atol(argv[++i]);
        else if (!strcmp(a, "--wav") && v) wav1 = argv[++i];
        else if (!strcmp(a, "--wav-bucle") && v) wav2 = argv[++i];
        else if (!ent) ent = a;
        else if (!sal) sal = a;
        else { fprintf(stderr, "no entiendo %s\n", a); return 2; }
    }
    if (!ent || !sal || tasa <= 0 || hasta <= 0 || vuelta < 0 || vuelta >= hasta || forma < 0 || forma > 2 || alinear < 1) {
        fprintf(stderr, "uso: mp3_dac ENTRADA.mp3 SALIDA.bin --tasa HZ --hasta N --vuelta N [--base 44100] [--pico DB]"
                        " [--forma 0|1|2] [--alinear N] [--wav PRUEBA.wav] [--wav-bucle BUCLE.wav]\n");
        return 2;
    }
    FILE* f = fopen(ent, "rb");
    if (!f) { fprintf(stderr, "no puedo abrir %s\n", ent); return 1; }
    fseek(f, 0, SEEK_END);
    long tam = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* mp3 = malloc((size_t)tam);
    if (!mp3 || fread(mp3, 1, (size_t)tam, f) != (size_t)tam) { fprintf(stderr, "no puedo leer %s\n", ent); return 1; }
    fclose(f);
    static mp3dec_t dec;
    mp3dec_file_info_t info;
    if (mp3dec_load_buf(&dec, mp3, (size_t)tam, &info, 0, 0) || !info.samples || info.channels < 1) {
        fprintf(stderr, "%s: no es un MP3 que entienda\n", ent);
        return 1;
    }
    free(mp3);
    int hz = info.hz, can = info.channels;
    n_mono = (long)(info.samples / (size_t)can);
    mono = malloc(sizeof(float) * (size_t)n_mono);
    for (long i = 0; i < n_mono; ++i) {
        float s = 0;
        for (int c = 0; c < can; ++c) s += info.buffer[i * can + c];
        mono[i] = s / (32768.0f * (float)can);
    }
    free(info.buffer);
    // las posiciones vienen a `base` Hz; la grabación puede tener otra frecuencia
    hasta = lround((double)hasta * hz / base);
    vuelta = lround((double)vuelta * hz / base);
    if (hasta > n_mono) {
        fprintf(stderr, "%s: dura %ld muestras y el bucle acaba en la %ld\n", ent, n_mono, hasta);
        return 1;
    }
    // tasa efectiva: el bucle (hasta - vuelta) ocupa un número de muestras de salida múltiplo de alinear
    long bucle = alinear * lround((double)(hasta - vuelta) * tasa / hz / alinear);
    double paso = (double)(hasta - vuelta) / (double)bucle;          // muestras de entrada por muestra de salida
    long ini_nivel = alinear * (long)floor((double)vuelta / paso / alinear);   // salida en la que empieza el bucle
    long fin = ini_nivel + bucle;
    double t0 = (double)vuelta - (double)ini_nivel * paso;           // entrada en la salida 0 (~0, puede ser < 0)

    // tabla del filtro: corte a 0,94 de la mitad de la tasa nueva (relativo a la entrada)
    double fc = 0.94 * 0.5 / paso;                                   // ciclos por muestra de la entrada
    int nt = 2 * H * FASES + 1;
    float* tabla = malloc(sizeof(float) * (size_t)(nt + 1));
    double i0b = bessel_i0(BETA);
    for (int i = 0; i <= nt; ++i) {
        double u = (double)i / FASES - H;                            // -H..H
        double r = u / H;
        double w = fabs(r) >= 1 ? 0 : bessel_i0(BETA * sqrt(1 - r * r)) / i0b;
        double s = u == 0 ? 1 : sin(2 * PI * fc * u) / (2 * PI * fc * u);
        tabla[i] = (float)(2 * fc * s * w);
    }
    float* y = malloc(sizeof(float) * (size_t)fin);
    double pico = 1e-9;
    for (long k = 0; k < fin; ++k) {
        double t = t0 + (double)k * paso;
        long n0 = (long)floor(t);
        double fr = t - (double)n0;
        double acc = 0;
        // coeficiente de la muestra n = n0 + j: h(t - n) = h(fr - j), índice (fr - j + H) * FASES
        for (int j = -H + 1; j <= H; ++j) {
            double pos = (fr - j + H) * FASES;
            int ip = (int)pos;
            float a = (float)(pos - ip);
            float h = tabla[ip] + a * (tabla[ip + 1] - tabla[ip]);
            acc += (double)h * x_de(n0 + j);
        }
        y[k] = (float)acc;
        if (fabs(acc) > pico) pico = fabs(acc);
    }
    double g = 127.0 * pow(10, -pico_db / 20) / pico;
    uint8_t* q = malloc((size_t)fin);
    uint32_t rnd = 0x2545F491u;
    double e1 = 0, e2 = 0;
    long recortes = 0;
    const double c1 = forma == 0 ? 0 : forma == 1 ? 1 : 2, c2 = forma == 2 ? -1 : 0;
    for (long k = 0; k < fin; ++k) {
        rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5;
        double d1 = (rnd & 0xFFFF) / 65536.0;
        rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5;
        double d2 = (rnd & 0xFFFF) / 65536.0;
        double v = y[k] * g - c1 * e1 - c2 * e2;
        double r = floor(v + d1 - d2 + 0.5);
        if (r > 127) { r = 127; ++recortes; }
        if (r < -128) { r = -128; ++recortes; }
        double e = r - v;
        if (e > 1.5) e = 1.5;                                        // tras un recorte: que no se dispare
        if (e < -1.5) e = -1.5;
        e2 = e1;
        e1 = e;
        q[k] = (uint8_t)((int)r + 128);
    }
    f = fopen(sal, "wb");
    if (!f || fwrite(q, 1, (size_t)fin, f) != (size_t)fin) { fprintf(stderr, "no puedo escribir %s\n", sal); return 1; }
    fclose(f);
    double tasa_ef = hz / paso;
    if (wav1) wav(wav1, q, fin, 0, 0, (uint32_t)lround(tasa_ef));
    if (wav2) {                                                      // 5 s antes del bucle y 5 s después
        long n = (long)(5 * tasa_ef);
        if (n > bucle) n = bucle;
        wav(wav2, q + fin - n, n, q + ini_nivel, n, (uint32_t)lround(tasa_ef));
    }
    printf("{\"tasa\": %.4f, \"nivel\": %ld, \"fin\": %ld, \"entrada_hz\": %d, \"canales\": %d, \"ganancia_db\": %.2f, "
           "\"recortes\": %ld, \"t0\": %.3f}\n",
           tasa_ef, ini_nivel, fin, hz, can, 20 * log10(g / 127.0), recortes, t0);
    return 0;
}
