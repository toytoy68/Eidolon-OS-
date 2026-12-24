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
test: all build/test-panel build/test-sat-net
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
