/* The sparse histogram exchange of a transbound gives what the complete one
   gives.

   Two contexts on the same communicator get the same histograms in every
   step. One runs the sequence up to v2.6.0 (MPI_Alltoall, two MPI_Allreduce,
   and in secondary mode two MPI_Allgather; OH_STEP_COLLECTIVES=legacy), the
   other sends a histogram only to the processes that can hold a count for it
   and gathers the rest in one MPI_Allgather. After every transbound they must
   agree in the mode, the helped region, the table of counts received from the
   other processes, the population and the load of every region, the family
   tree, and

     counts:    the send and receive counts of the Level 1 schedule;
     particles: the particle buffers, byte for byte in aos and column for
                column in soa (Level 3). Every particle is in the region it
                was sent to, and the particles of a region are held by its
                family.

   The load stays uneven, so most steps are in secondary mode, with particles
   that walk to adjacent regions. In some steps a few particles jump over
   regions, and processes inject particles. A jump has to make the sparse
   context fall back to the complete exchange in that step; the test checks
   that both ways were taken (on a grid where a region has non-adjacent ones).

   usage: test_oh_step_collectives counts|aos|soa [px py pz [steps [weighted]]]
                                                     (default: n x 1 x 1) */
#define _POSIX_C_SOURCE 200112L        /* setenv() */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ohhelp_c.h"
#include "ohhelp1_internal.h"
#include "oh_context_internal.h"

#define MAXFRAC 20
enum { WIDTH = 8, LEGACY = 0, SPARSE = 1 };

struct particle {
  double x, y, z, id;
  int region, species;
};

struct twin {
  oh_context *ctx;
  int sdid[2];
  int *hist, *total, *base, *rcounts, *scounts, *nbor;
  int capacity;
  struct particle *aos;
  double *x, *y, *z, *id;
  int *region, *species;
};

static int rank, nn, px, py, pz, use_soa;
static struct twin twins[2];

static unsigned
next_random(unsigned *seed) {
  *seed = *seed * 1664525u + 1013904223u;
  return *seed >> 8;
}
static unsigned
hash2(unsigned a, unsigned b) {
  unsigned h = a * 2654435761u ^ (b + 0x9e3779b9u + (a << 6) + (a >> 2));
  h ^= h >> 15;  h *= 2246822519u;  h ^= h >> 13;
  return h;
}
static int
shifted(int r, int dx, int dy, int dz) {
  int x = r % px, y = (r / px) % py, z = r / (px * py);
  return (x + dx + px) % px +
         (((y + dy + py) % py) + ((z + dz + pz) % pz) * py) * px;
}
static int
random_neighbor(int r, unsigned h) {
  return shifted(r, (int)(h % 3) - 1, (int)((h / 3) % 3) - 1,
                 (int)((h / 9) % 3) - 1);
}
static int
adjacent(int a, int b) {
  int size[3] = {px, py, pz}, ca[3], cb[3], d;
  ca[0] = a % px;  ca[1] = (a / px) % py;  ca[2] = a / (px * py);
  cb[0] = b % px;  cb[1] = (b / px) % py;  cb[2] = b / (px * py);
  for (d = 0; d < 3; d++) {
    int dist = (ca[d] - cb[d] + size[d]) % size[d];
    if (dist > 1 && dist < size[d] - 1)  return 0;
  }
  return 1;
}
/* A region that is not adjacent to r, or r if all are. */
static int
far_region(int r) {
  int i;
  for (i = 0; i < nn; i++) {
    int c = (r + nn / 2 + i) % nn;
    if (!adjacent(r, c))  return c;
  }
  return r;
}
static double
region_weight(int r, int phase) {
  return 1.0 + (double)((r * 2 + phase) % 3);
}
static void
fail(int step, const char *what) {
  fprintf(stderr, "rank %d step %d: the sparse exchange differs in %s\n",
          rank, step, what);
  MPI_Abort(MPI_COMM_WORLD, 1);
}

