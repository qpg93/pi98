CXX ?= g++
CXXFLAGS ?= -O2
STRICT_CXXFLAGS := -std=c++98 -pedantic-errors -Wall -Wextra
PLATFORM_CPPFLAGS := -D_FILE_OFFSET_BITS=64
SOURCES := src/main.cpp src/startup.cpp src/encoding.cpp src/permissions.cpp src/render.cpp src/help.cpp src/project.cpp src/context.cpp src/sessions.cpp src/scope.cpp src/terminal.cpp src/editor.cpp src/config.cpp src/transport.cpp src/stream.cpp src/local.cpp src/read_page.cpp src/skills.cpp src/agent.cpp src/diff.cpp src/files.cpp src/search.cpp src/shell.cpp src/logs.cpp
HEADERS := src/pi98.hpp src/startup.hpp src/encoding.hpp src/render.hpp src/live.hpp src/project.hpp src/context.hpp src/sessions.hpp src/terminal.hpp src/editor.hpp src/stream.hpp src/local.hpp src/skills.hpp src/tools.hpp third_party/picojson/picojson.h
PLATFORM_LIBS := -lrt
BUNDLE_INPUTS := LICENSE third_party/picojson/LICENSE $(SOURCES) $(HEADERS)

.PHONY: all test test-integration bundle test-bundle clean

all: build/pi98

build/pi98: $(SOURCES) $(HEADERS) Makefile
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(PLATFORM_CPPFLAGS) $(CXXFLAGS) $(STRICT_CXXFLAGS) $(LDFLAGS) -o $@ $(SOURCES) $(LDLIBS) $(PLATFORM_LIBS)

test: build/pi98
	sh tests/smoke.sh ./build/pi98

test-integration: build/pi98
	python3 tests/integration.py ./build/pi98
	python3 tests/test_tools.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_read.py ./build/pi98
	python3 tests/test_model.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_stream.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_terminal.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_search.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_context.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_sessions.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_project.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_live.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_render.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_permissions.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_encoding.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_startup.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_workflow.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_engineering.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_reliability.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_completion.py ./build/pi98
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_legacy.py ./build/pi98

bundle:
	python3 tools/make_bundle.py --output dist/pi98-source.sh --version "$(VERSION)" \
		--cxxflags "$(PLATFORM_CPPFLAGS) -O2 $(STRICT_CXXFLAGS)" --ldflags="$(PLATFORM_LIBS)" $(BUNDLE_INPUTS)

test-bundle: bundle
	CXX="$(CXX)" sh tests/bundle.sh dist/pi98-source.sh

clean:
	rm -rf build dist
