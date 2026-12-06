BUILD_DIR := build
GENERATOR := $(shell command -v ninja >/dev/null 2>&1 && echo "Ninja" || echo "Unix Makefiles")
COUNT ?= 100000
THREADS ?= $(shell nproc 2>/dev/null || echo 4)
SEED ?= 42

.PHONY: all build test bench run clean

all: build

$(BUILD_DIR)/CMakeCache.txt: CMakeLists.txt
	cmake -S . -B $(BUILD_DIR) -G "$(GENERATOR)" -DCMAKE_BUILD_TYPE=Release

build: $(BUILD_DIR)/CMakeCache.txt
	cmake --build $(BUILD_DIR) --parallel

test: build
	ctest --test-dir $(BUILD_DIR) --output-on-failure

bench: build
	./$(BUILD_DIR)/bond_engine bench --count $(COUNT) --threads 1 --seed $(SEED)
	./$(BUILD_DIR)/bond_engine bench --count $(COUNT) --threads $(THREADS) --seed $(SEED)

run: build
	./$(BUILD_DIR)/bond_engine sample --out-dir data
	./$(BUILD_DIR)/bond_engine price --market data/market.json --bonds data/bonds.json --demand data/demand.json --out data/results.json --threads $(THREADS)
	@echo "Pricing complete. Sample output written to data/results.json"

clean:
	rm -rf $(BUILD_DIR)