/* What the two contexts keep inside, after a transbound. */
static void
compare_states(int step, int mode[2]) {
  oh_context *a = twins[LEGACY].ctx, *b = twins[SPARSE].ctx;
  int i;

  assert(a->step_exchange && a->step_exchange->mode == OH_STEP_LEGACY);
  assert(b->step_exchange && b->step_exchange->mode == OH_STEP_SPARSE);
  if (mode[0] != mode[1])  fail(step, "the mode");
  if (a->acc_mode != b->acc_mode)  fail(step, "the access mode");
  if (twins[0].sdid[1] != twins[1].sdid[1])  fail(step, "the helped region");
  if (memcmp(a->n_of_primaries, b->n_of_primaries,
             (size_t)(2 * nn) * sizeof(int)))
    fail(step, "the counts received");
  if (memcmp(a->total_particles_global, b->total_particles_global,
             (size_t)nn * sizeof(dint)))
    fail(step, "the population of the regions");
  if (memcmp(a->total_load_global, b->total_load_global,
             (size_t)nn * sizeof(double)))
    fail(step, "the load of the regions");
  if (a->n_of_particles != b->n_of_particles ||
      a->total_load != b->total_load ||
      a->n_of_local_load_max != b->n_of_local_load_max)
    fail(step, "the totals");
  if (mode[0] != OH_MODE_NORMAL_PRIMARY)
    for (i = 0; i < nn; i++)
      if (a->nodes[i].parentid != b->nodes[i].parentid)
        fail(step, "the family tree");
  if (memcmp(twins[0].total, twins[1].total, 2 * sizeof(int)))
    fail(step, "the particles held");
}

static void
report(const char *what, int steps, int weighted, const int *modes,
       int can_jump) {
  struct S_step_exchange *x = twins[SPARSE].ctx->step_exchange;

  assert(twins[LEGACY].ctx->step_exchange->steps[2] == steps);
  assert(x->steps[0] + x->steps[1] == steps && x->steps[2] == 0);
  if (rank == 0)
    printf("test_oh_step_collectives %s%s: grid %dx%dx%d, %d steps: primary "
           "%d, stable secondary %d, rebalance %d; sparse exchange in %lld, "
           "complete in %lld\n", what, weighted ? " weighted" : "", px, py, pz,
           steps, modes[0], modes[1], modes[2], x->steps[0], x->steps[1]);
  assert(x->steps[0] > steps / 2);
  if (can_jump)  assert(x->steps[1] > 0);
  else           assert(x->steps[1] == 0);
  assert(modes[1] > 0);
}

