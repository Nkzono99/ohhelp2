---
name: ohhelp-issue-response
description: Triage and answer GitHub issues and issue comments for the OhHelp v2 library (ohhelp2). Finds the real failure behind a report, names the layer that owns the fix, decides accept / reframe / defer / reject / split against the v2 design instead of applying the reporter's workaround literally, picks the validation (including what needs an MPI run), and writes the issue comment. Use when asked to look at, reproduce, fix, answer or close an issue in this repository.
---

# OhHelp Issue Response

An issue is evidence, not a specification. Find the failure mode and the user
need behind it, and implement the literal request only when it matches the
direction in `AGENTS.md`. A reporter-proposed workaround is checked against
the v2 design and the owning layer before any of it is implemented.

## Triage

1. Read the issue, its latest comments, and linked logs or repro code. Search
   related issues, recent commits, and `doc/v2/` before editing.
2. Restate the problem in repository terms and name the layer that owns the
   durable answer:
   - context/API surface,
   - particle adapter contract,
   - MPI datatype or communication path,
   - load balancing and weighting model,
   - particle accounting and injection semantics,
   - Fortran migration shim,
   - Level 4 default-context bridge (Level 4p/4s are supported v2 APIs; see
     `doc/v2/design/level-scope.md`),
   - documentation, examples, or tests.
3. Decide whether to accept, reframe, defer, reject, or split the request.
   State the decision in code comments, docs, or the issue comment when it
   affects public API, migration expectations, or project scope.
4. Implement the smallest compilable step in the owning layer, with focused
   tests and docs in the same change.

Fix in the owning layer. Do not patch symptoms in samples, wrappers, or
compatibility paths when the contract belongs in the core v2 API, particle
adapter, MPI movement, or balancing model. If an issue crosses layers, say
which one owns the long-term fix and which changes are temporary migration
support.

## Fixes to avoid

- preserving v1 behavior by adding hidden mutable globals,
- encoding user particle layout through `S_particle` / `oh_particle`,
- making particle count the durable balancing metric,
- placing Fortran compatibility rules inside unrelated C-side state or context
  globals when an adapter, wrapper, or explicit option can express them
  locally,
- patching examples or tests while leaving the core contract ambiguous,
- optimizing by weakening the adapter contract or public ABI,
- making multiple independent OhHelp instances harder to support.

A compatibility shim is acceptable when it is explicit, named as temporary in
docs or comments with the place of its long-term replacement, covered by
tests, and kept outside the core context/adapter/weighted-load abstraction.

New direct `nid`, `spec`, or coordinate field access stays inside the
documented migration boundary. If one is unavoidable, update
`doc/v2/design/particle-adapter.md` and `tests/test_particle_contract_audit.sh`
in the same change.

## Design checks by topic

- Compatibility request: decide whether it belongs in a shim, an adapter
  option, documentation, or should be intentionally broken in v2.
- Fortran indexing: distinguish internal canonical indices from external
  Fortran layout conventions (`doc/v2/design/index-conventions.md`). Prefer
  adapter-level contracts over context-wide switches.
- Particle movement: inspect ownership, lifetime, species, region id,
  `totalp`, `pbase`, injection accounting, and Level 3/secondary behavior
  together.
- MPI datatypes or buffers: verify datatype extent, ownership flags, and
  borrowed vs owned pointer lifetime.
- Balancing: identify whether the path is count-based, weight-based, or a
  documented temporary compatibility path.
- Performance: preserve the public contract first. Put hot-path
  classification or caches in context-owned/internal state rather than
  expanding public adapter structs or creating layout shortcuts.
- Docs or examples: check whether the code contract is actually unclear or
  broken. Fix the contract when needed, then document it.

## Validation

Choose the validation tied to the owning layer before editing, run the
narrowest useful set, and broaden for MPI, layout-sensitive, or public API
changes. How the gate runs, where it runs on KUDPC, and how a new test is
wired in are in `AGENTS.md` "Checks".

- Every change: `git diff --check` and
  `bash tests/test_particle_contract_audit.sh`.
- Particle layout, adapter access, or hidden field access: the audit, and
  update `doc/v2/design/particle-adapter.md` if the migration boundary moves.
- Particle adapter, species, region, injection, or context ownership:
  the lifecycle and adapter tests (`tests/test_oh_context_*lifecycle*`,
  `tests/test_oh_particle_adapter*`). `scripts/docker-build-test.sh` runs the
  whole suite; for a focused run, use that test's compile and `run_mpi` lines
  from the script.
- Balancing behavior: add or update coverage that distinguishes weighted,
  count-based, and temporary compatibility paths.
- MPI communication or datatypes: run `scripts/docker-build-test.sh` with
  both OpenMPI and an MPICH-family MPI (MPICH, or Intel MPI on KUDPC) when
  practical. On KUDPC, MPI runtime validation means a compute-node run; a
  login-node singleton run does not count.
- Fortran API: compile `src/fortran/oh_v2.F90` and run the Fortran lifecycle
  and raw-init tests (`tests/test_oh_context_lifecycle_fortran.F90`,
  `tests/test_oh_v2_fortran*.F90`).
- Public API or migration behavior: update the v2 docs or migration notes in
  the same change.
- Documentation-only responses: verify links and keep v1/v2 guidance
  separated.

## Issue comment

When commenting on, closing, or summarizing an issue-driven change, include
the parts that apply:

- the real problem and the owning layer,
- the design decision (accepted, reframed, deferred, rejected, or split), not
  just the patch summary,
- the commit hash,
- the validation commands that passed, with the MPI implementation and rank
  counts where they matter,
- remaining uncertainty and what the reporter should confirm.

Do not close an issue only because local tests pass when the reporter's case
needs confirmation; say what evidence would help if the bug persists. Keep
issue communication public when possible. If an issue is out of scope, a
duplicate, not reproducible, or better handled upstream/downstream, say so
briefly and link the evidence or docs instead of leaving it open-ended.
