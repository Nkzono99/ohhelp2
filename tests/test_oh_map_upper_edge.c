/* The region of a position next to a boundary between regions, or next to the
   edge of the system.

   oh_context_map_particle_to_subdomain() multiplies the position by the
   reciprocal of the width of a region. For some sizes the result of the last
   position below the upper edge rounds up to the number of regions, and up to
   v2.8.0 the function then read past the end of the table of the regions. For
   every size this test compares the positions around each boundary with the
   boundaries themselves, on each axis, and on two axes at once if the number of
   processes is even. A particle injected there has to get the last region too.

   usage: test_oh_map_upper_edge   (3 processes or more) */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "ohhelp_c.h"

enum { MAX_WIDTH = 130, NEIGHBORS = 3 };

static int rank, nranks, failures, rounded_up;

/* First coordinate of region i when `size` is divided by n: the regions that
   are longer by one come last. */
static int
boundary(int size, int n, int i) {
  const int width = size / n, shorter = n - size % n;
  return i * width + (i > shorter ? i - shorter : 0);
}

static int
expected_index(double x, int size, int n) {
  int i;
  if (x < 0.0 || x >= size) return -1;
  for (i = 0; x >= boundary(size, n, i + 1); i++) ;
  return i;
}

static void
check(oh_context *ctx, const int *pc, const int *size, const double *x) {
  int d, factor = 1, expected = 0, found;
  for (d = 0; d < OH_DIMENSION; d++) {
    const int i = expected_index(x[d], size[d], pc[d]);
    if (i < 0) { expected = -1;  break; }
    expected += factor * i;
    factor *= pc[d];
  }
#if OH_DIMENSION == 1
  found = oh_context_map_particle_to_subdomain(ctx, x[0], 0.0, 0.0);
#elif OH_DIMENSION == 2
  found = oh_context_map_particle_to_subdomain(ctx, x[0], x[1], 0.0);
#else
  found = oh_context_map_particle_to_subdomain(ctx, x[0], x[1], x[2]);
#endif
  if (found == expected) return;
  if (failures++ < 5) {
    printf("rank %d: region %d, expected %d for", rank, found, expected);
    for (d = 0; d < OH_DIMENSION; d++)
      printf(" %.17g (size %d over %d)", x[d], size[d], pc[d]);
    printf("\n");
  }
}

static void
configure(oh_context *ctx, const int *pc, const int *size) {
  int sc[OH_DIMENSION][2], bc[OH_DIMENSION][2] = {{0}}, d;
  for (d = 0; d < OH_DIMENSION; d++) { sc[d][0] = 0;  sc[d][1] = size[d]; }
  oh_context_configure_level3(ctx, pc, NULL, &sc[0][0], 2, &bc[0][0], NULL,
                              NULL, NULL, NULL, NULL);
}

/* All combinations of the positions around the boundaries of two axes. */
static void
check_grid(oh_context *ctx, const int *pc, const int *size, int a, int b) {
  double x[OH_DIMENSION];
  int d, i, j, k, l;
  for (d = 0; d < OH_DIMENSION; d++) x[d] = 0.5;
  for (i = 0; i <= pc[a]; i++)
    for (k = -NEIGHBORS; k <= NEIGHBORS; k++) {
      x[a] = boundary(size[a], pc[a], i);
      for (l = 0; l < abs(k); l++) x[a] = nextafter(x[a], k < 0 ? -1.0 : 1.0e9);
      if (a == b) { check(ctx, pc, size, x);  continue; }
      for (j = 0; j <= pc[b]; j++) {
        x[b] = boundary(size[b], pc[b], j);
        check(ctx, pc, size, x);
        x[b] = nextafter(x[b], -1.0);
        check(ctx, pc, size, x);
      }
    }
}

/* Is this a size whose last position rounds up? */
static int
rounds_up(int size, int n) {
  volatile double reciprocal = 1.0 / (double)(size / n);
  volatile double quotient = nextafter((double)size, 0.0) * reciprocal;
  return size % n == 0 && quotient >= n;
}

