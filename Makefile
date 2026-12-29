# Psychic: a CLAP generative synthesizer for the Akai MPC Sample (64-bit ARM Linux, Cortex-A55).
# Build inside a Linux arm64 image with ./build.sh, which runs `make all test`.
#   make            build/Psychic.clap
#   make test       the tests against the built plug-in (tests/host.cpp) and the sound's fingerprint
#                   (tests/fingerprint.cpp: the output to the bit, against tests/fingerprint.txt)
#   make bench      build/bench: renders a busy pattern; tools/bench.sh counts its instructions
#   make sanitize   the host tests against a build with AddressSanitizer and UBSan
# The SP-16 edition (32-bit ARM Linux, Cortex-A9), built with PSYCHIC_IMAGE=sp16-toolchain:gcc11-egl ./build.sh:
#   make sp16             build/Psychic-sp16.clap
#   make sp16-test        its glibc check, the SP-16 page's tests (tests/sp16.cpp), the host tests and the
#                         fingerprint against tests/fingerprint-sp16.txt, all under qemu-arm
#   make sp16-preview     an arm64 Linux copy for the DriftOS desktop preview
CXX ?= g++
OUT := build
WARN := -Wall -Wextra -Werror
# The MPC's cores. -ffp-contract=fast lets the compiler fuse multiply-adds; nothing here relies on IEEE errno,
# traps or exceptions.
OPT := -O3 -mcpu=cortex-a55 -ffp-contract=fast -fno-math-errno -fno-trapping-math
CXXFLAGS := -std=c++17 $(OPT) $(WARN) -fno-exceptions -fno-rtti -fvisibility=hidden -fPIC -Ithird_party/clap/include -Isrc
# Only clap_entry is exported; libstdc++ and libgcc are linked in so the MPC needs nothing beyond libc and libm. -s
# leaves out the symbol table (the code is the same; the exported clap_entry stays).
LDFLAGS := -shared -s -static-libgcc -static-libstdc++ -Wl,--gc-sections -Wl,-z,now -Wl,-O1 -Wl,--version-script=src/exports.map

