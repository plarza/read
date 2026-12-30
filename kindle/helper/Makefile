# readsync. `make test`: for this Mac, its tests, on a pretend node; again with SAN=address,undefined. `make kindle`: for the Kindle, a static program, into the plugin.
SAN ?=
comma := ,
KIND := $(if $(SAN),$(subst $(comma),-,$(SAN)),release)
OUT := build/$(KIND)
CORE := ../../core
AZA ?= $(if $(wildcard ../../.deps/protocol/c/Makefile),../../.deps/protocol/c,../../../protocol-read/c)
READ_FILES := $(patsubst $(CORE)/%,%,$(wildcard $(CORE)/book/*.c)) library/data.c
LIBREAD := $(CORE)/build/kindle-$(KIND)/libread.a
LIBAZA := $(AZA)/build/kindle-$(KIND)/libaza.a
SOURCES := account.c sync.c books.c outbox.c kept.c xp.c theirs.c
TESTS := $(patsubst tests/%.c,$(OUT)/tests/%,$(wildcard tests/*.c))
GATE := $(if $(wildcard /Users/aiden/aza/read-c/.build/gate),/Users/aiden/aza/read-c/.build/gate 8)
CC := $(GATE) xcrun clang
WARN := -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -Wno-missing-field-initializers -Werror
FLAGS := -target arm64-apple-macos27.0 -std=gnu23 -O$(if $(SAN),1,2) -g -fno-omit-frame-pointer -I. -I$(CORE) -I$(AZA) $(WARN) $(if $(SAN),-fsanitize=$(SAN) -fno-sanitize-recover=all)
LIBS := -lsqlite3 -lz -licucore -framework Foundation -framework Security -framework CoreFoundation

all: $(OUT)/readsync
$(LIBREAD): FORCE
	@$(MAKE) -s -C $(CORE) WHO=kindle SAN=$(SAN) FILES='$(READ_FILES)' build/kindle-$(KIND)/libread.a
$(LIBAZA): FORCE
	@$(MAKE) -s -C $(AZA) WHO=kindle SAN=$(SAN) build/kindle-$(KIND)/libaza.a
$(OUT)/%.o: %.c
	@mkdir -p $(@D)
	@$(CC) $(FLAGS) -MMD -MP -c $< -o $@
PARTS := $(SOURCES:%.c=$(OUT)/%.o) $(LIBREAD) $(LIBAZA)
$(OUT)/readsync: $(OUT)/main.o $(PARTS)
	@$(CC) $(FLAGS) $(OUT)/main.o $(PARTS) $(LIBS) -o $@
$(OUT)/tests/%: tests/%.c $(PARTS)
	@mkdir -p $(@D)
	@$(CC) $(FLAGS) -MMD -MP $< $(PARTS) $(LIBS) -o $@
test: $(TESTS:=.run)
$(TESTS:=.run): %.run: %
	@$<

# ---- for the Kindle: libaza's linux.mk says what it is compiled for and how
KINDLE := build/kindle
KINDLE_AZA := $(AZA)/build/linux-kindle/libaza.a
KINDLE_CC = $(GATE) $(subst -Ibase/,-I$(AZA)/base/,$(subst build/sqlite,$(AZA)/build/sqlite,$(shell $(MAKE) -s -C $(AZA) -f linux.mk flags))) -Wno-unused-command-line-argument
KINDLE_FLAGS := -Os -include $(AZA)/base/linux/system.h -I. -I$(CORE) -I$(AZA) $(WARN)
KINDLE_PARTS := $(SOURCES:%.c=$(KINDLE)/%.o) $(READ_FILES:%.c=$(KINDLE)/core/%.o) $(KINDLE_AZA)
$(KINDLE_AZA): FORCE
	@$(MAKE) -s -C $(AZA) kindle
$(KINDLE)/core/%.o: $(CORE)/%.c
	@mkdir -p $(@D)
	@$(KINDLE_CC) $(KINDLE_FLAGS) -MMD -MP -c $< -o $@
$(KINDLE)/%.o: %.c
	@mkdir -p $(@D)
	@$(KINDLE_CC) $(KINDLE_FLAGS) -MMD -MP -c $< -o $@
$(KINDLE)/readsync: $(KINDLE)/main.o $(KINDLE_PARTS)
	@$(KINDLE_CC) -s $(KINDLE)/main.o $(KINDLE_PARTS) -o $@
# The tests as they are on a Kindle: soft float and 32 bits, on a processor that qemu plays.
$(KINDLE)/tests/%: tests/%.c $(KINDLE_PARTS)
	@mkdir -p $(@D)
	@$(KINDLE_CC) $(KINDLE_FLAGS) -MMD -MP $< $(KINDLE_PARTS) -o $@
test-kindle: $(KINDLE)/tests/xp $(KINDLE)/tests/round
	docker run --rm --tmpfs /tmp --platform linux/arm/v7 --security-opt seccomp=unconfined -v "$(abspath ../..):/read" -w /read/kindle/helper alpine sh -ec '$(KINDLE)/tests/xp; $(KINDLE)/tests/round'
kindle: $(KINDLE)/readsync
	cp $< ../plugin/azaread.koplugin/readsync
clean:
	rm -rf build
FORCE:
.PHONY: all test kindle test-kindle clean FORCE $(TESTS:=.run)
.SECONDARY:
-include $(wildcard $(OUT)/*.d $(OUT)/tests/*.d $(KINDLE)/*.d $(KINDLE)/tests/*.d $(KINDLE)/core/*/*.d)
