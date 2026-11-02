# VANTA developer commands. Run `make help`.
PRESET ?= debug
JOBS   ?= $(shell nproc)

.DEFAULT_GOAL := help
.PHONY: help configure build run test asan tsan release check memory package fuzz fuzz-run format tidy clean

help: ## Show this help
	@grep -E '^[a-z-]+:.*## ' $(MAKEFILE_LIST) | awk -F':.*## ' '{printf "  make %-10s %s\n", $$1, $$2}'
	@echo; echo "  Override preset: make build PRESET=release"

configure: ## Configure the build (PRESET=debug|release|asan|tsan)
	cmake --preset $(PRESET)

build: configure ## Build the selected preset
	cmake --build --preset $(PRESET) -j $(JOBS)

run: build ## Open the interactive interface
	./build/$(PRESET)/vanta

test: build ## Build and run tests for the selected preset
	ctest --preset $(PRESET) -j $(JOBS)

asan: ## Tests under AddressSanitizer + UBSan
	$(MAKE) test PRESET=asan

tsan: ## Tests under ThreadSanitizer
	$(MAKE) test PRESET=tsan

release: ## Optimised build
	$(MAKE) build PRESET=release

check: ## Full gate: debug + asan tests
	$(MAKE) test PRESET=debug
	$(MAKE) test PRESET=asan

MEMORY_ARGS ?=
memory: release ## Measure peak memory (MEMORY_ARGS="--size-mib 9000")
	./build/release/vanta_peak_memory $(MEMORY_ARGS)

PACKAGE_ARCH    := $(shell uname -m | sed 's/aarch64/arm64/')
PACKAGE_TRIPLET := $(if $(filter arm64,$(PACKAGE_ARCH)),arm64,x64)-linux-release

# Roda as mesmas etapas do CI. O resultado fica em dist/.
package: ## Build and verify the portable Linux package (needs Docker)
	scripts/build_linux_package.sh --triplet $(PACKAGE_TRIPLET) --platform linux-$(PACKAGE_ARCH)
	python3 scripts/build_package.py --verify dist/vanta-*-linux-$(PACKAGE_ARCH).tar.gz

fuzz: ## Build libFuzzer targets (Clang + libc++)
	cmake --preset fuzz
	cmake --build --preset fuzz -j $(JOBS)

FUZZ_TIME ?= 30
fuzz-run: fuzz ## Run every fuzz target for FUZZ_TIME seconds (default 30)
	@for t in build/fuzz/fuzz_*; do \
	  [ -x $$t ] || continue; echo "== $$t"; \
	  mkdir -p build/fuzz-corpus/$$(basename $$t); \
	  $$t -max_total_time=$(FUZZ_TIME) -max_len=4096 build/fuzz-corpus/$$(basename $$t) || exit 1; \
	done

format: ## Format sources with clang-format
	find include src apps tests fuzz benchmarks -name '*.cpp' -o -name '*.hpp' | xargs clang-format-18 -i

# Usa a base de compilação do preset fuzz: o Clang 18 só tem std::expected com a libc++.
tidy: ## Run clang-tidy over src/
	cmake --preset fuzz
	find src apps -name '*.cpp' | grep -vE 'main.cpp|console_windows.cpp' | xargs clang-tidy-18 -p build/fuzz --quiet

clean: ## Remove build outputs
	rm -rf build dist

