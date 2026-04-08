# simcm top-level Makefile
#
# Targets
#   all      (default) - configure and build everything supported on this host:
#              64-bit host: simcm (64-bit), simcm32 (32-bit), simcm_tests
#              32-bit host: simcm32, simcm_tests  (no 64-bit binary)
#   build64  - build only the 64-bit binary (simcm); errors on a 32-bit host
#   build32  - build only the 32-bit binary (simcm32)
#   tests    - build only the test binary (simcm_tests)
#   docs     - generate Doxygen HTML documentation into docs/doxygen/
#   pkg      - build all Arch Linux packages via makepkg (output: pkg/*.pkg.tar.*)
#   clean    - remove the build directory, symlinks, temporary files and all
#              makepkg artifacts (pkg/pkg/, pkg/src/, packages, logs, source tarball)
#
# All binaries are placed directly in build/ - no subdirectories.
#
# compile_commands.json
#   The configure step exports compile_commands.json into build/ and a symlink
#   at the project root points to it so clangd / LSP editors pick up the exact
#   compiler flags (including -I/usr/include/PCSC).  The symlink is refreshed
#   on every configure (i.e. whenever the build/ directory is (re)created).

BUILD_DIR := build

# Extract the version from the single source of truth: CMakeLists.txt
VERSION := $(shell grep -A2 'project.simcm' CMakeLists.txt | grep VERSION | tr -s ' ' | cut -d' ' -f3)

# Detect host word size: 8-byte pointer → 64-bit
HOST_BITS := $(shell getconf LONG_BIT 2>/dev/null || echo 64)

.PHONY: all build64 build32 tests docs pkg clean

# ---------------------------------------------------------------------------
# Configure step - runs once; subsequent make invocations skip it because
# $(BUILD_DIR)/CMakeCache.txt already exists.
# ---------------------------------------------------------------------------
$(BUILD_DIR)/CMakeCache.txt:
	cmake -S . -B $(BUILD_DIR) \
	      -DCMAKE_BUILD_TYPE=Release \
	      -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
	      -DBUILD_TESTS=ON
	@ln -sf $(BUILD_DIR)/compile_commands.json compile_commands.json

# ---------------------------------------------------------------------------
# all - build every target supported on this host
# ---------------------------------------------------------------------------
all: $(BUILD_DIR)/CMakeCache.txt
ifeq ($(HOST_BITS),64)
	cmake --build $(BUILD_DIR) --parallel
else
	@echo "32-bit host: skipping simcm (64-bit only)"
	cmake --build $(BUILD_DIR) --target simcm32   --parallel
	cmake --build $(BUILD_DIR) --target simcm_tests --parallel
endif

# ---------------------------------------------------------------------------
# build64 - 64-bit binary only
# ---------------------------------------------------------------------------
build64: $(BUILD_DIR)/CMakeCache.txt
ifeq ($(HOST_BITS),64)
	cmake --build $(BUILD_DIR) --target simcm --parallel
else
	$(error build64 is not supported on a 32-bit host)
endif

# ---------------------------------------------------------------------------
# build32 - 32-bit binary only
# ---------------------------------------------------------------------------
build32: $(BUILD_DIR)/CMakeCache.txt
	cmake --build $(BUILD_DIR) --target simcm32 --parallel

# ---------------------------------------------------------------------------
# tests - test binary only
# ---------------------------------------------------------------------------
tests: $(BUILD_DIR)/CMakeCache.txt
	cmake --build $(BUILD_DIR) --target simcm_tests --parallel

# ---------------------------------------------------------------------------
# clean
# ---------------------------------------------------------------------------
clean:
	rm -rf $(BUILD_DIR) .tmp/
	rm -f compile_commands.json
	rm -rf docs/doxygen
	rm -rf pkg/pkg/ pkg/src/
	rm -f pkg/*.pkg.tar.* pkg/*.src.tar.* pkg/*.log pkg/simcm-*.tar.gz

# ---------------------------------------------------------------------------
# pkg - build all Arch Linux packages via makepkg
#
# Runs makepkg inside pkg/ so that all generated artefacts (src/, pkg/,
# *.pkg.tar.*) land there, keeping the project root clean.
#
# Flags used:
#   --nodeps    - skip dependency checks (assumed satisfied in the build env)
#   --skipinteg - skip checksum verification (sha256sums=('SKIP') in PKGBUILD)
#   --force     - overwrite any previously built packages
# ---------------------------------------------------------------------------
pkg:
	tar --transform 's,^\.,simcm-$(VERSION),' \
	    --exclude='./.git' \
	    --exclude='./build*' \
	    --exclude='./pkg/src' \
	    --exclude='./pkg/pkg' \
	    --exclude='./pkg/*.pkg.tar.*' \
	    --exclude='./pkg/*.src.tar.*' \
	    --exclude='./pkg/*.log' \
	    --exclude='./pkg/simcm-*.tar.gz' \
	    --exclude='./pkg/PKGBUILD' \
	    --exclude='./pkg/README' \
	    -czf pkg/simcm-$(VERSION).tar.gz .
	sed -i "s/^pkgver=.*/pkgver=$(VERSION)/" pkg/PKGBUILD
	cd pkg && makepkg --nodeps --skipinteg --force

# ---------------------------------------------------------------------------
# docs - generate Doxygen HTML into docs/doxygen/
# ---------------------------------------------------------------------------
docs: $(BUILD_DIR)/CMakeCache.txt
	cmake --build $(BUILD_DIR) --target docs
