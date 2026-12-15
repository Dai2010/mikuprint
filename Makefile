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
CUPS_DIR := core/third_party/cups
CUPS_SRC := $(wildcard $(CUPS_DIR)/cups/*.c)
CUPS_OBJ := $(patsubst $(CUPS_DIR)/cups/%.c,build/cups/%.o,$(CUPS_SRC))
CUPS_CFLAGS := -std=gnu11 -O2 -g0 -fPIC -D_GNU_SOURCE -D_CUPS_SOURCE -pthread \
	-I$(CUPS_DIR) -I$(CUPS_DIR)/cups

all: build/libmikuprint.a build/libmikuprint.so build/kpcli

build build/cups:
	mkdir -p $@

build/cups/%.o: $(CUPS_DIR)/cups/%.c | build/cups
	$(CC) $(CUPS_CFLAGS) -c -o $@ $<

build/libmikuprint.a: $(OBJ) $(CUPS_OBJ) | build
	ar rcs $@ $(OBJ) $(CUPS_OBJ)

build/libmikuprint.so: $(OBJ) $(CUPS_OBJ) | build
	$(CC) $(CFLAGS) -shared -o $@ $(OBJ) $(CUPS_OBJ) $(LDFLAGS)

build/kpcli: cli/kpcli.c $(OBJ) $(CUPS_OBJ) $(HDR) | build
	$(CC) $(CFLAGS) -Icore/include -Icore/src -o $@ cli/kpcli.c $(OBJ) $(CUPS_OBJ) $(LDFLAGS)

%.o: %.c $(HDR)
	$(CC) $(CFLAGS) -fPIC -Icore/include -Icore/src -c -o $@ $<

clean:
	rm -rf build core/src/*.o

.PHONY: all clean
