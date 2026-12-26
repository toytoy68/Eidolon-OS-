CC ?= cc
CFLAGS ?= -O2 -std=c99 -Wall -Wextra -Wpedantic -Werror
.PHONY: all test clean
all: build/panel-preview
build:
	mkdir -p build
build/panel-preview: ui/preview.c ui/panel.c ui/panel.h ui/font_data.h ui/font_codepoints.h ui/glyph_lookup.h | build
	$(CC) $(CFLAGS) ui/panel.c ui/preview.c -o $@
build/test-panel: tests/test_panel.c ui/panel.c ui/panel.h ui/font_data.h ui/font_codepoints.h ui/glyph_lookup.h | build
	$(CC) $(CFLAGS) ui/panel.c tests/test_panel.c -o $@
test: all build/test-panel
	./build/test-panel
	PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -p 'test_*.py' -v
clean:
	rm -rf build
