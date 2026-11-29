# `make` builds fnv_physics.dll (clang-cl, 32-bit) and refreshes stage/ (a modlink source tree).
BUILD_TYPE ?= RelWithDebInfo
WIN   := build/win
NATIVE := build/native
JOBS  ?= $(shell nproc)

.PHONY: all win stage selftest test clean format dist

all: win stage

$(WIN)/Makefile: CMakeLists.txt cmake/clang-cl-x86.cmake
	cmake -S . -B $(WIN) -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=$(BUILD_TYPE) \
	      -DCMAKE_TOOLCHAIN_FILE=$(CURDIR)/cmake/clang-cl-x86.cmake

# refuses while the game runs: the deployed DLL is a link into build/
win: $(WIN)/Makefile
	@tools/gamecheck.sh
	$(MAKE) -C $(WIN) -j$(JOBS) --no-print-directory

stage: win
	tools/stage.sh

# native unit tests and the save guard's own test (no game, no Wine)
$(NATIVE)/Makefile: tests/CMakeLists.txt
	cmake -S tests -B $(NATIVE) -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Debug

test: $(NATIVE)/Makefile
	$(MAKE) -C $(NATIVE) -j$(JOBS) --no-print-directory
	$(NATIVE)/sm3_test
	$(NATIVE)/patch_test
	$(NATIVE)/config_test
	mkdir -p $(NATIVE)/plots && $(NATIVE)/physics_test $(NATIVE)/plots
	bash tests/saveguard_test.sh

# the release archive in dist/ (tools/dist.sh)
dist: win
	tools/dist.sh

# make selftest SCRIPT=tests/selftest/boot.txt
selftest: all
	tools/selftest.sh $(SCRIPT)

format:
	clang-format -i $(shell git ls-files --cached --others --exclude-standard 'src/*.cpp' 'src/*.h' 'tests/*.cpp')

clean:
	rm -rf build stage dist
