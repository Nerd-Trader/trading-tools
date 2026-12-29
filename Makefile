TOOL_NAME_1 = ticker-scraper
TOOL_NAME_2 = historical-data-scraper
TOOL_NAME_3 = chart-generator

OPTFLAGS ?= -O2
WARNFLAGS = -pedantic -Wall -Wextra -Wshadow -Wfatal-errors -pedantic-errors
BASE_CFLAGS = -std=c99 $(WARNFLAGS) -D_XOPEN_SOURCE=500 -D_POSIX_C_SOURCE=200809L $(OPTFLAGS) $(EXTRA_CFLAGS)
CFLAGS ?=
LDFLAGS ?=
CC ?= cc

BUILD_DIR = build
BIN_DIR   = bin

CAIRO_CFLAGS ?= $(shell pkg-config --cflags cairo 2>/dev/null)
CAIRO_LIBS   ?= $(shell pkg-config --libs cairo 2>/dev/null)

SRCS_1 = \
	src/common.c \
	src/curl.c \
	src/$(TOOL_NAME_1)/$(TOOL_NAME_1).c \
	src/$(TOOL_NAME_1)/data-sources/finviz.c \
	src/$(TOOL_NAME_1)/data-sources/otcmarkets.c

SRCS_2 = \
	src/common.c \
	src/curl.c \
	src/$(TOOL_NAME_2)/$(TOOL_NAME_2).c \
	src/$(TOOL_NAME_2)/data-sources/tdameritrade.c

SRCS_3 = \
	src/common.c \
	src/$(TOOL_NAME_3)/$(TOOL_NAME_3).c

OBJS_1 = $(SRCS_1:%.c=$(BUILD_DIR)/$(TOOL_NAME_1)/%.o)
OBJS_2 = $(SRCS_2:%.c=$(BUILD_DIR)/$(TOOL_NAME_2)/%.o)
OBJS_3 = $(SRCS_3:%.c=$(BUILD_DIR)/$(TOOL_NAME_3)/%.o)

DEPS = $(OBJS_1:.o=.d) $(OBJS_2:.o=.d) $(OBJS_3:.o=.d)

all: $(TOOL_NAME_1) $(TOOL_NAME_2) $(TOOL_NAME_3)
.PHONY: all

debug:
	$(MAKE) OPTFLAGS="-g -O0 -fsanitize=address,undefined -fno-omit-frame-pointer" \
		LDFLAGS="$(LDFLAGS) -fsanitize=address,undefined" all
.PHONY: debug

release:
	$(MAKE) OPTFLAGS="-O3" all
.PHONY: release

test: $(BIN_DIR)
	$(CC) $(BASE_CFLAGS) -g -O0 -fsanitize=address,undefined -fno-omit-frame-pointer \
		-I inc src/common.c tests/test_common.c -o $(BIN_DIR)/test-common
	./$(BIN_DIR)/test-common
.PHONY: test

$(BIN_DIR):
	@mkdir -p $(BIN_DIR)

$(TOOL_NAME_1): $(BIN_DIR)/$(TOOL_NAME_1)
.PHONY: $(TOOL_NAME_1)

$(TOOL_NAME_2): $(BIN_DIR)/$(TOOL_NAME_2)
.PHONY: $(TOOL_NAME_2)

$(TOOL_NAME_3): $(BIN_DIR)/$(TOOL_NAME_3)
.PHONY: $(TOOL_NAME_3)

$(BUILD_DIR)/$(TOOL_NAME_1)/%.o: %.c | inc/config.h
	@mkdir -p $(dir $@)
	$(CC) $(BASE_CFLAGS) $(CFLAGS) -MMD -MP -DPROG="\"$(TOOL_NAME_1)\"" -I inc -I inc/$(TOOL_NAME_1) -c $< -o $@

$(BUILD_DIR)/$(TOOL_NAME_2)/%.o: %.c | inc/config.h
	@mkdir -p $(dir $@)
	$(CC) $(BASE_CFLAGS) $(CFLAGS) -MMD -MP -DPROG="\"$(TOOL_NAME_2)\"" -I inc -I inc/$(TOOL_NAME_2) -c $< -o $@

$(BUILD_DIR)/$(TOOL_NAME_3)/%.o: %.c | inc/config.h
	@mkdir -p $(dir $@)
	$(CC) $(BASE_CFLAGS) $(CFLAGS) $(CAIRO_CFLAGS) -MMD -MP -DPROG="\"$(TOOL_NAME_3)\"" -I inc -I inc/$(TOOL_NAME_3) -c $< -o $@

$(BIN_DIR)/$(TOOL_NAME_1): $(OBJS_1) | $(BIN_DIR)
	$(CC) $(OBJS_1) $(LDFLAGS) -lcsv -lcurl -ltidy -o $@

$(BIN_DIR)/$(TOOL_NAME_2): $(OBJS_2) | $(BIN_DIR)
	$(CC) $(OBJS_2) $(LDFLAGS) -lcsv -lcurl -ljson-c -o $@

$(BIN_DIR)/$(TOOL_NAME_3): $(OBJS_3) | $(BIN_DIR)
	$(CC) $(OBJS_3) $(LDFLAGS) $(CAIRO_LIBS) -ljson-c -lm -o $@

clean:
	@rm -rf $(BIN_DIR) $(BUILD_DIR)
.PHONY: clean

config: inc/config.h
.PHONY: config

data:
	@mkdir -p data

inc/config.h: inc/config.h.def
	@cp inc/config.h.def inc/config.h

run-$(TOOL_NAME_1): data
	@$(BIN_DIR)/$(TOOL_NAME_1) NASDAQ OTC > data/tickers.csv
.PHONY: run-$(TOOL_NAME_1)

run-$(TOOL_NAME_2): data
	@$(BIN_DIR)/$(TOOL_NAME_2) -P 5 --include-missing-price -M 0.5B --include-missing-market-cap -o data/historical/ data/tickers.csv
.PHONY: run-$(TOOL_NAME_2)

run-$(TOOL_NAME_3): data
	@$(BIN_DIR)/$(TOOL_NAME_3) -o data/charts/ data/historical/*
.PHONY: run-$(TOOL_NAME_3)

run: run-$(TOOL_NAME_1) run-$(TOOL_NAME_2) run-$(TOOL_NAME_3)
.PHONY: run

-include $(DEPS)
