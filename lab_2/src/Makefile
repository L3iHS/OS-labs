CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic -Werror -O2

.PHONY: all run clean

all: build/parent build/child

build:
	mkdir -p build

build/parent: parent.c common.c common.h | build
	$(CC) $(CFLAGS) parent.c common.c -o $@

build/child: child.c common.c common.h | build
	$(CC) $(CFLAGS) child.c common.c -o $@

run: all
	./build/parent ./build/child

clean:
	rm -rf build
