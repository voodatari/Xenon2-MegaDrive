# minimp3 (el decodificador de MP3)

`minimp3.h` y `minimp3_ex.h`, de lieff, **sin cambios**, CC0 1.0 (la dedicatoria está en la cabecera de cada fichero).
Commit `601b520ca4cb72937a11bfb8e257d27d0205d895` de https://github.com/lieff/minimp3, copiados del port de PC
(`third_party/audio`).

`../../mp3_dac.c` los usa con `MINIMP3_NO_STDIO` y `mp3dec_load_buf`, que quita el retardo y el relleno del
codificador que anota la etiqueta Xing/LAME: así las posiciones de las muestras coinciden con las de `music/ost.txt` del
port de PC (las que enseña un editor de audio).
