CXX ?= g++
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -pthread
LDFLAGS ?= -pthread

CORE_SRCS := src/config.cpp src/http.cpp src/parser.cpp src/router.cpp src/server.cpp
CORE_OBJS := $(CORE_SRCS:.cpp=.o)

.PHONY: all test clean

all: http_server http_tests

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -Iinclude -c $< -o $@

http_server: $(CORE_OBJS) src/main.o
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

http_tests: $(CORE_OBJS) tests/test_http.o
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

test: http_tests
	./http_tests

clean:
	rm -f $(CORE_OBJS) src/main.o tests/test_http.o http_server http_tests
