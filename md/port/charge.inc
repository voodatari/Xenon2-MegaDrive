| En la ROM de depuración el banco cobra al juego lo que costaba el código que se hace aquí de otra forma, para que la
| partida siga a la del Amiga. measure.py no cuenta las zonas que empiezan por cobro_.
.macro COBRO n
.ifdef DEPURAR
cobro_\@:   move.w  #\n,0xA1FF08
sigue_\@:
.endif
.endm
