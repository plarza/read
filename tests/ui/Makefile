# What run.sh runs. Everything the interface stands on, straight from its sources; only what changed. What doesn't compile is said and left out, or stands as it last did: nobody waits for
# somebody else's half-written file. OUT: the folder it goes to; SAN: sanitizers.
ROOT := $(abspath ../..)
ENGINE ?= $(abspath $(firstword $(wildcard $(ROOT)/.deps/ui/engine $(ROOT)/../ui-read/engine)))
AZA ?= $(abspath $(firstword $(wildcard $(ROOT)/.deps/protocol/c $(ROOT)/../protocol-read/c)))
OUT ?= $(ROOT)/build/ui
SAN ?=
# Eight at a time, for all who build beside each other here.
GATE := $(if $(wildcard /Users/aiden/aza/read-c/.build/gate),/Users/aiden/aza/read-c/.build/gate 8)
CLANG := $(shell xcrun -f clang) -isysroot $(shell xcrun --show-sdk-path)
CACHE ?= $(ROOT)/build/compiled
export GATE CACHE ROOT
INCLUDE := -I$(ENGINE)/tests -I$(ENGINE)/src -I$(ENGINE)/hosts -I$(ROOT)/ui -I$(ROOT)/core -I$(ROOT)/hosts -I$(AZA)
FLAGS := -std=gnu23 -g -O$(if $(SAN),1,2) -fno-omit-frame-pointer $(if $(SAN),-fsanitize=$(SAN) -fno-sanitize-recover=all) $(INCLUDE) -Wno-everything
OURS := -Wall -Wextra -Wno-missing-field-initializers -Wno-sign-compare
FRAMEWORKS := -lsqlite3 -lz -licucore $(addprefix -framework ,Foundation AppKit Metal QuartzCore CoreGraphics CoreText ImageIO UniformTypeIdentifiers Security Accelerate Network AVFoundation AVKit CoreFoundation)

SOURCES := $(wildcard $(ROOT)/ui/*.c) $(foreach d,book page pdf library reading,$(wildcard $(ROOT)/core/$d/*.c $(ROOT)/core/$d/*.m)) \
  $(foreach d,base store sync account crypto,$(wildcard $(AZA)/$d/*.c $(AZA)/$d/*.m)) \
  $(wildcard $(ENGINE)/src/*.c) $(filter-out %/web.c,$(wildcard $(ENGINE)/hosts/*.m)) $(ENGINE)/tests/robot.c $(ROOT)/hosts/gpu.m $(ROOT)/tests/ui/main.m $(ROOT)/tests/ui/invented.m $(ROOT)/tests/ui/pretend.c
OBJECTS := $(patsubst /%,$(OUT)/%.o,$(SOURCES))

all: $(OBJECTS)
	@$(ROOT)/tests/ui/good.sh $(OUT) $(CACHE)/good$(SAN:address,undefined=-play) $(ROOT) $(AZA) $(ENGINE) $(OBJECTS) > $(OUT)/objects
	@$(ROOT)/tests/ui/link.sh $(OUT) "$(CLANG) $(FLAGS) $(FRAMEWORKS)"
$(OUT)/%.o: /%
	@mkdir -p $(@D)
	@$(ROOT)/tests/ui/cc.sh $< $@ $(CLANG) $(FLAGS) $(if $(filter $(ROOT)/ui/%,$<),$(OURS)) $(if $(filter %.m,$<),-fobjc-arc)
.PHONY: all
-include $(OBJECTS:.o=.d)
