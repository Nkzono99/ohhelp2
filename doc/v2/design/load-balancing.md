# Weighted Load Balancing

v2 balances estimated work, not only particle count.

For historical count-based behavior, see [`../../v1/`](../../v1/).

![Particles in 4 by 4 regions and the number of particles per process. 420 particles gather in region 5; after OhHelp shared the work every process has 100](../figures/overview.en.svg)

The bars are the output of [`balance_example.c`](../figures/balance_example.c)
with the default weights. The process of region `m` always keeps region `m`
(primary) and takes particles of at most one more region (secondary).

## Load Model

Each region has a `double` / `real(c_double)` weight. The scheduler computes:

```text
region load = local particle count in that region * region weight
target load = total weighted load / number of nodes
```

Transfer schedules still move integer particle counts. Weights affect the
amount of load each region contributes to the target and rebalance decision.

Weights must be finite and greater than zero. Passing `NULL` resets all region
weights to `1.0` and disables non-uniform weighted mode. Supplying all `1.0`
weights also uses count-equivalent behavior, even though the load helper uses
the same weighted formula.

When a weighted rebalance chooses how many particles to transfer from a donor
region, it rounds up the receiver's load deficit divided by the donor region
weight and caps the result by the donor's available integer particle count.

## Loads of a Process

A process can have work that stays with it whatever particles it holds, such as
injecting particles into its region or writing output for others. Its load is
then

```text
process load = own load + load of the primary particles + load of the secondary particles
```

in the unit of a region load. A negative own load stands for a process that
gets through its particles faster than the region weights say.

The target is no longer the average. It is the level that the region loads
reach when they are poured over the processes like water over an uneven floor:
`sum(max(0, level - own load)) = total weighted load`. A process whose own load
is above the level gets no particles, and the others share what it cannot take.
The limit of a process is `max(level, own load) + level * maxfrac / 100`.

Some rules of the rebalance take the particles into account that a process has
left, because a process with a large own load may have few. The process that
gives first is the one with the most load above the level, counting no more
than its particles, among those that have enough to fill up the helper. A helper stays with the region it helped before only if that
region has enough particles to fill it up. And a process helps one region only,
so that some processes can stay above the level. The largest excess is
remembered and added to the limit as long as the families stay as they are,
since rebalancing again right away would not get further; it fades by 1% per `transbound`, so that the schedule tries again
as the loads change.

Adding the same amount to all own loads does not change who gets how many
particles in a rebalance, but it raises the level and with it the limit.

Without own loads (`NULL`, or zeros only) none of this applies and the schedule
is the one described above, bit for bit. With own loads the weighted path is
used even if all region weights are `1.0`.

```c
oh_context_set_process_loads_n(ctx, loads, nranks);   /* NULL removes them */
```

```fortran
call oh_context_set_process_loads(ctx, loads)         ! without loads: removes them
```

## C

```c
double weights[nregions];
/* fill weights; pass NULL to reset all weights to 1.0 */
oh_context_set_region_weights_n(ctx, weights, nregions);
```

`oh_context_region_count(ctx)` returns the required array length. Setting
weights requires configured region storage, which is established by
`oh_context_configure_particles()`, `oh3_init_raw()`, or the equivalent
Level-1/2/3 initialization path. It does not require Level 3 geometry.
`oh_context_is_level3_configured(ctx)` can be used separately when an
application needs to gate geometry-dependent work.
`oh_context_set_region_weights(ctx, weights)` remains as an uncounted
compatibility shim; new C code should prefer the counted form.

## Fortran

```fortran
real(c_double), target :: weights(nregions)

call oh_context_set_region_weights(ctx, weights)
```

`size(weights)` must match the number of regions/nodes in the context. Weights
must remain valid through the call. OhHelp copies them into the context-owned
state.

## Default Weight

If no weights are supplied, every region has weight `1.0`. That reduces the v2
metric to particle-count balancing. The current migration code keeps this case
on the count-equivalent compatibility path; non-uniform positive weights select
the weighted-load rebalance path.

