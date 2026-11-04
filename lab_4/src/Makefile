CC ?= cc
CPPFLAGS += -D_POSIX_C_SOURCE=200809L
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
BUILD := build

.PHONY: all run clean

all: $(BUILD)/parent $(BUILD)/child

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/ipc.o: ipc.c ipc.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c ipc.c -o $@

$(BUILD)/parent: parent.c ipc.h $(BUILD)/ipc.o
	$(CC) $(CPPFLAGS) $(CFLAGS) parent.c $(BUILD)/ipc.o $(LDLIBS) -o $@

$(BUILD)/child: child.c ipc.h $(BUILD)/ipc.o
	$(CC) $(CPPFLAGS) $(CFLAGS) child.c $(BUILD)/ipc.o $(LDLIBS) -o $@

run: all
	./$(BUILD)/parent ./$(BUILD)/child

clean:
	rm -rf $(BUILD)
