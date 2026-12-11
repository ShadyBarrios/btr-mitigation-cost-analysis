# gem5 SE-mode config for the mitigation-cost test suite.
#
# Same system as gem5-configs/example/o3-config.py on falak-full-flush
# (X86 O3 CPU, 32 kB L1I/L1D, DDR3, 1 GHz), so results are comparable with
# results/*.stats.txt, plus:
#   - passes program arguments (e.g. the suite's scale argument)
#   - fails loudly if a flush is requested on a gem5 without the BTR patch
#
# Usage:
#   [BTR_FLUSH_ENABLED=1 BTR_FLUSH_EVERY=N] gem5.opt gem5-config.py <binary> [args...]
#
# Build the binaries with `make M5=1` so ROI_BEGIN/ROI_END reset and dump
# stats: the second block in stats.txt is the measured region.
import os
import sys

import m5
from m5.objects import *

if len(sys.argv) < 2:
    print("usage: gem5.opt gem5-config.py <binary> [args...]", file=sys.stderr)
    sys.exit(1)

binary = sys.argv[1]
args = sys.argv[2:]

flush_enabled = os.environ.get("BTR_FLUSH_ENABLED", "0") == "1"
flush_every = int(os.environ.get("BTR_FLUSH_EVERY", "0"))


class L1Cache(Cache):
    assoc = 8
    tag_latency = 1
    data_latency = 1
    response_latency = 1
    mshrs = 16
    tgts_per_mshr = 20


class L1ICache(L1Cache):
    size = "32kB"


class L1DCache(L1Cache):
    size = "32kB"


system = System()
system.clk_domain = SrcClockDomain(clock="1GHz", voltage_domain=VoltageDomain())
system.mem_mode = "timing"
system.mem_ranges = [AddrRange("512MB")]

system.cpu = X86O3CPU()

# BTR full-flush mitigation knobs (only exist on a gem5 built with
# patches/btr-full-flush.patch).
try:
    system.cpu.branchPred.btrFullFlushEnabled = flush_enabled
    system.cpu.branchPred.btrFullFlushEveryLookups = flush_every
    patched = True
except AttributeError:
    patched = False
    if flush_enabled:
        print(
            "error: BTR_FLUSH_ENABLED=1 but this gem5 build has no "
            "btrFullFlush* parameters. Apply patches/btr-full-flush.patch "
            "and rebuild gem5.",
            file=sys.stderr,
        )
        sys.exit(1)

print(
    f"BTR full flush: patched_gem5={patched} enabled={flush_enabled} "
    f"every={flush_every}"
)

system.membus = SystemXBar()

system.cpu.icache = L1ICache()
system.cpu.dcache = L1DCache()
system.cpu.icache.cpu_side = system.cpu.icache_port
system.cpu.dcache.cpu_side = system.cpu.dcache_port
system.cpu.icache.mem_side = system.membus.cpu_side_ports
system.cpu.dcache.mem_side = system.membus.cpu_side_ports

system.cpu.createInterruptController()
system.cpu.interrupts[0].pio = system.membus.mem_side_ports
system.cpu.interrupts[0].int_requestor = system.membus.cpu_side_ports
system.cpu.interrupts[0].int_responder = system.membus.mem_side_ports
system.system_port = system.membus.cpu_side_ports

system.mem_ctrl = MemCtrl()
system.mem_ctrl.dram = DDR3_1600_8x8()
system.mem_ctrl.dram.range = system.mem_ranges[0]
system.mem_ctrl.port = system.membus.mem_side_ports

system.workload = SEWorkload.init_compatible(binary)
process = Process()
process.cmd = [binary] + args
system.cpu.workload = process
system.cpu.createThreads()

root = Root(full_system=False, system=system)
m5.instantiate()

print("Starting simulation...")
event = m5.simulate()
print(f"Exiting @ tick {m5.curTick()} because {event.getCause()}")
