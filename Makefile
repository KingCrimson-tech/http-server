CXX ?= g++
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -pthread
LDFLAGS ?= -pthread

CORE_SRCS := src/config.cpp src/http.cpp
CORE_OBJS := $(CORE_SRCS:.cpp=.o)

.PHONY: all test clean

all: http_server

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -Iinclude -c $< -o $@

http_server: $(CORE_OBJS) src/main.o
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

clean:
	rm -f $(CORE_OBJS) src/main.o http_server
