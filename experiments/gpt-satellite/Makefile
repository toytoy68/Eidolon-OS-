CC ?= cc
CFLAGS ?= -O2 -std=c99 -Wall -Wextra -Wpedantic -Werror
.PHONY: all test clean
all: build/panel-preview
build:
	mkdir -p build
build/panel-preview: ui/preview.c ui/panel.c ui/panel.h ui/font_data.h ui/font_codepoints.h ui/glyph_lookup.h ui/pug_sprite.h | build
	$(CC) $(CFLAGS) ui/panel.c ui/preview.c -o $@
build/test-panel: tests/test_panel.c ui/panel.c ui/panel.h ui/font_data.h ui/font_codepoints.h ui/glyph_lookup.h ui/pug_sprite.h | build
	$(CC) $(CFLAGS) ui/panel.c tests/test_panel.c -o $@
test: all build/test-panel build/test-sat-net prefs-test audio-test
	./build/test-panel
	./build/test-sat-net
	PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -p 'test_*.py' -v
clean:
	rm -rf build

# Host OpenSSL backend only. ARM production backend must be qualified separately.
TLS_CFLAGS ?= $(shell pkg-config --cflags openssl)
TLS_LIBS ?= $(shell pkg-config --libs openssl)
.PHONY: net-test tls-test
build/native-demo: net/native_demo.c net/tls_openssl.c net/tls_openssl.h net/sat_net.c net/sat_net.h ui/panel.c ui/panel.h ui/font_data.h ui/font_codepoints.h ui/glyph_lookup.h ui/pug_sprite.h | build
	$(CC) $(CFLAGS) $(TLS_CFLAGS) net/native_demo.c net/tls_openssl.c net/sat_net.c ui/panel.c -o $@ $(TLS_LIBS)
tls-test: build/native-demo
	PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -p 'tls_integration.py' -v
build/test-sat-net: tests/test_sat_net.c net/sat_net.c net/sat_net.h ui/panel.c ui/panel.h ui/font_data.h ui/font_codepoints.h ui/glyph_lookup.h ui/pug_sprite.h | build
	$(CC) $(CFLAGS) tests/test_sat_net.c net/sat_net.c ui/panel.c -o $@
net-test: build/test-sat-net
	./build/test-sat-net
	PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -p 'test_edl1.py' -v

# Real Core API contract, synthetic runtime and temp store only.
# CORE_SRC must point at eidolon-core/src of the reviewed Core checkout.
.PHONY: core-test
core-test: build/native-demo
	test -n "$(CORE_SRC)"
	PYTHONDONTWRITEBYTECODE=1 PYTHONPATH="$(CORE_SRC)" python3 -m unittest discover -s tests -p 'core_contract_integration.py' -v

# Host-only mascot cost measurement; no framebuffer hardware in this test.
.PHONY: pet-bench
build/bench-pet: tools/bench_pet.c ui/panel.c ui/panel.h ui/font_data.h ui/font_codepoints.h ui/glyph_lookup.h ui/pug_sprite.h | build
	$(CC) $(CFLAGS) ui/panel.c tools/bench_pet.c -o $@
pet-bench: build/bench-pet
	./build/bench-pet

POWER_SRC = power/panel_power.c power/panel_backlight.c power/panel_backlight_linux.c
POWER_HEADERS = power/panel_power.h power/panel_backlight.h

# Optional Linux KMS lab backend. Requires exported kernel DRM UAPI headers
# (e.g. /usr/include/drm on Debian), no libdrm userspace runtime.
DRM_CFLAGS ?= -isystem /usr/include/drm
KMS_SRC = drm/panel_kms.c ui/panel.c
KMS_HEADERS = drm/panel_kms.h ui/panel.h ui/font_data.h ui/font_codepoints.h ui/glyph_lookup.h ui/pug_sprite.h
.PHONY: kms-test kms-lab
build/test-kms: tests/test_kms.c $(KMS_SRC) $(KMS_HEADERS) | build
	$(CC) $(CFLAGS) $(DRM_CFLAGS) tests/test_kms.c $(KMS_SRC) -o $@
