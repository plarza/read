# libread.a: Read's core. `make`, `make test`, `make test SAN=address,undefined`, `make test SAN=thread`. Each folder's *.c and *.m go in; tests/<name>.c is a program of
# its own, and links what it needs. While several people write: `make run-<test> WHO=me PARTS="book"` builds only those folders, beside everybody else's build; FILES=
# "page/type.c page/look.c" only those files. AZA: protocol's c folder.
SAN ?=
WHO ?=
PARTS ?= book page pdf library reading
AZA_PARTS ?= store sync account crypto
FILES ?=
comma := ,
OUT := build/$(if $(WHO),$(WHO)-)$(if $(SAN),$(subst $(comma),-,$(SAN)),release)
AZA ?= $(if $(wildcard ../.deps/protocol/c/Makefile),../.deps/protocol/c,../../protocol-read/c)
AZA_OUT := $(AZA)/build/$(if $(WHO),$(WHO)-)$(if $(SAN),$(subst $(comma),-,$(SAN)),release)
SDK ?= macosx
TARGET ?= arm64-apple-macos27.0
GATE := $(if $(wildcard /Users/aiden/aza/read-c/.build/gate),/Users/aiden/aza/read-c/.build/gate 8)
CC := $(GATE) xcrun --sdk $(SDK) clang
WARN := -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -Wno-missing-field-initializers -Werror
FLAGS := -target $(TARGET) -std=gnu23 -O$(if $(SAN),1,2) -g -fno-omit-frame-pointer -I. -I$(AZA) $(WARN) $(if $(SAN),-fsanitize=$(SAN) -fno-sanitize-recover=all)
LIBS := -lsqlite3 -lz -licucore -framework Foundation -framework Security -framework CoreFoundation -framework CoreGraphics -framework CoreText -framework ImageIO -framework UniformTypeIdentifiers -framework Accelerate -framework Network
SOURCES := $(if $(FILES),$(FILES),$(wildcard $(PARTS:%=%/*.c) $(PARTS:%=%/*.m)))
OBJECTS := $(SOURCES:%=$(OUT)/%.o)
TESTS := $(patsubst tests/%.c,$(OUT)/tests/%,$(wildcard tests/*.c))

all: $(OUT)/libread.a
$(OUT)/sources: FORCE
	@mkdir -p $(@D)
	@echo '$(SOURCES)' | cmp -s - $@ || echo '$(SOURCES)' > $@
$(OUT)/libread.a: $(OBJECTS) $(OUT)/sources
	@rm -f $@
	ar rcs $@ $(OBJECTS)
$(AZA_OUT)/libaza.a: FORCE
	@$(MAKE) -s -C $(AZA) CC='$(GATE) xcrun --sdk $(SDK) clang' SAN=$(SAN) WHO=$(WHO) PARTS='$(AZA_PARTS)' SDK=$(SDK) TARGET=$(TARGET) $(patsubst $(AZA)/%,%,$@)
$(OUT)/%.c.o: %.c
	@mkdir -p $(@D)
	$(CC) $(FLAGS) -MMD -MP -c $< -o $@
$(OUT)/%.m.o: %.m
	@mkdir -p $(@D)
	$(CC) $(FLAGS) -fobjc-arc -MMD -MP -c $< -o $@
# The parser every place was counted with, to hold ours against.
$(OUT)/tests/markup $(OUT)/bench/markup: LIBS += -lxml2
$(OUT)/tests/%: tests/%.c $(OUT)/libread.a $(AZA_OUT)/libaza.a
	@mkdir -p $(@D)
	$(CC) $(FLAGS) -MMD -MP $< $(OUT)/libread.a $(AZA_OUT)/libaza.a $(LIBS) $(TEST_LIBS) -o $@
$(OUT)/bench/%: bench/%.c $(OUT)/libread.a $(AZA_OUT)/libaza.a
	@mkdir -p $(@D)
	$(CC) $(FLAGS) -MMD -MP $< $(OUT)/libread.a $(AZA_OUT)/libaza.a $(LIBS) -o $@
tests: $(TESTS)
# Each by itself, so `make -j4 test` runs them side by side; what one says comes in one piece.
test: $(TESTS:=.run)
$(TESTS:=.run): %.run: %
	@$< > $@ 2>&1 && tail -1 $@ | sed 's|^|$(notdir $<): |' || { cat $@; exit 1; }
run-%: $(OUT)/tests/%
	$<
bench-%: $(OUT)/bench/%
	$<
clean:
	rm -rf build
FORCE:
.PHONY: all tests test clean FORCE $(TESTS:=.run)
.SECONDARY:
-include $(OBJECTS:.o=.d) $(TESTS:=.d)
