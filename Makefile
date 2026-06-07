EXE=main
DLFLAGS=-fPIC -shared -ldl -D_GNU_SOURCE
CFLAGS=-c -Wall -Wextra -std=gnu99 -pedantic -O3

all:
	gcc dl_hook.c -o dl_hook.so -fPIC -shared -ldl -D_GNU_SOURCE
	gcc -o main main.c

run:
	$(MAKE); LD_PRELOAD="./dl_hook.so" ./main

clean:
	-rm main *.so
