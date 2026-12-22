.DEFAULT_GOAL := help

FAUST ?= faust
FAUSTRS ?= faust-rs
FAUSTPROBE ?= ../faust-rs/target/release/faustprobe
PYTHON ?= python3
CXX ?= c++
PORT ?= 8090
# A checkout of https://github.com/georgi/fablesynth (reference/fablesynth/
# UPSTREAM_COMMIT), only for render-ref and compare: the engine's sources need
# headers of the whole tree.
FABLESYNTH_DIR ?=

.PHONY: help check check-extremes check-jumps check-reinit check-long check-sr check-precision check-robust params tables fir render-ref compare fx-compare web-compare web-test web web-serve pages juce-export juce juce-run juce-snapshot juce-compare cpp clean

help:
	@printf '%s\n' \
	  'FableSynth WT-1 — Faust port of georgi/fablesynth' \
	  '' \
	  '  make check        Compile dsp/ with faust-rs, run faustprobe on the voice' \
	  '  make check-robust check-extremes, check-jumps, check-reinit, check-long, check-sr and check-precision (faustcheck, about 1 h 15)' \
	  '  make check-extremes  controls at their bounds, all and one by one, 44.1 and 192 kHz' \
	  '  make check-jumps     controls jumping between their bounds (the voice'"'"'s all together)' \
	  '  make check-reinit    a second init(), same rate and rate change: equal to a fresh instance' \
	  '  make check-long      2 min at 192 kHz, -single against -double: subnormals, growth, drift' \
	  '  make check-sr        the same sound at 44.1, 96 and 192 kHz: spectrum, level, onset, decay' \
	  '  make check-precision -single against -double, 44.1 to 192 kHz: non-finite, level gap' \
	  '  make params       Regenerate dsp/params.lib and presets/factory.json from reference/' \
	  '  make tables       Regenerate dsp/tables.lib (the six factory wavetables, the sub square)' \
	  '  make fir          Regenerate dsp/fxfir.lib (the half-band filters of the drive)' \
	  '  make render-ref   Build build/render_ref, the original engine (needs FABLESYNTH_DIR)' \
	  '  make compare      Every factory preset, Faust against the original (build/compare.json)' \
	  '  make fx-compare   The effect chain alone, sample by sample against the original' \
	  '  make web-compare  The web engine (WASM in Node) against the original' \
	  '  make web-test     The page'"'"'s load meter, in simulated time (Node)' \
	  '  make web          Compile the WebAssembly modules with faust-rs' \
	  '  make web-serve    Serve the web version at http://127.0.0.1:$(PORT)/web/' \
	  '  make pages        Rebuild web/dsp and commit web/ to the gh-pages branch (then git push origin gh-pages)' \
	  '  make juce-export  Export the plugin with faust2juce to generated/juce/fablesynth' \
	  '  make juce         Build the AU/VST3/standalone plugin with the custom editor' \
	  '  make juce-run     Build and open the standalone application' \
	  '  make cpp          Export the voice and the effect as C++ to generated/' \
	  '  make clean        Remove build/, generated/ and test-results/' \
	  '' \
	  'Variables: FAUST=$(FAUST) FAUSTRS=$(FAUSTRS) FAUSTPROBE=$(FAUSTPROBE) PORT=$(PORT)' \
	  '  FAUSTCHECK_ARGS (check-*: options of python -m faustcheck, as --faustprobe PATH)' \
	  '  FABLESYNTH_DIR=$(FABLESYNTH_DIR) JUCE_DIR=$(JUCE_DIR)'

# faust-rs only: the voice and the effect use ondemand, which the C++ Faust
# compiler does not have; --timeout 0, the voice takes longer than the default.
check:
	"$(FAUSTRS)" --timeout 0 dsp/fablesynth.dsp -o /dev/null
	"$(FAUSTRS)" --timeout 0 dsp/effect.dsp -o /dev/null
	"$(FAUSTRS)" --timeout 0 dsp/effect_web.dsp -o /dev/null
	"$(FAUSTPROBE)" --double -I dsp -n 48000 --nvoices 1 --note 60:100@0..24000 --quiet --fail-above 4 dsp/fablesynth.dsp

