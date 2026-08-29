CXX = g++
CXXFLAGS = -std=c++17 -O2 -pipe -Wall -Wextra
CFLAGS = $(shell pkg-config --cflags sdl2 sdl2_image sdl2_ttf)
LIBS   = $(shell pkg-config --libs sdl2 sdl2_image sdl2_ttf)

# Phase 1: main.cpp only. Restore the full list as sources land:
# SRCS = src/main.cpp src/ui.cpp src/rom.cpp src/cover.cpp src/view.cpp
SRCS = src/main.cpp

launcher: $(SRCS) src/lib.h
	$(CXX) $(CXXFLAGS) $(CFLAGS) -o launcher $(SRCS) $(LIBS)

run: launcher
	./launcher

clean:
	rm -f launcher

.PHONY: run clean
