/* A process that helps a region emits particles into the regions around it.

   On a periodic row of processes region 0 holds almost all the particles, so
   the other processes help it or each other. Every helper then injects one
   particle into the region it helps and into each region adjacent to that one,
   most of which are far from its own region. These particles move like the
   secondary particles of the helper, by one region at most. The transbound has
   to stay in the normal access mode (a global exchange in "anywhere" mode is
   for particles that jump over regions), and to deliver every particle.

     - step 1 leaves the injected particles pending, step 2 finalizes them with
       oh_context_set_total_particles() before the transbound;
     - removing an injected particle, and removing and remapping it, has to
       undo and redo exactly the count of the injection;
     - in step 3 all particles move on by one region before the injection. The
       families are rebuilt, and the helpers of a region now help the one beside
       it, into which they have injected particles. These stay in the process,
       and have to come from the injection area into the secondary particles.

   usage: test_oh_inject_beside_helped aos|soa   (6 processes or more) */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ohhelp_c.h"
#include "ohhelp1_internal.h"
#include "oh_context_internal.h"

enum { WIDTH = 8 };

struct particle {
  double x, y, z, id;
  int region, species;
};

static int rank, nranks, use_soa;
static oh_context *ctx;
static struct particle *aos;
static double *column_x, *column_y, *column_z, *column_id;
static int *column_region, *column_species;

static void
put(int i, struct particle p) {
  if (!use_soa) { aos[i] = p;  return; }
  column_x[i] = p.x;  column_y[i] = p.y;  column_z[i] = p.z;
  column_id[i] = p.id;  column_region[i] = p.region;
  column_species[i] = p.species;
}

static int region_of(int i) { return use_soa ? column_region[i] : aos[i].region; }
static double id_of(int i) { return use_soa ? column_id[i] : aos[i].id; }

static struct particle
make(int region, double id) {
  struct particle p = {region * WIDTH + 0.5 * WIDTH, 0.5 * WIDTH, 0.5 * WIDTH,
                       id, region, 1};
  return p;
}

/* Inject p. With `keep` 0 remove the copy again, with 2 remove and remap it.
   `hist` (n_hist entries) has to follow. */
static void
inject(struct particle p, int keep, int *hist, int n_hist) {
  int *before = (int *)malloc((size_t)n_hist * 2 * sizeof(int));
  int *counted = before + n_hist;

  assert(before);
  memcpy(before, hist, (size_t)n_hist * sizeof(int));
  if (use_soa) {
    const void *values[6] = {&p.x, &p.y, &p.z, &p.id, &p.region, &p.species};
    oh_particle_ref ref;
    assert(oh_context_inject_soa_particle(ctx, values, 6, &ref) == MPI_SUCCESS);
    memcpy(counted, hist, (size_t)n_hist * sizeof(int));
    if (keep != 1) {
      assert(oh_context_remove_injected_particle_ref(ctx, ref) == MPI_SUCCESS);
      assert(memcmp(before, hist, (size_t)n_hist * sizeof(int)) == 0);
    }
    if (keep == 2) {
      column_region[ref.index] = p.region;
      assert(oh_context_remap_injected_particle_ref(ctx, ref) == MPI_SUCCESS);
    }
  } else {
    struct particle *copy =
      (struct particle *)oh_context_inject_particle_get(ctx, &p);
    memcpy(counted, hist, (size_t)n_hist * sizeof(int));
    if (keep != 1) {
      oh_context_remove_injected_particle(ctx, copy);
      assert(memcmp(before, hist, (size_t)n_hist * sizeof(int)) == 0);
    }
    if (keep == 2) {
      copy->region = p.region;
      oh_context_remap_injected_particle(ctx, copy);
    }
  }
  assert(memcmp(before, counted, (size_t)n_hist * sizeof(int)) != 0);
  if (keep) assert(memcmp(counted, hist, (size_t)n_hist * sizeof(int)) == 0);
  free(before);
}