Weighted mode reuses the current secondary schedule as long as the loads fit.
Particles that are outside the family of the region they are in (those that
crossed a region boundary, and injected ones) are handed to the owner and the
helpers of that region, the least loaded first, until all of them reach a
common load. No other particle moves, and the family communicators stay as they
are. A weighted rebalance happens only when a process would exceed the load
limit (`average load * (100 + maxfrac) / 100`) or its particle buffer.

The count-equivalent path does the same with particle counts, as the original
OhHelp does. It can also take particles away from a process to stay under the
limit; the weighted path leaves that to the rebalance. A simulation moves
particles across region boundaries in every step, so these stable schedules are
what keeps secondary mode from rebuilding its families every step.

The loads drift between two rebalances, and new weights change them at once, so
the imbalance to expect in weighted mode is anything up to `maxfrac`. A smaller
`maxfrac` buys a better balance with more rebalances.

Every process derives the schedule by itself from the replicated counts and
weights. All processes therefore have to set the same weights, between the same
two `transbound` calls.

## What a Transbound Exchanges First

![Up to v2.6.0 a process sent its counts to all processes; since v2.7.0 it sends them only to the owners of the regions adjacent to its own and its helped region](../figures/transbound-exchange.svg)

Before it decides anything, a transbound makes three things known: to every
process, how many particles each other process holds for its region; to all
processes, the population of every region and, in secondary mode, how many
particles every process keeps where they are; and whether a particle left the
neighborhood it was in (the "anywhere" mode).

A process can hold particles for a region without the "anywhere" mode only if
the region is adjacent to its own region or, as a helper, to the region it
helps. It sends its counts for a region to these processes alone, as
non-blocking point-to-point messages: at most 26 in primary mode and 53 in
secondary mode, whatever the number of processes. The process of region `m`
receives from the regions `m` is adjacent to and from their helpers. Both
sides read this from data that all processes hold (the neighbors of every
region, gathered once, and the family tree), so the messages match whatever
the counts are.

One `MPI_Allreduce` follows. Every process fills its own slots of an array of
zeros and all processes sum the arrays: the population of its region (the sum
of the counts it received) and, in secondary mode, its staying primary and
secondary particles packed into one 64-bit integer. Two more slots count the
processes that saw a particle outside its neighborhood (the "anywhere" flag)
and those that hold a count their messages did not carry. The sums are exact,
so all processes get the values a gather would give them; the reduction is
used because a gather of the same size is several times slower on a few
hundred processes. A particle that jumped over regions shows up as a count
that was not carried. All processes then repeat the exchange with the complete
`MPI_Alltoall`, and reduce again. The tables are the same as those of the
complete exchange in both cases.

The load of a region is its population times its weight, computed by every
process from the summed population. It does not depend on the order in which
MPI sums, and with weights of `1.0` it equals the population exactly. With
non-uniform weights it can differ in the last bits from the sum of the
per-process products that v2.6.0 reduced.

Up to v2.6.0 a transbound called `MPI_Alltoall` on the histograms (a message
to every process), two `MPI_Allreduce` (population and load) and, in secondary
mode, two `MPI_Allgather` (staying particles). `OH_STEP_COLLECTIVES=legacy` in
the environment of all processes selects that sequence; it exists to compare
timings and results.

## Integer Donor Assignments and Heap Ordering

The count-equivalent compatibility path rounds per-process targets to the
floor or ceiling of the global average. An old parent is eligible for reuse
only when its remaining primary particles can supply the receiver's entire
secondary assignment. Otherwise the scheduler selects the largest remaining
donor. A floor-average donor must not be overdrawn to satisfy a ceil-average
receiver; no particle counts are clipped or invented to repair a schedule.
Non-uniform weighted mode keeps its existing weighted transfer calculation
and its cap on the donor's available integer particles.

Both paths share indexed heaps. Removing an arbitrary old parent from a heap
must repair the replacement item upwards when it outranks its new parent,
or downwards otherwise. This preserves ordering for both particle-count keys
and weighted-load keys.

The standard test gate exercises the actual scheduler implementation with
arbitrary heap removals and checks primary/secondary particle conservation,
non-negative donor remainders, and floor/ceiling process totals across
deterministic count-based rebalance trees.
