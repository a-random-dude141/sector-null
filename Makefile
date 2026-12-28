CXX := g++
CXXFLAGS := -std=c++20 -Wall -Wextra -Wpedantic

ifeq ($(DEBUG),1)
    CXXFLAGS += -g -O0 -DDEBUG
else
    CXXFLAGS += -O2 -DNDEBUG
endif

ifeq ($(PORTABLE_STATIC),1)
    PORTABLE_PREFIX ?= /opt/portable
    BUILD_DIR := build/portable
    APP_BIN := $(BUILD_DIR)/sector-null-linux-x86_64
    SERVER_BIN := $(BUILD_DIR)/sector-null-server-linux-x86_64
    CXXFLAGS += -ffunction-sections -fdata-sections -DAL_LIBTYPE_STATIC
    HEADLESS_PKG_CFLAGS := -I$(PORTABLE_PREFIX)/include -I$(PORTABLE_PREFIX)/include/opus
    FRONTEND_PKG_CFLAGS := -I$(PORTABLE_PREFIX)/include -I$(PORTABLE_PREFIX)/include/opus
    TEST_PKG_CFLAGS := $(shell pkg-config --cflags gtest_main 2>/dev/null) -I$(PORTABLE_PREFIX)/include -I$(PORTABLE_PREFIX)/include/opus
    PORTABLE_LIB_DIR := $(shell if [ -f "$(PORTABLE_PREFIX)/lib64/libSDL3.a" ]; then echo "$(PORTABLE_PREFIX)/lib64"; else echo "$(PORTABLE_PREFIX)/lib"; fi)
    OPENAL_STATIC_LIB := $(shell if [ -f "$(PORTABLE_PREFIX)/lib64/libopenal.a" ]; then echo "$(PORTABLE_PREFIX)/lib64/libopenal.a"; else echo "$(PORTABLE_PREFIX)/lib/libopenal.a"; fi)
    OPUS_STATIC_LIB := $(shell if [ -f "$(PORTABLE_PREFIX)/lib64/libopus.a" ]; then echo "$(PORTABLE_PREFIX)/lib64/libopus.a"; else echo "$(PORTABLE_PREFIX)/lib/libopus.a"; fi)
    APP_PKG_LIBS := $(PORTABLE_LIB_DIR)/libSDL3.a $(OPENAL_STATIC_LIB) $(OPUS_STATIC_LIB) -static-libstdc++ -static-libgcc -Wl,--gc-sections -Wl,--as-needed -lpthread -ldl -lm -lrt
    SERVER_PKG_LIBS := $(OPUS_STATIC_LIB) -static-libstdc++ -static-libgcc -Wl,--gc-sections -Wl,--as-needed -lpthread -ldl -lm -lrt
    TEST_PKG_LIBS := $(shell pkg-config --libs gtest_main 2>/dev/null) $(OPUS_STATIC_LIB) -lpthread -ldl -lm
    LDFLAGS := -rdynamic
else
    BUILD_DIR := build
    APP_BIN := $(BUILD_DIR)/ki_horror
    SERVER_BIN := $(BUILD_DIR)/ki_horror_server
    HEADLESS_PKG_CFLAGS := $(shell pkg-config --cflags opus)
    FRONTEND_PKG_CFLAGS := $(shell pkg-config --cflags sdl3 openal opus)
    TEST_PKG_CFLAGS := $(shell pkg-config --cflags gtest_main opus)
    APP_PKG_LIBS := $(shell pkg-config --libs sdl3 openal opus)
    SERVER_PKG_LIBS := $(shell pkg-config --libs opus) -lpthread
    TEST_PKG_LIBS := $(shell pkg-config --libs gtest_main opus)
    LDFLAGS := -rdynamic
endif

OBJ_DIR := $(BUILD_DIR)/obj
TEST_BIN := $(BUILD_DIR)/ki_horror_tests

# Headless simulation, world, AI, pure-CPU audio synthesis/codec, networking, and procedural textures.
# Auto-discovers files created across modules without needing Makefile edits.
HEADLESS_SRCS := \
	$(wildcard src/core/*.cpp) \
	$(wildcard src/world/*.cpp) \
	$(wildcard src/gameplay/*.cpp) \
	$(wildcard src/ai/*.cpp) \
	$(wildcard src/net/*.cpp) \
	$(wildcard src/audio/SoundSynth.cpp) \
	$(wildcard src/audio/VoiceCodec.cpp) \
	$(wildcard src/render/ProceduralTextures.cpp)

# Frontend rendering (built-in SDL3 OpenGL 3.3 loader), OpenAL Soft audio backend, UI, SDL3 app loop, and entry point.
FRONTEND_SRCS := \
	$(filter-out src/render/ProceduralTextures.cpp, $(wildcard src/render/*.cpp)) \
	$(filter-out src/audio/SoundSynth.cpp src/audio/VoiceCodec.cpp, $(wildcard src/audio/*.cpp)) \
	$(wildcard src/ui/*.cpp) \
	$(wildcard src/app/*.cpp) \
	$(wildcard src/main.cpp)

# Headless Dedicated Server sources (zero SDL3/OpenGL/OpenAL dependencies).
SERVER_SRCS := $(wildcard src/server/*.cpp)
SERVER_LIB_SRCS := $(filter-out src/server/ServerMain.cpp, $(SERVER_SRCS))

TEST_SRCS := $(wildcard tests/*.cpp)

HEADLESS_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(HEADLESS_SRCS))
FRONTEND_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(FRONTEND_SRCS))
SERVER_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(SERVER_SRCS))
SERVER_LIB_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(SERVER_LIB_SRCS))
TEST_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(TEST_SRCS))

ALL_DEPS := $(HEADLESS_OBJS:.o=.d) $(FRONTEND_OBJS:.o=.d) $(SERVER_OBJS:.o=.d) $(TEST_OBJS:.o=.d)

$(HEADLESS_OBJS): PKG_CFLAGS := $(HEADLESS_PKG_CFLAGS)
$(FRONTEND_OBJS): PKG_CFLAGS := $(FRONTEND_PKG_CFLAGS)
$(SERVER_OBJS): PKG_CFLAGS := $(HEADLESS_PKG_CFLAGS)
$(TEST_OBJS): PKG_CFLAGS := $(TEST_PKG_CFLAGS)

.PHONY: all server run run-server test portable clean

all: $(APP_BIN) $(SERVER_BIN)

server: $(SERVER_BIN)

$(APP_BIN): $(HEADLESS_OBJS) $(SERVER_LIB_OBJS) $(FRONTEND_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $^ -o $@ $(APP_PKG_LIBS)

$(SERVER_BIN): $(HEADLESS_OBJS) $(SERVER_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $^ -o $@ $(SERVER_PKG_LIBS)

$(TEST_BIN): $(HEADLESS_OBJS) $(SERVER_LIB_OBJS) $(TEST_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -rdynamic $^ -o $@ $(TEST_PKG_LIBS)

$(OBJ_DIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -Isrc $(PKG_CFLAGS) -MMD -MP -c $< -o $@

run: $(APP_BIN)
	./$(APP_BIN)

run-server: $(SERVER_BIN)
	./$(SERVER_BIN)

test: $(TEST_BIN)
	./$(TEST_BIN)

portable:
	./scripts/build_portable.sh

clean:
	rm -rf build dist

-include $(ALL_DEPS)
