CC      ?= cc
CXX     := c++
RANLIB  := ranlib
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

MUPDF_DIR := core/third_party/mupdf
MUPDF_OUT := build/mupdf
MUPDF_LIB := $(MUPDF_OUT)/libmupdf.a
MUPDF_THIRD := $(MUPDF_OUT)/libmupdf-third.a
MUPDF_CFLAGS := -fPIC -DNOTO_SMALL -DTOFU_NOTO -DFZ_ENABLE_HYPHEN=0
MUPDF_ARGS := OS=Linux OUT=$(abspath $(MUPDF_OUT)) \
	html=no xps=no svg=no mujs=no brotli=no extract=no barcode=no \
	tesseract=no HAVE_OBJCOPY=no USE_SYSTEM_LIBS=no \
	XCFLAGS="$(MUPDF_CFLAGS)" CC="$(CC)" CXX="$(CXX)" AR="$(AR)" RANLIB="$(RANLIB)"

CFLAGS  += -I$(MUPDF_DIR)/include
LDFLAGS += -lm
ifneq (,$(findstring android,$(shell $(CC) -dumpmachine 2>/dev/null)))
LDFLAGS += -llog
endif

all: build/libmikuprint.a build/libmikuprint.so build/kpcli

build build/cups:
	mkdir -p $@

build/cups/%.o: $(CUPS_DIR)/cups/%.c | build/cups
	$(CC) $(CUPS_CFLAGS) -c -o $@ $<

$(MUPDF_LIB) $(MUPDF_THIRD) &: $(MUPDF_DIR)/Makefile $(MUPDF_DIR)/Makerules \
              $(MUPDF_DIR)/Makelists $(MUPDF_DIR)/Makethird | build
	$(MAKE) -C $(MUPDF_DIR) $(MUPDF_ARGS) libs

build/libmikuprint.a: $(OBJ) $(CUPS_OBJ) $(MUPDF_LIB) $(MUPDF_THIRD) | build
	{ echo 'create $@'; \
	  for f in $(OBJ) $(CUPS_OBJ); do echo "addmod $$f"; done; \
	  echo 'addlib $(MUPDF_LIB)'; \
	  echo 'addlib $(MUPDF_THIRD)'; \
	  echo save; echo end; } | $(AR) -M

build/libmikuprint.so: $(OBJ) $(CUPS_OBJ) $(MUPDF_LIB) $(MUPDF_THIRD) | build
	$(CC) $(CFLAGS) -shared -o $@ $(OBJ) $(CUPS_OBJ) $(MUPDF_LIB) $(MUPDF_THIRD) $(LDFLAGS)

build/kpcli: cli/kpcli.c $(OBJ) $(CUPS_OBJ) $(MUPDF_LIB) $(MUPDF_THIRD) $(HDR) | build
	$(CC) $(CFLAGS) -Icore/include -Icore/src -o $@ cli/kpcli.c $(OBJ) $(CUPS_OBJ) $(MUPDF_LIB) $(MUPDF_THIRD) $(LDFLAGS)

%.o: %.c $(HDR)
	$(CC) $(CFLAGS) -fPIC -Icore/include -Icore/src -c -o $@ $<

clean:
	rm -rf build core/src/*.o core/third_party/mupdf/generated

.PHONY: all clean