/* Level 1: histograms only. */
static void
run_counts(int steps, int weighted) {
  int pcoord[3] = {px, py, pz};
  int *hist = (int *)calloc((size_t)(2 * nn), sizeof(int));
  double *weights = (double *)malloc((size_t)nn * sizeof(double));
  int modes[3] = {0, 0, 0}, mode[2];
  int t, i, step, can_jump = far_region(0) != 0;
  unsigned seed = 20261224u + 7919u * (unsigned)rank;

  assert(hist && weights);
  for (t = 0; t < 2; t++) {
    int *sdid = NULL;
    assert(oh_context_create(MPI_COMM_WORLD, &twins[t].ctx) == MPI_SUCCESS);
    init1_state(twins[t].ctx, &sdid, 1, MAXFRAC, &twins[t].hist,
                &twins[t].total, &twins[t].rcounts, &twins[t].scounts, 0, 0,
                &twins[t].nbor, pcoord, 0, 0, 0);
    twins[t].sdid[0] = sdid[0];  twins[t].sdid[1] = sdid[1];
  }
  hist[rank] = 200 + (rank == 0 ? 200 * nn : 0);
  mode[0] = mode[1] = OH_MODE_NORMAL_PRIMARY;
  for (step = 0; step < steps; step++) {
    if (step > 0) {
      const int *total = twins[0].total;
      int sec = twins[0].sdid[1], ps;
      memset(hist, 0, (size_t)(2 * nn) * sizeof(int));
      for (ps = 0; ps < 2; ps++) {
        int r = ps == 0 ? rank : sec, k;
        int held = total[ps], *h = hist + ps * nn;
        if (r < 0)  continue;
        held -= held / 50;
        h[r] += held;
        for (k = 0; k < 4; k++) {
          int moving = (int)(next_random(&seed) % (unsigned)(h[r] / 16 + 1));
          int to = random_neighbor(r, next_random(&seed));
          h[r] -= moving;  h[to] += moving;
        }
        /* Some particles of one process jump over regions. */
        if (step % 9 == 4 && rank == step % nn && h[r] > 3) {
          h[r] -= 3;  h[far_region(r)] += 3;
        }
      }
      if (rank == 0)  hist[rank] += 6 * nn;
      if (rank == nn / 2)  hist[rank] += 2 * nn;
    }
    if (weighted && step % 100 == 0)
      for (i = 0; i < nn; i++)  weights[i] = region_weight(i, step / 100);
    for (t = 0; t < 2; t++) {
      oh_context *ctx = twins[t].ctx;
      int *sdid = ctx->subdomain_id;
      memcpy(twins[t].hist, hist, (size_t)(2 * nn) * sizeof(int));
      if (weighted && step % 100 == 0)
        oh_context_set_region_weights(ctx, weights);
      if (t == LEGACY)  setenv("OH_STEP_COLLECTIVES", "legacy", 1);
      else              unsetenv("OH_STEP_COLLECTIVES");
      mode[t] = oh_context_transbound1(ctx, mode[t], 0);
      twins[t].sdid[0] = sdid[0];  twins[t].sdid[1] = sdid[1];
    }
    compare_states(step, mode);
    if (memcmp(twins[0].rcounts, twins[1].rcounts,
               (size_t)(2 * nn) * sizeof(int)))
      fail(step, "the receive counts");
    if (memcmp(twins[0].scounts, twins[1].scounts,
               (size_t)(2 * nn) * sizeof(int)))
      fail(step, "the send counts");
    modes[mode[0] == OH_MODE_NORMAL_PRIMARY ? 0 :
          (mode[0] == OH_MODE_NORMAL_SECONDARY ? 1 : 2)]++;
    for (t = 0; t < 2; t++)
      if (mode[t] == OH_MODE_REBALANCE_SECONDARY)
        mode[t] = OH_MODE_NORMAL_SECONDARY;
  }
  report("counts", steps, weighted, modes, can_jump);
  for (t = 0; t < 2; t++)  oh_context_destroy(twins[t].ctx);
  free(hist);  free(weights);
}

