#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ohhelp_c.h"

/* Verify fast int-nid chunked SoA compaction (>65536 particles, upward &
   downward moves, removed particles, multi-species, injections, secondary
   rebalance), fresh_particle_range, preflight_verify(0), get_level3_geometry,
   bind_families, and bind_mycomm_f. With verification off, one rank then
   rebinds its columns alone; no rank may enter a collective the others skip.

   The compaction has to keep the staying particles of a species in their
   order, whatever the positions of the leaving ones. Steps 3 to 7 place them
   where the block scan of the region ids changes its path: nowhere, at the
   ends of a scan block and of a 65536-particle chunk, sparsely, densely, and
   everywhere. In step 8 rank 0 gives away almost all of its first species,
   so the second species moves by more than its own size, upward on rank 0
   and downward on rank 1.

   With the argument "unordered" the test calls
   oh_context_set_stable_compaction(ctx, 0). The staying particles of a
   species then have to be the same set, in any order, and step 4 has to
   change the order, which shows that the unordered path ran. */
enum { N_STEPS = 9 };

static int compare_double(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

/* Deterministic pseudo-random number in [0, m) for particle i of a step. */
static unsigned draw(int rank, int step, int species, int i, unsigned m) {
  unsigned v = (unsigned)i * 2654435761u + (unsigned)rank * 40503u +
               (unsigned)step * 9973u + (unsigned)species * 101u;
  v ^= v >> 15;  v *= 2246822519u;  v ^= v >> 13;
  return v % m;
}

/* Destination of particle i (of count) of a species in steps 3 to 7:
   the particle's own rank, `to` for a leaving one, -1 for a removed one. */
static int late_destination(int rank, int step, int species, int i, int count,
                            int to) {
  if (species == 0) {
    switch (step) {
    case 3: return rank;
    case 4:
      if (i == 0 || i == 31 || i == 32 || i == 63 || i == 64 || i == 65 ||
          i == 65535 || i == 65536 || i == count - 1) return to;
      if (i == 66 || i == 65534) return -1;
      return rank;
    case 5:
      if (draw(rank, step, species, i, 1000) == 0) return to;
      if (draw(rank, step, species, i, 3000) == 1) return -1;
      return rank;
    case 6:
      /* Rank 0 loses a third of the species and its neighbor grows, so the
         next species moves upward on one rank and downward on the other. */
      if (draw(rank, step, species, i, rank == 0 ? 3 : 40) == 0) return to;
      return rank;
    case 8:
      if (rank == 0 && draw(rank, step, species, i, 20) != 0) return to;
      return rank;
    default: return rank;
    }
  }
  switch (step) {
  case 3: return i == count - 1 ? to : rank;
  case 4: return (i < 3 || i == count - 1) ? to : rank;
  case 5: return rank;
  case 6: return draw(rank, step, species, i, 40) == 0 ? to : rank;
  case 8: return rank;
  default: return to;
  }
}

int main(int argc, char **argv) {
  oh_context *ctx;
  int rank, n, s, i;
  const int nspec = 2;
  const int n_init_sp0 = 70000; /* crosses CHUNK=65536 boundary */
  const int n_init_sp1 = 2000;
  const int cap = 180000;
  int pc[OH_DIMENSION], sc[OH_DIMENSION][2], bc[OH_DIMENSION][2] = {{0}};
  /* One field; the row with a non-positive element size ends the table. */
  int ft[2][OH_FTYPE_N] = {{1, 0, 1, 0, 0, 0, 1}, {-1, 0, 0, 0, 0, 0, 0}};
  int cf[] = {-1};
  int fsizes[OH_DIMENSION * 2];
  int sdid[2];
  int *hist, *total, *base;
  int *sdoms, *bounds, nbor[OH_NEIGHBORS];
  int *famind, *fammbr;
  struct S_mycommf mycommf;
  double *x, *y, *z, *vx;
  int *nid, *spec, *tag;
  double *kept_ids, *stay_ids;
  void *bases[7];
  const int unordered = argc > 1 && strcmp(argv[1], "unordered") == 0;

  oh_particle_field fields[] = {
    {0, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_X, sizeof(double)},
    {1, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_Y, sizeof(double)},
    {2, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_Z, sizeof(double)},
    {3, OH_PARTICLE_FIELD_DOUBLE, OH_PARTICLE_ROLE_PAYLOAD, sizeof(double)},
    {4, OH_PARTICLE_FIELD_INT, OH_PARTICLE_ROLE_REGION, sizeof(int)},
    {5, OH_PARTICLE_FIELD_INT, OH_PARTICLE_ROLE_SPECIES, sizeof(int)},
    {6, OH_PARTICLE_FIELD_INT, OH_PARTICLE_ROLE_PAYLOAD, sizeof(int)}
  };

  MPI_Init(&argc, &argv);
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_size(MPI_COMM_WORLD, &n);
  assert(n >= 2);

  hist = (int *)calloc((size_t)(2 * nspec * n), sizeof(int));
  total = (int *)calloc((size_t)(2 * nspec), sizeof(int));
  base = (int *)calloc(3, sizeof(int));
  sdoms = (int *)calloc((size_t)(n * OH_DIMENSION * 2), sizeof(int));
  bounds = (int *)calloc((size_t)(n * OH_DIMENSION * 2), sizeof(int));
  famind = (int *)calloc((size_t)(n + 1), sizeof(int));
  fammbr = (int *)calloc((size_t)(2 * n), sizeof(int));

  x = (double *)calloc((size_t)cap, sizeof(double));
  y = (double *)calloc((size_t)cap, sizeof(double));
  z = (double *)calloc((size_t)cap, sizeof(double));
  vx = (double *)calloc((size_t)cap, sizeof(double));
  nid = (int *)calloc((size_t)cap, sizeof(int));
  spec = (int *)calloc((size_t)cap, sizeof(int));
  tag = (int *)calloc((size_t)cap, sizeof(int));
  kept_ids = (double *)calloc((size_t)cap, sizeof(double));
  stay_ids = (double *)calloc((size_t)cap, sizeof(double));
  bases[0] = x; bases[1] = y; bases[2] = z; bases[3] = vx;
  bases[4] = nid; bases[5] = spec; bases[6] = tag;

  assert(oh_context_create(MPI_COMM_WORLD, &ctx) == MPI_SUCCESS);
  oh_context_configure_particles(ctx, nspec, 100);
  assert(oh_context_set_particle_storage(ctx, OH_PARTICLE_STORAGE_SOA) == MPI_SUCCESS);
  assert(oh_context_configure_soa(ctx, fields, 7, 1) == MPI_SUCCESS);
  assert(oh_context_set_stable_compaction(NULL, 0) == MPI_ERR_ARG);
  if (unordered)
    assert(oh_context_set_stable_compaction(ctx, 0) == MPI_SUCCESS);

  for (int d = 0; d < OH_DIMENSION; ++d) {
    pc[d] = (d == 0) ? n : 1;
    sc[d][0] = 0;
    sc[d][1] = pc[d] * 8;
  }
  oh_context_configure_level3(ctx, pc, NULL, &sc[0][0], 2, &bc[0][0], NULL,
                              &ft[0][0], cf, NULL, fsizes);
  assert(oh_context_bind_region_ids(ctx, sdid, OH_PARTICLES_BORROWED) == sdid);
  oh_context_bind_particle_accounting(ctx, &hist, &total, &base, OH_PARTICLES_BORROWED);
  assert(oh_context_bind_soa_particles(ctx, bases, 7, cap, OH_PARTICLES_BORROWED) == MPI_SUCCESS);
  assert(oh_context_bind_mycomm_f(ctx, &mycommf) == MPI_SUCCESS);
  assert(oh_context_bind_families(ctx, famind, fammbr) == MPI_SUCCESS);
  assert(oh_context_get_level3_geometry(ctx, sdoms, bounds, 1, nbor) == MPI_SUCCESS);
  assert(sdoms[rank * OH_DIMENSION * 2 + 0] == rank * 8);
  assert(sdoms[rank * OH_DIMENSION * 2 + 1] == (rank + 1) * 8);
  assert(bounds[rank * OH_DIMENSION * 2 + 0] == 1); /* 0 + bounds_base(1) */
  assert(nbor[OH_NEIGHBORS >> 1] == rank);

  /* Populate species 1 (70000 particles -> upward compaction across chunk boundary)
     and species 2 (2000 particles -> downward compaction when species 1 grows). */
  int idx = 0;
  for (i = 0; i < n_init_sp0; ++i, ++idx) {
    x[idx] = rank * 8.0 + 4.0;
    y[idx] = 4.0;
    vx[idx] = (double)(rank * 1000000 + i);
    z[idx] = vx[idx] + 0.25;
    nid[idx] = rank;
    spec[idx] = 1;
    tag[idx] = 1; /* staying */
    hist[0 * n + rank]++;
  }
  for (i = 0; i < n_init_sp1; ++i, ++idx) {
    x[idx] = rank * 8.0 + 4.0;
    y[idx] = 4.0;
    vx[idx] = (double)(rank * 1000000 + 500000 + i);
    z[idx] = vx[idx] + 0.25;
    nid[idx] = rank;
    spec[idx] = 2;
    tag[idx] = 1; /* staying */
    hist[1 * n + rank]++;
  }
  oh_context_set_total_particles(ctx);
  {
    int fstart, fcount;
    /* No transbound yet: there is no fresh range to report. */
    assert(oh_context_get_fresh_particle_range(ctx, 0, 0, &fstart, &fcount) ==
           MPI_ERR_OTHER);
  }

  /* Step 1: mixed staying, removed (nid=-1), and migrating particles + injections.
     Rank 0 sends extra species-1 particles to rank 1 so rank 1's species 1 grows
     and pushes species 2 DOWNWARD (testing compact_downward!), while rank 0's
     species 1 shrinks and pulls species 2 UPWARD (testing compact_upward!). */
  int mode = OH_MODE_NORMAL_PRIMARY;
  for (int step = 0; step < N_STEPS; ++step) {
    int p0 = total[0], p1 = total[1];
    int n_kept[2] = {0, 0};
    memset(hist, 0, (size_t)(2 * nspec * n) * sizeof(int));

    for (i = 0; i < p0; ++i) {
      int dst = rank;
      if (step >= 3) {
        dst = late_destination(rank, step, 0, i, p0, (rank + 1) % n);
        tag[i] = dst == rank ? 1 : 2;
      } else if (i % 100 == 0) {
        dst = -1; /* remove */
      } else if (step == 0 && rank == 0 && i < 3000) {
        dst = 1; /* migrate 0 -> 1 to trigger downward shift of species 2 on rank 1 */
        tag[i] = 2;
      } else if (i % 53 == 0) {
        dst = (rank + 1) % n;
        tag[i] = 2; /* migrated -> fresh on receiver */
      } else {
        tag[i] = 1; /* stays */
      }
      nid[i] = dst;
      if (dst >= 0) hist[0 * n + dst]++;
      if (dst == rank) kept_ids[n_kept[0]++] = vx[i];
    }
    for (i = p0; i < p0 + p1; ++i) {
      int dst = rank;
      if (step >= 3) {
        dst = late_destination(rank, step, 1, i - p0, p1, (rank + n - 1) % n);
        tag[i] = dst == rank ? 1 : 2;
      } else if ((i - p0) % 41 == 0) {
        dst = -1;
      } else if ((i - p0) % 19 == 0) {
        dst = (rank + n - 1) % n;
        tag[i] = 2;
      } else {
        tag[i] = 1;
      }
      nid[i] = dst;
      if (dst >= 0) hist[1 * n + dst]++;
      if (dst == rank) kept_ids[p0 + n_kept[1]++] = vx[i];
    }

    /* Inject 10 particles per species */
    for (s = 1; s <= nspec; ++s) {
      for (int k = 0; k < 10; ++k) {
        double ix = rank * 8.0 + 1.0, iy = 1.0, ivx = -999.0, iz = ivx + 0.25;
        int inid = rank, ispec = s, itag = 2;
        const void *vals[7] = {&ix, &iy, &iz, &ivx, &inid, &ispec, &itag};
        oh_particle_ref ref;
        assert(oh_context_inject_soa_particle(ctx, vals, 7, &ref) == MPI_SUCCESS);
      }
    }

    if (step == 1)
      assert(oh_context_set_preflight_verify(ctx, 0) == MPI_SUCCESS);

    mode = oh_context_transbound3(ctx, mode, 0);
    assert(mode == OH_MODE_NORMAL_PRIMARY);

    /* Verify exact fresh particle ranges for both species! */
    int sp_off = 0;
    for (s = 0; s < nspec; ++s) {
      int fstart = -1, fcount = -1;
      assert(oh_context_get_fresh_particle_range(ctx, 0, s, &fstart, &fcount) == MPI_SUCCESS);
      assert(fstart >= sp_off && fstart + fcount <= sp_off + total[s]);
      int n_fresh_actual = 0;
      int n_kept_actual = 0;
      int n_out_of_order = 0;
      double *kept = kept_ids + (s == 0 ? 0 : p0);
      for (i = sp_off; i < sp_off + total[s]; ++i) {
        assert(nid[i] == rank);
        assert(spec[i] == s + 1);
        assert(z[i] == vx[i] + 0.25); /* the columns moved together */
        int in_fresh = (i >= fstart && i < fstart + fcount);
        if (in_fresh) {
          assert(tag[i] == 2); /* every particle in fresh range MUST be migrated/injected */
          n_fresh_actual++;
        } else {
          assert(tag[i] == 1); /* every particle outside fresh range MUST be staying */
          assert(n_kept_actual < n_kept[s]);
          if (vx[i] != kept[n_kept_actual]) n_out_of_order++;
          stay_ids[n_kept_actual++] = vx[i];
        }
      }
      assert(n_fresh_actual == fcount);
      assert(n_kept_actual == n_kept[s]);
      if (unordered) {
        /* The staying particles are the same ones, each exactly once. */
        qsort(kept, (size_t)n_kept[s], sizeof(double), compare_double);
        qsort(stay_ids, (size_t)n_kept_actual, sizeof(double), compare_double);
        for (i = 0; i < n_kept_actual; ++i) assert(stay_ids[i] == kept[i]);
        /* Step 4 frees slot 0 of the first species, which the unordered
           path fills from the end of the species. */
        if (step == 4 && s == 0) assert(n_out_of_order > 0);
      } else {
        /* ... and the staying ones keep their order. */
        assert(n_out_of_order == 0);
      }
      sp_off += total[s];
    }
    assert(sp_off == base[2]);
  }

  /* Verification is off since step 1. Rank 0 alone unbinds and rebinds its
     columns, as an application does to grow one rank's capacity. Every rank
     then recounts its particles, and the next transbound has to keep them. */
  {
    const int kept[2] = {total[0], total[1]};
    const int nlocal = kept[0] + kept[1];
    int fstart, fcount;

    if (rank == 0) {
      oh_context_unbind_particles(ctx);
      assert(oh_context_bind_soa_particles(ctx, bases, 7, cap,
                                           OH_PARTICLES_BORROWED) == MPI_SUCCESS);
    }
    memset(hist, 0, (size_t)(2 * nspec * n) * sizeof(int));
    for (i = 0; i < nlocal; ++i) {
      assert(nid[i] == rank);
      hist[(spec[i] - 1) * n + rank]++;
    }
    oh_context_set_total_particles(ctx);
    assert(oh_context_get_fresh_particle_range(ctx, 0, 0, &fstart, &fcount) ==
           MPI_ERR_OTHER);

    mode = oh_context_transbound3(ctx, mode, 0);
    assert(mode == OH_MODE_NORMAL_PRIMARY);
    assert(total[0] == kept[0] && total[1] == kept[1]);
    for (i = 0; i < nlocal; ++i) {
      assert(nid[i] == rank);
      assert(spec[i] == (i < kept[0] ? 1 : 2));
    }
    for (s = 0; s < nspec; ++s) {
      assert(oh_context_get_fresh_particle_range(ctx, 0, s, &fstart, &fcount) ==
             MPI_SUCCESS);
      assert(fcount == 0);
    }
  }

  /* The family arrays can be unbound before they are freed. */
  assert(oh_context_bind_families(ctx, NULL, fammbr) == MPI_ERR_ARG);
  assert(oh_context_bind_families(ctx, NULL, NULL) == MPI_SUCCESS);

  oh_context_destroy(ctx);
  free(x); free(y); free(z); free(vx); free(nid); free(spec); free(tag);
  free(kept_ids); free(stay_ids);
  free(hist); free(total); free(base); free(sdoms); free(bounds); free(famind); free(fammbr);
  MPI_Finalize();
  if (rank == 0)
    printf("test_oh_soa_v5_extensions%s PASSED\n", unordered ? " (unordered)" : "");
  return 0;
}