/* Inject a particle at the last position below the upper edge of every axis. */
static void
inject_at_edge(int size_per_axis) {
  const oh_particle_field fields[] = {
    {0, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_X, sizeof(double)},
    {1, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_Y, sizeof(double)},
    {2, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_Z, sizeof(double)},
    {3, OH_PARTICLE_FIELD_INT, OH_PARTICLE_ROLE_REGION, sizeof(int)},
    {4, OH_PARTICLE_FIELD_INT, OH_PARTICLE_ROLE_SPECIES, sizeof(int)}
  };
  enum { CAPACITY = 64 };
  double column[3][CAPACITY] = {{0.0}}, x[3];
  int region[CAPACITY] = {0}, species[CAPACITY] = {0};
  void *columns[5];
  const void *values[5];
  int pc[OH_DIMENSION], size[OH_DIMENSION], sdid[2], d, wrong = 0, one = 1;
  int total[2] = {0, 0}, base[3] = {0, 0, 0}, *total_p = total, *base_p = base;
  int *hist = (int *)calloc((size_t)(2 * nranks), sizeof(int));
  oh_particle_ref ref;
  oh_context *ctx;

  assert(hist);
  assert(oh_context_create(MPI_COMM_WORLD, &ctx) == MPI_SUCCESS);
  oh_context_configure_particles(ctx, 1, 20);
  assert(oh_context_set_particle_storage(ctx, OH_PARTICLE_STORAGE_SOA) ==
         MPI_SUCCESS);
  assert(oh_context_configure_soa(ctx, fields, 5, 1) == MPI_SUCCESS);
  for (d = 0; d < OH_DIMENSION; d++) {
    pc[d] = d == OH_DIMENSION - 1 ? nranks : 1;
    size[d] = size_per_axis;
  }
  configure(ctx, pc, size);
  oh_context_bind_region_ids(ctx, sdid, OH_PARTICLES_BORROWED);
  for (d = 0; d < 3; d++) {
    columns[d] = column[d];
    x[d] = nextafter((double)size_per_axis, 0.0);
    values[d] = &x[d];
  }
  columns[3] = region;  columns[4] = species;
  values[3] = &wrong;  values[4] = &one;
  assert(oh_context_bind_soa_particles(ctx, columns, 5, CAPACITY,
                                       OH_PARTICLES_BORROWED) == MPI_SUCCESS);
  oh_context_bind_particle_accounting(ctx, &hist, &total_p, &base_p,
                                      OH_PARTICLES_BORROWED);
  oh_context_set_total_particles(ctx);
  assert(oh_context_inject_soa_particle(ctx, values, 5, &ref) == MPI_SUCCESS);
  if (region[ref.index] != nranks - 1) {
    printf("rank %d: injected into region %d, expected %d\n", rank,
           region[ref.index], nranks - 1);
    failures++;
  }
  oh_context_destroy(ctx);
  free(hist);
}

int
main(int argc, char **argv) {
  oh_context *ctx;
  int d, e, s, all, edge_size = 0;

  MPI_Init(&argc, &argv);
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_size(MPI_COMM_WORLD, &nranks);
  assert(nranks >= 3);

  assert(oh_context_create(MPI_COMM_WORLD, &ctx) == MPI_SUCCESS);
  oh_context_configure_particles(ctx, 1, 20);
  for (s = 4 * nranks; s <= MAX_WIDTH * nranks; s++) {
    int pc[OH_DIMENSION], size[OH_DIMENSION];
    if (rounds_up(s, nranks)) { rounded_up++;  edge_size = s; }
    for (d = 0; d < OH_DIMENSION; d++) {
      for (e = 0; e < OH_DIMENSION; e++) {
        pc[e] = e == d ? nranks : 1;
        size[e] = e == d ? s : 8;
      }
      configure(ctx, pc, size);
      check_grid(ctx, pc, size, d, d);
      /* half of the processes on this axis and two on the next one */
      if (nranks % 2 == 0 && d + 1 < OH_DIMENSION) {
        pc[d] = nranks / 2;  pc[d + 1] = 2;  size[d + 1] = s;
        configure(ctx, pc, size);
        check_grid(ctx, pc, size, d, d + 1);
      }
    }
  }
  oh_context_destroy(ctx);

  assert(rounded_up > 0);       /* otherwise the sizes do not cover the case */
  inject_at_edge(edge_size);

  MPI_Allreduce(&failures, &all, 1, MPI_INT, MPI_SUM, MPI_COMM_WORLD);
  if (rank == 0)
    printf("map_upper_edge: %d processes, %d sizes round up, %d failures\n",
           nranks, rounded_up, all);
  MPI_Finalize();
  return all != 0;
}
