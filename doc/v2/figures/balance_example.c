/* Prints how OhHelp shares the particles of an uneven population.
   make_figures.py holds the output of the two runs named there.

   usage: balance_example MAXFRAC PX PY P0,P1,...,Pn-1 [W0,W1,...,Wn-1]
     PX,PY  the domain is cut into PX x PY regions; region x + PX*y belongs to
            process x + PX*y, so that n = PX*PY MPI processes are needed
     Pi     particles that process i holds in region i before the transbound
     Wi     weight of region i (default: 1 for every region) */
#include <stdio.h>
#include <stdlib.h>

#include <mpi.h>

#include "oh_context.h"

static void
parse_list(const char *text, double *values, int count) {
  char *end;
  for (int i=0; i<count; i++) {
    values[i] = strtod(text, &end);
    if (end==text || *end!=(i+1<count ? ',' : '\0')) {
      fprintf(stderr, "expected %d comma-separated numbers\n", count);
      MPI_Abort(MPI_COMM_WORLD, 1);
    }
    text = end + 1;
  }
}

int
main(int argc, char **argv) {
  oh_context *context = NULL;
  int *nphgram = NULL, *totalp = NULL, *pbase = NULL;
  int rank, nranks, mode, mine[3], *all = NULL;
  int sdid[2], pcoord[3], scoord[3][2], bcond[3][2] = {{0}};
  double *population, *weights;

  MPI_Init(&argc, &argv);
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_size(MPI_COMM_WORLD, &nranks);
  if (argc<5 || atoi(argv[2])*atoi(argv[3])!=nranks) {
    if (rank==0)
      fprintf(stderr, "usage: %s MAXFRAC PX PY P0,P1,... [W0,W1,...]\n"
              "with PX*PY processes\n", argv[0]);
    MPI_Abort(MPI_COMM_WORLD, 1);
  }
  population = (double*)malloc(sizeof(double)*nranks);
  weights = (double*)malloc(sizeof(double)*nranks);
  parse_list(argv[4], population, nranks);
  for (int i=0; i<nranks; i++) weights[i] = 1.0;
  if (argc>5) parse_list(argv[5], weights, nranks);

  if (oh_context_create(MPI_COMM_WORLD, &context)!=MPI_SUCCESS)
    MPI_Abort(MPI_COMM_WORLD, 1);
  oh_context_configure_particles(context, 1, atoi(argv[1]));
  oh_context_set_region_weights_n(context, weights, nranks);
  /* The transbound needs to know which regions are adjacent, on Level 1 too. */
  pcoord[0] = atoi(argv[2]);  pcoord[1] = atoi(argv[3]);  pcoord[2] = 1;
  for (int d=0; d<3; d++) {
    scoord[d][0] = 0;  scoord[d][1] = 8*pcoord[d];
  }
  oh_context_configure_level3(context, pcoord, NULL, &scoord[0][0], 1,
                              &bcond[0][0], NULL, NULL, NULL, NULL, NULL);
  sdid[0] = rank;  sdid[1] = -1;
  oh_context_bind_region_ids(context, sdid, OH_PARTICLES_BORROWED);
  oh_context_bind_particle_accounting(context, &nphgram, &totalp, &pbase,
                                      OH_PARTICLES_OWNED);
  for (int i=0; i<2*nranks; i++) nphgram[i] = 0;
  nphgram[rank] = (int)population[rank];
  oh_context_set_total_particles(context);

  mode = oh_context_transbound1(context, OH_MODE_NORMAL_PRIMARY, 0);

  mine[0] = sdid[1];  mine[1] = totalp[0];  mine[2] = totalp[1];
  if (rank==0) all = (int*)malloc(sizeof(int)*3*nranks);
  MPI_Gather(mine, 3, MPI_INT, all, 3, MPI_INT, 0, MPI_COMM_WORLD);
  if (rank==0) {
    printf("mode %d\n", mode);
    printf("%7s %10s %7s %9s %9s %8s\n", "process", "population", "helps",
           "primary", "secondary", "load");
    for (int i=0; i<nranks; i++) {
      int helped=all[3*i], own=all[3*i+1], help=all[3*i+2];
      printf("%7d %10d %7d %9d %9d %8g\n", i, (int)population[i], helped,
             own, help,
             own*weights[i] + (helped>=0 ? help*weights[helped] : 0.0));
    }
  }

  oh_context_unbind_particle_accounting(context);
  oh_context_unbind_region_ids(context);
  oh_context_destroy(context);
  free(all);  free(population);  free(weights);
  MPI_Finalize();
  return 0;
}
