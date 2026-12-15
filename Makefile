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
WPRINT_DIR := core/third_party/wprint
WPRINT_C_SRC := $(wildcard $(WPRINT_DIR)/lib/*.c) $(wildcard $(WPRINT_DIR)/ipphelper/*.c) \
	$(wildcard $(WPRINT_DIR)/plugins/*.c) $(wildcard $(WPRINT_DIR)/*.c)
WPRINT_CXX_SRC := $(wildcard $(WPRINT_DIR)/plugins/*.cpp) \
	$(wildcard $(WPRINT_DIR)/plugins/genPCLm/src/*.cpp)
WPRINT_OBJ := $(patsubst $(WPRINT_DIR)/%.c,build/wprint/%.o,$(WPRINT_C_SRC)) \
	$(patsubst $(WPRINT_DIR)/%.cpp,build/wprint/%.o,$(WPRINT_CXX_SRC))
WPRINT_CFLAGS := -std=gnu11 -O2 -g0 -fPIC -D_GNU_SOURCE -DINCLUDE_PDF=1 -pthread \
	-Dstrlcpy=kp_wprint_strlcpy \
	-Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers -Wno-format \
	-Wno-missing-braces -Wno-deprecated-declarations \
	-I$(WPRINT_DIR) -I$(WPRINT_DIR)/include -I$(WPRINT_DIR)/ipphelper \
	-I$(WPRINT_DIR)/plugins -I$(WPRINT_DIR)/plugins/genPCLm/inc \
	-I$(CUPS_DIR) -I$(CUPS_DIR)/cups -I$(MUPDF_DIR)/include \
	-I$(MUPDF_DIR)/thirdparty/libjpeg -I$(MUPDF_DIR)/scripts/libjpeg \
	-I$(MUPDF_DIR)/source/fitz -Icore/include -Icore/src
WPRINT_CXXFLAGS := $(WPRINT_CFLAGS) -std=gnu++11 -fno-exceptions -fno-rtti

MUPDF_OUT := build/mupdf
MUPDF_LIB := $(MUPDF_OUT)/libmupdf.a
MUPDF_THIRD := $(MUPDF_OUT)/libmupdf-third.a
MUPDF_CFLAGS := -fPIC -DNOTO_SMALL -DTOFU_NOTO -DFZ_ENABLE_HYPHEN=0
MUPDF_ARGS := OS=Linux OUT=$(abspath $(MUPDF_OUT)) \
	html=no xps=no svg=no mujs=no brotli=no extract=no barcode=no \
	tesseract=no HAVE_OBJCOPY=no USE_SYSTEM_LIBS=no \
	XCFLAGS="$(MUPDF_CFLAGS)" CC="$(CC)" CXX="$(CXX)" AR="$(AR)" RANLIB="$(RANLIB)"

# core 侧的 IPP / 能力 / 打印桥接直接调用内嵌 libcups 与 wprint 头文件。
CFLAGS  += -I$(CUPS_DIR) -I$(CUPS_DIR)/cups -I$(MUPDF_DIR)/include \
	-I$(WPRINT_DIR) -I$(WPRINT_DIR)/include -I$(WPRINT_DIR)/ipphelper \
	-I$(WPRINT_DIR)/plugins -I$(WPRINT_DIR)/plugins/genPCLm/inc \
	$(EXTRA_CFLAGS)
LDFLAGS += -lm
ifneq (,$(findstring android,$(shell $(CC) -dumpmachine 2>/dev/null)))
LDFLAGS += -llog
endif

all: build/libmikuprint.a build/libmikuprint.so build/kpcli

build build/cups:
	mkdir -p $@

build/cups/%.o: $(CUPS_DIR)/cups/%.c | build/cups
	$(CC) $(CUPS_CFLAGS) -c -o $@ $<

build/wprint/%.o: $(WPRINT_DIR)/%.c | build
	@mkdir -p $(dir $@)
	$(CC) $(WPRINT_CFLAGS) -c -o $@ $<

build/wprint/%.o: $(WPRINT_DIR)/%.cpp | build
	@mkdir -p $(dir $@)
	$(CXX) $(WPRINT_CXXFLAGS) -c -o $@ $<

$(MUPDF_LIB) $(MUPDF_THIRD) &: $(MUPDF_DIR)/Makefile $(MUPDF_DIR)/Makerules \
              $(MUPDF_DIR)/Makelists $(MUPDF_DIR)/Makethird | build
	$(MAKE) -C $(MUPDF_DIR) $(MUPDF_ARGS) libs

build/libmikuprint.a: $(OBJ) $(CUPS_OBJ) $(WPRINT_OBJ) $(MUPDF_LIB) $(MUPDF_THIRD) | build
	{ echo 'create $@'; \
	  for f in $(OBJ) $(CUPS_OBJ) $(WPRINT_OBJ); do echo "addmod $$f"; done; \
	  echo 'addlib $(MUPDF_LIB)'; \
	  echo 'addlib $(MUPDF_THIRD)'; \
	  echo save; echo end; } | $(AR) -M

build/libmikuprint.so: $(OBJ) $(CUPS_OBJ) $(WPRINT_OBJ) $(MUPDF_LIB) $(MUPDF_THIRD) | build
	$(CC) $(CFLAGS) -shared -o $@ $(OBJ) $(CUPS_OBJ) $(WPRINT_OBJ) $(MUPDF_LIB) $(MUPDF_THIRD) $(LDFLAGS)

build/kpcli: cli/kpcli.c $(OBJ) $(CUPS_OBJ) $(WPRINT_OBJ) $(MUPDF_LIB) $(MUPDF_THIRD) $(HDR) | build
	$(CC) $(CFLAGS) -Icore/include -Icore/src -o $@ cli/kpcli.c $(OBJ) $(CUPS_OBJ) $(WPRINT_OBJ) $(MUPDF_LIB) $(MUPDF_THIRD) $(LDFLAGS)

%.o: %.c $(HDR)
	$(CC) $(CFLAGS) -fPIC -Icore/include -Icore/src -c -o $@ $<

clean:
	rm -rf build core/src/*.o core/third_party/mupdf/generated

.PHONY: all clean
