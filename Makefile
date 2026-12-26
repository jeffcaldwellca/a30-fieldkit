CC      ?= cc
CFLAGS  ?= -std=c11 -Wall -Wextra -O2 -g -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE
# snprintf truncation is deliberate throughout (bounded buffers); GCC's guesses
# about it are noise. Test helpers ignore some results on purpose.
CFLAGS  += $(shell $(CC) -Wno-format-truncation -E -x c /dev/null >/dev/null 2>&1 && echo -Wno-format-truncation)
TEST_CFLAGS := -Wno-unused-result
CPPFLAGS += -Ithird_party/libvterm/include -Ithird_party/qrcodegen -Isrc
BUILD   := build

VTERM_SRC := $(wildcard third_party/libvterm/src/*.c)
VTERM_OBJ := $(patsubst third_party/libvterm/src/%.c,$(BUILD)/vterm/%.o,$(VTERM_SRC))

# Core sources shared by the app and the tests (no platform backend, no main).
CORE_SRC := $(filter-out src/main.c src/platform_sdl.c src/platform_fb.c,$(wildcard src/*.c))
CORE_OBJ := $(patsubst src/%.c,$(BUILD)/core/%.o,$(CORE_SRC))
TEST_SRC := $(wildcard tests/*.c)
TEST_OBJ := $(patsubst tests/%.c,$(BUILD)/tests/%.o,$(TEST_SRC))

SDL_CFLAGS := $(shell sdl2-config --cflags 2>/dev/null)
SDL_LIBS   := $(shell sdl2-config --libs 2>/dev/null)
# The desktop build uses SDL2 (macOS or Linux). Without SDL2 on Linux it falls
# back to the framebuffer backend, as on the device.
ifneq ($(SDL_LIBS),)
  PLAT_SRC := src/platform_sdl.c
  PLAT_CFLAGS := $(SDL_CFLAGS) -DFK_DESKTOP
  PLAT_LIBS := $(SDL_LIBS)
else
  PLAT_SRC := src/platform_fb.c
endif
LIBS := -lutil

.PHONY: all desktop test clean font asan device dist ubsan-arm check-dist check-extra sources release
all: desktop

$(BUILD)/vterm/%.o: third_party/libvterm/src/%.c
	@mkdir -p $(dir $@)
	$(CC) -std=c99 -O2 -w -Ithird_party/libvterm/include -c $< -o $@
$(BUILD)/qrcodegen.o: third_party/qrcodegen/qrcodegen.c
	@mkdir -p $(dir $@)
	$(CC) -std=c11 -O2 -w -Ithird_party/qrcodegen -c $< -o $@
$(BUILD)/libvterm.a: $(VTERM_OBJ)
	ar rcs $@ $^

$(BUILD)/core/%.o: src/%.c $(wildcard src/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@
$(BUILD)/tests/%.o: tests/%.c $(wildcard src/*.h) tests/t.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(TEST_CFLAGS) $(CPPFLAGS) -c $< -o $@

$(BUILD)/tests_bin: $(TEST_OBJ) $(CORE_OBJ) $(BUILD)/qrcodegen.o $(BUILD)/libvterm.a
	$(CC) $(CFLAGS) -o $@ $^ $(LIBS)

test: $(BUILD)/tests_bin $(BUILD)/fieldkit-if-present
	./$(BUILD)/tests_bin $(T)

# Tests that exec the app binary (log-shell) need it built first when main.c exists.
$(BUILD)/fieldkit-if-present:
	@if [ -f src/main.c ]; then $(MAKE) --no-print-directory desktop; fi

desktop: $(BUILD)/fieldkit
$(BUILD)/fieldkit: src/main.c $(PLAT_SRC) $(CORE_OBJ) $(BUILD)/qrcodegen.o $(BUILD)/libvterm.a
	$(CC) $(CFLAGS) $(CPPFLAGS) $(PLAT_CFLAGS) -o $@ src/main.c $(PLAT_SRC) $(CORE_OBJ) $(BUILD)/qrcodegen.o $(BUILD)/libvterm.a $(PLAT_LIBS) $(LIBS)

font:
	python3 tools/gen_font.py third_party/spleen/spleen-8x16.bdf src/font_spleen.c

clean:
	rm -rf $(BUILD)

# Hostile-input checks under AddressSanitizer/UBSan (covers vendored libvterm).
ASAN := -fsanitize=address,undefined -fno-omit-frame-pointer -g -O1
asan:
	@mkdir -p $(BUILD)/asan
	$(CC) -std=c11 $(ASAN) -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE $(CPPFLAGS) -w -o $(BUILD)/asan/tests \
	  tests/test_main.c tests/test_vterm_hostile.c src/vtscreen.c third_party/libvterm/src/*.c
	./$(BUILD)/asan/tests

# ARMv7 device build in Docker: static fieldkit + bundled tools -> dist/App/{FieldKit,FieldKitProbe}
DOCKER_IMG := fieldkit-build
device:
	docker build -q --platform linux/arm/v7 -t $(DOCKER_IMG) device
	docker run --rm --platform linux/arm/v7 -v "$(CURDIR)":/src $(DOCKER_IMG) sh /src/device/build.sh
dist: device

# Same hostile-input tests on 32-bit ARMv7 with signed-overflow trapping (long is 32-bit there).
ubsan-arm:
	docker run --rm --platform linux/arm/v7 -v "$(CURDIR)":/src $(DOCKER_IMG) sh -c '\
	  cd /src && gcc -std=c11 -O1 -w -D_DEFAULT_SOURCE -Isrc -Ithird_party/libvterm/include \
	  -fsanitize=signed-integer-overflow,shift,bounds -fsanitize-undefined-trap-on-error \
	  -o /tmp/ubsan tests/test_main.c tests/test_vterm_hostile.c src/vtscreen.c third_party/libvterm/src/*.c \
	  && for t in csi_ c1_ rep_ vts_finish; do /tmp/ubsan $$t || exit 1; done'

# Runs every bundled command once in a glibc ARMv7 container laid out like the SD card.
check-dist:
	docker run --rm --platform linux/arm/v7 --pids-limit 256 -v "$(CURDIR)/dist":/mnt/SDCARD -v "$(CURDIR)/device":/d debian:bookworm-slim sh /d/check-dist.sh

# Functional checks: python3, git, tcpdump, socat, ssh and the Alpine
# environment (needs --privileged for loop mounts, and network access).
check-extra:
	docker run --rm --platform linux/arm/v7 --privileged -v "$(CURDIR)/dist":/mnt/SDCARD -v "$(CURDIR)/device":/d debian:bookworm-slim sh /d/check-extra.sh

# Corresponding source for the bundled GPL/LGPL/NPSL packages -> dist/sources/
sources:
	docker run --rm --platform linux/arm/v7 -v "$(CURDIR)":/src $(DOCKER_IMG) sh /src/device/fetch-sources.sh

# Release archives: make dist sources release. The version comes from src/fk.h.
VERSION := $(shell sed -n 's/^\#define FK_VERSION "\(.*\)"/\1/p' src/fk.h)
release:
	@test -f dist/App/FieldKit/fieldkit || { echo "run make dist first"; exit 1; }
	@test -d dist/sources || { echo "run make sources first"; exit 1; }
	rm -f dist/fieldkit-*.zip dist/fieldkit-*.tar.gz dist/SHA256SUMS
	cd dist && zip -qrX fieldkit-$(VERSION)-miyoo-a30.zip App
	cd dist && tar -czf fieldkit-$(VERSION)-sources.tar.gz sources
	cd dist && shasum -a 256 fieldkit-$(VERSION)-* > SHA256SUMS && cat SHA256SUMS
