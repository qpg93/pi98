CXX ?= g++
CXXFLAGS ?= -O2
STRICT_CXXFLAGS := -std=c++98 -pedantic-errors -Wall -Wextra
SOURCES := src/main.cpp src/config.cpp src/transport.cpp src/local.cpp src/skills.cpp
HEADERS := src/pi98.hpp src/local.hpp src/skills.hpp third_party/picojson/picojson.h
BUNDLE_INPUTS := $(SOURCES) $(HEADERS) third_party/picojson/LICENSE

.PHONY: all test test-integration bundle test-bundle clean

all: build/pi98

build/pi98: $(SOURCES) $(HEADERS) Makefile
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(STRICT_CXXFLAGS) $(LDFLAGS) -o $@ $(SOURCES) $(LDLIBS)

test: build/pi98
	sh tests/smoke.sh ./build/pi98

test-integration: build/pi98
	python3 tests/integration.py ./build/pi98

bundle:
	python3 tools/make_bundle.py --output dist/pi98-source.sh --version "$(VERSION)" \
		--cxxflags "-O2 $(STRICT_CXXFLAGS)" $(BUNDLE_INPUTS)

test-bundle: bundle
	CXX="$(CXX)" sh tests/bundle.sh dist/pi98-source.sh

clean:
	rm -rf build dist
