CC ?= gcc
CFLAGS ?= -std=c17 -O2 -Wall -Wextra -Werror -Iinclude
RELEASE_CFLAGS := -std=c17 -O2 -s -Wall -Wextra -Werror -Iinclude

CORE_SRCS := src/stats.c src/sparkline.c src/probe.c src/format.c src/cli.c
APP_SRCS  := $(CORE_SRCS) src/main.c
TEST_SRCS := $(CORE_SRCS) tests/test_netpulse.c

ifeq ($(OS),Windows_NT)
	EXE := .exe
	LDLIBS := -lws2_32 -lm
	TEST_LDLIBS := -lws2_32 -lm
	CLEAN_CMD = powershell -NoProfile -Command "Remove-Item -Force -ErrorAction SilentlyContinue '$(TARGET)', '$(TEST_BIN)'"
else
	EXE :=
	LDLIBS := -lm
	TEST_LDLIBS := -lm -pthread
	CLEAN_CMD = rm -f $(TARGET) $(TEST_BIN)
endif

TARGET := netpulse-probe$(EXE)
TEST_BIN := tests/test_netpulse$(EXE)

.PHONY: all test release clean

all: $(TARGET)

$(TARGET): $(APP_SRCS) include/netpulse.h
	$(CC) $(CFLAGS) $(APP_SRCS) -o $(TARGET) $(LDLIBS)

$(TEST_BIN): $(TEST_SRCS) include/netpulse.h
	$(CC) $(CFLAGS) $(TEST_SRCS) -o $(TEST_BIN) $(TEST_LDLIBS)

test: $(TEST_BIN)
	./$(TEST_BIN)

release: $(APP_SRCS) include/netpulse.h
	$(CC) $(RELEASE_CFLAGS) $(APP_SRCS) -o $(TARGET) $(LDLIBS)

clean:
	$(CLEAN_CMD)
