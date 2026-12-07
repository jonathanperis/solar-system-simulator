CC ?= cc
# CFLAGS/CPPFLAGS from the environment or command line tune the build
# (optimization, debug info, extra include paths) but cannot replace the
# project contract below. Recipes use ALL_CFLAGS/ALL_CPPFLAGS, which put the
# required flags first and the caller's flags after them. Leaving CFLAGS
# itself untouched (rather than rewriting it with `override`) also means a
# recursive $(MAKE) never sees the required flags twice.
#
# -ffp-contract=off forbids fusing a*b+c into one FMA instruction. Clang on
# arm64 fuses by default while WebAssembly never does; fused and unfused
# arithmetic round differently, so native and browser runs of the same lesson
# would drift apart in their last digits.
CFLAGS ?= -O2 -g
REQUIRED_CFLAGS := -std=c11 -Wall -Wextra -Wpedantic -ffp-contract=off
ALL_CFLAGS = $(REQUIRED_CFLAGS) $(CFLAGS)
ALL_CPPFLAGS = -Isrc -Ibuild $(CPPFLAGS)
# Shipped WebAssembly gets its own tuning knob. The native default carries -g,
# and in emcc that embeds DWARF sections with absolute build paths and keeps
# the JS glue unminified (about 4x the download). Override WEB_CFLAGS='-O2 -g'
# locally to debug the browser build. -O3 measured +8% frame rate for the
# 300-body Saturn scene on a throttled phone for ~10% more WASM.
WEB_CFLAGS ?= -O3
# -msimd128 lets the vectorized gravity kernel (src/sim/physics.c) use
# WebAssembly f64x2 lanes. Lane arithmetic is the same IEEE double arithmetic,
# so native and browser results stay identical (tools/test_learning_wasm.mjs).
WEB_ALL_CFLAGS = $(REQUIRED_CFLAGS) -msimd128 $(WEB_CFLAGS)
LDFLAGS ?=
LDLIBS ?= -lm

APP := build/solar-system-simulator
LAB := build/solar-lab
TEST_DIR := build/tests
WEB_DIR := build/web
WEB_APP := $(WEB_DIR)/solar-system-simulator.js
WEB_WASM := $(WEB_DIR)/solar-system-simulator.wasm
WEB_MANIFEST := $(WEB_DIR)/build-info.json
LAB_WEB_JS := $(WEB_DIR)/learning-lab.mjs
LAB_WEB_WASM := $(WEB_DIR)/learning-lab.wasm
WASM_ZIP := build/solar-system-simulator-wasm.zip

RAYLIB_LOCAL_PREFIX ?= $(HOME)/.local
RAYLIB_CFLAGS ?= $(shell pkg-config --cflags raylib 2>/dev/null || if [ -f "$(RAYLIB_LOCAL_PREFIX)/include/raylib.h" ]; then echo -I$(RAYLIB_LOCAL_PREFIX)/include; fi)
RAYLIB_LIBS ?= $(shell pkg-config --libs raylib 2>/dev/null || if [ -f "$(RAYLIB_LOCAL_PREFIX)/lib/libraylib.a" ]; then echo -L$(RAYLIB_LOCAL_PREFIX)/lib -lraylib -lm -ldl -lpthread; else echo -lraylib -lm -ldl -lpthread -lGL -lrt -lX11; fi)
RAYLIB_WEB_SRC ?= $(RAYLIB_LOCAL_PREFIX)/src/raylib/src
RAYLIB_WEB_LIB ?= $(RAYLIB_WEB_SRC)/libraylib.web.a
RAYLIB_WEB_CFLAGS ?= -I$(RAYLIB_WEB_SRC) -DPLATFORM_WEB -DGRAPHICS_API_OPENGL_ES2
# No -s ASYNCIFY: the browser drives one frame per callback through
# emscripten_set_main_loop_arg, so C never blocks. raylib only needs Asyncify
# for emscripten_sleep inside WindowShouldClose(), which the web build never
# calls (src/main.c uses that loop natively only). Dropping it removes the
# stack-unwinding instrumentation (~30 KB of WASM). Calling a blocking raylib
# API on the web would abort at runtime; restore the flag if one is needed.
# _malloc/_free and HEAPU8 let the page copy fetched texture bytes into WASM
# memory for solar_web_load_texture; KEEPALIVE functions export themselves.
# A scene is ~41 KB (300 bodies x 136 B) and loading one keeps a few copies
# alive at once (session trial/initial, lesson builder, return values), so the
# simulator gets the same 1 MB stack as the learning-lab module.
RAYLIB_WEB_LDFLAGS ?= -s USE_GLFW=3 -s ALLOW_MEMORY_GROWTH=1 -s STACK_SIZE=1048576 -s EXPORTED_RUNTIME_METHODS=ccall,HEAPU8 -s EXPORTED_FUNCTIONS=_main,_malloc,_free