build/kms-demo: drm/kms_demo.c $(KMS_SRC) $(KMS_HEADERS) $(POWER_SRC) $(POWER_HEADERS) | build
	$(CC) $(CFLAGS) $(DRM_CFLAGS) drm/kms_demo.c $(KMS_SRC) $(POWER_SRC) -o $@
kms-test: build/test-kms
	./build/test-kms
kms-lab: build/kms-demo

# Local screen power policy and sysfs-only backlight adapter; tests never
# modify a real sysfs backlight. Kept independent of DRM or fbdev.
.PHONY: power-test
build/test-power: tests/test_power.c $(POWER_SRC) $(POWER_HEADERS) ui/panel.c ui/panel.h ui/font_data.h ui/font_codepoints.h ui/glyph_lookup.h ui/pug_sprite.h | build
	$(CC) $(CFLAGS) tests/test_power.c $(POWER_SRC) ui/panel.c -o $@
power-test: build/test-power
	./build/test-power

# Optional local preferences backend. Tests use private temporary directories.
PREFS_SRC = prefs/panel_prefs.c prefs/panel_prefs_linux.c
PREFS_HEADERS = prefs/panel_prefs.h
.PHONY: prefs-test
build/test-prefs: tests/test_prefs.c $(PREFS_SRC) $(PREFS_HEADERS) $(POWER_SRC) $(POWER_HEADERS) ui/panel.c ui/panel.h ui/font_data.h ui/font_codepoints.h ui/glyph_lookup.h ui/pug_sprite.h | build
	$(CC) $(CFLAGS) tests/test_prefs.c $(PREFS_SRC) $(POWER_SRC) ui/panel.c -o $@
prefs-test: build/test-prefs
	./build/test-prefs

# Optional native audio: simulated PCM only, no microphone or speaker opened.
AUDIO_SRC = audio/panel_audio.c audio/panel_pcm_linux.c
AUDIO_HEADERS = audio/panel_audio.h audio/panel_pcm_linux.h
AUDIO_COMMON = net/sat_net.c ui/panel.c
.PHONY: audio-test
build/test-audio: tests/test_audio.c $(AUDIO_SRC) $(AUDIO_HEADERS) $(AUDIO_COMMON) power/panel_power.c power/panel_power.h net/sat_net.h ui/panel.h ui/font_data.h ui/font_codepoints.h ui/glyph_lookup.h ui/pug_sprite.h | build
	$(CC) $(CFLAGS) tests/test_audio.c $(AUDIO_SRC) $(AUDIO_COMMON) power/panel_power.c -o $@
build/test-pcm-linux: tests/test_pcm_linux.c audio/panel_pcm_linux.c $(AUDIO_HEADERS) | build
	$(CC) $(CFLAGS) tests/test_pcm_linux.c audio/panel_pcm_linux.c -Wl,--wrap=open,--wrap=fstat,--wrap=ioctl,--wrap=close -o $@
audio-test: build/test-audio build/test-pcm-linux
	./build/test-audio
	./build/test-pcm-linux

# Local preference status contract; no worker process or file access.
.PHONY: prefs-worker-test
build/test-prefs-worker: tests/test_prefs_worker.c prefs/panel_prefs.c prefs/panel_prefs.h ui/panel.c ui/panel.h ui/font_data.h ui/font_codepoints.h ui/glyph_lookup.h ui/pug_sprite.h | build
	$(CC) $(CFLAGS) tests/test_prefs_worker.c prefs/panel_prefs.c ui/panel.c -o $@
prefs-worker-test: build/test-prefs-worker
	./build/test-prefs-worker
test: prefs-worker-test

# Local battery: real read-only sysfs adapter exercised against fake kernel.
.PHONY: battery-test
build/test-battery: tests/test_battery.c power/panel_battery.c power/panel_battery_linux.c power/panel_battery.h ui/panel.c ui/panel.h ui/font_data.h ui/font_codepoints.h ui/glyph_lookup.h ui/pug_sprite.h | build
	$(CC) $(CFLAGS) tests/test_battery.c power/panel_battery.c power/panel_battery_linux.c ui/panel.c -Wl,--wrap=open,--wrap=openat,--wrap=read,--wrap=close,--wrap=fstat,--wrap=fstatfs -o $@
battery-test: build/test-battery
	./build/test-battery
test: battery-test
