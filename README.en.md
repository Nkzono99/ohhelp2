# ohhelp2

> Lang: [日本語](README.md) | **English**

OhHelp balances the particle load of MPI particle-in-cell (PIC) simulations.
Processes with few particles take over a part of the particles of a crowded
region, while the domain decomposition stays as it is. The method is by
Nakashima et al. [^nakashima_2009] and is mainly used for plasma simulations
in which the particle density is non-uniform and changes with time.

![Particles in 4 by 4 regions and the number of particles per process. 420 particles gather in region 5; after OhHelp shared the work every process has 100](doc/v2/figures/overview.en.svg)

*The bars are the output of [`balance_example.c`](doc/v2/figures/balance_example.c)
on 16 processes.*

This repository is the independent v2 line of the library. It does not keep the
API of v1.

## Features

- **Your own particle layout**: records of any `struct` or derived type (AoS),
  or one array per field (SoA).
- **Weighted load**: regions can have different costs per particle.
- **Independent contexts**: one program can balance several simulations.
- **Four levels**: leave only the schedule to OhHelp (Level 1), or also the
  particle transfer (Level 2), the mapping and field exchange (Level 3), and
  sorting by grid point (Level 4p/4s).
- **C and Fortran**: the Fortran module `ohhelp_v2` offers contexts, particle
  adapter handles, and the bridge for v1 argument lists
  (`oh2_init_raw()` / `oh3_init_raw()`).

## Install

With [fpm](https://fpm.fortran-lang.org/), add this to `fpm.toml`:

```toml
[dependencies]
ohhelp2 = { git = "https://github.com/Nkzono99/ohhelp2", tag = "v2.7.2" }
```

Build with the MPI compiler wrappers:

```sh
fpm build --compiler mpifort --c-compiler mpicc
```

Without fpm, compile the sources directly; `oh_v2.F90` is needed only for Fortran:

```sh
mpicc -c -Iinclude src/c/*.c
mpifort -c -Iinclude src/fortran/oh_v2.F90
ar rcs libohhelp2.a *.o
```

Pass these macros to both the library and the program that uses it:

| Macro | Meaning |
| --- | --- |
| `-DOH_DIMENSION=2` | number of space dimensions (1 to 3, default 3) |
| `-DOH_LIB_LEVEL_4P` / `-DOH_LIB_LEVEL_4S` | build Level 4p / 4s |

## Documentation

The usage guide is written in Japanese; its code and figures show the calls in
order. The design guide is in English.

| Read | For |
| --- | --- |
| [How OhHelp works](doc/v2/usage/concepts.md) | what a process owns, who helps whom, one step |
| PIC integration: [C](doc/v2/usage/pic-lifecycle.md), [Fortran](doc/v2/usage/pic-lifecycle-fortran.md) | the calls in order |
| [Geometry and fields](doc/v2/usage/level3-geometry.md) | arguments of `oh_context_configure_level3()` |
| Levels and functions: [C](doc/v2/usage/api-by-level.md), [Fortran](doc/v2/usage/api-by-level-fortran.md) | choosing a level |
| Particle layout and weights: [C](doc/v2/usage/v2-particle-and-weight.md), [Fortran](doc/v2/usage/v2-particle-and-weight-fortran.md) | adapters, region weights |
| [SoA particles](doc/v2/usage/soa-particles.md) | one array per field |
| [Design guide](doc/v2/design/README.md) | implementation and contracts |
| [v1 manuals](doc/v1/) | the original OhHelp |

## Development checks

The figures in `doc/v2/figures/` are drawn by `make_figures.py` in the same
directory; edit the script and rerun it (`--check` compares without writing).

Run the standard local gate from the repository root:

```sh
bash scripts/test.sh
```

This gate expects MPI C, Fortran, and C++ compiler wrappers (`mpicc` or
`MPICC`, `mpifort` or `MPIFC`, `mpic++` or `MPICXX`), `mpirun` or `MPIRUN`,
`fpm`, and `timeout`. MPI test timeout defaults to `60s` and can be overridden
with `TEST_TIMEOUT`. The fpm gate is a package build check; runtime coverage
comes from `scripts/docker-build-test.sh`. Set `OH_CHECK_FPM=0` only for local
environments that do not have fpm installed.
If OpenMPI reports too few slots in a constrained CI runner, set
`MPIRUN_FLAGS=--oversubscribe`.

Fortran and C coverage can be collected for the hand-wired MPI runtime suite
when the MPI compiler wrappers are backed by GCC/GFortran:

```sh
bash scripts/coverage.sh
```

The coverage script runs:

```sh
COVERAGE=1 bash scripts/docker-build-test.sh
```

and then writes two `gcovr` reports. `build/coverage/full/` is the
legacy-inclusive source report across `src/` and `include/`. The default
85% line coverage gate applies to the v2 modernization surface in
`build/coverage/coverage.xml` and `build/coverage/index.html`: context
objects, particle adapter support, load balancing helpers, and the Fortran v2
facade. Override the gate with `COVERAGE_MIN_LINE` only when intentionally
measuring a different threshold. MPI ranks and expected-failure cases can make
coverage counters noisy, and non-GNU compiler stacks such as NVIDIA HPC SDK or
Intel require their own coverage tooling or a GCC-backed MPI module. If an MPI
wrapper does not support OpenMPI-style `-showme:compile`, set
`FC_MPI_COMPILE_FLAGS` to the Fortran MPI module include flags for that
compiler.

Historical v1 Markdown is generated from PDFs with Python 3.10 or newer. Check
reproducibility separately after installing `requirements-doc.txt`:

```sh
bash scripts/check-v1-markdown.sh
```

If the default `python3` is older, pass a newer interpreter explicitly:

```sh
PYTHON=python3.11 bash scripts/check-v1-markdown.sh
```

## License notice

This repository contains code derived from the original OhHelp software.
Some original source files include a non-commercial-use notice.

Repository-level license information is summarized in [LICENSE.md](LICENSE.md).
The original OhHelp notice is reproduced in
[`LICENSES/OhHelp-NonCommercial.txt`](LICENSES/OhHelp-NonCommercial.txt), and
the MIT text for contributions by Jin Nakazono is reproduced in
[`LICENSES/MIT.txt`](LICENSES/MIT.txt).

The MIT License applies only to files or portions explicitly authored by Jin
Nakazono, unless otherwise stated. It does not override the license terms of
the original OhHelp code.

Commercial use of the repository as a whole has not been confirmed.
Please contact the relevant rights holders before any commercial use.

## References

[^nakashima_2009]: Nakashima, H., Y. Miyake, H. Usui, and Y. Omura (2009), OhHelp: A Scalable Domain-Decomposing Dynamic Load Balancing for Particle-in-Cell Simulations, *Proceedings of the 23rd International Conference on Supercomputing (ICS '09)*, 90–99, [doi:10.1145/1542275.1542293](https://doi.org/10.1145/1542275.1542293).
