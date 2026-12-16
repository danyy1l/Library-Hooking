CC=gcc
BUILD=build

CPPFLAGS= -Iinclude
WARN=-Wall -Wextra -std=gnu11

SO_CFLAGS=$(WARN) -O2 -fPIC -pthread
SO_LDFLAGS=-shared -pthread
SO_LDLIBS=-ldl

TEST_CFLAGS=$(WARN) -O0 -g -pthread \
						-fno-builtin-malloc -fno-builtin-free \
						-fno-builtin-calloc -fno-builtin-realloc 

SRCS=$(wildcard src/*.c)
OBJS=$(patsubst src/%.c,$(BUILD)/obj/%.o, $(SRCS))
HDRS=$(wildcard include/*.h)
LIB = $(BUILD)/dl_hook.so

TEST_SRCS = $(wildcard tests/*.c)
TEST_BINS = $(patsubst tests/%.c,$(BUILD)/tests/%,$(TEST_SRCS))

all: $(LIB) tests

$(LIB): $(OBJS)
	$(CC) $(SO_LDFLAGS) -o $@ $^ $(SO_LDLIBS)

$(BUILD)/obj/%.o: src/%.c $(HDRS)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(SO_CFLAGS) -c -o $@ $<

tests: $(TEST_BINS)

$(BUILD)/tests/%: tests/%.c tests/test_common.h $(HDRS)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(TEST_CFLAGS) -o $@ $<

$(BUILD)/unit/test_fmt: unit/test_fmt.c src/fmt.c $(HDRS)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(TEST_CFLAGS) -o $@ unit/test_fmt.c src/fmt.c

test: $(LIB) tests
	./scripts/run_tests.sh $(LIB) $(BUILD)/tests

$(BUILD)/early.so: unit/early.c
	@mkdir -p $(@D)
	$(CC) $(WARN) -O2 -fPIC -shared -o $@ $<

clean:
	-rm -rf $(BUILD)

.PHONY: all tests test clean
