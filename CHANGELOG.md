# Changelog

## v2.8.1 - 2026-12-30

### Fixed

- `oh_context_map_particle_to_subdomain()` (and the other Level 3 functions that
  map a position to a region) read past the end of the table of the regions for
  the last position below the upper edge of the system, for some sizes and
  numbers of processes. The position times the reciprocal of the region width
  rounds up to the number of regions there. The region it returned did not
  exist, or was another one on the x and y axes, and the next transbound stopped
  with "SoA region returned destination N outside node range". An SoA injection
  maps every particle by its position, so a particle that enters through the
  upper boundary meets this position once in about 10^12 injections: 2 of 10
  production runs of MPIEMSES3D with 1000 processes stopped. An example is
  z = 800 - 1.1e-13 with 40 regions of width 20.

### Verification

- `test_oh_map_upper_edge` compares the positions around every boundary with the
  boundaries, for up to 130 cells per region; it fails with v2.8.0.

## v2.8.0 - 2026-12-28

### Added

- `oh_context_set_process_loads_n()` (Fortran: `oh_context_set_process_loads()`)
  gives a process a load of its own, for work that stays with it whatever
  particles it holds. The weighted schedule then evens out the sum of this load
  and the load of the particles. Without process loads the schedule does not
  change.

### Verification

- `test_transfer_process_loads` checks the schedule with process loads for random
  cases, and that equal loads give the schedule without them, bit for bit.
- The unit, MPI and integration tests of MPIEMSES3D pass with this code. The main
  loop of one of its production inputs took about 4% less time on 1000 processes.

## v2.7.2 - 2026-12-25

### Fixed

- An AoS transbound that gives a process more particles than its buffer holds
  now stops with "transbound: local particle buffer overflow" and the numbers.
  Up to v2.7.1 it wrote past the end of the buffer without a message (Level 2/3,
  and Level 4 without helpers). Region weights make it more likely, because
  processes with light regions get more particles than the average. SoA storage
  was checked already.
- With an adapter that maps by the position
  (`oh3_particle_adapter_use_subdomain_position_fields()`, or the default
  `S_particle` in Level 3), an injected particle taken back with
  `oh_context_remove_injected_particle()` was still sent when the transbound
  rebalanced, and another particle was lost. Taking the same particle back twice
  lowered its count twice. Adapters that map by the region field and SoA storage
  are not affected.

### Verification

- `test_oh_particle_guards` covers both; it fails with v2.7.1.

### Documentation

- The usage guide is rewritten in Japanese, and the documentation has 23 new
  figures. New pages: how OhHelp works (`doc/v2/usage/concepts.md`) and the
  geometry and field arguments of `oh_context_configure_level3()`
  (`doc/v2/usage/level3-geometry.md`). `README.md` is in Japanese and
  `README.en.md` in English.
- Corrected in the usage guide:
  - The examples passed `OH_MODE_NORMAL_PRIMARY` to every transbound, which
    aborts in the step after the first rebalance. Pass the previous return value.
  - Levels 1 and 2 need the regions set with `oh_context_configure_level3()` as
    well (the field arguments can be `NULL`); a rebalance aborts without them.
  - With Level 4p/4s, region weights are set after `oh4p_init()` / `oh4s_init()`,
    not before.
  - A SoA schema needs a coordinate column for every dimension in Level 3.
  - The Fortran example did not set `pbase(1)`, which the library never writes.
- `doc/v2/figures/make_figures.py` draws the figures; `--check` compares the
  committed SVG files with it.

## v2.7.1 - 2026-12-25

### Fixed

- A rebalance that moves a helper to a region adjacent to the one it helped,
  in a step in which the helper has injected particles into that region,
  corrupted the particles of the helper (Level 2/3, AoS and SoA, in v2.6.0 and
  v2.7.0).
  v2.6.0 counts these injected particles as secondary, and the rebalance forgot
  them: they got no slots in the send buffer, where they overwrote (or were
  overwritten by) a particle bound for another region, and were not copied back,
  so that the same number of slots of the new secondary particles kept old data.
  In MPIEMSES3D runs on 1000 processes with weights such a particle stopped the
  run ("array index out of bounds") sooner or later; it can also stay unnoticed.
  Weights make rebalances frequent, but uniform weights are affected as well.

### Verification

- `test_oh_inject_beside_helped` has a step in which the helpers move on to the
  next region after injecting into it. It fails with v2.6.0 on each process
  that moves on.

## v2.7.0 - 2026-12-25

