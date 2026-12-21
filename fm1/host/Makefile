# Host (Linux/macOS) tests for the FM-1 port.
#   make            build everything
#   make test       math test, module test, render both engines, compare
#   make sanitize   render the port with UBSan/ASan
# Needs: cc, c++, python3 + numpy, and
#   git submodule update --init lib/DaisySP lib/fm1_open
# Outputs WAVs (port + reference) and LCD screenshots (.ppm) in $(OUT).

ROOT      := ../..
DSP       := ../dsp
DAISYSP   := $(ROOT)/lib/DaisySP/Source
BUILD     ?= build
OUT       ?= $(BUILD)/wav

CFLAGS    ?= -O2 -g
WARN      := -Wall -Wextra -Wdouble-promotion -Wfloat-conversion
CPPFLAGS  := -DFM1_HOST_TEST -I$(DSP) -I.

PORT_SRC  := $(DSP)/audrey_engine.c $(DSP)/audrey_synth.c
REF_SRC   := reference/ref_render.cpp reference/sdram_alloc_host.cpp \
             $(ROOT)/Source/FeedbackSynthEngine.cpp $(ROOT)/Source/KarplusString.cpp \
             $(ROOT)/Source/BiquadFilters.cpp \
             $(DAISYSP)/Effects/reverbsc.cpp $(DAISYSP)/Effects/overdrive.cpp \
             $(DAISYSP)/Filters/tone.cpp $(DAISYSP)/Utility/dcblock.cpp \
             $(DAISYSP)/Dynamics/crossfade.cpp $(DAISYSP)/Dynamics/limiter.cpp

all: $(BUILD)/test_math $(BUILD)/test_modules $(BUILD)/render_wav $(BUILD)/ref_render $(BUILD)/ui_sim $(BUILD)/test_gate

$(BUILD):
	mkdir -p $(BUILD) $(OUT)

$(BUILD)/test_math: test_math.c $(DSP)/audrey_math.h | $(BUILD)
	$(CC) -std=c11 $(CFLAGS) $(WARN) $(CPPFLAGS) $< -lm -o $@

$(BUILD)/render_wav: render_wav.c $(PORT_SRC) $(wildcard $(DSP)/*.h) presets.h | $(BUILD)
	$(CC) -std=c11 $(CFLAGS) $(WARN) $(CPPFLAGS) render_wav.c $(PORT_SRC) -lm -o $@

# Prototype variant: 2-tap linear reverb comb read (see audrey_engine.c).
# Not in `all`: built explicitly when quantifying the variant.
$(BUILD)/render_wav_rvlin: render_wav.c $(PORT_SRC) $(wildcard $(DSP)/*.h) presets.h | $(BUILD)
	$(CC) -std=c11 $(CFLAGS) $(WARN) $(CPPFLAGS) -DAUDREY_RV_LINEAR2TAP render_wav.c $(PORT_SRC) -lm -o $@

$(BUILD)/render_wav_san: render_wav.c $(PORT_SRC) $(wildcard $(DSP)/*.h) presets.h | $(BUILD)
	$(CC) -std=c11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all $(CPPFLAGS) \
	    render_wav.c $(PORT_SRC) -lm -o $@

FM1       := $(ROOT)/lib/fm1_open
UI_INC    := -I../app -I$(FM1)/app -I$(FM1)/app/synth -I$(FM1)/sdk/include -I$(FM1)/sdk/config

# Panel UI (fm1/app/screen.c) against a mock SDK; needs lib/fm1_open headers.
$(BUILD)/ui_sim: ui_sim.c ../app/screen.c ../app/audrey_render.c $(PORT_SRC) $(wildcard $(DSP)/*.h) | $(BUILD)
	$(CC) -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
	    $(CPPFLAGS) $(UI_INC) ui_sim.c ../app/screen.c ../app/audrey_render.c $(PORT_SRC) -lm -o $@

MOD_REF   := $(ROOT)/Source/KarplusString.cpp $(ROOT)/Source/BiquadFilters.cpp \
             $(DAISYSP)/Effects/reverbsc.cpp $(DAISYSP)/Filters/tone.cpp \
             $(DAISYSP)/Utility/dcblock.cpp $(DAISYSP)/Dynamics/crossfade.cpp

$(BUILD)/module_port.o: module_port.c $(PORT_SRC) $(wildcard $(DSP)/*.h) | $(BUILD)
	$(CC) -std=c11 $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(BUILD)/test_gate: test_gate.c $(PORT_SRC) $(wildcard $(DSP)/*.h) | $(BUILD)
	$(CC) -std=c11 $(CFLAGS) $(WARN) $(CPPFLAGS) test_gate.c $(PORT_SRC) -lm -o $@

$(BUILD)/test_modules: test_modules.cpp $(BUILD)/module_port.o $(MOD_REF)
	$(CXX) -std=c++17 $(CFLAGS) -w -I$(ROOT)/Source -I$(DAISYSP) -I$(DAISYSP)/Utility $< $(BUILD)/module_port.o $(MOD_REF) -lm -o $@

$(BUILD)/ref_render: $(REF_SRC) presets.h | $(BUILD)
	$(CXX) -std=c++17 $(CFLAGS) -w $(CPPFLAGS) -I$(ROOT)/Source -I$(DAISYSP) -I$(DAISYSP)/Utility $(REF_SRC) -lm -o $@

test: all
	mkdir -p $(OUT)
	$(BUILD)/test_gate
	$(BUILD)/test_math
	$(BUILD)/test_modules
	$(BUILD)/render_wav $(OUT)
	$(BUILD)/ref_render $(OUT)
	python3 compare.py $(OUT)
	$(BUILD)/ui_sim $(OUT)

sanitize: $(BUILD)/render_wav_san
	mkdir -p $(OUT)
	$(BUILD)/render_wav_san $(OUT)

clean:
	rm -rf $(BUILD)

.PHONY: all test sanitize clean
