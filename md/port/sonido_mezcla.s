| SPDX-License-Identifier: GPL-3.0-or-later
| Bucle de mezcla del sonido (sonido.c): dos canales a la vez, una muestra de salida por vuelta.
|
| void mezclar_par(Canal* a, Canal* b, int16_t* buf, uint8_t* bytes, int n, int modo, const uint8_t* recorte)
|   Canal: +0 muestras, +4 posición 16.16, +8 paso 16.16, +12 tabla de volumen (ver sonido.c). Los dos avanzan n
|   muestras; la suma de las dos muestras s va:
|     modo bits 2-3 = 0: a buf (palabras);  1: a bytes, recorte[s];  2: a bytes, recorte[buf + s] (la otra pareja)
|   s según modo bits 0-1: 1 = volumen 64 en los dos (a + b), 2 = 32 en los dos ((a + b) >> 1), 0 = con las tablas de
|   volumen, que dan (muestra * v >> 6) + 128 indexadas con la muestra como byte sin signo (sin extender el signo:
|   el registro del índice no se toca), y se quita el sesgo. Índices de muestra de 16 bits (vueltas de menos de 32 KB).
| Ciclos por muestra: 2 x 30 de leer y avanzar, 12-32 de sumar, 8-26 de salida y 10 del bucle (90-128).

    .section .text

    .macro  LEER
    swap    %d0
    move.b  (%a0,%d0.w),%d4
    swap    %d0
    add.l   %d2,%d0
    swap    %d1
    move.b  (%a2,%d1.w),%d5
    swap    %d1
    add.l   %d3,%d1
    .endm

    .macro  SUMAR vol
    .if \vol == 0
    move.b  (%a3,%d4.w),%d4         | d4 y d5 siguen con el byte alto a cero (solo se escribe el bajo)
    move.b  (%a4,%d5.w),%d5
    move.w  %d4,%d6
    add.w   %d5,%d6
    subi.w  #256,%d6                | el sesgo de las dos tablas
    .else
    ext.w   %d4
    ext.w   %d5
    move.w  %d4,%d6
    add.w   %d5,%d6
    .if \vol == 2
    asr.w   #1,%d6
    .endif
    .endif
    .endm

    .macro  SALIR sal
    .if \sal == 0
    move.w  %d6,(%a1)+
    .endif
    .if \sal == 1
    move.b  (%a5,%d6.w),(%a6)+
    .endif
    .if \sal == 2
    add.w   (%a1)+,%d6
    move.b  (%a5,%d6.w),(%a6)+
    .endif
    .endm

| Bucle desenrollado de 4 en 4 (entra a mitad de vuelta si n no es múltiplo de 4). d7 = n - 1 al entrar.
    .macro  CUERPO vol, sal
    LEER
    SUMAR   \vol
    SALIR   \sal
    .endm

    .macro  BUCLE vol, sal
    move.w  %d7,%d5
    addq.w  #1,%d5                  | n
    moveq   #3,%d4
    and.w   %d5,%d4                 | n & 3
    lsr.w   #2,%d5
    move.w  %d5,%d7                 | vueltas que quedan tras la primera (parcial si n & 3)
    add.w   %d4,%d4
    move.w  t\@(%pc,%d4.w),%d4
    jmp     t\@(%pc,%d4.w)
t\@: .word e0\@-t\@, e1\@-t\@, e2\@-t\@, e3\@-t\@
e0\@: subq.w #1,%d7
    moveq   #0,%d4
    moveq   #0,%d5
    bra     c1\@
e1\@: moveq  #0,%d4
    moveq   #0,%d5
    bra     c4\@
e2\@: moveq  #0,%d4
    moveq   #0,%d5
    bra     c3\@
e3\@: moveq  #0,%d4
    moveq   #0,%d5
    bra     c2\@
c1\@: CUERPO \vol, \sal
c2\@: CUERPO \vol, \sal
c3\@: CUERPO \vol, \sal
c4\@: CUERPO \vol, \sal
    dbra    %d7,c1\@
    bra     99f
    .endm

    .globl  mezclar_par
mezclar_par:
    movem.l %d2-%d7/%a2-%a6,-(%sp)
    move.l  48(%sp),%a1             | canal a
    move.l  (%a1)+,%a0
    move.l  (%a1)+,%d0
    move.l  (%a1)+,%d2
    move.l  (%a1)+,%a3
    move.l  52(%sp),%a1             | canal b
    move.l  (%a1)+,%a2
    move.l  (%a1)+,%d1
    move.l  (%a1)+,%d3
    move.l  (%a1)+,%a4
    move.l  56(%sp),%a1             | buf
    move.l  60(%sp),%a6             | bytes
    move.l  64(%sp),%d7
    subq.w  #1,%d7
    bmi     99f
    move.l  72(%sp),%a5             | recorte
    move.l  68(%sp),%d6             | modo: tabla de saltos
    andi.w  #15,%d6
    add.w   %d6,%d6
    move.w  2f(%pc,%d6.w),%d6
    jmp     2f(%pc,%d6.w)
2:  .word   b00-2b, b10-2b, b20-2b, 99f-2b
    .word   b01-2b, b11-2b, b21-2b, 99f-2b
    .word   b02-2b, b12-2b, b22-2b, 99f-2b
    .word   99f-2b, 99f-2b, 99f-2b, 99f-2b
b00: BUCLE 0, 0
b10: BUCLE 1, 0
b20: BUCLE 2, 0
b01: BUCLE 0, 1
b11: BUCLE 1, 1
b21: BUCLE 2, 1
b02: BUCLE 0, 2
b12: BUCLE 1, 2
b22: BUCLE 2, 2
99: move.l  48(%sp),%a1
    move.l  %d0,4(%a1)
    move.l  52(%sp),%a1
    move.l  %d1,4(%a1)
    movem.l (%sp)+,%d2-%d7/%a2-%a6
    rts

| void sonido_copiar(const uint8_t* bytes, int n, volatile uint8_t* destino): al anillo del Z80 (con el bus pedido),
| n <= 16, desenrollado
    .globl  sonido_copiar
sonido_copiar:
    move.l  4(%sp),%a0
    move.l  8(%sp),%d1
    move.l  12(%sp),%a1
    moveq   #16,%d0
    sub.w   %d1,%d0
    add.w   %d0,%d0
    jmp     1f(%pc,%d0.w)
1:  .rept   16
    move.b  (%a0)+,(%a1)+
    .endr
    rts