static void
put(struct twin *w, int i, struct particle p) {
  if (!use_soa) { w->aos[i] = p;  return; }
  w->x[i] = p.x;  w->y[i] = p.y;  w->z[i] = p.z;  w->id[i] = p.id;
  w->region[i] = p.region;  w->species[i] = p.species;
}
static int *
region_at(struct twin *w, int i) {
  return use_soa ? w->region + i : &w->aos[i].region;
}
static double
id_at(struct twin *w, int i) {
  return use_soa ? w->id[i] : w->aos[i].id;
}
static struct particle
make(int region, double id) {
  struct particle p = {region * WIDTH + 0.5 * WIDTH, 0.5 * WIDTH, 0.5 * WIDTH,
                       id, region, 1};
  return p;
}
static void
inject(struct twin *w, struct particle p) {
  if (use_soa) {
    const void *values[6] = {&p.x, &p.y, &p.z, &p.id, &p.region, &p.species};
    oh_particle_ref ref;
    assert(oh_context_inject_soa_particle(w->ctx, values, 6, &ref) ==
           MPI_SUCCESS);
  } else {
    oh_context_inject_particle(w->ctx, &p);
  }
}
static void
make_twin(struct twin *w) {
  int pc[OH_DIMENSION], sc[OH_DIMENSION][2], bc[OH_DIMENSION][2] = {{0}};
  int ft[2][OH_FTYPE_N] = {{1, 0, 1, 0, 0, 0, 1}, {-1, 0, 0, 0, 0, 0, 0}};
  int cf[] = {-1}, fsizes[OH_DIMENSION * 2], d;
  int grid[3] = {px, py, pz};
  MPI_Datatype type = MPI_DATATYPE_NULL;

  w->capacity = 2000 * nn + 4000;
  w->hist = (int *)calloc((size_t)(2 * nn), sizeof(int));
  w->total = (int *)calloc(2, sizeof(int));
  w->base = (int *)calloc(3, sizeof(int));
  assert(w->hist && w->total && w->base);
  assert(oh_context_create(MPI_COMM_WORLD, &w->ctx) == MPI_SUCCESS);
  oh_context_configure_particles(w->ctx, 1, MAXFRAC);
  if (use_soa) {
    const oh_particle_field fields[] = {
      {0, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_X, sizeof(double)},
      {1, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_Y, sizeof(double)},
      {2, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_Z, sizeof(double)},
      {3, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_PAYLOAD, sizeof(double)},
      {4, OH_PARTICLE_FIELD_INT, OH_PARTICLE_ROLE_REGION, sizeof(int)},
      {5, OH_PARTICLE_FIELD_INT, OH_PARTICLE_ROLE_SPECIES, sizeof(int)}
    };
    assert(oh_context_set_particle_storage(w->ctx, OH_PARTICLE_STORAGE_SOA) ==
           MPI_SUCCESS);
    assert(oh_context_configure_soa(w->ctx, fields, 6, 1) == MPI_SUCCESS);
  }
  for (d = 0; d < OH_DIMENSION; d++) {
    pc[d] = d < 3 ? grid[d] : 1;
    sc[d][0] = 0;  sc[d][1] = pc[d] * WIDTH;
  }
  oh_context_configure_level3(w->ctx, pc, NULL, &sc[0][0], 2, &bc[0][0], NULL,
                              &ft[0][0], cf, NULL, fsizes);
  oh_context_bind_region_ids(w->ctx, w->sdid, OH_PARTICLES_BORROWED);
  if (use_soa) {
    void *columns[6];
    w->x = (double *)calloc((size_t)w->capacity * 4, sizeof(double));
    w->region = (int *)calloc((size_t)w->capacity * 2, sizeof(int));
    assert(w->x && w->region);
    w->y = w->x + w->capacity;  w->z = w->y + w->capacity;
    w->id = w->z + w->capacity;  w->species = w->region + w->capacity;
    columns[0] = w->x;  columns[1] = w->y;  columns[2] = w->z;
    columns[3] = w->id;  columns[4] = w->region;  columns[5] = w->species;
    assert(oh_context_bind_soa_particles(w->ctx, columns, 6, w->capacity,
                                         OH_PARTICLES_BORROWED) ==
           MPI_SUCCESS);
  } else {
    oh_particle_adapter adapter;
    w->aos = (struct particle *)calloc((size_t)w->capacity, sizeof(*w->aos));
    assert(w->aos);
    assert(oh_particle_adapter_make_byte_type(sizeof(*w->aos), &type) ==
           MPI_SUCCESS);
    adapter = oh_default_particle_adapter(type);
    adapter.stride = sizeof(*w->aos);
    oh_particle_adapter_use_int_fields(&adapter,
                                       offsetof(struct particle, region),
                                       offsetof(struct particle, species));
    oh_particle_adapter_set_species_base(&adapter, 1);
    oh_context_set_particle_adapter(w->ctx, &adapter);
    oh_context_bind_particles(w->ctx, w->aos, w->capacity,
                              OH_PARTICLES_BORROWED);
    MPI_Type_free(&type);
  }
  oh_context_bind_particle_accounting(w->ctx, &w->hist, &w->total, &w->base,
                                      OH_PARTICLES_BORROWED);
}
static void
free_twin(struct twin *w) {
  oh_context_unbind_particle_accounting(w->ctx);
  oh_context_unbind_particles(w->ctx);
  oh_context_unbind_region_ids(w->ctx);
  oh_context_destroy(w->ctx);
  free(w->aos);  free(w->x);  free(w->region);
  free(w->hist);  free(w->total);  free(w->base);
}