# The port checked as a Faust program by faustcheck (pip install faustcheck,
# 0.4 or later): faustcheck.json lists the cases, tests/*-baseline.json the
# accepted deviations with their reasons. faust-rs's faustprobe ($(FAUSTPROBE))
# renders, faust-rs lists the controls: the voice uses ondemand.
FAUSTCHECK ?= $(PYTHON) -m faustcheck
FAUSTCHECK_ARGS ?= --faustprobe $(FAUSTPROBE)

check-extremes check-jumps check-reinit check-long check-sr check-precision:
	mkdir -p test-results
	$(FAUSTCHECK) $(@:check-%=%) faustcheck.json --json test-results/$(@:check-%=%).json $(FAUSTCHECK_ARGS)

check-robust: check-extremes check-jumps check-reinit check-long check-sr check-precision

build/dump_params: tools/dump_params.cpp reference/fablesynth/dsp/Params.cpp reference/fablesynth/dsp/Presets.cpp
	mkdir -p build
	$(CXX) -std=c++20 -O1 -Ireference/fablesynth/dsp $< reference/fablesynth/dsp/Params.cpp reference/fablesynth/dsp/Presets.cpp -o $@

params: build/dump_params
	build/dump_params > presets/params-reference.json
	$(PYTHON) scripts/gen_params.py presets/params-reference.json dsp/params.lib presets/factory.json
	cp presets/params-reference.json web/fablesynth-params.json

tables:
	$(PYTHON) scripts/gen_tables.py dsp/tables.lib --preview web/wavetables.json

fir:
	$(PYTHON) scripts/gen_fx_fir.py dsp/fxfir.lib

REF_SRC = Engine.cpp Fx.cpp Params.cpp Presets.cpp Wavetables.cpp UserTables.cpp

render-ref: build/render_ref

build/render_ref: tools/render_ref.cpp
	@test -n "$(FABLESYNTH_DIR)" || { echo "set FABLESYNTH_DIR to a checkout of georgi/fablesynth" >&2; exit 1; }
	mkdir -p build
	$(CXX) -std=c++20 -O2 -I"$(FABLESYNTH_DIR)/juce/source/dsp" $< \
	  $(addprefix "$(FABLESYNTH_DIR)/juce/source/dsp/",$(REF_SRC)) -o $@

compare: build/render_ref
	FAUSTPROBE="$(FAUSTPROBE)" $(PYTHON) scripts/compare.py --json build/compare.json

fx-compare: build/render_ref
	FAUSTPROBE="$(FAUSTPROBE)" $(PYTHON) scripts/fx_compare.py --json build/fx_compare.json

web-compare: build/render_ref web
	FAUSTPROBE="$(FAUSTPROBE)" $(PYTHON) scripts/web_compare.py --json build/web_compare.json

web-test:
	node --test tests/load-meter.test.mjs

# The WebAssembly modules: the voice (polyphony is the page's, web/fablesynth-engine.js)
# and the effect chain. faust-rs keys the metadata of an imported library by its
# absolute path: strip the checkout's location so the published JSON does not carry it.
web: web/dsp/voice.wasm web/dsp/effect.wasm

web/dsp/voice.wasm: dsp/fablesynth.dsp dsp/params.lib dsp/tables.lib
	mkdir -p web/dsp
	"$(FAUSTRS)" -lang wasm -single --timeout 0 dsp/fablesynth.dsp -o $@
	sed -i.bak 's|$(CURDIR)/dsp/||g' web/dsp/voice.json && rm -f web/dsp/voice.json.bak

# The page's effect takes the per-sample math of fastmath.lib (FASTMATH in
# dsp/fablefx.lib): dsp/effect_web.dsp, not dsp/effect.dsp.
web/dsp/effect.wasm: dsp/effect_web.dsp dsp/effect.dsp dsp/fablefx.lib dsp/fxfir.lib dsp/params.lib
	mkdir -p web/dsp
	"$(FAUSTRS)" -lang wasm -single --timeout 0 dsp/effect_web.dsp -o $@
	sed -i.bak 's|$(CURDIR)/dsp/||g' web/dsp/effect.json && rm -f web/dsp/effect.json.bak

