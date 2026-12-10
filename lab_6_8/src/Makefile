CXX ?= c++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic -Werror
CPPFLAGS += $(shell pkg-config --cflags libzmq)
LDLIBS += $(shell pkg-config --libs libzmq)
BUILD := build

.PHONY: all run clean

all: $(BUILD)/controller $(BUILD)/worker

$(BUILD):
	mkdir -p $@

$(BUILD)/mailbox.o: mailbox.cpp mailbox.hpp | $(BUILD)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

$(BUILD)/controller: controller.cpp mailbox.hpp $(BUILD)/mailbox.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(BUILD)/mailbox.o $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/worker: worker.cpp mailbox.hpp $(BUILD)/mailbox.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(BUILD)/mailbox.o $(LDFLAGS) $(LDLIBS) -o $@

run: all
	./$(BUILD)/controller ./$(BUILD)/worker

clean:
	rm -rf $(BUILD)
