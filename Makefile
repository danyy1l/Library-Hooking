CC=gcc
WARN=-Wall -Wextra -std=gnu99

SO_CFLAGS=$(WARN) -O2 -fPIC -pthread
SO_LDFLAGS=-shared
LDLIBS=-ldl -pthread
TEST_CFLAGS=$(WARN) -O0 -g -fno-builtin-malloc -fno-builtin-free -pthread

LIB = dl_hook.so
EXE = main
TESTS = test_no_leaks test_fixed_leaks test_double_free test_calloc test_realloc test_concurrency
TEST_BINS = $(addprefix tests/,$(TESTS))

all: $(LIB) tests

$(LIB): dl_hook.c types.h
	$(CC) $(SO_CFLAGS) $(SO_LDFLAGS) -o $@ $< $(LDLIBS)

tests: $(TEST_BINS)

tests/%: tests/%.c types.h
	$(CC) $(TEST_CFLAGS) -o $@ $<

test: $(LIB) tests
	LD_PRELOAD=./$(LIB) ./tests/test_no_leaks 1
	LD_PRELOAD=./$(LIB) ./tests/test_no_leaks 1024

$(EXE): main.c
	$(CC) $(TEST_CFLAGS) -o $@ $<


run: $(LIB) $(EXE)
	LD_PRELOAD=./$(LIB) ./$(EXE)

clean:
	-rm -f $(LIB) $(EXE) $(TEST_BINS)

.PHONY=all test run clean
