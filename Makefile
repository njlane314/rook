CXX ?= c++
CPPFLAGS += -Iinclude
CXXFLAGS ?= -O2 -g
LDFLAGS ?=
LDLIBS ?=

ROOK_CXXFLAGS := -std=c++20 -Wall -Wextra -Wpedantic -Wconversion -Wshadow
THREAD_FLAGS := -pthread

# Some Apple Command Line Tools releases keep libc++ only in the active SDK.
# Use that complete header set when driving Apple clang, without affecting GCC.
ifeq ($(shell uname -s),Darwin)
ifneq ($(findstring Apple clang,$(shell $(CXX) --version 2>/dev/null)),)
SDKROOT ?= $(shell xcrun --show-sdk-path 2>/dev/null)
ifneq ($(wildcard $(SDKROOT)/usr/include/c++/v1/vector),)
CPPFLAGS += -isystem $(SDKROOT)/usr/include/c++/v1
endif
endif
endif

BUILD_DIR ?= .build
TARGET := $(BUILD_DIR)/rook
ENGINE_PROBE := $(BUILD_DIR)/rook-engine-probe
TMP_DIR := $(BUILD_DIR)/tmp

SOURCES := $(sort $(wildcard src/*.cpp))
LIB_SOURCES := $(filter-out src/main.cpp,$(SOURCES))
OBJECTS := $(SOURCES:src/%.cpp=$(BUILD_DIR)/%.o)
DEPS := $(OBJECTS:.o=.d)

COMMAND_TEST := $(BUILD_DIR)/command_test
POSITION_TEST := $(BUILD_DIR)/position_test
LEARNER_TEST := $(BUILD_DIR)/learner_test
LESSON_TEST := $(BUILD_DIR)/lesson_test
ANALYSER_TEST := $(BUILD_DIR)/analyser_test
GAME_TEST := $(BUILD_DIR)/game_test

UNIT_TESTS := \
	$(COMMAND_TEST) \
	$(POSITION_TEST) \
	$(LEARNER_TEST) \
	$(LESSON_TEST) \
	$(ANALYSER_TEST)
ifneq ($(wildcard tests/game_test.cpp),)
UNIT_TESTS += $(GAME_TEST)
endif

PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
MANDIR ?= $(DATADIR)/man
DESTDIR ?=

.PHONY: all check test check-shell check-style install clean sanitise

all: $(TARGET) $(ENGINE_PROBE)

$(TARGET): $(OBJECTS)
	@mkdir -p $(dir $@) $(TMP_DIR)
	TMPDIR=$(abspath $(TMP_DIR)) $(CXX) $(THREAD_FLAGS) $(OBJECTS) $(LDFLAGS) $(LDLIBS) -o $@

$(ENGINE_PROBE): tools/engine_probe.cpp $(BUILD_DIR)/analyser.o $(BUILD_DIR)/position.o
	$(CXX) $(CPPFLAGS) $(ROOK_CXXFLAGS) $(CXXFLAGS) $(THREAD_FLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD_DIR)/%.o: src/%.cpp
	@mkdir -p $(dir $@) $(TMP_DIR)
	TMPDIR=$(abspath $(TMP_DIR)) $(CXX) $(CPPFLAGS) $(ROOK_CXXFLAGS) $(CXXFLAGS) $(THREAD_FLAGS) -MMD -MP -c $< -o $@

$(COMMAND_TEST): tests/command_test.cpp $(BUILD_DIR)/command.o
	$(CXX) $(CPPFLAGS) $(ROOK_CXXFLAGS) $(CXXFLAGS) $(THREAD_FLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@

$(POSITION_TEST): tests/position_test.cpp $(BUILD_DIR)/position.o
	$(CXX) $(CPPFLAGS) $(ROOK_CXXFLAGS) $(CXXFLAGS) $(THREAD_FLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@

$(LEARNER_TEST): tests/learner_test.cpp $(BUILD_DIR)/learner.o $(BUILD_DIR)/ability.o $(BUILD_DIR)/evidence.o
	$(CXX) $(CPPFLAGS) $(ROOK_CXXFLAGS) $(CXXFLAGS) $(THREAD_FLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@

$(LESSON_TEST): tests/lesson_test.cpp $(BUILD_DIR)/lesson.o $(BUILD_DIR)/game.o $(BUILD_DIR)/position.o $(BUILD_DIR)/ability.o $(BUILD_DIR)/evidence.o
	$(CXX) $(CPPFLAGS) $(ROOK_CXXFLAGS) $(CXXFLAGS) $(THREAD_FLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@

$(ANALYSER_TEST): tests/analyser_test.cpp $(BUILD_DIR)/analyser.o $(BUILD_DIR)/position.o
	$(CXX) $(CPPFLAGS) $(ROOK_CXXFLAGS) $(CXXFLAGS) $(THREAD_FLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@

$(GAME_TEST): tests/game_test.cpp $(BUILD_DIR)/game.o $(BUILD_DIR)/position.o
	$(CXX) $(CPPFLAGS) $(ROOK_CXXFLAGS) $(CXXFLAGS) $(THREAD_FLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@

check: $(TARGET) $(ENGINE_PROBE) $(UNIT_TESTS) check-shell check-style
	$(COMMAND_TEST)
	$(POSITION_TEST)
	$(LEARNER_TEST)
	$(LESSON_TEST) lessons tests/invalid-lessons
	$(ANALYSER_TEST) ./tests/fake-uci.sh
	./tests/probe.sh $(ENGINE_PROBE) ./tests/fake-uci.sh
ifneq ($(wildcard tests/game_test.cpp),)
	$(GAME_TEST)
endif
	ROOK_BIN=$(abspath $(TARGET)) ./tests/smoke.sh

test: check

check-shell:
	@for script in scripts/*.sh tests/*.sh; do bash -n "$$script"; done

check-style:
	./tests/style.sh
	@if command -v mandoc >/dev/null 2>&1 && test -f man/rook.1; then mandoc -T lint man/rook.1; fi

sanitise:
	$(MAKE) BUILD_DIR=$(BUILD_DIR)/sanitise \
		CXXFLAGS='-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined' \
		LDFLAGS='-fsanitize=address,undefined' check

install: $(TARGET) $(ENGINE_PROBE)
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(DATADIR)/rook/lessons
	install -m 0755 $(TARGET) $(DESTDIR)$(BINDIR)/rook
	install -m 0755 $(ENGINE_PROBE) $(DESTDIR)$(BINDIR)/rook-engine-probe
	install -m 0644 lessons/*.rook $(DESTDIR)$(DATADIR)/rook/lessons/
	@if ls lessons/*.pgn >/dev/null 2>&1; then \
		install -m 0644 lessons/*.pgn $(DESTDIR)$(DATADIR)/rook/lessons/; \
	fi
	@if test -f man/rook.1; then \
		install -d $(DESTDIR)$(MANDIR)/man1; \
		install -m 0644 man/rook.1 $(DESTDIR)$(MANDIR)/man1/rook.1; \
	fi

clean:
	rm -rf -- .build

-include $(DEPS)