SOURCES := src/psychic.cpp src/screen.cpp
HEADERS := $(wildcard src/*.h src/ui/*.h)

.PHONY: all test bench clean fingerprint-update sanitize
all: $(OUT)/Psychic.clap

$(OUT)/Psychic.clap: $(SOURCES) $(HEADERS) src/exports.map Makefile
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) $(SOURCES) $(LDFLAGS) -o $@

$(OUT)/host: tests/host.cpp tests/wav.h src/melodee_screen.h src/sample_screen.h src/ui/font.h src/ui/sp16_layout.h src/engine.h src/params.h Makefile
	@mkdir -p $(OUT)
	$(CXX) -std=c++17 -O2 $(WARN) -Ithird_party/clap/include tests/host.cpp -ldl -pthread -o $@

$(OUT)/fingerprint: tests/fingerprint.cpp tests/fingerprint_scenarios.h Makefile
	@mkdir -p $(OUT)
	$(CXX) -std=c++17 -O2 $(WARN) -Ithird_party/clap/include tests/fingerprint.cpp -ldl -o $@

test: $(OUT)/Psychic.clap $(OUT)/host $(OUT)/fingerprint
	$(OUT)/host $(OUT)/Psychic.clap $(OUT)
	$(OUT)/fingerprint $(OUT)/Psychic.clap tests/fingerprint.txt > /dev/null

# The sound's hashes after a change meant to change the sound (see tests/fingerprint.cpp).
fingerprint-update: $(OUT)/Psychic.clap $(OUT)/fingerprint
	$(OUT)/fingerprint $(OUT)/Psychic.clap > tests/fingerprint.txt

$(OUT)/bench: tests/bench.cpp $(SOURCES) $(HEADERS) Makefile
	@mkdir -p $(OUT)
	$(CXX) -std=c++17 $(OPT) $(WARN) -g -Ithird_party/clap/include -Isrc tests/bench.cpp src/screen.cpp -o $@

bench: $(OUT)/bench

SAN := -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g -O1
sanitize: $(SOURCES) $(HEADERS) tests/host.cpp tests/wav.h src/melodee_screen.h Makefile
	@mkdir -p $(OUT)/san
	$(CXX) -std=c++17 $(SAN) -mcpu=cortex-a55 $(WARN) -fPIC -shared -Ithird_party/clap/include -Isrc $(SOURCES) -o $(OUT)/san/Psychic.clap
	$(CXX) -std=c++17 $(SAN) $(WARN) -Ithird_party/clap/include tests/host.cpp -ldl -pthread -o $(OUT)/san/host
	$(OUT)/san/host $(OUT)/san/Psychic.clap $(OUT)/san

clean:
	rm -rf $(OUT)

# SP-16 -----------------------------------------------------------------------------------------------------------
# The same engine and parameters; PSYCHIC_SP16 adds the SP-16 page (src/screen_sp16.cpp), its remote-control pages
# and its timer. Nothing above changes with it.
SP16_CXX ?= arm-linux-gnueabi-g++
SP16_OPT := -O3 -march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=softfp -ffp-contract=fast -fno-math-errno -fno-trapping-math
SP16_FLAGS := -DPSYCHIC_SP16 -DPSYCHIC_VERSION='"0.3.3-sp16.3"' -Ithird_party/sp16plugins
SP16_SOURCES := $(SOURCES) src/screen_sp16.cpp
SP16_HEADERS := $(HEADERS) $(wildcard third_party/sp16plugins/sixteen/*.h)
SP16_RUN ?= qemu-arm -cpu cortex-a9 -L /opt/sp16/sysroot
SP16_TEST_FLAGS := -std=c++17 -O2 $(WARN) -Wno-psabi -Ithird_party/clap/include -Ithird_party/sp16plugins

.PHONY: sp16 sp16-preview sp16-test sp16-sanitize sp16-fingerprint-update
sp16: $(OUT)/Psychic-sp16.clap
sp16-preview: $(OUT)/preview/data/driftos/Plugins/Psychic.clap

$(OUT)/Psychic-sp16.clap: $(SP16_SOURCES) $(SP16_HEADERS) src/exports.map Makefile
	@mkdir -p $(OUT)
	$(SP16_CXX) $(subst $(OPT),$(SP16_OPT),$(CXXFLAGS)) $(SP16_FLAGS) $(SP16_SOURCES) $(LDFLAGS) -o $@

# Share the desktop host’s C++ runtime so unloading the preview also releases its resources.
$(OUT)/preview/data/driftos/Plugins/Psychic.clap: $(SP16_SOURCES) $(SP16_HEADERS) src/exports.map Makefile
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(SP16_FLAGS) $(SP16_SOURCES) $(filter-out -static-libgcc -static-libstdc++,$(LDFLAGS)) -o $@

$(OUT)/sp16/host: tests/host.cpp tests/wav.h src/melodee_screen.h src/ui/font.h src/ui/sp16_layout.h src/engine.h src/params.h Makefile
	@mkdir -p $(@D)
	$(SP16_CXX) $(SP16_TEST_FLAGS) tests/host.cpp -static-libstdc++ -static-libgcc -ldl -pthread -o $@

$(OUT)/sp16/sp16: tests/sp16.cpp tests/png.h src/params.h src/ui/sp16_layout.h $(wildcard third_party/sp16plugins/sixteen/*.h) Makefile
	@mkdir -p $(@D)
	$(SP16_CXX) $(SP16_TEST_FLAGS) -Isrc tests/sp16.cpp -static-libstdc++ -static-libgcc -ldl -o $@

$(OUT)/sp16/fingerprint: tests/fingerprint.cpp tests/fingerprint_scenarios.h Makefile
	@mkdir -p $(@D)
	$(SP16_CXX) $(SP16_TEST_FLAGS) tests/fingerprint.cpp -static-libstdc++ -static-libgcc -ldl -o $@

# The inline fmax, fmin, rint and floor of the ARM build (src/engine.h) against libm, built as the plug-in is.
$(OUT)/sp16/math: tests/sp16-math.cpp src/engine.h src/params.h Makefile
	@mkdir -p $(@D)
	$(SP16_CXX) -std=c++17 $(SP16_OPT) $(WARN) -Wno-psabi tests/sp16-math.cpp -static-libstdc++ -static-libgcc -o $@

sp16-test: sp16 $(OUT)/sp16/sp16 $(OUT)/sp16/host $(OUT)/sp16/fingerprint $(OUT)/sp16/math
	sp16-check-glibc $(OUT)/Psychic-sp16.clap
	$(SP16_RUN) $(OUT)/sp16/math
	$(SP16_RUN) $(OUT)/sp16/sp16 $(OUT)/Psychic-sp16.clap $(OUT)/sp16
	$(SP16_RUN) $(OUT)/sp16/host $(OUT)/Psychic-sp16.clap $(OUT)/sp16
	$(SP16_RUN) $(OUT)/sp16/fingerprint $(OUT)/Psychic-sp16.clap tests/fingerprint-sp16.txt > $(OUT)/sp16/fingerprint.log

sp16-sanitize: $(SP16_SOURCES) $(SP16_HEADERS) tests/sp16.cpp tests/png.h tests/host.cpp tests/wav.h src/melodee_screen.h Makefile
	@mkdir -p $(OUT)/sp16-san
	$(CXX) -std=c++17 $(SAN) $(WARN) -fPIC -shared -Ithird_party/clap/include -Isrc $(SP16_FLAGS) $(SP16_SOURCES) -o $(OUT)/sp16-san/Psychic-sp16.clap
	$(CXX) -std=c++17 $(SAN) $(WARN) -Ithird_party/clap/include -Ithird_party/sp16plugins -Isrc tests/sp16.cpp -ldl -o $(OUT)/sp16-san/sp16
	$(CXX) -std=c++17 $(SAN) $(WARN) -Ithird_party/clap/include tests/host.cpp -ldl -pthread -o $(OUT)/sp16-san/host
	$(OUT)/sp16-san/sp16 $(OUT)/sp16-san/Psychic-sp16.clap $(OUT)/sp16-san
	$(OUT)/sp16-san/host $(OUT)/sp16-san/Psychic-sp16.clap $(OUT)/sp16-san

# The SP-16 build's own hashes: its 32-bit float code rounds differently from the MPC's, so it has its own list.
sp16-fingerprint-update: sp16 $(OUT)/sp16/fingerprint
	$(SP16_RUN) $(OUT)/sp16/fingerprint $(OUT)/Psychic-sp16.clap > tests/fingerprint-sp16.txt
