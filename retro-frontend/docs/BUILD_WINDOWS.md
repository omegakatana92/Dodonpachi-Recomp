# Windows build (MinGW cross-compile from Linux)
```
sudo apt install gcc-mingw-w64-x86-64 libz-mingw-w64-dev
# SDL2 development files for MinGW: https://github.com/libsdl-org/SDL/releases (SDL2-devel-2.30.x-mingw.tar.gz)
SDL=/path/to/SDL2-2.30.0/x86_64-w64-mingw32
CC=x86_64-w64-mingw32-gcc
for f in frontend/*.c third_party/cJSON.c adapters/ddp/ddp_adapter.c adapters/ddp/hw/*.c adapters/ddp/fe_ddp_main.c; do
  $CC -O2 -std=gnu11 -w -I. -Iadapters/ddp -I$SDL/include -c $f -o obj_$(basename $f .c).o; done
(cd adapters/ddp && $CC -O1 -w -I. -c game.c -o game_w.o)
$CC -o retro-frontend.exe obj_*.o adapters/ddp/game_w.o -L$SDL/lib -lmingw32 -lSDL2main -lSDL2 /usr/x86_64-w64-mingw32/lib/libz.a -lm -mconsole -static-libgcc
```
Ship `retro-frontend.exe`, `SDL2.dll` and an `assets/` folder (profiles, themes) next to each other.
Status: builds; smoke-tested only under Wine (identical state hashes to the Linux build); not run on real Windows.
