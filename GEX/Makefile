CXX      ?= c++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -pedantic
LDFLAGS  ?= -pthread
INCLUDES  = -Iinclude
LIB_SRC   = src/black_scholes.cpp src/chain.cpp src/gex.cpp
HEADERS   = include/gex/*.hpp
BUILD     = build

.PHONY: all test clean sample

all: $(BUILD)/gex $(BUILD)/gex_batch $(BUILD)/gex_tests

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/gex: $(LIB_SRC) src/main.cpp $(HEADERS) | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $(LIB_SRC) src/main.cpp -o $@

$(BUILD)/gex_batch: $(LIB_SRC) src/batch.cpp $(HEADERS) | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $(LIB_SRC) src/batch.cpp -o $@ $(LDFLAGS)

$(BUILD)/gex_tests: $(LIB_SRC) tests/test_main.cpp $(HEADERS) | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) $(LIB_SRC) tests/test_main.cpp -o $@

test: $(BUILD)/gex_tests
	./$(BUILD)/gex_tests

sample: $(BUILD)/gex
	python3 scripts/make_sample_chain.py data/sample/qqq_sample_synthetic.csv
	./$(BUILD)/gex data/sample/qqq_sample_synthetic.csv --profile $(BUILD)/profile.csv --strikes $(BUILD)/strikes.csv

clean:
	rm -rf $(BUILD)
