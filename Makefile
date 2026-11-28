# `make` builds fnv_physics.dll (clang-cl, 32-bit) and refreshes stage/ (a modlink source tree).
BUILD_TYPE ?= RelWithDebInfo
WIN   := build/win
JOBS  ?= $(shell nproc)

.PHONY: all win stage selftest clean format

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

# make selftest SCRIPT=tests/selftest/boot.txt
selftest: all
	tools/selftest.sh $(SCRIPT)

format:
	clang-format -i $(shell git ls-files --cached --others --exclude-standard 'src/*.cpp' 'src/*.h' 'tests/*.cpp')

clean:
	rm -rf build stage
