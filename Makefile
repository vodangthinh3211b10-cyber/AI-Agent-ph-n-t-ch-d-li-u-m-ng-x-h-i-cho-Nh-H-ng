CC := gcc
CFLAGS := -std=c11 -Wall -Wextra -Werror -pedantic -O2 -Iinclude
DEBUG_CFLAGS := -std=c11 -Wall -Wextra -Werror -pedantic -g -O0 -Iinclude

SRCS := src/main.c \
        src/collector.c \
        src/sorter.c \
        src/analyzer.c \
        src/reporter.c \
        src/hr_engine.c \
        src/web_server.c

BUILD_DIR := build

ifeq ($(OS),Windows_NT)
    EXE_EXT := .exe
    LDFLAGS := -lws2_32 -lwinhttp
    MKDIR_BUILD := if not exist $(BUILD_DIR) mkdir $(BUILD_DIR)
    RM_BUILD := if exist $(BUILD_DIR) rmdir /s /q $(BUILD_DIR)
else
    EXE_EXT :=
    LDFLAGS := -lm
    MKDIR_BUILD := mkdir -p $(BUILD_DIR)
    RM_BUILD := rm -rf $(BUILD_DIR)
endif

TARGET := $(BUILD_DIR)/social_agent$(EXE_EXT)

.PHONY: all debug run cli clean

all: $(TARGET)

$(TARGET): $(SRCS) include/*.h
	$(MKDIR_BUILD)
	$(CC) $(CFLAGS) $(SRCS) -o $(TARGET) $(LDFLAGS)

debug: $(SRCS) include/*.h
	$(MKDIR_BUILD)
	$(CC) $(DEBUG_CFLAGS) $(SRCS) -o $(TARGET) $(LDFLAGS)

run: $(TARGET)
	./$(TARGET)

cli: $(TARGET)
	./$(TARGET) --cli-only

clean:
	$(RM_BUILD)
