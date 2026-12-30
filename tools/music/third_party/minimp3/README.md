# minimp3 (the MP3 decoder)

`minimp3.h` and `minimp3_ex.h`, by lieff, **unchanged**, CC0 1.0 (the dedication is in the header of each file).
Commit `601b520ca4cb72937a11bfb8e257d27d0205d895` of https://github.com/lieff/minimp3, copied from the PC port
(`third_party/audio`).

`../../mp3_dac.c` uses them with `MINIMP3_NO_STDIO` and `mp3dec_load_buf`, which removes the encoder delay and padding
noted in the Xing/LAME tag: that way sample positions match those of the loop points chosen for the PC port (the ones an
audio editor shows).
