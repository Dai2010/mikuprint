CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -pthread
LDFLAGS ?= -pthread

SRC := $(wildcard core/src/*.c)
OBJ := $(SRC:.c=.o)
HDR := core/include/kamiprint.h core/src/kp_internal.h

all: build/libkamiprint.a build/libkamiprint.so build/kpcli

build:
	mkdir -p build

build/libkamiprint.a: $(OBJ) | build
	ar rcs $@ $(OBJ)

build/libkamiprint.so: $(SRC) $(HDR) | build
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $(SRC)

build/kpcli: cli/kpcli.c $(SRC) $(HDR) | build
	$(CC) $(CFLAGS) -Icore/include -Icore/src -o $@ cli/kpcli.c $(SRC) $(LDFLAGS)

%.o: %.c $(HDR)
	$(CC) $(CFLAGS) -fPIC -Icore/include -Icore/src -c -o $@ $<

clean:
	rm -rf build core/src/*.o

.PHONY: all clean
