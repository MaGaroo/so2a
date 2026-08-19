CXX ?= c++
CXXFLAGS ?= -O2 -g
CPPFLAGS ?=
WARNINGS := -Wall -Wextra -Wpedantic -Wconversion -Wshadow
STD := -std=c++17

SOURCES := $(wildcard src/*.cpp)
OBJECTS := $(SOURCES:src/%.cpp=build/%.o)
TARGET := build/so2a

.PHONY: all clean test install

all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(CXX) $(CXXFLAGS) $(OBJECTS) -o $@

build/%.o: src/%.cpp
	@mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(WARNINGS) $(STD) -Isrc -c $< -o $@

test: $(TARGET)
	python3 tests/run_tests.py $(abspath $(TARGET))

install: $(TARGET)
	install -Dm755 $(TARGET) $(DESTDIR)/usr/local/bin/so2a

clean:
	rm -rf build