/* Level 3: particles in AoS or SoA storage. */
static void
run_particles(int steps, int weighted) {
  double *weights = (double *)malloc((size_t)nn * sizeof(double));
  int *expected = (int *)calloc((size_t)(2 * nn), sizeof(int));
  int *found = expected + nn;
  int modes[3] = {0, 0, 0}, mode[2];
  int t, i, step, n_local, can_jump = far_region(0) != 0;
  double next_id = 1.0 + rank * 1.0e6;

  assert(weights && expected);
  for (t = 0; t < 2; t++)  make_twin(&twins[t]);
  n_local = rank == 0 ? 400 * nn : 20;
  for (i = 0; i < n_local; i++, next_id++)
    for (t = 0; t < 2; t++)  put(&twins[t], i, make(rank, next_id));
  for (t = 0; t < 2; t++) {
    twins[t].hist[rank] = n_local;
    oh_context_set_total_particles(twins[t].ctx);
  }
  mode[0] = mode[1] = OH_MODE_NORMAL_PRIMARY;

  for (step = 0; step < steps; step++) {
    double ids[2] = {0.0, 0.0};
    int injected = 0;

    if (weighted && step % 20 == 0)
      for (i = 0; i < nn; i++)  weights[i] = region_weight(i, step / 20);
    for (t = 0; t < 2; t++) {
      struct twin *w = &twins[t];
      const int held = w->total[0] + w->total[1];
      if (step > 0) {
        memset(w->hist, 0, (size_t)(2 * nn) * sizeof(int));
        for (i = 0; i < held; i++) {
          const int ps = i < w->total[0] ? 0 : 1;
          const int from = ps == 0 ? rank : w->sdid[1];
          const unsigned h = hash2((unsigned)id_at(w, i), (unsigned)step);
          int to = from;
          if (h % 8 == 0)  to = random_neighbor(from, h / 8);
          else if (step % 7 == 3 && h % 61 == 1)  to = far_region(from);
          *region_at(w, i) = to;
          w->hist[ps * nn + to]++;
        }
        /* Region 0 and one more emit; helpers emit beside what they help. */
        if (rank == 0 || rank == nn / 2) {
          for (i = 0; i < 2 * nn; i++)
            inject(w, make(random_neighbor(rank, hash2((unsigned)i,
                                                       (unsigned)step)),
                           next_id + i));
          injected = 2 * nn;
        } else if (w->sdid[1] >= 0 && step % 3 == 0) {
          inject(w, make(random_neighbor(w->sdid[1], (unsigned)step),
                         next_id));
          injected = 1;
        }
      }
      if (t == SPARSE) {
        for (i = 0; i < held + injected; i++)
          if (*region_at(w, i) >= 0)  ids[0] += id_at(w, i);
        for (i = 0; i < nn; i++)  expected[i] = w->hist[i] + w->hist[nn + i];
      }
      if (weighted && step % 20 == 0)
        oh_context_set_region_weights(w->ctx, weights);
      if (t == LEGACY)  setenv("OH_STEP_COLLECTIVES", "legacy", 1);
      else              unsetenv("OH_STEP_COLLECTIVES");
      mode[t] = oh_context_transbound3(w->ctx, mode[t], 0);
    }
    next_id += injected;
    compare_states(step, mode);

    /* The same particles in the same slots. */
    {
      struct twin *a = &twins[LEGACY], *b = &twins[SPARSE];
      const size_t n = (size_t)(b->total[0] + b->total[1]);
      if (memcmp(a->base, b->base, 3 * sizeof(int)))
        fail(step, "the particle bases");
      if (use_soa) {
        if (memcmp(a->x, b->x, n * sizeof(double)) ||
            memcmp(a->y, b->y, n * sizeof(double)) ||
            memcmp(a->z, b->z, n * sizeof(double)) ||
            memcmp(a->id, b->id, n * sizeof(double)) ||
            memcmp(a->region, b->region, n * sizeof(int)) ||
            memcmp(a->species, b->species, n * sizeof(int)))
          fail(step, "the particle columns");
      } else if (memcmp(a->aos, b->aos, n * sizeof(struct particle))) {
        fail(step, "the particle buffer");
      }
    }
    /* Every particle is where it was sent, held by the family of its region. */
    {
      struct twin *w = &twins[SPARSE];
      memset(found, 0, (size_t)nn * sizeof(int));
      for (i = 0; i < w->total[0] + w->total[1]; i++) {
        const int r = *region_at(w, i);
        if (r != (i < w->total[0] ? rank : w->sdid[1])) {
          fprintf(stderr, "rank %d step %d: particle %d of region %d is in "
                  "the part of region %d\n", rank, step, i, r,
                  i < w->total[0] ? rank : w->sdid[1]);
          MPI_Abort(MPI_COMM_WORLD, 1);
        }
        found[r]++;
        ids[1] += id_at(w, i);
      }
      MPI_Allreduce(MPI_IN_PLACE, expected, nn, MPI_INT, MPI_SUM,
                    MPI_COMM_WORLD);
      MPI_Allreduce(MPI_IN_PLACE, found, nn, MPI_INT, MPI_SUM,
                    MPI_COMM_WORLD);
      MPI_Allreduce(MPI_IN_PLACE, ids, 2, MPI_DOUBLE, MPI_SUM,
                    MPI_COMM_WORLD);
      for (i = 0; i < nn; i++) {
        if (found[i] != expected[i]) {
          fprintf(stderr, "step %d: region %d holds %d particles, expected "
                  "%d\n", step, i, found[i], expected[i]);
          MPI_Abort(MPI_COMM_WORLD, 1);
        }
      }
      assert(ids[0] == ids[1]);
    }
    modes[mode[0] == OH_MODE_NORMAL_PRIMARY ? 0 :
          (mode[0] == OH_MODE_NORMAL_SECONDARY ? 1 : 2)]++;
    for (t = 0; t < 2; t++)
      if (mode[t] == OH_MODE_REBALANCE_SECONDARY)
        mode[t] = OH_MODE_NORMAL_SECONDARY;
  }
  report(use_soa ? "soa" : "aos", steps, weighted, modes, can_jump);
  for (t = 0; t < 2; t++)  free_twin(&twins[t]);
  free(weights);  free(expected);
}

int
main(int argc, char **argv) {
  int steps, weighted = 0, counts;

  MPI_Init(&argc, &argv);
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_size(MPI_COMM_WORLD, &nn);
  assert(argc >= 2);
  counts = strcmp(argv[1], "counts") == 0;
  use_soa = strcmp(argv[1], "soa") == 0;
  px = nn;  py = pz = 1;
  if (argc >= 5) {
    px = atoi(argv[2]);  py = atoi(argv[3]);  pz = atoi(argv[4]);
  }
  steps = counts ? 300 : 60;
  if (argc >= 6)  steps = atoi(argv[5]);
  if (argc >= 7)  weighted = strcmp(argv[6], "weighted") == 0;
  if (nn < 4 || px * py * pz != nn) {
    if (rank == 0)
      printf("test_oh_step_collectives: needs 4+ ranks and px*py*pz ranks\n");
    MPI_Finalize();
    return nn < 4 ? 0 : 1;
  }
  if (counts)  run_counts(steps, weighted);
  else         run_particles(steps, weighted);
  MPI_Barrier(MPI_COMM_WORLD);
  if (rank == 0)
    printf("test_oh_step_collectives %s: ok (n=%d)\n", argv[1], nn);
  MPI_Finalize();
  return 0;
}