web-serve: web
	$(PYTHON) -I scripts/web_serve.py $(PORT)

pages:
	$(MAKE) -B web
	sh scripts/publish_pages.sh

cpp:
	mkdir -p generated
	"$(FAUSTRS)" --timeout 0 -lang cpp dsp/fablesynth.dsp -o generated/fablesynth.cpp
	"$(FAUSTRS)" --timeout 0 -lang cpp dsp/effect.dsp -o generated/effect.cpp

clean:
	rm -rf build generated test-results juce/build

# JUCE: the voice and the effect as bare C++ classes from faust-rs (the voice
# needs it, for ondemand), the controls and presets as FableData.h; the
# polyphony and the editor are juce/Source. JUCE_DIR: a local JUCE checkout
# (JUCE 8; 7.0.9 no longer builds with the macOS 15+ SDKs), else CMake
# downloads JUCE 8.0.10.
JUCE_DIR ?=
FAUST_ARCH_DIR ?= $(shell "$(FAUST)" --archdir 2>/dev/null || echo /usr/local/share/faust)
FAUST_INC_DIR ?= $(shell "$(FAUST)" --includedir 2>/dev/null || echo /usr/local/include)
JUCE_BUILD = juce/build
JUCE_APP = $(JUCE_BUILD)/FableSynth_artefacts/Release/Standalone/FableSynth WT-1.app
JUCE_SNAPSHOT = $(JUCE_BUILD)/FableSnapshot_artefacts/Release/FableSnapshot
FAUSTRS_CPP = "$(FAUSTRS)" -lang cpp -i --timeout 0 -A "$(FAUST_ARCH_DIR)" -I "$(FAUST_INC_DIR)" -a juce/arch/faust-class.cpp -I dsp

juce-export: generated/juce/FableVoice.h generated/juce/FableEffect.h generated/juce/FableData.h

generated/juce/FableVoice.h: dsp/fablesynth.dsp dsp/params.lib dsp/tables.lib juce/arch/faust-class.cpp
	mkdir -p generated/juce
	$(FAUSTRS_CPP) -cn FableVoice dsp/fablesynth.dsp -o $@

generated/juce/FableEffect.h: dsp/effect.dsp dsp/fablefx.lib dsp/fxfir.lib dsp/params.lib juce/arch/faust-class.cpp
	mkdir -p generated/juce
	$(FAUSTRS_CPP) -cn FableEffect dsp/effect.dsp -o $@

generated/juce/FableData.h: scripts/gen_juce.py web/fablesynth-params.json web/wavetables.json presets/factory.json
	mkdir -p generated/juce
	$(PYTHON) scripts/gen_juce.py $@

juce: juce-export
	cmake -S juce -B $(JUCE_BUILD) -DCMAKE_BUILD_TYPE=Release $(if $(JUCE_DIR),-DJUCE_DIR="$(JUCE_DIR)")
	cmake --build $(JUCE_BUILD) --config Release --parallel --target FableSynth_All

juce-run: juce
	open "$(JUCE_APP)"

# Offscreen check of the plugin, then the plugin against the engine alone.
juce-snapshot: juce-export build/engine-render
	cmake -S juce -B $(JUCE_BUILD) -DCMAKE_BUILD_TYPE=Release $(if $(JUCE_DIR),-DJUCE_DIR="$(JUCE_DIR)")
	cmake --build $(JUCE_BUILD) --config Release --parallel --target FableSnapshot
	"$(JUCE_SNAPSHOT)" build/snapshot
	build/engine-render build/engine > /dev/null
	$(PYTHON) scripts/juce_compare.py build/snapshot/render build/engine

# The plugin's engine without JUCE, against the web engine (WASM in Node).
build/engine-render: juce/tools/EngineRender.cpp juce/Source/FableEngine.h juce-export
	mkdir -p build
	$(CXX) -std=c++17 -O3 -Wno-unused-parameter -I generated/juce -I juce/Source $< -o $@

juce-compare: build/engine-render web
	build/engine-render build/engine > /dev/null
	node tests/web-render.mjs build/web-render > /dev/null
	$(PYTHON) scripts/juce_compare.py build/engine build/web-render
