CXX ?= g++
CXXFLAGS ?= -O2

.PHONY: all test clean

all: build/pi98

build/pi98: src/main.cpp Makefile
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++98 -pedantic-errors -Wall -Wextra $(LDFLAGS) -o $@ $< $(LDLIBS)

test: build/pi98
	sh tests/smoke.sh ./build/pi98

clean:
	rm -rf build
