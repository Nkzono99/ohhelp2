/* Secondary mode keeps its families while particles cross region boundaries.

   A count-only "simulation" on a periodic process grid drives oh1_transbound:
   two regions emit particles, every region loses a fraction of its particles,
   and in every step a part of the particles of each region walks to adjacent
   regions. The load stays uneven, so the library stays in secondary mode, and
   in every step some particles sit outside the family of the region they are
   in. Such steps must be served by the stable schedule (the mode returned is
   OH_MODE_NORMAL_SECONDARY), not by a rebalance, and in every step

     - each region keeps exactly the particles the histogram put in it,
     - no process holds more than the load limit,
     - what a process is told to send is what the receiver is told to receive.

   With "weighted" the regions have different costs per particle, which change
   every 100 steps. The limit then applies to the load (particles times the
   weight of their region) and not to the particle count. A helper of a light
   region holds more particles than the count limit; the test checks that this
   happens, so that count-based balancing cannot pass it.

   "process-loads" adds to that a load which belongs to the process, whatever
   particles it holds, and which changes every 100 steps as well (negative on
   some processes, larger than the common level on one). The limit then applies
   to the sum; the common level is the one that fills up the processes from the
   least loaded one. How far a rebalance may stay above it is what the library
   itself recorded, and the test checks that this stays small on average.

   usage: test_oh_stable_secondary [px py pz [steps [weighted|process-loads]]]
                                                      (default: n x 1 x 1) */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mpi.h>

#include "ohhelp1.h"
#include "ohhelp1_internal.h"
#include "oh_context_internal.h"
#include "oh_mode.h"

#define MAXFRAC 20

static int px, py, pz, nn;

static unsigned
next_random(unsigned *seed) {
  *seed = *seed * 1664525u + 1013904223u;
  return *seed >> 8;
}

/* A region adjacent to region r (or r itself on a grid one process wide). */
static int
random_neighbor(int r, unsigned *seed) {
  int x = r % px, y = (r / px) % py, z = r / (px * py);
  int dx = (int)(next_random(seed) % 3) - 1;
  int dy = (int)(next_random(seed) % 3) - 1;
  int dz = (int)(next_random(seed) % 3) - 1;

  return (x + dx + px) % px + (((y + dy + py) % py) + ((z + dz + pz) % pz) * py) * px;
}

/* Put `held` particles that are in region r into the histogram `hist`:
   a fraction is lost, and some of the rest walk to adjacent regions. */
static void
scatter(int *hist, int r, int held, unsigned *seed) {
  int k;

  held -= held / 50;
  hist[r] += held;
  for (k = 0; k < 4; k++) {
    int moving = (int)(next_random(seed) % (unsigned)(hist[r] / 16 + 1));
    int to = random_neighbor(r, seed);
    hist[r] -= moving;
    hist[to] += moving;
  }
}

/* Cost of a particle in region r: 1, 2 or 3, in another order in each phase. */
static double
region_weight(int r, int phase) {
  return 1.0 + (double)((r * 2 + phase) % 3);
}

/* Load of process r itself, in units of the mean load of the particles. */
static double
process_load(int r, int phase) {
  if (phase == 3)  return 0.0;                  /* back to weights only */
  if (r == phase % nn)  return 1.5;
  return 0.1 * (double)((r * 3 + phase) % 5 - 1);
}

/* The level that `total` reaches when it fills up the loads in `base`. */
static double
fill_level(const double *base, double total) {
  double low = base[0], high = base[0] + total;
  int i, k;

  for (i = 0; i < nn; i++) {
    if (base[i] < low)  low = base[i];
    if (base[i] + total > high)  high = base[i] + total;
  }
  for (k = 0; k < 200; k++) {
    double level = 0.5 * (low + high), sum = 0.0;
    for (i = 0; i < nn; i++)  if (base[i] < level)  sum += level - base[i];
    if (sum < total)  low = level;  else  high = level;
  }
  return high;
}