### Changed

- A transbound in the normal access mode no longer calls `MPI_Alltoall` on the
  particle histograms. A process sends its counts only to the processes that
  can hold a count for it (the neighbors of its region and of the region it
  helps; at most 26 messages in primary mode and 53 in secondary mode, whatever
  the number of processes), and one `MPI_Allreduce` over per-process slots
  (population of the own region, staying particles, two flags) replaces the two
  `MPI_Allreduce` (population and load of the regions) and, in secondary mode,
  the two `MPI_Allgather` of the staying particles.
  World-wide collectives per transbound: 3 to 1 in primary mode, 5 to 1 in
  secondary mode. A step with a particle that jumped over regions repeats the
  exchange with the complete `MPI_Alltoall`. The tables, the schedules and the
  delivered particles are the same as before.
- The load of a region is its population times its weight, computed by every
  process, instead of an `MPI_Allreduce` over per-process products. With
  uniform weights the value is the same. With non-uniform weights it can differ
  in the last bits.
- `OH_STEP_COLLECTIVES=legacy` in the environment of all processes selects the
  sequence of v2.6.0, to compare timings and results.

### Verification

- `test_oh_step_collectives` runs two contexts side by side, one with the
  sequence of v2.6.0 and one with the sparse exchange, on Level 1 histograms
  and on Level 3 particles (AoS and SoA), with particles that walk to adjacent
  regions, jump over regions and are injected, also with non-uniform weights.
  After every transbound the mode, the helped region, the counts received, the
  population and load of the regions, the family tree, the schedules and the
  particle buffers (byte for byte) are equal, and both the sparse and the
  complete exchange were taken.

## v2.6.0 - 2026-12-24

### Changed

- Weighted secondary mode (non-uniform region weights) keeps its families while
  particles cross region boundaries. The particles that are outside the family
  of their region go to the owner and the helpers of the region, the least
  loaded first; a weighted rebalance happens only when a process would exceed
  the load limit set by `maxfrac` or its particle buffer. Before, one particle
  outside its family was enough to rebuild all families, which a simulation did
  in every step. The global check of that condition (one `MPI_Allreduce` per
  transbound) is gone. The count-equivalent path is unchanged. All processes
  have to set the same weights, as a weighted rebalance already required.
- An injected particle whose destination is adjacent to the region the process
  helps, and not to its own region, is counted as a secondary particle
  (Level 2/3, AoS and SoA). It was counted as a primary particle that jumped
  over regions, so one such particle switched the whole transbound to the
  "anywhere" mode with its global `MPI_Alltoallv` exchanges. The counts of the
  other injected particles and the delivered particles are unchanged.

### Added

- `oh_load_fill_level()` in `oh_load_balance.h`: the common load that members
  reach when a load is spread over the least loaded of them.

### Verification

- `test_oh_stable_secondary ... weighted` drives weighted transbounds with
  weights that change every 100 steps and checks the region counts, the load
  limit and the matching of send and receive counts in every step. The families
  are kept in 380 to 390 of 400 steps; with the previous schedule in none.
- `test_transfer_weighted_families` checks the schedule on 16000 random trees
  of 2 to 256 processes: conservation, the limits, and the leveling.
- `test_oh_inject_beside_helped` injects particles beside helped regions, also
  with removal, remapping and `set_total_particles()`, and checks the access
  mode and the delivery. It fails with the previous accounting.

## v2.5.0 - 2026-12-09

### Added

- `oh_context_set_stable_compaction(ctx, 0)` (C and Fortran `ohhelp_v2`)
  lets a Level 2/3 transbound close the slots of leaving SoA particles
  without keeping the buffer order: a freed slot is filled with a staying
  particle from the end of the species. The stable compaction (default,
  unchanged) copies every particle behind the first freed slot, which in
  practice is the whole species in every transbound; the unordered one
  copies as many particles as there are freed slots. The particles, the
  counts and the slots of the fresh range are the same in both modes; only
  the order of the staying particles of a species differs. It applies to SoA
  storage with an `int` region column. Usage:
  `doc/v2/usage/soa-particles.md`. MPIEMSES3D ESSES benchmarks on Camphor3,
  stable and unordered build one after the other in the same allocation,
  two runs each: hole, 128 ranks, 63.3 s / 62.9 s -> 55.6 s / 55.5 s
  (-11.9 %); probe, 112 ranks, 206 M particles, 46.8 s / 46.8 s ->
  40.5 s / 40.5 s (-13.5 %); spacecraft, 112 ranks, 264 M particles,
  66.8 s / 66.8 s -> 59.1 s / 58.9 s (-11.6 %); hole, 16 ranks x 7 threads,
  52.8 s / 52.3 s -> 48.1 s / 48.1 s (-8.5 %). The application's results
  change at rounding level, because sums over the particles of a cell run
  in another order.

### Fixed

- The schedule of a transbound in normal secondary mode wrote one `int` in
  front of its work array when the rank has no first neighbor: a Level 1/2
  context whose application sets no neighbors, or one whose neighbor 0 is
  absent. The write is inherited from OhHelp 1.1.1
  (`TempArray[DstNeighbors[0]]`). With heap-allocated contexts it could
  damage the allocator's bookkeeping; `test_oh_soa_runtime` on 3 ranks,
  built with `mpiicc -qopenmp`, ended with a segmentation fault in 11 of 50
  runs of v2.4.1. Level 3 and 4 contexts always have a first neighbor and were not
  affected.

### Verification

- `test_oh_soa_v5_extensions unordered` runs the transbound steps of the
  test with the unordered compaction and checks after every step that the
  staying particles of each species are the same set, that all columns moved
  together, that the fresh range holds exactly the arrived and injected
  particles, and that the order did change. A new step moves the second
  species by more than its own size, upward on one rank and downward on the
  other, in both modes.

## v2.4.1 - 2026-12-09

### Changed

- The SoA compaction of a transbound (`compact_upward()` /
  `compact_downward()`, `int` region column) finds the particles that leave
  or are removed by testing 32 region ids with one branch
  (`oh_soa_first_other_region()` / `oh_soa_last_other_region()`), instead of
  one particle at a time. This scan runs on one thread, so it held back
  hybrid runs. Particle order and results are unchanged. MPIEMSES3D ESSES
  benchmarks on Camphor3, old and new build one after the other in the same
  allocation, two runs each: 16 ranks x 7 threads with 26 M particles
  55.5 s / 56.0 s -> 53.3 s / 53.4 s (-4 %); flat MPI (112 or 128 ranks)
  0.6 % to 1.0 % faster; text diagnostics identical.

### Verification

- `test_oh_soa_storage` compares both scans with a one-by-one search for
  every start, every end and every position of another id, including the id
  -1 of a removed particle.
- `test_oh_soa_v5_extensions` runs five more transbound steps whose leaving
  particles sit nowhere, at the ends of a scan block and of a 65536-particle
  chunk, sparsely, densely and everywhere, and checks after every step that
  the staying particles of each species kept their order and that all
  columns moved together. The extended test also passes on v2.4.0, and both
  tests fail when the scan skips the last id of a block.

## v2.4.0 - 2026-12-09

### Added

- Native SoA (structure-of-arrays) particle storage for heap-owned Level 2/3
  contexts and for the Level 4p/4s default context, in C
  (`oh_particle_storage.h`) and Fortran (`ohhelp_v2`). The application
  registers one column per particle field (region, coordinates, species and
  payloads; borrowed or library-owned) and the library moves, sorts and
  transfers particles in those columns without an AoS copy. AoS stays the
  default backend and its entry points are unchanged. Usage:
  `doc/v2/usage/soa-particles.md`; design:
  `doc/v2/design/particle-storage-backends.md`.
- Indexed mapping, injection and injected-particle references for SoA
  particles: `oh_context_map_soa_particle_to_neighbor()` /
  `..._to_subdomain()`, `oh_context_inject_soa_particle()`,
  `oh_context_remap_injected_particle_ref()` /
  `oh_context_remove_injected_particle_ref()`, and the Level 4 counterparts
  `oh4p_*_soa_particle*()` / `oh4s_*_soa_particle*()`.
- `oh_context_get_fresh_particle_range()` reports, per subdomain and species,
  the contiguous slot range that holds the particles received or injected in
  the last Level 2/3 transbound call, so that an application can process only
  those. It returns `MPI_ERR_OTHER` when no such range is known (before the
  first transbound, after `oh_context_set_total_particles()` or an unbind,
  and after a Level 4 transbound).
- `oh_context_set_preflight_verify(ctx, 0)` skips the collective
  backend/schema agreement check before a particle transfer once one transfer
  has verified it; local capacity checks stay. The default keeps the check.
  Set it to the same value on all ranks, and back to 1 for the transfer after
  a change of backend, schema or species count. A rank may rebind its columns
  alone (to grow its capacity) while the check is off.
- Heap-context Level 3 helpers for Fortran callers:
  `oh_context_bind_mycomm_f()`, `oh_context_get_level3_geometry()` and
  `oh_context_bind_families()` (NULL for both arrays unbinds them).

### Changed

- Every particle transfer is preceded by one small collective check that all
  ranks selected the same storage backend and schema, for AoS as well; see
  `oh_context_set_preflight_verify()` above.
- With OpenMP, SoA compaction of staying particles and typed pack/unpack run
  column-parallel in chunks.
- The C sources use C99 declarations in `for` statements, and
  `src/c/oh_particle_storage.c` is a new translation unit that Level 2 and
  above link. fpm finds it; a hand-written source list has to add it.

### Fixed

- Level 4p/4s: the per-grid histogram field declares its halo (2 layers in
  4p, 3 in 4s) again, so that its field descriptor has the extents the
  original OhHelp derives from the boundary communication types. In v2.3.8
  the descriptor was narrower than the histogram arrays (grid+2 against
  grid+4 in 4p and grid+6 in 4s), which changes the strides used when the
  histogram is reduced and exchanged between processes.
- Level 4p/4s: received particles that end exactly at the end of the particle
  buffer are sorted, and a receive beyond the buffer aborts with `Level 4
  receive cursor exceeds particle capacity`. In both cases the sort of the
  received particles was skipped without a message.
- Count-based secondary mode keeps its families again while particles cross
  region boundaries. Since v2.3.3 `try_stable1_state()` rejected the stable
  schedule whenever a single particle was outside the primary/secondary family
  of its region, which is the case in almost every step of a simulation, so
  secondary mode rebuilt the families and re-sent the secondary particles in
  every step. The check now applies to non-uniform weighted balancing only,
  where the stable path has no way to place such particles; with uniform
  weights the stable traversals of the original OhHelp place them, as they
  did up to v2.3.2.
- The v2.3.3 check was a workaround for a `PARTICLE TRANSFER SCHEDULING ERROR`
  in an MPIEMSES3D development build (issue #13), whose cause was not found at
  the time. The new test below passes on the v2.3.2 sources as well, so the
  stable schedule places crossing particles without the check.

### Verification

- New tests `test_oh_soa_storage`, `test_oh_soa_runtime`, `test_oh_soa_guard`,
  `test_oh_soa_level3`, `test_oh_soa_level4`, `test_oh_soa_v5_extensions`,
  `test_oh_soa_fortran` and `test_oh_soa_level34_fortran`.
  `test_oh_soa_v5_extensions` moves more than 65536 particles of a species
  through the chunked compaction, checks the fresh ranges, and rebinds the
  columns of one rank while the agreement check is off.
  `scripts/docker-build-test.sh` passes with KUDPC Intel MPI 2023.2, with and
  without OpenMP.
- MPIEMSES3D on the heap-context Level 3 SoA path passes its unit, MPI and
  integration tests, and its 128-rank ESSES benchmarks give the same energy,
  charge and current histories as its previous release on the AoS path.
- `tests/test_oh_stable_secondary.c` drives `oh1_transbound` with a count-only
  model (two emitting regions, losses, random walks to adjacent regions) and
  checks in every step that each region keeps its particles, that no process
  exceeds the load limit, and that send and receive counts agree. It requires
  the stable schedule in most secondary steps, and fails with the v2.3.3 check
  in place (0 stable steps). Passes on KUDPC Intel MPI 2023.2 for 11 process
  grids from 4x1x1 to 4x4x2, 2x2x8 and 32x1x1.

## v2.3.8 - 2026-12-08

### Changed

- `move_to_sendbuf_uw()` / `move_to_sendbuf_dw()` compact the particles that
  stay in the subdomain as contiguous blocks (`compact_upward()` /
  `compact_downward()`) instead of copying them one at a time. Particle order
  is unchanged, and a run with no departures before it copies nothing. In a
  1-rank MPIEMSES3D ESSES run (32^3, 4.2M particles, 30 steps) the run time
  fell from 8.1 s to 7.45 s. The per-particle destination scan remains serial
  and is bound by memory bandwidth.

### Verification

- `scripts/test.sh` passes with KUDPC Intel MPI 2023.2
  (`MPICC=mpiicc MPIFC=mpiifort MPICXX=mpiicpc`); the MPIEMSES3D energy
  history matches the previous build to 8 digits.

## v2.3.7 - 2026-11-22

### Changed

- Build the secondary-mode family communicators with two `MPI_Comm_split`
  calls (one per black/red colour of the family root) instead of one
  `MPI_Comm_create` per family. Families whose roots share a colour are
  disjoint, so each split gives every rank at most one new communicator, with
  the same members and rank order as before. A rebalance on `N` ranks now costs
  two collectives instead of up to `N`; in a 1000-rank MPIEMSES3D run with
  terrain, `MPI_Comm_create` alone took about 0.08 s per step (7%).

### Verification

- `tests/test_oh_context_lifecycle.c` checks after two rebalances that every
  rank's primary and secondary family communicators are `MPI_IDENT` to
  `{root, children in sibling order}` and that the ranks match; KUDPC Intel MPI
  2023.2 with 1-6 ranks. Reversing the child order makes the test fail with 3
  and 4 ranks.
- `tests/test_oh_default_family_comms.c` uses the default (legacy `oh1_init`)
  state, whose `Comms.body[]` is allocated without initialisation, and checks
  that after each rebalance every entry is `MPI_COMM_NULL` unless it is one of
  the rank's two families (the next rebalance frees every non-null entry).
  Without the reset the test fails on 4 ranks; in MPIEMSES3D the second
  rebalance aborted in `MPI_Comm_free` ("Invalid communicator").

## v2.3.6 - 2026-11-09

### Fixed

- Reuse an old count-equivalent rebalance donor only when it can supply the
  receiver's full secondary assignment, and reject particle-count underflow
  before updating the donor.
- Repair indexed heaps upwards or downwards after arbitrary removal,
  preserving donor ordering for both particle counts and weighted loads.
- Validate transfer-scheduler sender indices before accessing node and
  particle-count arrays.

### Added

- Added regressions against the actual scheduler for 1,024,000 deterministic
  count/weighted min/max heap removals and 10,000 rebalance trees, including
  particle conservation, nonnegative donor remainders, empty/sparse systems,
  and floor/ceiling process totals.
- Documented integer donor assignment and shared heap ordering semantics.

### Verification

- `git diff --check`
- GitHub Actions `standard-gate`, including the particle-contract audit,
  fpm package build, and C/Fortran MPI runtime tests.
- GitHub Actions `coverage`: v2 modernization line coverage passed at 90%
  against the 85% gate.
- KUDPC compute-node fpm build and particle-contract audit with GNU 8.5 /
  OpenMPI 4.0.5.
- Both new regressions fail against the pre-fix scheduler and pass with the
  fix on a KUDPC compute node.
- Focused regression tests pass with AddressSanitizer and UndefinedBehaviorSanitizer
  using GNU 12.2 / OpenMPI 4.0.5 (MPI leak detection disabled).

## v2.3.5 - 2026-07-07

### Added

- Added semantic particle-contract coverage for single-species adapter context
  binding, injected-copy accounting, remove/remap ordering, and Level 4p/4s
  default/custom adapter injection paths.
- Extended the particle contract audit guardrail so these semantic checks stay
  present as the v2 adapter boundary evolves.

### Verification

- `git diff --check`
- `bash tests/test_particle_contract_audit.sh`
- KUDPC `tssrun` focused C builds for context lifecycle and Level 4p/4s smoke
  tests.
- KUDPC `tssrun` runtime coverage for context lifecycle with 1/2/3 ranks and
  Level 4p/4s default, custom-adapter, weighted-load, and weighted-secondary
  modes.
- `scripts/coverage.sh` with GCC-backed MPI wrappers: v2 modernization
  coverage gate passed at 89% line coverage.

## v2.3.4 - 2026-05-31

### Changed

- Kept integer-field particle adapter fast-path classification in
  context-owned internal state rather than mutable public adapter fields,
  preserving the v2 adapter contract while keeping the Level 2/3 hot path
  efficient for MPIEMSES3D-style byte-stride layouts.
- Strengthened the repository issue-response skill so issue fixes are triaged
  against the long-term v2 responsibility boundary instead of short-term
  reporter-side workarounds.

### Fixed

- Synchronized default-context custom adapter state before raw Level 3
  initialization, eliminating the stale adapter window that caused
  `oh3_init_raw()` crashes after the integer-field adapter optimization.
- Initialized raw Level 3 active subdomain backing storage and default
  coordinate/boundary state for caller-owned `sdoms`/`bounds` configurations.
- Documented that the built-in default particle adapter is only valid for
  buffers with the exact `struct S_particle` ABI, and that external but similar
  particle layouts should use explicit byte-stride adapters.

### Verification

- `git diff --check`
- `bash tests/test_particle_contract_audit.sh`
- `fpm build --compiler mpifort --c-compiler mpicc`
- KUDPC `tssrun` `scripts/test.sh` with `MPIRUN_FLAGS=--oversubscribe`
- GitHub Actions `standard-gate`
- MPIEMSES3D 32-rank `flatpe32`, `dshield0_32`, `lhole32`, `lsurface`,
  `secondary32`, `scraft1_32`, `plasma-only`, and `insulator_bt` validation
  reported status 0 with empty stderr for commit `3f55406`.

## v2.3.3 - 2026-05-31

### Fixed

- Guarded unweighted secondary stable transfer reuse with the same
  primary/secondary-family validity check used by weighted stable reuse, so a
  stale family tree triggers rebalance instead of producing an invalid particle
  transfer schedule.

### Verification

- `git diff --check`
- GitHub Actions `standard-gate`
- KUDPC `tssrun` `scripts/test.sh` with `MPIRUN_FLAGS=--oversubscribe`
- KUDPC `tssrun` `scripts/fpm-build-test.sh`

## v2.3.2 - 2026-05-30

### Added

- Added context query APIs for region count and Level 3 configuration state in
  C and Fortran.
- Added a counted C region-weight setter for size-safe weight updates.
- Added explicit Level 3 neighbor-position and subdomain-position adapter
  helpers so applications can avoid ambiguous position-field side effects.
- Documented the supported scope of `oh_context_configure_level3_legacy()` and
  the recommended `oh3_init_raw()` migration path for historical Fortran field
  descriptors.
- Clarified that Level 4p/4s remain default-context APIs until Level 4 storage
  becomes heap-context owned.
- Added a GitHub Actions CI gate and made the standard local gate include fpm
  package-build coverage.
- Added `MPIRUN_FLAGS` support for constrained CI MPI launchers.
- Updated GitHub Actions CI to avoid Node.js 20 actions by using a Node 24
  checkout action and installing fpm from its release binary.

### Fixed

- Removed duplicate Level 4 test definitions of `gridMask`/`logGrid` so GCC
  `-fno-common` CI builds link cleanly.
- Initialized Level 4 position-aware field exchange tables on the context state
  so Fortran Level 4 initialization does not dereference NULL state pointers.
- Changed legacy Level 4 Fortran interfaces to pass raw contiguous arrays to
  the C implementation on gfortran instead of assumed-shape descriptors.
- Changed legacy Level 1/2/3 Fortran init interfaces to pass raw contiguous
  arrays to the C implementation on gfortran.
- Preserved Level 4p send counts separately from send-buffer cursors before
  particle exchange.
- Improved injection overflow diagnostics with rank, particle counts,
  injection index, capacity, species count, adapter mode, and API path.
- Reported a clear region-weight precondition error when Fortran callers set
  weights before context/region configuration.
- Kept weighted rebalance schedule load accounting balanced after assigning a
  weighted transfer.
- Reused stable weighted secondary schedules when particles remain inside the
  existing primary/secondary family, avoiding repeated weighted rebalance on
  unchanged ownership.

### Verification

- `git diff --check`
- `bash tests/test_particle_contract_audit.sh`
- `bash scripts/fpm-build-test.sh`
- `bash scripts/test.sh`

## v2.3.1 - 2026-05-30

### Added

- Added Level 4p/4s Fortran runtime transbound coverage for default and
  weighted secondary paths.

### Fixed

- Made Level 4p/4s Fortran per-grid histogram wrappers allocate their internal
  grids safely instead of treating a Fortran scalar argument as an offset
  C-side grid buffer.
- Converted Level 4p/4s Fortran boundary condition ids before storing the
  Level 4 mapping boundary table.

### Verification

- `git diff --check`
- `bash tests/test_particle_contract_audit.sh`
- `bash -n scripts/docker-build-test.sh`
- KUDPC `tssrun` two-rank smoke tests for Level 4p/4s Fortran default and
  weighted-secondary paths.

## v2.3.0 - 2026-05-30

This minor release promotes Level 4p/4s into the supported v2 API surface and
adds runtime coverage for weighted secondary transbound.

### Changed

- Promoted Level 4p/4s from migration-smoke coverage to supported v2 API
  coverage through the Level 4 C/Fortran entry points.
- Added successful Level 4 weighted secondary transbound coverage for both
  4p and 4s.

### Fixed

- Preserved Level 4s send counts separately from send-buffer cursors so
  weighted secondary transbound posts matching particle transfers.

### Verification

- `git diff --check`
- `bash tests/test_particle_contract_audit.sh`
- KUDPC `tssrun` two-rank smoke tests for Level 4p/4s default,
  custom-adapter, weighted-load, and weighted-secondary paths.

## v2.2.0 - 2026-05-30

This minor release advances the v2 context and particle-adapter migration while
keeping the supported public v2 scope at Level 1-3. Level 4 sources now live
only in the normal `src/` and `include/` tree and remain covered as migration
and compile-smoke paths.

### Added

- Added broader C and Fortran runtime coverage for context lifecycle, raw
  Fortran initialization, legacy Fortran compatibility entry points, public
  header C++ compatibility, and Level 4 capacity/runtime smoke checks.
- Added v2 Level 2 custom-particle samples for C and Fortran.
- Added repository-local `scripts/test.sh` as the standard release gate.
- Added v1 Markdown reproducibility checking through
  `scripts/check-v1-markdown.sh`.

### Changed

- Strengthened context ownership, particle-buffer, accounting, and default
  particle-type guards around the v2 adapter contract.
- Expanded weighted-load and particle-adapter tests so layout, callback, and
  accounting assumptions are checked directly.
- Updated C and Fortran usage documentation for context lifecycle, particle
  adapter ownership, injected-particle accounting, and API scope by level.
- Updated sample makefiles and Docker build checks to cover the current sample
  set and migration smoke paths.

### Removed

- Removed stale duplicate Level 4 source copies from `bag_src/`; canonical
  Level 4 sources are under `src/c`, `src/fortran`, and `include`.

### Verification

- `bash scripts/test.sh`
- `git diff --check`
- `PYTHON=/tmp/ohhelp2-doc-check-venv/bin/python bash scripts/check-v1-markdown.sh`

## v2.1.3 - 2026-05-24

This patch release publishes the repository with clarified licensing and keeps
the supported v2 scope at Level 1-3.

### Fixed

- Preserved integer-region `map_to_subdomain` routing when Level 3
  position-field helpers are attached to a particle adapter.
- Finalized pending injected particles before `oh_context_set_total_particles()`
  / `oh2_set_total_particles()` recomputes particle totals and buffer offsets.
- Documented Level 1-3 `transbound` return modes separately from historical
  compatibility mode constants.

### License

- Added repository-level license summary in `LICENSE.md`.
- Renamed `LISENCES/` to `LICENSES/`.
- Reproduced the original OhHelp non-commercial notice and the MIT text for
  contributions by Jin Nakazono under `LICENSES/`.
- Clarified that the repository as a whole should be treated as
  `LicenseRef-OhHelp-NonCommercial AND MIT`.

### Verification

- `git diff --check`
- `bash tests/test_particle_contract_audit.sh`
- Docker `mpicc` / `mpifort` full build and runtime smoke:
  `scripts/docker-build-test.sh`
- Docker Intel MPI C lifecycle and POS_AWARE lifecycle smoke tests.

## v2.1.2 - 2026-05-24

This patch release fixes two downstream migration issues reported from DRIFT
while keeping the supported v2 scope at Level 1-3.

### Fixed

- Fixed default fpm dependency builds so Level 4 C translation units compile
  without downstream users defining `OH_LIB_LEVEL_4P` or `OH_LIB_LEVEL_4S`.
- Added the Fortran v2 helper `oh_context_configure_level3_legacy()` for
  migration code that still has the old active-decomposition sentinel and
  one-based Level 3 boundary IDs.

### Documentation

- Documented the Level 4 fpm build guard in the v2 level-scope design note.
- Documented the Fortran Level 3 legacy configuration helper in the v2 usage
  and context design guides.

### Verification

- `bash tests/test_particle_contract_audit.sh`
- Docker `mpicc` compile check for Level 4 C sources with and without Level 4
  macros.
- Docker fpm builds:
  - `fpm build --compiler mpifort --c-compiler mpicc`
  - `fpm build --compiler mpiifx --c-compiler mpiicx`

## v2.1.1 - 2026-05-24

This patch release keeps the supported scope at Level 1-3 and promotes the
non-default context path from migration-only smoke coverage to a runtime-covered
C/Fortran use path.

### Added

- Added named public `currmode` constants for C and Fortran:
  - `OH_MODE_NORMAL_PRIMARY`
  - `OH_MODE_NORMAL_SECONDARY`
  - `OH_MODE_REBALANCE_SECONDARY`
  - `OH_MODE_ANY_PRIMARY`
  - `OH_MODE_ANY_SECONDARY`
- Added C and Fortran runtime smoke coverage for two heap-owned non-default
  contexts on the same communicator.
- Added direct runtime coverage for `oh_context_transbound1()`,
  `oh_context_transbound2()`, and `oh_context_transbound3()` on non-default
  contexts.

### Changed

- Level-2 injection state entry points now preserve layout opacity by accepting
  `void *` particle pointers internally instead of forcing context callers back
  through `struct S_particle *`.
- Documentation now states that C and Fortran can use non-default Level 1-3
  contexts, with Level 3 geometry, mapping, field facade, particle/accounting
  binding, and transbound calls covered by Docker runtime tests.

### Verification

- `bash tests/test_particle_contract_audit.sh`
- Docker build/runtime smoke using Ubuntu 24.04 with `mpicc`, `gfortran`,
  `mpich`, and `libmpich-dev`: `scripts/docker-build-test.sh`

## v2.1.0 - 2026-05-24

This minor release keeps the supported scope at Level 1-3 and adds explicit
lifecycle control for the mutable particle state that OhHelp stores in the
default context.

### Added

- Added particle-buffer binding APIs:
  - `oh_context_bind_particles()`
  - `oh_context_unbind_particles()`
- Added particle accounting binding APIs for `nphgram`, `totalp`, and `pbase`:
  - `oh_context_bind_particle_accounting()`
  - `oh_context_unbind_particle_accounting()`
- Added storage ownership flags:
  - `OH_PARTICLES_BORROWED`
  - `OH_PARTICLES_OWNED`
- Added matching Fortran `ohhelp_v2` bindings for particle buffer and
  accounting state binding.
- Added guards so transfer calls fail clearly when required particle buffer or
  accounting state is not bound.

### Documentation

- Documented the lifetime and ownership contract for particle buffers,
  accounting arrays, adapters, MPI datatypes, and callback state.
- Clarified that explicit binding currently targets the default context, while
  fully independent non-default contexts remain the next v2.x refactor.

### Release Scope

- Level 1-3 remain the supported API surface.
- Level 4p/4s remain under compile coverage only; full v2 support is deferred
  to v2.x.
- This release is intended as the last checkpoint before continuing the global
  context migration.

### Verification

- `bash tests/test_particle_contract_audit.sh`
- Docker build smoke using Ubuntu 24.04 with `mpicc`, `gfortran`, `mpich`, and
  `libmpich-dev`: `scripts/docker-build-test.sh`

## v2.0.1 - 2026-05-23

This patch release keeps the v2.0 supported scope at Level 1-3 and adds the
missing Fortran raw initialization path for custom particle layouts.

### Added

- Added `ohhelp_v2` raw init bridge APIs:
  - `oh2_init_raw()`
  - `oh3_init_raw()`
- Added `oh_mycomm_v2` for C-interoperable Fortran raw init calls.
- Added C bridge entry points for raw init:
  - `oh_fortran_oh2_init_raw()`
  - `oh_fortran_oh3_init_raw()`
- Added compile-smoke coverage for Fortran custom particle layout init through
  `tests/test_oh_v2_fortran.F90`.

### Documentation

- Updated Fortran usage docs to describe `c_loc()`-based raw init for arbitrary
  `bind(C)` particle layouts.
- Clarified that the traditional Fortran `oh_init()` path remains available for
  the default `type(oh_particle)` layout.

### Release Scope

- Level 1-3 remain the supported v2.0 API surface.
- Level 4p/4s remain under compile coverage only; full v2 support is deferred
  to v2.x.
- The context API still targets the default OhHelp instance. Fully independent
  multiple contexts remain a v2.x task.

### License Notice

This repository contains code derived from the original OhHelp software. Some
original source files include a non-commercial-use notice. Commercial use of
the repository as a whole has not been confirmed.

## v2.0.0 - 2026-05-22

Initial release of the independent `ohhelp2` v2 line.

### Highlights

- Renamed the package/repository line to `ohhelp2`.
- Supported Level 1-3 as the primary usable scope.
- Deferred full Level 4p/4s v2 support to v2.x while keeping compile coverage.
- Added default-context wrappers for Level 1-3 operations through
  `oh_context_*`.
- Added `ohhelp_v2` Fortran bindings for context handles and opaque particle
  adapter handles.
- Added weighted region load support through `oh_set_region_weights()`.
