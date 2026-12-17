# Linux build: the app (SDL3 + OpenGL, for testing under Xvfb), the tests
# and the tools. Windows builds with build.bat. Run with nice and -j4.
CXX ?= g++
CC ?= gcc
OUT := build/linux
CXXFLAGS ?= -O2
CXXFLAGS += -std=c++17 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -MMD -MP \
	-DIMGUI_USER_CONFIG=\"imconfig_fw.h\" -Isrc -Ithird_party -Ithird_party/imgui -Ithird_party/imgui/backends_linux
CFLAGS ?= -O2
LDLIBS := -lpthread -ldl -lm

CORE := src/model.cpp src/gp.cpp src/gp345.cpp src/gpif.cpp src/gpwrite.cpp src/drumkit_data.cpp src/notation.cpp \
	src/playorder.cpp src/sequence.cpp src/player.cpp src/edit.cpp src/layout.cpp src/highway.cpp
CORE_C := third_party/miniz/miniz.c src/miniaudio.c
CORE_X := third_party/pugixml/pugixml.cpp
IMGUI := third_party/imgui/imgui.cpp third_party/imgui/imgui_draw.cpp third_party/imgui/imgui_tables.cpp \
	third_party/imgui/imgui_widgets.cpp
APP := src/app.cpp src/scoreview.cpp src/highwayview.cpp src/theme.cpp src/library.cpp src/state.cpp src/bravura_data.cpp linux/main_linux.cpp \
	third_party/imgui/backends_linux/imgui_impl_sdl3.cpp third_party/imgui/backends_linux/imgui_impl_opengl3.cpp

obj = $(patsubst %.c,$(OUT)/%.o,$(patsubst %.cpp,$(OUT)/%.o,$(1)))
CORE_O := $(call obj,$(CORE) $(CORE_X) $(CORE_C))

all: build/fretwork build/tests tools

build/fretwork: $(CORE_O) $(call obj,$(IMGUI) $(APP))
	$(CXX) $(LDFLAGS) -o $@ $^ $(shell pkg-config --libs sdl3) $(LDLIBS)

build/tests: $(CORE_O) $(call obj,tests/tests.cpp tests/edit_tests.cpp tests/writer_tests.cpp src/scoreview.cpp $(IMGUI))
	$(CXX) -o $@ $^ $(LDLIBS)

test: build/tests
	./build/tests

tools: build/dump build/resave build/render build/demo

build/dump: $(CORE_O) $(call obj,tools/dump.cpp)
	$(CXX) -o $@ $^ $(LDLIBS)
build/demo: $(CORE_O) $(call obj,tools/demo.cpp)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

build/resave: $(CORE_O) $(call obj,tools/resave.cpp)
	$(CXX) -o $@ $^ $(LDLIBS)
build/render: $(CORE_O) $(call obj,tools/render.cpp)
	$(CXX) -o $@ $^ $(LDLIBS)

$(OUT)/linux/%.o: linux/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(shell pkg-config --cflags sdl3) -c $< -o $@
$(OUT)/third_party/imgui/backends_linux/%.o: third_party/imgui/backends_linux/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(shell pkg-config --cflags sdl3) -c $< -o $@
$(OUT)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@
$(OUT)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Ithird_party -c $< -o $@

clean:
	rm -rf $(OUT) build/fretwork build/tests build/dump build/resave build/render build/demo

.PHONY: all test tools clean
-include $(shell find $(OUT) -name '*.d' 2>/dev/null)
