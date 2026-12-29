CXX      ?= g++
CXXFLAGS ?= -O2 -g
WARNINGS := -std=c++17 -Wall -Wextra -Wpedantic -Werror
SANITIZE := -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
PYTHON   ?= python3
PORT     ?= 8000

LIB_SRCS := $(filter-out src/main.cpp,$(wildcard src/*.cpp))
LIB_OBJS := $(LIB_SRCS:%.cpp=build/release/%.o)
ASAN_OBJS := $(LIB_SRCS:%.cpp=build/asan/%.o)

.PHONY: all test test-unit test-integration test-asan test-asan-unit \
        test-asan-integration web clean

all: exprc

exprc: $(LIB_OBJS) build/release/src/main.o
	$(CXX) $(LDFLAGS) -o $@ $^

build/unit_tests: $(LIB_OBJS) build/release/tests/unit_tests.o
	$(CXX) $(LDFLAGS) -o $@ $^

build/asan/unit_tests: $(ASAN_OBJS) build/asan/tests/unit_tests.o
	$(CXX) $(SANITIZE) $(LDFLAGS) -o $@ $^

build/asan/exprc: $(ASAN_OBJS) build/asan/src/main.o
	$(CXX) $(SANITIZE) $(LDFLAGS) -o $@ $^

build/release/%.o: %.cpp
	@mkdir -p $(@D)
	$(CXX) $(WARNINGS) $(CXXFLAGS) -Isrc -MMD -MP -c -o $@ $<

build/asan/%.o: %.cpp
	@mkdir -p $(@D)
	$(CXX) $(WARNINGS) $(SANITIZE) -O1 -g -Isrc -MMD -MP -c -o $@ $<

test: test-unit test-integration

test-unit: build/unit_tests
	./build/unit_tests

# CLI and web server, end to end.
test-integration: exprc
	EXPRC=./exprc $(PYTHON) -B tests/integration_tests.py

# Both suites again with AddressSanitizer and UndefinedBehaviorSanitizer.
test-asan: test-asan-unit test-asan-integration

test-asan-unit: build/asan/unit_tests
	./build/asan/unit_tests

test-asan-integration: build/asan/exprc
	EXPRC=./build/asan/exprc $(PYTHON) -B tests/integration_tests.py

web: exprc
	$(PYTHON) web/server.py --port $(PORT)

clean:
	rm -rf build exprc

-include $(wildcard build/*/src/*.d build/*/tests/*.d)
