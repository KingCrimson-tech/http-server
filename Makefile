CXX ?= g++
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -pthread
LDFLAGS ?= -pthread

SANITIZE ?= 0
ifeq ($(SANITIZE),1)
CXXFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer -g
LDFLAGS += -fsanitize=address,undefined
endif

CORE_SRCS := src/config.cpp src/http.cpp src/parser.cpp src/router.cpp src/server.cpp
CORE_OBJS := $(CORE_SRCS:.cpp=.o)
ALL_OBJS := $(CORE_OBJS) src/main.o tests/test_http.o tests/test_integration.o

.PHONY: all test clean

all: http_server http_tests http_integration_tests

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -MMD -MP -Iinclude -c $< -o $@

-include $(ALL_OBJS:.o=.d)

http_server: $(CORE_OBJS) src/main.o
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

http_tests: $(CORE_OBJS) tests/test_http.o
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

http_integration_tests: $(CORE_OBJS) tests/test_integration.o
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

test: http_tests http_integration_tests
	./http_tests
	./http_integration_tests

clean:
	rm -f $(ALL_OBJS) $(ALL_OBJS:.o=.d) \
	      http_server http_tests http_integration_tests
