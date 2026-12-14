CC      ?= cc
CFLAGS  ?= -std=c11 -D_GNU_SOURCE -O2 -Wall -Wextra -pthread
LDFLAGS ?= -pthread

# 443 上的 eSCL 需要 TLS。缺 OpenSSL 时静默降级：只探 80。
TLS_CFLAGS := $(shell pkg-config --cflags openssl 2>/dev/null)
TLS_LIBS   := $(shell pkg-config --libs openssl 2>/dev/null)
ifneq ($(strip $(TLS_LIBS)),)
CFLAGS  += -DKP_HAVE_TLS $(TLS_CFLAGS)
LDFLAGS += $(TLS_LIBS)
endif

SRC := $(wildcard core/src/*.c)
OBJ := $(SRC:.c=.o)
HDR := core/include/mikuprint.h core/src/kp_internal.h

all: build/libmikuprint.a build/libmikuprint.so build/kpcli

build:
	mkdir -p build

build/libmikuprint.a: $(OBJ) | build
	ar rcs $@ $(OBJ)

build/libmikuprint.so: $(SRC) $(HDR) | build
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $(SRC)

build/kpcli: cli/kpcli.c $(SRC) $(HDR) | build
	$(CC) $(CFLAGS) -Icore/include -Icore/src -o $@ cli/kpcli.c $(SRC) $(LDFLAGS)

%.o: %.c $(HDR)
	$(CC) $(CFLAGS) -fPIC -Icore/include -Icore/src -c -o $@ $<

clean:
	rm -rf build core/src/*.o

.PHONY: all clean
