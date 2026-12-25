/* Injected particles that are taken back, and a buffer that is too small.

   removed: every process injects a few particles, does ACTION with them, and
     calls a transbound. The particles of the start and the injected ones that
     were not taken back have to be there afterwards, and nothing else. Run for
     adapters that map by the region field and by the position, for injections
     into the own region and into regions one and two away, and for transbounds
     without helpers, with the same helpers, and with new helpers.
   overflow: light regions get more particles than the buffer holds. The
     transbound has to stop with a message instead of writing past the end.
   fits: the same with a buffer that holds exactly the largest number.

   usage: test_oh_particle_guards removed|overflow|fits   (4 processes) */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mpi.h>

#include "ohhelp_c.h"

enum { WIDTH = 4, CAPACITY = 20000, INJECTED = 5 };
enum action { REMOVE, REMOVE_TWICE, REMOVE_FINALIZE, REMOVE_REMAP, KEEP, ACTIONS };
enum balance { PRIMARY, SAME_HELPERS, NEW_HELPERS, BALANCES };

struct particle { double x, y, z, id; int region, injected, kept; };

static int rank, nranks;

static struct particle
make(int region, double id) {
  struct particle p = {WIDTH*region + 0.5*WIDTH, 0.5*WIDTH, 0.5*WIDTH, id,
                       region, 0, 1};
  return p;
}

static oh_context *
make_context(int position) {
  int pcoord[3] = {nranks, 1, 1}, bcond[3][2] = {{0}};
  int scoord[3][2] = {{0, WIDTH*nranks}, {0, WIDTH}, {0, WIDTH}};
  MPI_Datatype type = MPI_DATATYPE_NULL;
  oh_particle_adapter adapter;
  oh_context *ctx = NULL;

  assert(oh_context_create(MPI_COMM_WORLD, &ctx) == MPI_SUCCESS);
  oh_context_configure_particles(ctx, 1, 20);
  oh_particle_adapter_make_byte_type(sizeof(struct particle), &type);
  adapter = oh_default_particle_adapter(type);
  adapter.stride = sizeof(struct particle);
  oh_particle_adapter_use_single_species_integer_region(
    &adapter, offsetof(struct particle, region), sizeof(int));
  if (position)
    oh3_particle_adapter_use_subdomain_position_fields(
      &adapter, offsetof(struct particle, x), offsetof(struct particle, y),
      offsetof(struct particle, z));
  oh_context_set_particle_adapter(ctx, &adapter);
  MPI_Type_free(&type);
  oh_context_configure_level3(ctx, pcoord, NULL, &scoord[0][0], 1, &bcond[0][0],
                              NULL, NULL, NULL, NULL, NULL);
  return ctx;
}

