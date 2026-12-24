# PS5SXP Installer
#   make ps5    -> build/ps5/PS5SXPInstaller.elf   (payload for the console's ELF loader)
#   make host   -> build/host/ps5sxp-installer     (Linux build for the tests; works under $PS5SXP_ROOT)
#   make test   -> host build + tests/run-tests.sh
#
# Mbed TLS 3.6.7 and miniz 3.1.1 (fetch-deps.sh) are in $(DEPS), the PS5 payload SDK in $(PS5_PAYLOAD_SDK).

PS5_PAYLOAD_SDK ?= $(HOME)/ps5sxp/sdk-1442
DEPS ?= $(HOME)/ps5sxp/installer-deps
BUILD ?= build

MBEDTLS := $(DEPS)/mbedtls-3.6.7
MINIZ := $(DEPS)/miniz-3.1.1

SRC_COMMON := src/util.c src/paths.c src/log.c src/fsx.c src/net.c src/tls.c src/http.c src/json.c \
              src/github.c src/zipx.c src/app.c src/install.c src/report.c src/logger.c src/main.c
MBED_SRC := $(wildcard $(MBEDTLS)/library/*.c)

DEFS := -DMBEDTLS_USER_CONFIG_FILE='"mbedtls_user_config.h"'

INCS := -Isrc -Iconfig -I$(MBEDTLS)/include -I$(MINIZ)
MINIZ_DEFS := -DMINIZ_NO_STDIO -DMINIZ_NO_TIME -DMINIZ_NO_ARCHIVE_WRITING_APIS -DMINIZ_NO_ZLIB_COMPATIBLE_NAMES
WARN := -Wall -Wextra -Werror -Wno-unused-parameter

# ---------------- PS5 ----------------
# The SDK takes the newest LLVM, also one that has no linker.
ifeq ($(origin LLVM_CONFIG),undefined)
export LLVM_CONFIG := $(firstword $(foreach v,21 20 19 18,$(if $(wildcard /usr/lib/llvm-$(v)/bin/ld.lld),/usr/lib/llvm-$(v)/bin/llvm-config)))
endif
PS5_CC := $(PS5_PAYLOAD_SDK)/bin/prospero-clang
PS5_AR := $(PS5_PAYLOAD_SDK)/bin/prospero-ar
PS5_OUT := $(BUILD)/ps5
PS5_CRT := $(PS5_PAYLOAD_SDK)/target/lib/crt1.o
PS5_CFLAGS := -std=gnu11 -O2 -fPIC -ffile-prefix-map=$(HOME)=/build $(DEFS) $(INCS)

PS5_OBJ := $(patsubst src/%.c,$(PS5_OUT)/%.o,$(SRC_COMMON) src/plat_ps5.c) $(PS5_OUT)/cacert_data.o $(PS5_OUT)/history_data.o
PS5_MBED_OBJ := $(patsubst $(MBEDTLS)/library/%.c,$(PS5_OUT)/mbedtls/%.o,$(MBED_SRC))

ps5: $(PS5_OUT)/PS5SXPInstaller.elf

# Another SDK: everything is compiled again.
$(PS5_OBJ) $(PS5_MBED_OBJ) $(PS5_OUT)/miniz.o: $(PS5_CRT)

$(PS5_OUT)/%.o: src/%.c src/*.h config/mbedtls_user_config.h | $(PS5_OUT)
	$(PS5_CC) $(PS5_CFLAGS) $(WARN) -c -o $@ $<

$(PS5_OUT)/cacert_data.o: $(PS5_OUT)/cacert_data.c
	$(PS5_CC) $(PS5_CFLAGS) -c -o $@ $<

$(PS5_OUT)/history_data.o: $(PS5_OUT)/history_data.c src/history.h
	$(PS5_CC) $(PS5_CFLAGS) $(WARN) -c -o $@ $<

$(PS5_OUT)/mbedtls/%.o: $(MBEDTLS)/library/%.c config/mbedtls_user_config.h | $(PS5_OUT)/mbedtls
	$(PS5_CC) $(PS5_CFLAGS) -I$(MBEDTLS)/library -c -o $@ $<

$(PS5_OUT)/miniz.o: $(MINIZ)/miniz.c | $(PS5_OUT)
	$(PS5_CC) $(PS5_CFLAGS) $(MINIZ_DEFS) -Wno-unused-function -c -o $@ $<

$(PS5_OUT)/libmbedtls_all.a: $(PS5_MBED_OBJ)
	rm -f $@ && $(PS5_AR) rcs $@ $^

$(PS5_OUT)/PS5SXPInstaller.elf: $(PS5_OBJ) $(PS5_OUT)/miniz.o $(PS5_OUT)/libmbedtls_all.a
	$(PS5_CC) -o $@ $(PS5_OBJ) $(PS5_OUT)/miniz.o $(PS5_OUT)/libmbedtls_all.a -lSceNet

# ---------------- host ----------------
HOST_CC ?= cc
HOST_OUT := $(BUILD)/host
HOST_SAN ?= -fsanitize=address,undefined -fno-omit-frame-pointer
HOST_CFLAGS := -std=gnu11 -O1 -g -D_GNU_SOURCE -DPS5SXP_HOST $(DEFS) $(INCS)

HOST_OBJ := $(patsubst src/%.c,$(HOST_OUT)/%.o,$(SRC_COMMON) src/plat_host.c) $(HOST_OUT)/cacert_data.o $(HOST_OUT)/history_data.o
HOST_MBED_OBJ := $(patsubst $(MBEDTLS)/library/%.c,$(HOST_OUT)/mbedtls/%.o,$(MBED_SRC))

host: $(HOST_OUT)/ps5sxp-installer

$(HOST_OUT)/%.o: src/%.c src/*.h config/mbedtls_user_config.h | $(HOST_OUT)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_SAN) $(WARN) -c -o $@ $<

$(HOST_OUT)/cacert_data.o: $(HOST_OUT)/cacert_data.c
	$(HOST_CC) $(HOST_CFLAGS) -c -o $@ $<

$(HOST_OUT)/history_data.o: $(HOST_OUT)/history_data.c src/history.h
	$(HOST_CC) $(HOST_CFLAGS) $(WARN) -c -o $@ $<

$(HOST_OUT)/mbedtls/%.o: $(MBEDTLS)/library/%.c config/mbedtls_user_config.h | $(HOST_OUT)/mbedtls
	$(HOST_CC) $(HOST_CFLAGS) -I$(MBEDTLS)/library -c -o $@ $<

$(HOST_OUT)/miniz.o: $(MINIZ)/miniz.c | $(HOST_OUT)
	$(HOST_CC) $(HOST_CFLAGS) $(MINIZ_DEFS) $(HOST_SAN) -Wno-unused-function -c -o $@ $<

$(HOST_OUT)/libmbedtls_all.a: $(HOST_MBED_OBJ)
	rm -f $@ && ar rcs $@ $^

$(HOST_OUT)/ps5sxp-installer: $(HOST_OBJ) $(HOST_OUT)/miniz.o $(HOST_OUT)/libmbedtls_all.a
	$(HOST_CC) $(HOST_SAN) -o $@ $(HOST_OBJ) $(HOST_OUT)/miniz.o $(HOST_OUT)/libmbedtls_all.a

# ---------------- shared ----------------
%/cacert_data.c: ca/cacert.pem tools/embed.py | %
	python3 tools/embed.py ca/cacert.pem $@

%/history_data.c: tools/history.py | %
	python3 tools/history.py $@ history

$(PS5_OUT) $(PS5_OUT)/mbedtls $(HOST_OUT) $(HOST_OUT)/mbedtls:
	mkdir -p $@

test: host
	BUILD=$(abspath $(BUILD)) bash tests/run-tests.sh

clean:
	rm -rf $(BUILD)

.PHONY: ps5 host test clean FORCE
FORCE:
.SECONDARY:
