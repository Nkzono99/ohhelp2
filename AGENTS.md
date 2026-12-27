# AGENTS.md

This repository is the v2 line of OhHelp, a dynamic load-balancing library for
MPI particle-in-cell codes. Compatibility with the v1 public API, binary
layout, or behavior is not a constraint unless a task explicitly says so.

## Direction

- Prefer a cleaner v2 design over preserving historical interfaces.
- Reduce library-wide mutable globals. New state should move toward explicit
  context objects that can support multiple independent OhHelp instances.
- Do not make `S_particle` / `oh_particle` the long-term owner of user particle
  layout. The library should operate on user-owned particle data through an
  adapter, offsets, callbacks, or an opaque byte-stride API.
- Load balancing must support non-uniform per-region particle cost. Particle
  count alone is not an acceptable balancing metric for v2.
- Keep C and Fortran users in scope, but do not block a C-side redesign merely
  to preserve v1 Fortran signatures. Add clear migration shims where useful.

## Contracts in place

The context API, the particle adapter, AoS/SoA particle storage and weighted
balancing are implemented for Level 1-4; Level 4p/4s run through the
default-context bridge, which is a supported surface. `doc/v2/design/`
describes the supported design; read the page for the layer you change.
Changes keep these contracts:

- Particle adapter: element size / stride, an MPI datatype or pack/unpack
  callbacks, and accessors for region id, species, and coordinates where
  needed.
- Weighted load: each region has a `real(8)` / `double` weight; region load =
  local particle count in that region times region weight; balancing target =
  total weighted load divided by node count; transfer schedules still move
  integer particle counts. A process can have a load of its own on top of its
  particles (`oh_context_set_process_loads_n()`); the target is then the level
  that the region loads reach when they fill up the processes. Without process
  loads the schedule stays what it is, bit for bit.
- `doc/v1/markdown/` is generated from the PDFs by
  `scripts/convert_pdfs_to_md.py` and must stay reproducible. Check with
  `bash scripts/check-v1-markdown.sh` (Python 3.10 or newer and
  `requirements-doc.txt`; the standard gate runs it only when
  `OH_CHECK_V1_MARKDOWN=1`).

## Checks

- `bash scripts/test.sh` is the standard gate and what CI runs:
  `git diff --check`, the particle contract audit, an fpm package build, then
  `scripts/docker-build-test.sh`. Environment variables and the coverage gate
  (`scripts/coverage.sh`, GCC-backed wrappers only) are in `README.en.md`
  "Development checks" (`README.md` 「開発時の検査」).
- `doc/v2/usage/` and `README.md` are in Japanese, `doc/v2/design/` and
  `README.en.md` in English. The audit looks for exact sentences in them; when
  one is reworded, change the audit in the same commit.
- The SVG files in `doc/v2/figures/` are written by `make_figures.py` there.
  Edit the script, run it, and check with `make_figures.py --check`.
- `scripts/docker-build-test.sh` does not use Docker; the name is historical.
  It compiles the library and every test with the MPI compiler wrappers into
  `build/docker/` and runs them with `mpirun` on 1 to 8 ranks. It takes no
  arguments and has no per-test selection. A new file under `tests/` runs
  only after its compile and `run_mpi` lines are added to this script; fpm
  does not discover tests here (`auto-tests = false`).
- On KUDPC, MPI programs are not run on the login node. Run the gate on a
  compute node (`tssrun`, or `sbatch` with `srun`); the "Verification" entries
  in `CHANGELOG.md` record the toolchains that have passed there (for example
  `MPICC=mpiicc MPIFC=mpiifort MPICXX=mpiicpc` with Intel MPI 2023.2).
  `git diff --check` and `bash tests/test_particle_contract_audit.sh` only
  read files and can run anywhere.

## Engineering Notes

- When handling GitHub issues or issue comments, use the repository-local
  skill at `.agents/skills/ohhelp-issue-response/SKILL.md`.
- Treat the old PDF manuals as historical references, not binding v2 specs.
- When changing balancing behavior, document whether a path is count-based,
  weight-based, or a temporary compatibility shim.
- `tests/test_particle_contract_audit.sh` is the guardrail for hidden
  particle-layout contracts. It greps sources, docs, samples and this file for
  required and forbidden text, so a reworded doc sentence can fail it. If a
  new direct `nid`/`spec`/coordinate access is intentional, update
  `doc/v2/design/particle-adapter.md` in the same change and keep the access
  inside the documented migration boundary.
- Treat injected-particle accounting as part of the particle contract. In
  Level 2/3, remap/remove APIs operate on the injected copy inside OhHelp's
  particle buffer, and remap is additive; avoid examples or code paths that
  remap an already-counted injected particle without first removing its count.
  (The audit requires the phrase "remap is additive" in this file.)