static void
check_removed(int position, int distance, enum balance balance,
              enum action action) {
  oh_context *ctx = make_context(position);
  struct particle *p = (struct particle*)calloc(CAPACITY, sizeof(*p));
  int *count = NULL, *total = NULL, *base = NULL, ids[2] = {rank, -1};
  int n = balance != PRIMARY && rank == 0 ? 1000 : 100;
  int i, side, mode, destination = (rank + distance) % nranks, ok;
  double here[4] = {0, 0, 0, 0}, expected[4], found[4];

  oh_context_bind_region_ids(ctx, ids, OH_PARTICLES_BORROWED);
  oh_context_bind_particles(ctx, p, CAPACITY, OH_PARTICLES_BORROWED);
  oh_context_bind_particle_accounting(ctx, &count, &total, &base,
                                      OH_PARTICLES_OWNED);
  for (i = 0; i < n; i++) p[i] = make(rank, 10000*rank + i + 1);
  count[rank] = n;
  oh_context_set_total_particles(ctx);
  mode = oh_context_transbound3(ctx, OH_MODE_NORMAL_PRIMARY, 0);

  for (side = 0; side < 2; side++)
    for (i = base[side]; i < base[side+1]; i++) {
      if (balance == NEW_HELPERS && p[i].region == 0) p[i] = make(1, p[i].id);
      count[p[i].region + nranks*side]++;
      here[0]++;  here[1] += p[i].id;
    }
  for (i = 0; i < INJECTED; i++) {
    struct particle q = make(destination, 1e6 + 100*rank + i), *copy;
    q.injected = 1;
    q.kept = action == REMOVE_REMAP || action == KEEP;
    if (q.kept) { here[0]++;  here[1] += q.id;  here[2]++; }
    /* The region field has no meaning for an adapter that maps by position. */
    if (action == KEEP && position) q.region = -1;
    copy = (struct particle*)oh_context_inject_particle_get(ctx, &q);
    if (action == KEEP) continue;
    oh_context_remove_injected_particle(ctx, copy);
    if (action == REMOVE_TWICE) oh_context_remove_injected_particle(ctx, copy);
    if (action == REMOVE_REMAP) {
      *copy = make((destination + 1) % nranks, q.id);
      copy->injected = 1;
      oh_context_remap_injected_particle(ctx, copy);
    }
  }
  if (action == REMOVE_FINALIZE) oh_context_set_total_particles(ctx);
  mode = oh_context_transbound3(ctx, mode, 0);
  MPI_Allreduce(here, expected, 4, MPI_DOUBLE, MPI_SUM, MPI_COMM_WORLD);

  memset(here, 0, sizeof(here));
  for (side = 0; side < 2; side++)
    for (i = base[side]; i < base[side+1]; i++) {
      here[0]++;  here[1] += p[i].id;  here[2] += p[i].injected;
      here[3] += !p[i].kept || (int)(p[i].x/WIDTH) != ids[side];
    }
  MPI_Allreduce(here, found, 4, MPI_DOUBLE, MPI_SUM, MPI_COMM_WORLD);
  ok = memcmp(found, expected, sizeof(found)) == 0;
  if (balance == PRIMARY) ok = ok && mode == OH_MODE_NORMAL_PRIMARY;
  if (balance == SAME_HELPERS) ok = ok && mode == OH_MODE_NORMAL_SECONDARY;
  if (balance == NEW_HELPERS) ok = ok && mode == OH_MODE_REBALANCE_SECONDARY;
  if (!ok) {
    if (rank == 0)
      fprintf(stderr, "position %d distance %d balance %d action %d mode %d: "
              "particles %g (expected %g), injected %g (%g), removed or in a "
              "wrong region %g, sum of ids %s\n", position, distance, balance,
              action, mode, found[0], expected[0], found[2], expected[2],
              found[3], found[1] == expected[1] ? "same" : "differs");
    MPI_Barrier(MPI_COMM_WORLD);
    MPI_Abort(MPI_COMM_WORLD, 1);
  }
  oh_context_destroy(ctx);
  free(p);
}

/* Region 0 is ten times heavier, so its process keeps a part of its particles
   and the others take the rest. */
static int
check_capacity(int capacity) {
  oh_context *ctx = make_context(0);
  const int n = 100, room = 1000;
  struct particle *p = (struct particle*)calloc(room, sizeof(*p));
  int *count = NULL, *total = NULL, *base = NULL, ids[2] = {rank, -1};
  double *weights = (double*)malloc(sizeof(double)*nranks);
  int i, most;

  for (i = 0; i < nranks; i++) weights[i] = i == 0 ? 10.0 : 1.0;
  oh_context_set_region_weights_n(ctx, weights, nranks);
  oh_context_bind_region_ids(ctx, ids, OH_PARTICLES_BORROWED);
  oh_context_bind_particles(ctx, p, capacity, OH_PARTICLES_BORROWED);
  oh_context_bind_particle_accounting(ctx, &count, &total, &base,
                                      OH_PARTICLES_OWNED);
  for (i = 0; i < room; i++) p[i].kept = -1;
  for (i = 0; i < n; i++) p[i] = make(rank, 10000*rank + i + 1);
  count[rank] = n;
  oh_context_set_total_particles(ctx);
  assert(oh_context_transbound3(ctx, OH_MODE_NORMAL_PRIMARY, 0) ==
         OH_MODE_REBALANCE_SECONDARY);
  for (i = capacity; i < room; i++) assert(p[i].kept == -1);
  MPI_Allreduce(&base[2], &most, 1, MPI_INT, MPI_MAX, MPI_COMM_WORLD);
  oh_context_destroy(ctx);
  free(weights);
  free(p);
  return most;
}

int
main(int argc, char **argv) {
  const char *test = argc > 1 ? argv[1] : "removed";

  MPI_Init(&argc, &argv);
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_size(MPI_COMM_WORLD, &nranks);
  assert(nranks >= 4);
  if (strcmp(test, "removed") == 0) {
    int position, distance, balance, action;
    for (position = 0; position < 2; position++)
      for (distance = 0; distance < 3; distance++)
        for (balance = 0; balance < BALANCES; balance++)
          for (action = 0; action < ACTIONS; action++)
            check_removed(position, distance, (enum balance)balance,
                          (enum action)action);
  } else {
    int most = check_capacity(1000);
    assert(most > 100);
    if (strcmp(test, "fits") == 0) assert(check_capacity(most) == most);
    else check_capacity(most - 1);
  }
  if (rank == 0) printf("test_oh_particle_guards %s: ok (n=%d)\n", test, nranks);
  MPI_Finalize();
  return 0;
}
