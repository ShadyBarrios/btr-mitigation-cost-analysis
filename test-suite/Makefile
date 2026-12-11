# Mitigation-cost test suite.
#
#   make            native static binaries  -> build/native/  (ROI markers are no-ops)
#   make M5=1       gem5 m5ops ROI binaries -> build/m5/      (reset/dump stats)
#
# For M5=1, build libm5 first:
#   cd $(GEM5)/util/m5 && scons build/x86/out/m5

GEM5    ?= $(HOME)/gem5
CC      ?= gcc
CFLAGS  ?= -O2 -static -Wall -Wextra
LDLIBS  :=

ifeq ($(M5),1)
CFLAGS  += -DUSE_M5 -I$(GEM5)/include
LDLIBS  += $(GEM5)/util/m5/build/x86/out/libm5.a
BUILD   := build/m5
else
BUILD   := build/native
endif

NORMAL  := n1_compute n2_memory n3_textproc
BINS    := $(addprefix $(BUILD)/,$(NORMAL))

.PHONY: all normal clean run-native

all: normal
normal: $(BINS)

$(BUILD)/%: %.c common.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

$(BUILD):
	mkdir -p $@

run-native:
	@$(MAKE) --no-print-directory M5=0
	@for p in $(NORMAL); do ./build/native/$$p || exit 1; done

clean:
	rm -rf build
