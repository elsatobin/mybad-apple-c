CC ?= gcc 
CFLAGS ?= -O2 -g -Wall -Wextra -Wpedantic
LDFLAGS ?= 

# ffmpeg libraries via pkg-config
FFMPEG_LIBS = libavformat libavcodec libavutil libswscale libswresample
PKG_CFLAGS = $(shell pkg-config --cflags $(FFMPEG_LIBS))
PKG_LIBS = $(shell pkg-config --libs $(FFMPEG_LIBS))

# zstd for v5 compression
ZSTD_CFLAGS = $(shell pkg-config --cflags libzstd 2>/dev/null)
ZSTD_LIBS = $(shell pkg-config --libs libzstd 2>/dev/null || echo "-lzstd")

# zig setup
ZIG ?= zig
ZIG_OBJ = rle_zig.o

# include path
CPPFLAGS = -Iinclude

# targets
CONVERTER = mp4_to_avascii
PLAYER = ascii_player

# source files
CONVERTER_SRC = src/main.c
PLAYER_SRC = src/ascii_player.c

# default target
all: $(ZIG_OBJ) $(PLAYER) bad_apple

# build zig object file
$(ZIG_OBJ): src/rle_zig.zig include/zig_rle.h
	$(ZIG) build-obj src/rle_zig.zig -O ReleaseFast -lc --name rle_zig

# build converter
$(CONVERTER): $(CONVERTER_SRC) $(ZIG_OBJ)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(PKG_CFLAGS) $(ZSTD_CFLAGS) -o $@ $< $(LDFLAGS) $(PKG_LIBS) $(ZSTD_LIBS) $(ZIG_OBJ)

# build player
$(PLAYER): $(PLAYER_SRC) $(ZIG_OBJ)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(ZSTD_CFLAGS) -o $@ $< $(LDFLAGS) $(ZSTD_LIBS) $(ZIG_OBJ)

# convert example video to avascii with optimal high-quality settings
bad_apple: $(CONVERTER)
	@echo "converting bad apple with 'hq' preset (width 180)..."
	./$(CONVERTER) -i examples/bad_apple@2160p60fps.ia.mp4 -o bad_apple_hq.avascii -w 180 -p hq

# additional quality variants  
bad_apple_ultra: $(CONVERTER)
	@echo "converting bad apple with 'ultra' preset (width 240)..."
	./$(CONVERTER) -i examples/bad_apple@2160p60fps.ia.mp4 -o bad_apple_ultra.avascii -w 240 -p ultra -f 30

bad_apple_smooth: $(CONVERTER)
	@echo "converting bad apple with 'smooth' preset (width 160)..."
	./$(CONVERTER) -i examples/bad_apple@2160p60fps.ia.mp4 -o bad_apple_smooth.avascii -w 160 -p smooth -f 30

bad_apple_classic: $(CONVERTER)
	@echo "converting bad apple with 'classic' preset (width 180)..."
	./$(CONVERTER) -i examples/bad_apple@2160p60fps.ia.mp4 -o bad_apple_classic.avascii -w 180 -p classic -f 30

# unicode version (for terminals with good font support)
bad_apple_unicode: $(CONVERTER)
	@echo "converting bad apple with 'unicode' preset (width 180)..."
	./$(CONVERTER) -i examples/bad_apple@2160p60fps.ia.mp4 -o bad_apple_unicode.avascii -w 180 -p unicode -f 30

convert_video: $(CONVERTER)
	./$(CONVERTER) -i $(VIDEO_PATH) -o $(OUTPUT_PATH) -w $(WIDTH) -p ultra 

# clean build artifacts
clean:
	rm -f $(CONVERTER) $(PLAYER)
	rm -f *.o *.a *.so *.avascii
	rm -f core vgcore.*
	rm -rf zig-out zig-cache

# install binaries (optional PREFIX, defaults to /usr/local)
PREFIX ?= /usr/local
install: all
	mkdir -p $(PREFIX)/bin
	cp $(CONVERTER) $(PREFIX)/bin/
	cp $(PLAYER) $(PREFIX)/bin/

# uninstall binaries
uninstall:
	rm -f $(PREFIX)/bin/$(CONVERTER)
	rm -f $(PREFIX)/bin/$(PLAYER)

# check if dependencies are available
check-deps:
	@echo "checking for required dependencies..."
	@pkg-config --exists $(FFMPEG_LIBS) && echo "[ok] ffmpeg libraries found" || (echo "[error] ffmpeg libraries missing" && false)
	@pkg-config --exists libzstd && echo "[ok] zstd library found" || (echo "[error] zstd library missing" && false)
	@command -v $(ZIG) >/dev/null 2>&1 && echo "[ok] zig compiler found" || (echo "[error] zig compiler missing" && false)

# help target
help:
	@echo "available targets:"
	@echo "  all        - build both converter and player (default)"
	@echo "  $(CONVERTER) - build mp4 to avascii converter"
	@echo "  $(PLAYER)    - build avascii player"
	@echo "  zig-obj    - build zig object file only"
	@echo "  bad_apple       - convert using 'hq' preset (width 180)"
	@echo "  bad_apple_ultra - convert using 'ultra' preset (width 240)"
	@echo "  bad_apple_smooth- convert using 'smooth' preset (width 160)"
	@echo "  bad_apple_classic- convert using 'classic' preset (width 180)"
	@echo "  bad_apple_unicode- convert using 'unicode' preset (width 180)"
	@echo "  clean      - remove build artifacts"
	@echo "  install    - install binaries to PREFIX (default: /usr/local)"
	@echo "  uninstall  - remove installed binaries"
	@echo "  check-deps - verify required dependencies"
	@echo "  help       - show this help"
	@echo ""
	@echo "variables:"
	@echo "  CC         - compiler (default: gcc)"
	@echo "  CFLAGS     - compiler flags (default: -O2 -g -Wall -Wextra -Wpedantic)"
	@echo "  LDFLAGS    - linker flags"
	@echo "  ZIG        - zig compiler (default: zig)"
	@echo "  PREFIX     - install prefix (default: /usr/local)"

# declare phony targets
.PHONY: all bad_apple bad_apple_ultra bad_apple_smooth bad_apple_classic bad_apple_unicode zig-obj clean install uninstall check-deps help

# convenience target for building just the zig object
zig-obj: $(ZIG_OBJ) 