SIM_SRCS := \
    src/sim/vec3d.c \
    src/sim/units.c \
    src/sim/body.c \
    src/sim/physics.c \
    src/sim/diagnostics.c \
    src/sim/lessons.c \
    src/sim/collisions.c \
    src/sim/satellite.c \
    src/sim/orbit.c \
    src/sim/experiment.c \
    src/sim/satellite_catalog.c \
    src/sim/scene_epoch.c \
    src/sim/events.c \
    src/sim/solar_system.c

SESSION_SRCS := src/app/body_trails.c src/app/simulation_step.c src/app/simulation_session.c
LAB_SRCS := src/app/csv_export.c src/app/input_file.c src/app/lab_config.c src/app/comparison.c $(SESSION_SRCS) $(SIM_SRCS)
RENDER_SRCS := src/render/renderer.c src/render/render_scale.c src/render/scene_style.c src/render/image_decode.c src/render/render_resources.c
APP_SRCS := src/main.c src/app/orbit_camera.c $(RENDER_SRCS) $(LAB_SRCS)
APP_OBJS := $(APP_SRCS:%.c=build/%.o)

# Shared session/clock layouts must rebuild every native consumer after a header edit.
-include $(APP_OBJS:.o=.d)
.DEFAULT_GOAL := all

TEST_VEC3D := $(TEST_DIR)/test_vec3d
TEST_PHYSICS := $(TEST_DIR)/test_physics
TEST_SOLAR_SYSTEM := $(TEST_DIR)/test_solar_system
TEST_ORBIT_CAMERA := $(TEST_DIR)/test_orbit_camera
TEST_BODY_TRAILS := $(TEST_DIR)/test_body_trails
TEST_SIMULATION_STEP := $(TEST_DIR)/test_simulation_step
TEST_SIMULATION_SESSION := $(TEST_DIR)/test_simulation_session
TEST_RENDERER := $(TEST_DIR)/test_renderer
TEST_SATELLITES := $(TEST_DIR)/test_satellites
TEST_BINS := $(TEST_VEC3D) $(TEST_PHYSICS) $(TEST_SOLAR_SYSTEM) $(TEST_ORBIT_CAMERA) $(TEST_BODY_TRAILS) $(TEST_SIMULATION_STEP) $(TEST_SIMULATION_SESSION) $(TEST_RENDERER) $(TEST_SATELLITES) $(TEST_DIR)/test_orbit $(TEST_DIR)/test_outer_planets
TEST_BINS += $(TEST_DIR)/test_experiment
TEST_BINS += $(TEST_DIR)/test_learning_lab
TEST_BINS += $(TEST_DIR)/test_advanced_lessons
TEST_BINS += $(TEST_DIR)/test_comparison
TEST_BINS += $(TEST_DIR)/test_input_file
TEST_BINS += $(TEST_DIR)/test_csv_export
TEST_BINS += $(TEST_DIR)/test_scene_style
TEST_BINS += $(TEST_DIR)/test_image_decode
TEST_BINS += $(TEST_DIR)/test_events
HEADLESS_TEST_BINS = $(filter-out $(TEST_RENDERER),$(TEST_BINS))
SOURCE_HEADERS := $(wildcard src/app/*.h src/sim/*.h src/render/*.h src/render/third_party/*.h src/sim/*.inc src/render/*.inc)

.PHONY: all run headless test test-binaries test-core test-sanitize test-build test-cli test-validators web raylib-web dist-wasm docs-assets docs-textures docs-check analysis-web-boundary test-native-shaders clean FORCE

all: $(APP)

headless: $(LAB)

build/revision.h: FORCE
	@python3 tools/build_revision.py $@

$(LAB): src/headless.c $(LAB_SRCS) $(SOURCE_HEADERS) build/revision.h
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

test-cli: $(LAB)
	python3 tests/test_headless.py

test-validators:
	@mkdir -p build
	python3 tests/test_artifact_checks.py

run: $(APP)
	$(APP)

test: test-core $(TEST_RENDERER)
	$(TEST_RENDERER)

# Pure C/application contracts need no raylib headers, graphics libraries or window.
test-core: build/catalog-orbits.dylib $(HEADLESS_TEST_BINS)
	python3 tools/satellite_catalog.py --check
	python3 tools/planet_epoch.py --check
	python3 tools/scene_epoch.py --check
	python3 tools/comets_snapshot.py --check
	python3 tools/belt_sample.py --check
	python3 tools/constellations.py --check
	python3 tools/stars.py --check
	python3 tests/test_small_body_catalog.py
	python3 tests/test_satellite_catalog.py
	python3 tests/test_planet_epoch.py
	python3 tests/test_scene_epoch.py
	python3 tests/test_comets_snapshot.py
	$(MAKE) test-binaries TEST_BINS="$(HEADLESS_TEST_BINS)"

test-binaries: $(TEST_BINS)
	@set -e; for test_bin in $(TEST_BINS); do \
		echo "Running $$test_bin"; \
		"$$test_bin"; \
	done

test-build:
	python3 tests/test_build_contract.py

test-sanitize:
	$(MAKE) test-binaries headless TEST_DIR=build/sanitized-tests LAB=build/solar-lab-sanitized CFLAGS='-Werror -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer'
	SOLAR_LAB_BINARY=build/solar-lab-sanitized python3 tests/test_headless.py

web: $(WEB_MANIFEST)
	python3 tools/check_wasm_artifacts.py $(WEB_DIR)

$(WEB_MANIFEST): $(WEB_APP) $(WEB_WASM) $(WEB_DIR)/catalog-orbits.wasm $(LAB_WEB_JS) $(LAB_WEB_WASM) build/revision.h tools/write_wasm_manifest.py
	python3 tools/write_wasm_manifest.py $(WEB_DIR) build/revision.h

# The label font is embedded at build time (tools/embed_binary.py), so both the
# native and browser builds draw labels without loading a file.
build/label_font.inc: assets/fonts/jetbrains-mono-medium-ascii.ttf tools/embed_binary.py
	@mkdir -p $(@D)
	python3 tools/embed_binary.py $< $@ label_font

build/src/render/render_resources.o: build/label_font.inc

docs-assets: web docs-textures
	python3 tools/prepare_wasm.py $(WEB_DIR) docs/public/wasm

# assets/textures/ is the single source; the site copy is an ignored build output.
docs-textures:
	@mkdir -p docs/public/textures docs/public/belt docs/public/sky
	cp assets/textures/*.jpg assets/textures/*.png docs/public/textures/
	cp assets/belt/small_bodies.bin docs/public/belt/
	cp assets/sky/stars_faint.bin docs/public/sky/

raylib-web:
	$(MAKE) PLATFORM=PLATFORM_WEB -C $(RAYLIB_WEB_SRC)

dist-wasm: web
	@rm -f $(WASM_ZIP)
	python3 -m zipfile -c $(WASM_ZIP) $(WEB_APP) $(WEB_WASM) $(WEB_DIR)/catalog-orbits.wasm $(LAB_WEB_JS) $(LAB_WEB_WASM) $(WEB_MANIFEST)
	@echo "Created $(WASM_ZIP)"

# Compile the browser descriptor/command boundary with the host compiler so
# CodeQL analyzes it too; emcc-only code is otherwise never traced.
analysis-web-boundary: build/revision.h
	@mkdir -p build/analysis
	$(CC) $(ALL_CPPFLAGS) -Itools/analysis-stubs $(ALL_CFLAGS) -DPLATFORM_WEB -c src/lab_web.c -o build/analysis/lab_web.o

# macOS only: render Earth offscreen with the real GLSL 330 shader through a
# CGL OpenGL context (no window) and check the pixels. Other platforms skip.
test-native-shaders: build/label_font.inc
ifeq ($(shell uname -s),Darwin)
	@mkdir -p $(TEST_DIR)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) -Wno-deprecated-declarations $(RAYLIB_CFLAGS) tests/native_shader_check.c src/render/scene_style.c src/render/image_decode.c src/render/render_scale.c src/sim/orbit.c src/sim/vec3d.c $(RAYLIB_LIBS) $(LDLIBS) -framework OpenGL -o $(TEST_DIR)/native_shader_check
	$(TEST_DIR)/native_shader_check
else
	@echo "test-native-shaders: macOS only (CGL); skipped"
endif

docs-check:
	python3 tools/check_docs_routes.py docs/dist

$(WEB_APP): $(APP_SRCS) $(SOURCE_HEADERS) build/revision.h build/label_font.inc $(RAYLIB_WEB_LIB)
	@mkdir -p $(@D)
	emcc $(ALL_CPPFLAGS) $(WEB_ALL_CFLAGS) $(RAYLIB_WEB_CFLAGS) $(APP_SRCS) $(RAYLIB_WEB_LIB) $(RAYLIB_WEB_LDFLAGS) -o $@

# Emscripten produces both files in one link. Re-link if the companion binary
# was removed, even when the JS target itself is still up to date.
$(WEB_WASM): $(WEB_APP)
	@test -f $@ || { rm -f $(WEB_APP); $(MAKE) $(WEB_APP); }

$(RAYLIB_WEB_LIB):
	$(MAKE) PLATFORM=PLATFORM_WEB -C $(RAYLIB_WEB_SRC)

$(APP): $(APP_OBJS)
	@mkdir -p $(@D)
	$(CC) $(LDFLAGS) $^ $(RAYLIB_LIBS) $(LDLIBS) -o $@

build/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(RAYLIB_CFLAGS) -MMD -MP -c $< -o $@

build/src/app/csv_export.o: build/revision.h

$(TEST_BINS): $(SOURCE_HEADERS)

$(TEST_VEC3D): tests/test_vec3d.c src/sim/vec3d.c src/sim/units.c src/render/render_scale.c
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(TEST_PHYSICS): tests/test_physics.c src/sim/vec3d.c src/sim/body.c src/sim/physics.c
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(TEST_SOLAR_SYSTEM): tests/test_solar_system.c $(SIM_SRCS)
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(TEST_SATELLITES): tests/test_satellites.c $(SIM_SRCS)
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(TEST_ORBIT_CAMERA): tests/test_orbit_camera.c src/app/orbit_camera.c src/app/orbit_camera.h
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) tests/test_orbit_camera.c src/app/orbit_camera.c $(LDLIBS) -o $@

$(TEST_BODY_TRAILS): tests/test_body_trails.c src/app/body_trails.c src/app/body_trails.h $(SIM_SRCS)
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) tests/test_body_trails.c src/app/body_trails.c $(SIM_SRCS) $(LDLIBS) -o $@

$(TEST_SIMULATION_STEP): tests/test_simulation_step.c src/app/simulation_step.c src/app/simulation_step.h src/app/body_trails.c src/app/body_trails.h $(SIM_SRCS)
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) tests/test_simulation_step.c src/app/simulation_step.c src/app/body_trails.c $(SIM_SRCS) $(LDLIBS) -o $@

$(TEST_RENDERER): tests/test_renderer.c src/render/renderer.c src/render/renderer.h src/render/render_scale.c src/render/scene_style.c src/app/body_trails.c src/app/body_trails.h $(SIM_SRCS)
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(RAYLIB_CFLAGS) tests/test_renderer.c src/render/renderer.c src/render/render_scale.c src/render/scene_style.c src/app/body_trails.c $(SIM_SRCS) $(RAYLIB_LIBS) $(LDLIBS) -o $@

$(TEST_SIMULATION_SESSION): tests/test_simulation_session.c src/app/simulation_session.c src/app/simulation_session.h src/app/simulation_step.c src/app/simulation_step.h src/app/body_trails.c src/app/body_trails.h $(SIM_SRCS)
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) tests/test_simulation_session.c src/app/simulation_session.c src/app/simulation_step.c src/app/body_trails.c $(SIM_SRCS) $(LDLIBS) -o $@

clean:
	rm -rf build

build/benchmark_simulation: tools/benchmark_simulation.c src/app/body_trails.c src/app/simulation_step.c $(SIM_SRCS) $(wildcard src/sim/*.h src/sim/*.inc src/app/*.h)
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(TEST_DIR)/test_orbit: tests/test_orbit.c src/sim/orbit.c src/sim/vec3d.c
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(TEST_DIR)/test_outer_planets: tests/test_outer_planets.c $(SIM_SRCS)
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(TEST_DIR)/test_experiment: tests/test_experiment.c src/app/simulation_session.c src/app/simulation_step.c src/app/body_trails.c $(SIM_SRCS) $(wildcard src/app/*.h)
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

build/catalog-orbits.dylib: src/sim/orbit.c src/sim/vec3d.c $(wildcard src/sim/*.h)
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) -shared -fPIC $(filter %.c,$^) -lm -o $@

$(WEB_DIR)/catalog-orbits.wasm: src/sim/orbit.c src/sim/vec3d.c $(wildcard src/sim/*.h)
	@mkdir -p $(@D)
	emcc $(ALL_CPPFLAGS) $(WEB_ALL_CFLAGS) $(filter %.c,$^) -s STANDALONE_WASM --no-entry -Wl,--export=catalog_coordinate -Wl,--export=catalog_period_days -o $@

$(TEST_DIR)/test_learning_lab: tests/test_learning_lab.c $(SIM_SRCS)
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(TEST_DIR)/test_events: tests/test_events.c $(SIM_SRCS)
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(TEST_DIR)/test_advanced_lessons: tests/test_advanced_lessons.c $(SESSION_SRCS) $(SIM_SRCS)
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(TEST_DIR)/test_comparison: tests/test_comparison.c $(LAB_SRCS) build/revision.h
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(TEST_DIR)/test_csv_export: tests/test_csv_export.c $(LAB_SRCS) build/revision.h
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(TEST_DIR)/test_input_file: tests/test_input_file.c src/app/input_file.c
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(LAB_WEB_JS): src/lab_web.c $(LAB_SRCS) $(SOURCE_HEADERS) build/revision.h
	@mkdir -p $(@D)
	emcc $(ALL_CPPFLAGS) $(WEB_ALL_CFLAGS) -DPLATFORM_WEB $(filter %.c,$^) --no-entry -s MODULARIZE=1 -s EXPORT_ES6=1 -s EXPORT_NAME=createLearningLab -s ALLOW_MEMORY_GROWTH=1 -s STACK_SIZE=1048576 -s EXPORTED_RUNTIME_METHODS=ccall,UTF8ToString -o $@

$(LAB_WEB_WASM): $(LAB_WEB_JS)
	@test -f $@ || { rm -f $(LAB_WEB_JS); $(MAKE) $(LAB_WEB_JS); }

# Cinematic renderer style math is raylib-free, so it runs with the headless suite.
build/src/render/scene_style.o: src/render/constellation_lines.inc src/render/star_catalog.inc

$(TEST_DIR)/test_scene_style: tests/test_scene_style.c src/render/scene_style.c src/sim/orbit.c src/sim/vec3d.c src/render/scene_style.h src/render/constellation_lines.inc src/render/star_catalog.inc
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@

$(TEST_DIR)/test_image_decode: tests/test_image_decode.c src/render/image_decode.c src/render/image_decode.h src/render/third_party/stb_image.h
	@mkdir -p $(@D)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(filter %.c,$^) $(LDLIBS) -o $@
