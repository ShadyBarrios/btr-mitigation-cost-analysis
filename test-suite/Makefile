# Mitigation-cost test suite.
#
#   make            native static binaries  -> build/native/  (ROI markers are no-ops)
#   make M5=1       gem5 m5ops ROI binaries -> build/m5/      (reset/dump stats)
#
# M5=1 builds gem5's libm5 automatically if it is missing.
# To run in gem5: ./run-test-suite.sh (see README.md).

GEM5    ?= $(HOME)/gem5
CC      ?= gcc
CFLAGS  ?= -O2 -static -Wall -Wextra
LDLIBS  :=

M5LIB   := $(GEM5)/util/m5/build/x86/out/libm5.a

ifeq ($(M5),1)
CFLAGS  += -DUSE_M5 -I$(GEM5)/include
LDLIBS  += $(M5LIB)
BUILD   := build/m5
LIBDEP  := $(M5LIB)
else
BUILD   := build/native
LIBDEP  :=
endif

NORMAL   := n1_compute n2_memory n3_textproc
# Targeted at the BTR full-flush mitigation (patches/btr-full-flush.patch):
#   t1 - learnable indirect dispatch  -> cost of iPred->reset()
#   t2 - large direct-branch footprint -> cost of btb->memInvalidate()
TARGETED := t1_indirect_interp t2_btb_footprint
BINS     := $(addprefix $(BUILD)/,$(NORMAL) $(TARGETED))

.PHONY: all normal targeted clean run-native m5lib

all: normal targeted
normal: $(addprefix $(BUILD)/,$(NORMAL))
targeted: $(addprefix $(BUILD)/,$(TARGETED))

$(BUILD)/%: %.c common.h $(LIBDEP) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

$(M5LIB):
	cd $(GEM5)/util/m5 && scons build/x86/out/m5

$(BUILD):
	mkdir -p $@

run-native:
	@$(MAKE) --no-print-directory M5=0
	@for p in $(NORMAL) $(TARGETED); do ./build/native/$$p || exit 1; done

m5lib: $(M5LIB)

clean:
	rm -rf build
