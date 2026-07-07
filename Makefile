# Crankcase — Playdate IDE shell (M0).
# Links the sibling raylib checkout (../raylib/src), which carries a local patch
# for GLFW 3.4 monitor enumeration failing on macOS 26. Brew raylib 5.5 crashes
# in InitWindow on macOS 26 — do not link it.
CC ?= cc
RAYLIB_DIR ?= ../raylib/src

CFLAGS = -std=c11 -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -Ivendor -I$(RAYLIB_DIR)

UNAME := $(shell uname)
ifeq ($(UNAME), Darwin)
LDLIBS = $(RAYLIB_DIR)/libraylib.a -framework Cocoa -framework IOKit \
         -framework CoreVideo -framework OpenGL -framework CoreAudio \
         -framework AudioToolbox -lpthread -lm
else
LDLIBS = $(RAYLIB_DIR)/libraylib.a -lGL -lpthread -ldl -lrt -lX11 -lm
endif

SRC = $(wildcard src/*.c)
OBJ = $(patsubst src/%.c,build/%.o,$(SRC))

crankcase: $(OBJ) $(RAYLIB_DIR)/libraylib.a
	$(CC) -o $@ $(OBJ) $(LDLIBS)

$(RAYLIB_DIR)/libraylib.a:
	$(MAKE) -C $(RAYLIB_DIR) PLATFORM=PLATFORM_DESKTOP

build/%.o: src/%.c src/crankcase.h | build
	$(CC) $(CFLAGS) -c $< -o $@

build:
	mkdir -p build

test: | build
	$(CC) -std=c11 -O0 -g -Wall -Wextra -Isrc tests/buffer_test.c src/buffer.c -o build/buffer_test
	./build/buffer_test
	$(CC) -std=c11 -O0 -g -Wall -Wextra -Isrc tests/canvas_test.c src/canvas.c -o build/canvas_test
	./build/canvas_test
	$(CC) -std=c11 -O0 -g -Wall -Wextra -Isrc tests/tmap_test.c src/buffer.c src/tmapcore.c -o build/tmap_test
	./build/tmap_test
	$(CC) -std=c11 -O0 -g -Wall -Wextra -Isrc tests/smf_test.c src/smf.c -o build/smf_test
	./build/smf_test

clean:
	rm -rf build crankcase

.PHONY: clean test
