CXX      ?= c++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -pedantic
INCLUDES  = -Iinclude
BOOK_SRC  = src/order_book.cpp
SIM_SRC   = src/order_book.cpp src/simulator.cpp
HEADERS   = $(wildcard include/mm/*.hpp)
BUILD     = build

.PHONY: all test bench sim clean

all: $(BUILD)/ob_tests $(BUILD)/sim_tests $(BUILD)/ob_bench $(BUILD)/sim

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/ob_tests: $(BOOK_SRC) tests/test_order_book.cpp $(HEADERS) | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $(BOOK_SRC) tests/test_order_book.cpp -o $@

$(BUILD)/sim_tests: $(SIM_SRC) tests/test_simulator.cpp $(HEADERS) | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $(SIM_SRC) tests/test_simulator.cpp -o $@

$(BUILD)/ob_bench: $(BOOK_SRC) bench/bench_order_book.cpp $(HEADERS) | $(BUILD)
	$(CXX) $(CXXFLAGS) -DNDEBUG $(INCLUDES) $(BOOK_SRC) bench/bench_order_book.cpp -o $@

$(BUILD)/sim: $(SIM_SRC) apps/sim_main.cpp $(HEADERS) | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $(SIM_SRC) apps/sim_main.cpp -o $@

test: $(BUILD)/ob_tests $(BUILD)/sim_tests
	./$(BUILD)/ob_tests
	./$(BUILD)/sim_tests

bench: $(BUILD)/ob_bench
	./$(BUILD)/ob_bench 1000000

# make sim            -> seed 42, one hour
# make sim SEED=7 HORIZON=23400
SEED    ?= 42
HORIZON ?= 3600
sim: $(BUILD)/sim
	./$(BUILD)/sim $(SEED) $(HORIZON) $(BUILD)

clean:
	rm -rf $(BUILD)