int
main(int argc, char **argv) {
  int *sdid = 0, *nphgram = 0, *totalp = 0, *rcounts = 0, *scounts = 0;
  int *nbor = 0, *expect, *held, *peer;
  int pcoord[3];
  int rank, i, step, steps = 400, mode = OH_MODE_NORMAL_PRIMARY;
  int stable = 0, rebalanced = 0, primary = 0, crossed_in_secondary = 0;
  int weighted = 0, over_count_limit = 0, with_process_loads = 0;
  double *weights, *own_load, sum_unreached = 0.0;
  unsigned seed;

  MPI_Init(&argc, &argv);
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_size(MPI_COMM_WORLD, &nn);
  px = nn;  py = pz = 1;
  if (argc >= 4) {
    px = atoi(argv[1]);  py = atoi(argv[2]);  pz = atoi(argv[3]);
  }
  if (argc >= 5)  steps = atoi(argv[4]);
  if (argc >= 6)  with_process_loads = strcmp(argv[5], "process-loads") == 0;
  if (argc >= 6)  weighted = with_process_loads ||
                             strcmp(argv[5], "weighted") == 0;
  if (nn < 4 || px * py * pz != nn) {
    if (rank == 0)
      printf("test_oh_stable_secondary: needs 4+ ranks and px*py*pz ranks\n");
    MPI_Finalize();
    return nn < 4 ? 0 : 1;
  }
  seed = 20261208u + 7919u * (unsigned)rank;

  pcoord[0] = px;  pcoord[1] = py;  pcoord[2] = pz;
  oh1_init(&sdid, 1, MAXFRAC, &nphgram, &totalp, &rcounts, &scounts, NULL,
           &nbor, pcoord, 0, 0, 0);
  expect = (int*)calloc((size_t)nn * 3, sizeof(int));
  assert(expect);
  held = expect + nn;  peer = held + nn;
  weights = (double*)malloc((size_t)nn * 2 * sizeof(double));
  assert(weights);
  own_load = weights + nn;
  for (i = 0; i < nn; i++)  { weights[i] = 1.0;  own_load[i] = 0.0; }

  /* nphgram[ps][0][region]: particles this process holds as primary (ps=0)
     or secondary (ps=1) that are now in `region`. */
  nphgram[rank] = 200 + (rank == 0 ? 200 * nn : 0);
  for (step = 0; step < steps; step++) {
    int crossed = 0, any_crossed, was_secondary = mode != OH_MODE_NORMAL_PRIMARY;
    long long total = 0;
    double load, total_load = 0.0, load_limit;
    int limit;

    if (step > 0) {
      int sec = sdid[1];
      scatter(nphgram, rank, totalp[0], &seed);
      if (sec >= 0)  scatter(nphgram + nn, sec, totalp[1], &seed);
      if (rank == 0)  nphgram[rank] += 6 * nn;
      if (rank == nn / 2)  nphgram[rank] += 2 * nn;
      for (i = 0; i < nn; i++) {
        if (i != rank)  crossed += nphgram[i];
        if (i != sec)  crossed += nphgram[nn + i];
      }
    }
    for (i = 0; i < nn; i++)  expect[i] = nphgram[i] + nphgram[nn + i];
    MPI_Allreduce(MPI_IN_PLACE, expect, nn, MPI_INT, MPI_SUM, MPI_COMM_WORLD);
    MPI_Allreduce(&crossed, &any_crossed, 1, MPI_INT, MPI_SUM, MPI_COMM_WORLD);
    for (i = 0; i < nn; i++)  total += expect[i];
    limit = (int)(total * (MAXFRAC + 100) / 100 / nn);

    if (weighted && step % 100 == 0) {
      for (i = 0; i < nn; i++)  weights[i] = region_weight(i, step / 100);
      oh1_set_region_weights(weights);
    }
    for (i = 0; i < nn; i++)  total_load += expect[i] * weights[i];
    load_limit = total_load * (MAXFRAC + 100) / 100 / nn;
    if (with_process_loads && step % 100 == 0) {
      for (i = 0; i < nn; i++)
        own_load[i] = process_load(i, step / 100) * total_load / nn;
      oh_context_set_process_loads_n(NULL, own_load, nn);
      assert((oh1_state()->process_loads != NULL) == (step / 100 != 3));
    }

    mode = oh1_transbound(mode, 0);

    if (mode == OH_MODE_NORMAL_PRIMARY)  primary++;
    else if (mode == OH_MODE_NORMAL_SECONDARY)  stable++;
    else  rebalanced++;
    if (was_secondary && any_crossed && mode != OH_MODE_NORMAL_PRIMARY)
      crossed_in_secondary++;

    /* Each region holds what the histogram put in it. */
    for (i = 0; i < nn; i++)  held[i] = 0;
    held[rank] = totalp[0];
    if (sdid[1] >= 0)  held[sdid[1]] += totalp[1];
    else  assert(totalp[1] == 0);
    MPI_Allreduce(MPI_IN_PLACE, held, nn, MPI_INT, MPI_SUM, MPI_COMM_WORLD);
    for (i = 0; i < nn; i++) {
      if (held[i] != expect[i]) {
        fprintf(stderr, "step %d mode %d: region %d holds %d particles, "
                "expected %d\n", step, mode, i, held[i], expect[i]);
        MPI_Abort(MPI_COMM_WORLD, 1);
      }
    }
    load = totalp[0] * weights[rank];
    if (sdid[1] >= 0)  load += totalp[1] * weights[sdid[1]];
    if (oh1_state()->process_loads) {
      double level = fill_level(own_load, total_load);
      double unreached = oh1_state()->unreached_load;
      load += own_load[rank];
      load_limit = (own_load[rank] > level ? own_load[rank] : level) +
                   (0.01 * MAXFRAC + unreached) * level;
      sum_unreached += unreached;
    }
    if (load > load_limit * (1.0 + 1.0e-12)) {
      fprintf(stderr, "step %d mode %d: rank %d has load %g, limit %g\n",
              step, mode, rank, load, load_limit);
      MPI_Abort(MPI_COMM_WORLD, 1);
    }
    if (totalp[0] + totalp[1] > limit)  over_count_limit++;
    if (!weighted && totalp[0] + totalp[1] > limit) {
      fprintf(stderr, "step %d mode %d: rank %d holds %d + %d particles, "
              "limit %d\n", step, mode, rank, totalp[0], totalp[1], limit);
      MPI_Abort(MPI_COMM_WORLD, 1);
    }

    /* scounts[ps][0][dst] of the sender is rcounts[ps][0][src] of the
       receiver. */
    {
      int ps;
      for (ps = 0; ps < 2; ps++) {
        MPI_Alltoall(scounts + ps * nn, 1, MPI_INT, peer, 1, MPI_INT,
                     MPI_COMM_WORLD);
        for (i = 0; i < nn; i++) {
          if (peer[i] != rcounts[ps * nn + i]) {
            fprintf(stderr, "step %d mode %d ps %d: rank %d sends %d to rank "
                    "%d, which expects %d\n", step, mode, ps, i, peer[i],
                    rank, rcounts[ps * nn + i]);
            MPI_Abort(MPI_COMM_WORLD, 1);
          }
        }
      }
    }
    /* As an application does after it has rebuilt its secondary data. */
    if (mode == OH_MODE_REBALANCE_SECONDARY)  mode = OH_MODE_NORMAL_SECONDARY;
  }

  MPI_Allreduce(MPI_IN_PLACE, &over_count_limit, 1, MPI_INT, MPI_SUM,
                MPI_COMM_WORLD);
  if (weighted)  assert(over_count_limit > 0);
  if (with_process_loads) {
    if (rank == 0)  printf("test_oh_stable_secondary: %.4f of the level not "
                           "reached on average\n", sum_unreached / steps);
    assert(sum_unreached / steps < 0.02);
  }
  if (rank == 0)
    printf("test_oh_stable_secondary%s: grid %dx%dx%d, %d steps: primary %d, "
           "stable secondary %d, rebalance %d; secondary steps with "
           "particles outside their region: %d\n",
           with_process_loads ? " process-loads" : weighted ? " weighted" : "",
           px, py, pz, steps,
           primary, stable, rebalanced, crossed_in_secondary);
  /* The load never evens out, and particles cross in every step. */
  assert(crossed_in_secondary > steps / 2);
  /* Most of those steps keep the families. */
  if (stable < crossed_in_secondary / 2) {
    if (rank == 0)
      fprintf(stderr, "secondary mode kept its families in only %d of %d "
              "steps with crossing particles\n", stable, crossed_in_secondary);
    MPI_Abort(MPI_COMM_WORLD, 1);
  }

  free(weights);
  free(expect);
  MPI_Barrier(MPI_COMM_WORLD);
  if (rank == 0)  printf("test_oh_stable_secondary: ok (n=%d)\n", nn);
  MPI_Finalize();
  return 0;
}
