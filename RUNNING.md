# BTR full-flush experiment

Setup used:
- gem5 26.0.0.0, commit 9d368896ce119c17e1289dcbb18f33624724b843
- Minimal build config: build_opts_X86_BTR (copy into gem5/build_opts/X86_BTR)
- Build: scons build/X86_BTR/gem5.opt -j"$(nproc)"
- Apply mitigation: cd gem5 && git apply /path/to/patches/btr-full-flush.patch
- Rebuild after applying patch.

Workload:
- gcc -static -O0 -o indirect_workload indirect_workload.c
- Native check: ./indirect_workload 100000

Run sweep:
- Config: gem5-configs/example/o3-config.py
- Env vars: BTR_FLUSH_ENABLED=0/1, BTR_FLUSH_EVERY=N
- Example off:
  BTR_FLUSH_ENABLED=0 BTR_FLUSH_EVERY=0 /work/gem5/build/X86_BTR/gem5.opt gem5-configs/example/o3-config.py ./indirect_workload
- Example flush every 10k lookups:
  BTR_FLUSH_ENABLED=1 BTR_FLUSH_EVERY=10000 /work/gem5/build/X86_BTR/gem5.opt gem5-configs/example/o3-config.py ./indirect_workload

Results:
- results/off.stats.txt
- results/flush100k.stats.txt
- results/flush10k.stats.txt
- results/flush1k.stats.txt

Notes:
- Periodic full flush clears BTB + indirect predictor every N predictor lookups.
- Flush latency not modeled.
- Indirect workload is worst-case random 32-target dispatch.
