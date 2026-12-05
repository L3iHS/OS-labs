CC ?= cc
CPPFLAGS += -D_POSIX_C_SOURCE=200809L
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror
BUILD := build

ifeq ($(shell uname -s),Darwin)
LIB_EXT := dylib
SHARED = -dynamiclib -Wl,-install_name,@rpath/$(@F)
RPATH := -Wl,-rpath,@loader_path
else
LIB_EXT := so
SHARED = -shared -Wl,-soname,$(@F)
RPATH := -Wl,-rpath,'$$ORIGIN'
DL_LIBS := -ldl
endif

LIB1 := $(BUILD)/libcontracts_1.$(LIB_EXT)
LIB2 := $(BUILD)/libcontracts_2.$(LIB_EXT)

.PHONY: all run-linked run-dynamic clean

all: $(LIB1) $(LIB2) $(BUILD)/linked $(BUILD)/dynamic

$(BUILD):
	mkdir -p $@

$(LIB1): rectangles.c contracts.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -fPIC $(SHARED) $< -lm $(LDFLAGS) -o $@

$(LIB2): trapezoids.c contracts.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -fPIC $(SHARED) $< -lm $(LDFLAGS) -o $@

$(BUILD)/commands.o: commands.c commands.h contracts.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/linked: linked.c commands.h contracts.h $(BUILD)/commands.o $(LIB1)
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(BUILD)/commands.o -L$(BUILD) -lcontracts_1 $(RPATH) $(LDFLAGS) -o $@

$(BUILD)/dynamic: dynamic.c commands.h contracts.h $(BUILD)/commands.o | $(LIB1) $(LIB2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DLIB_EXT='"$(LIB_EXT)"' $< $(BUILD)/commands.o $(DL_LIBS) $(LDFLAGS) -o $@

run-linked: all
	$(BUILD)/linked

run-dynamic: all
	cd $(BUILD) && ./dynamic

clean:
	rm -rf $(BUILD)