int
main(int argc, char **argv) {
  int pc[OH_DIMENSION], sc[OH_DIMENSION][2], bc[OH_DIMENSION][2] = {{0}};
  int ft[2][OH_FTYPE_N] = {{1, 0, 1, 0, 0, 0, 1}, {-1, 0, 0, 0, 0, 0, 0}};
  int cf[] = {-1}, fsizes[OH_DIMENSION * 2], sdid[2];
  int *hist, *total, *base, *expected, *found;
  int capacity, d, i, step, n_local, mode = OH_MODE_NORMAL_PRIMARY;
  double next_id;
  MPI_Datatype type = MPI_DATATYPE_NULL;

  MPI_Init(&argc, &argv);
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_size(MPI_COMM_WORLD, &nranks);
  assert(argc == 2 && nranks >= 6);
  use_soa = strcmp(argv[1], "soa") == 0;
  capacity = 500 * nranks;
  hist = (int *)calloc((size_t)(2 * nranks), sizeof(int));
  total = (int *)calloc(2, sizeof(int));
  base = (int *)calloc(3, sizeof(int));
  expected = (int *)calloc((size_t)(2 * nranks), sizeof(int));
  assert(hist && total && base && expected);
  found = expected + nranks;

  assert(oh_context_create(MPI_COMM_WORLD, &ctx) == MPI_SUCCESS);
  oh_context_configure_particles(ctx, 1, 20);
  if (use_soa) {
    const oh_particle_field fields[] = {
      {0, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_X, sizeof(double)},
      {1, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_Y, sizeof(double)},
      {2, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_Z, sizeof(double)},
      {3, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_PAYLOAD, sizeof(double)},
      {4, OH_PARTICLE_FIELD_INT, OH_PARTICLE_ROLE_REGION, sizeof(int)},
      {5, OH_PARTICLE_FIELD_INT, OH_PARTICLE_ROLE_SPECIES, sizeof(int)}
    };
    assert(oh_context_set_particle_storage(ctx, OH_PARTICLE_STORAGE_SOA) ==
           MPI_SUCCESS);
    assert(oh_context_configure_soa(ctx, fields, 6, 1) == MPI_SUCCESS);
  }
  for (d = 0; d < OH_DIMENSION; d++) {
    pc[d] = d == 0 ? nranks : 1;
    sc[d][0] = 0;  sc[d][1] = pc[d] * WIDTH;
  }
  oh_context_configure_level3(ctx, pc, NULL, &sc[0][0], 2, &bc[0][0], NULL,
                              &ft[0][0], cf, NULL, fsizes);
  oh_context_bind_region_ids(ctx, sdid, OH_PARTICLES_BORROWED);
  if (use_soa) {
    void *columns[6];
    column_x = (double *)calloc((size_t)capacity * 4, sizeof(double));
    column_region = (int *)calloc((size_t)capacity * 2, sizeof(int));
    assert(column_x && column_region);
    column_y = column_x + capacity;  column_z = column_y + capacity;
    column_id = column_z + capacity;  column_species = column_region + capacity;
    columns[0] = column_x;  columns[1] = column_y;  columns[2] = column_z;
    columns[3] = column_id;  columns[4] = column_region;
    columns[5] = column_species;
    assert(oh_context_bind_soa_particles(ctx, columns, 6, capacity,
                                         OH_PARTICLES_BORROWED) == MPI_SUCCESS);
  } else {
    oh_particle_adapter adapter;
    aos = (struct particle *)calloc((size_t)capacity, sizeof(*aos));
    assert(aos);
    assert(oh_particle_adapter_make_byte_type(sizeof(*aos), &type) ==
           MPI_SUCCESS);
    adapter = oh_default_particle_adapter(type);
    adapter.stride = sizeof(*aos);
    oh_particle_adapter_use_int_fields(&adapter,
                                       offsetof(struct particle, region),
                                       offsetof(struct particle, species));
    oh_particle_adapter_set_species_base(&adapter, 1);
    oh_context_set_particle_adapter(ctx, &adapter);
    oh_context_bind_particles(ctx, aos, capacity, OH_PARTICLES_BORROWED);
  }
  oh_context_bind_particle_accounting(ctx, &hist, &total, &base,
                                      OH_PARTICLES_BORROWED);

  n_local = rank == 0 ? 400 * nranks : 20;
  next_id = 1.0 + rank * 1.0e6;
  for (i = 0; i < n_local; i++)  put(i, make(rank, next_id++));
  hist[rank] = n_local;
  oh_context_set_total_particles(ctx);

  for (step = 0; step < 4; step++) {
    const int helped = step > 0 ? sdid[1] : -1;
    double ids[2] = {0.0, 0.0};
    int far_away = 0;

    if (step > 0) {
      if (step == 3)
        for (i = 0; i < total[0] + total[1]; i++)
          put(i, make((region_of(i) + 1) % nranks, id_of(i)));
      memset(hist, 0, (size_t)(2 * nranks) * sizeof(int));
      for (i = 0; i < total[0] + total[1]; i++)
        hist[(i < total[0] ? 0 : nranks) + region_of(i)]++;
      for (i = -1; helped >= 0 && i <= 1; i++) {
        const int to = (helped + i + nranks) % nranks;
        const int away = (to - rank + nranks) % nranks;
        /* One is kept, one is removed, one is removed and counted again. */
        inject(make(to, next_id++), 1, hist, 2 * nranks);
        inject(make(to, -1.0e9), 0, hist, 2 * nranks);
        inject(make(to, next_id++), 2, hist, 2 * nranks);
        if (to != helped && away > 1 && away < nranks - 1)  far_away++;
      }
      MPI_Allreduce(MPI_IN_PLACE, &far_away, 1, MPI_INT, MPI_SUM,
                    MPI_COMM_WORLD);
      assert(far_away > 0);
      for (i = 0; i < total[0] + total[1] + ctx->n_of_injections; i++)
        if (region_of(i) >= 0)  ids[0] += id_of(i);
    } else {
      for (i = 0; i < n_local; i++)  ids[0] += id_of(i);
    }
    if (step == 2) {
      int *pending = (int *)malloc((size_t)(2 * nranks) * sizeof(int));
      assert(pending);
      memcpy(pending, hist, (size_t)(2 * nranks) * sizeof(int));
      oh_context_set_total_particles(ctx);
      assert(ctx->n_of_injections == 0);
      assert(memcmp(pending, hist, (size_t)(2 * nranks) * sizeof(int)) == 0);
      free(pending);
    }
    for (i = 0; i < nranks; i++)  expected[i] = hist[i] + hist[nranks + i];
    MPI_Allreduce(MPI_IN_PLACE, expected, nranks, MPI_INT, MPI_SUM,
                  MPI_COMM_WORLD);

    mode = oh_context_transbound3(ctx, mode, 0);

    assert(mode != OH_MODE_NORMAL_PRIMARY);
    if (ctx->acc_mode) {
      if (rank == 0)
        fprintf(stderr, "step %d: a particle beside the helped region was "
                "taken for one that jumped over regions\n", step);
      MPI_Abort(MPI_COMM_WORLD, 1);
    }
    memset(found, 0, (size_t)nranks * sizeof(int));
    for (i = 0; i < total[0] + total[1]; i++) {
      assert(region_of(i) == (i < total[0] ? rank : sdid[1]));
      found[region_of(i)]++;
      ids[1] += id_of(i);
    }
    MPI_Allreduce(MPI_IN_PLACE, found, nranks, MPI_INT, MPI_SUM,
                  MPI_COMM_WORLD);
    MPI_Allreduce(MPI_IN_PLACE, ids, 2, MPI_DOUBLE, MPI_SUM, MPI_COMM_WORLD);
    for (i = 0; i < nranks; i++)  assert(found[i] == expected[i]);
    assert(ids[0] == ids[1]);
    if (rank == 0 && step > 0)
      printf("step %d: %d particles injected beside a helped region, away "
             "from the own one\n", step, 2 * far_away);
    if (step == 3) {
      const int away = helped < 0 ? 0 : (helped + 1 - rank + nranks) % nranks;
      int moved_on = away > 1 && away < nranks - 1 &&
                     sdid[1] == (helped + 1) % nranks;
      MPI_Allreduce(MPI_IN_PLACE, &moved_on, 1, MPI_INT, MPI_SUM,
                    MPI_COMM_WORLD);
      assert(mode == OH_MODE_REBALANCE_SECONDARY && moved_on > 0);
      if (rank == 0)
        printf("step %d: %d processes help the region beside the one they "
               "helped\n", step, moved_on);
    }
    if (mode == OH_MODE_REBALANCE_SECONDARY)  mode = OH_MODE_NORMAL_SECONDARY;
  }

  oh_context_unbind_particle_accounting(ctx);
  oh_context_unbind_particles(ctx);
  oh_context_unbind_region_ids(ctx);
  oh_context_destroy(ctx);
  if (type != MPI_DATATYPE_NULL)  MPI_Type_free(&type);
  free(aos);  free(column_x);  free(column_region);
  free(hist);  free(total);  free(base);  free(expected);
  if (rank == 0)
    printf("test_oh_inject_beside_helped %s: ok (n=%d)\n", argv[1], nranks);
  MPI_Finalize();
  return 0;
}
