/* File: ohhelp1.c
   Version 1.1.1 (2015/10/23)
   Copyright (C) 2009-2015  Hiroshi Nakashima <h.nakashima@media.kyoto-u.ac.jp>
                            (ACCMS, Kyoto University)
   This program can be freely used, redistributed and modified for non-
   commercial purpose providing that the copyright notice above remains
   unchanged.
*/
#define EXTERN
#define OH_DEFINE_STATS
#include <math.h>
#include "ohhelp1.h"
#include "ohhelp1_internal.h"
#include "oh_context_internal.h"
#include "oh_load_balance.h"
#include "oh_particle_ownership.h"

/* Prototypes for private functions. */
static struct S_step_exchange *step_exchange_state(struct oh_state *state);
static void  step_exchange_add_peers(struct S_step_exchange *x,
                                     const int *regions, int n, int *npeers);
static void  exchange_histograms_state(struct oh_state *state,
                                       struct S_step_exchange *x, int sec,
                                       int anywhere);
static void  count_stay_state(struct oh_state *state);
static int   keep_weighted_families(struct oh_state *state, int level);
static double process_load(const struct oh_state *state, int process);
static double common_load_level(const struct oh_state *state);
static int   exceeds_load_limit(const struct oh_state *state, int process,
                                double load, double common_level,
                                double excess);
static void  update_weighted_mode(struct oh_state *state);
static int   compare_double(const void* x, const void* y);
static dint  assign_particles_state(struct oh_state *state, dint npr, dint npt,
                                    struct S_node *ch, int incgp, int *nget);
static int   compare_int(const void* x, const void* y);
static void  schedule_particle_exchange_state(struct oh_state *state, int reb);
static int   count_real_stay_state(struct oh_state *state, int *np);
static void  sched_comm_state(struct oh_state *state, int toget, int rid,
                              int tag, int reb,
                              struct S_commsched_context *context);
static void  make_comm_count_state(struct oh_state *state, int currmode,
                                   int level, int reb, int oldparent,
                                   int stats);
static void  make_recv_count_state(struct oh_state *state,
                                   struct S_commlist* rlist, int rlsize);
static void  make_send_count_state(struct oh_state *state,
                                   struct S_commlist* slist, int slsize);
static void  count_next_particles_state(struct oh_state *state,
                                        struct S_commlist* rlist, int rlsize);
struct S_heap_key {
  dint *particles;
  double *loads;
  int weighted;
};
static void  push_heap(int id, struct S_heap* heap, int greater,
                       const struct S_heap_key *key);
static int   pop_heap(struct S_heap* heap, int greater,
                      const struct S_heap_key *key);
static double load_to_give(double load, double target, double movable);
static int   pop_giver_with_enough(struct oh_state *state, double deficit,
                                   const struct S_heap_key *key);
static void  remove_heap(struct S_heap* heap, int greater, int rem,
                         const struct S_heap_key *key);
static int   heap_key_greater(const struct S_heap_key *key, int left,
                              int right);
static void  clear_stats(struct S_statstotal *stotal);
static void  oh1_init_stats_state(struct oh_state *state, int key, int ps);
static void  stats_primary_comm_state(struct oh_state *state, int currmode);
static void  stats_secondary_comm_state(struct oh_state *state, int currmode,
                                        int reb);
static void  stats_comm_state(struct oh_state *state, int* nrecv, int* nsend,
                              dint* scp, int ns);
static void  oh1_show_stats_state(struct oh_state *state, int step,
                                  int currmode);
static void  update_stats_state(struct oh_state *state,
                                struct S_statstotal *stotal,
                                int step, int currmode);
static void  stats_reduce_part(void* inarg, void* ioarg, int* len,
                               MPI_Datatype* type);
static void  print_stats_state(struct oh_state *state,
                               struct S_statstotal *stotal, int cstep, int n);
static void  stats_reduce_time(void* inarg, void* ioarg, int* len,
                               MPI_Datatype* type);
static void  mem_alloc_invalid_size_error(char *varname, int esize,
                                          int count);

MPI_Comm
oh1_comm(void) {
  if (!fam_comm_initialized) return MPI_COMM_WORLD;
  return fam_comm;
}

void
oh1_fam_comm_(MPI_Fint *fortran_comm) {
  fam_comm = MPI_Comm_f2c(*fortran_comm);
  fam_comm_initialized = 1;
}

void
oh1_init_(int *sdid, int *nspec, int *maxfrac, int *nphgram,
          int *totalp, int *rcounts, int *scounts, struct S_mycommf *mycomm,
          int *nbor, int *pcoord, int *stats, int *repiter, int *verbose) {
  init1_state(&OhDefaultState, &sdid, *nspec, *maxfrac, &nphgram, &totalp,
              &rcounts, &scounts, NULL, mycomm, &nbor, pcoord, *stats,
              *repiter, *verbose);
}
void
oh1_init(int **sdid, int nspec, int maxfrac, int **nphgram,
         int **totalp, int **rcounts, int **scounts, void *mycomm,
         int **nbor, int *pcoord, int stats, int repiter, int verbose) {
  init1_state(&OhDefaultState, sdid, nspec, maxfrac, nphgram, totalp, rcounts,
              scounts, (struct S_mycommc*)mycomm, NULL, nbor, pcoord, stats,
              repiter, verbose);
}
static int (*NeighborsShadow)[OH_NEIGHBORS] = NULL;
static int *NeighborsTemp = NULL;
void
init1(int **sdid, int nspec, int maxfrac, int **nphgram,
      int **totalp, int **rcounts, int **scounts, struct S_mycommc *mycommc,
      struct S_mycommf *mycommf, int **nbor, int *pcoord,
      int stats, int repiter, int verbose) {

  int nn, ns, me, i, s, clsize;
  int *nb = *nbor;
  int nphgram_ownership, totalp_ownership;
  MPI_Datatype vector_type = MPI_DATATYPE_NULL;
  MPI_Aint int_extent = (MPI_Aint)sizeof(int);

  MPI_Comm_size(MCW, &nn);  nOfNodes = nn;
  MPI_Comm_rank(MCW, &me);  myRank = me;
  currMode = MODE_NORM_PRI;  accMode = 0;
  if (nspec<=0) local_errstop("oh_init() requires nspec > 0");
  if (maxfrac<0) local_errstop("oh_init() requires maxfrac >= 0");
  oh_context_validate_species_node_capacity(nn, nspec, "oh_init()");

  verboseMode = verbose;
  Verbose(1, vprint("oh_init"));

  if (!*sdid)  *sdid = (int*)mem_alloc(sizeof(int), 2, "SubdomainID");
  SubdomainId = *sdid;
  (*sdid)[0] = RegionId[0] = me;  (*sdid)[1] = RegionId[1] = -1;
  ns = nOfSpecies = nspec;
  maxFraction = maxfrac;

  nphgram_ownership = *nphgram ? OH_PARTICLES_BORROWED : OH_PARTICLES_OWNED;
  if (!*nphgram)
    *nphgram = (int*)mem_alloc(sizeof(int), 2*ns*nn, "NOfPLocal");
  NOfPLocal = *nphgram;
  totalp_ownership = *totalp ? OH_PARTICLES_BORROWED : OH_PARTICLES_OWNED;
  if (!*totalp)  *totalp = (int*)mem_alloc(sizeof(int), 2*ns, "TotalP");
  TotalPNext = *totalp;
  TotalP = NULL;
  for(i=0; i<2*ns*nn; i++)  NOfPLocal[i] = 0;

  if (rcounts) {
    if (!*rcounts)
      *rcounts = (int*)mem_alloc(sizeof(int), 2*ns*nn, "RecvCounts");
    RecvCounts = *rcounts;
  }
  if (scounts) {
    if (!*scounts)
      *scounts = (int*)mem_alloc(sizeof(int), 2*ns*nn, "SendCounts");
    SendCounts = *scounts;
  }
  NOfRecv = (int*)mem_alloc(sizeof(int), 2*ns*nn, "NOfRecv");
  NOfSend = (int*)mem_alloc(sizeof(int), 2*ns*nn, "NOfSend");

  NOfPrimaries = (int*) mem_alloc(sizeof(int),  2*ns*nn, "NOfPrimaries");
  TotalPGlobal = (dint*)mem_alloc(sizeof(dint), nn+1, "TotalPGlobal");
  RegionWeights = (double*)mem_alloc(sizeof(double), nn, "RegionWeights");
  TotalLoadGlobal = (double*)mem_alloc(sizeof(double), nn, "TotalLoadGlobal");
  NOfPToStay   = (dint*)mem_alloc(sizeof(dint), nn, "NOfPToStay");
  for (i=0; i<nn; i++) {
    RegionWeights[i] = 1.0;
    TotalLoadGlobal[i] = 0.0;
  }
  weightedLoadBalancing = FALSE;
  InjectedParticles = (int*)mem_alloc(sizeof(int), 4*ns, "InjectedParticles");
  for (s=0; s<ns*2; s++)  InjectedParticles[s] = 0;
#ifndef OH_POS_AWARE
  TempArray    = (int*) mem_alloc(sizeof(int),  nn, "TempArray");
#endif

  MPI_Type_vector(2*ns, 1, nn, MPI_INT, &vector_type);
  MPI_Type_create_resized(vector_type, 0, int_extent, &T_Histogram);
  MPI_Type_commit(&T_Histogram);
  MPI_Type_free(&vector_type);

  Nodes = (struct S_node*)mem_alloc(sizeof(struct S_node), nn, "Nodes");
  NodesNext = (struct S_node*)mem_alloc(sizeof(struct S_node), nn,
                                        "NodesNext");
  for (i=0; i<nn; i++) Nodes[i].id = i;
  NodeQueue =(struct S_node**)mem_alloc(sizeof(struct S_node*), nn,
                                        "NodeQueue");

  LessHeap.node     = (int*)mem_alloc(sizeof(int), nn*2, "LessHeap") - 1;
  LessHeap.index    = LessHeap.node + nn + 1;
  GreaterHeap.node  = (int*)mem_alloc(sizeof(int), nn*2, "GreaterHeap") - 1;
  GreaterHeap.index = GreaterHeap.node + nn + 1;

  clsize = 2*OH_NEIGHBORS*(nn*ns+1)+nn*(ns+3);
  if (clsize<(14+4*ns)*nn)  clsize = (14+4*ns)*nn;
  CommList = (struct S_commlist*)mem_alloc(sizeof(struct S_commlist), clsize,
                                           "CommList");
  MPI_Type_contiguous(sizeof(struct S_commlist), MPI_BYTE, &T_Commlist);
  MPI_Type_commit(&T_Commlist);

  Comms.body = (MPI_Comm*)mem_alloc(sizeof(MPI_Comm), nn, "Comms");
  Comms.n = 0;
  MPI_Comm_group(MCW, &GroupWorld);
  MyComm = (struct S_mycommc*)mem_alloc(sizeof(struct S_mycommc), 1, "MyComm");
  MyComm->prime = MyComm->sec  = MPI_COMM_NULL;
  MyComm->rank  = MyComm->root = MyComm->black = 0;
  if ((MyCommC=mycommc))  *mycommc = *MyComm;
  if ((MyCommF=mycommf)) {
    MyCommF->prime = MyCommF->sec = MPI_Comm_c2f(MPI_COMM_NULL);
    MyCommF->rank = MyCommF->root = MyCommF->black = 0;
  }
  if (!nb) {
    if (NeighborsShadow) {
      nb = *nbor = (int*)mem_alloc(sizeof(int), OH_NEIGHBORS, "Neighbors");
    } else {
      nb = *nbor = (int*)mem_alloc(sizeof(int), 3*OH_NEIGHBORS, "Neighbors");
    }
    nb[0] = -1;
  }
  if (nb[0]==-1) {
    int p=pcoord[0];
    int q=(OH_DIMENSION>1)?pcoord[1]:1, r=(OH_DIMENSION>2)?pcoord[2]:1;
    int j, k, l;
    int yplus=(OH_DIMENSION>1)?2:0, zplus=(OH_DIMENSION>2)?2:0;
    int xoff, yoff, zoff;
    if (nn!=p*q*r || p<0 || q<0 || r<0)
      errstop("<# of x-nodes>(%d) * <# of y-nodes>(%d) * <# of z-nodes>(%d) "
              "should be equal to <# of nodes>(%d)", p, q, r, nn);
    i = me % p;  j = (me/p) % q;  k = me / (p*q);
    for (l=0,zoff=-1; zoff<zplus; zoff++) {
      for (yoff=-1; yoff<yplus; yoff++) {
        for (xoff=-1; xoff<2; xoff++,l++) {
          nb[l] = (i+xoff+p)%p + (((j+yoff+q)%q) + ((k+zoff+r)%r)*q)*p;
        }
      }
    }
  } else {
    for (i=0; i<OH_NEIGHBORS; i++) {
      int n=nb[i], m=nb[(OH_NEIGHBORS-1)-i], k;
      MPI_Status st;
      if (m>=0) {
        if (n>=0)
          MPI_Sendrecv(&i, 1, MPI_INT, n, 0, &k, 1, MPI_INT, m, 0, MCW, &st);
        else
          MPI_Recv(&k, 1, MPI_INT, m, 0, MCW, &st);
        if (k!=i)
          local_errstop("rank-%d's %d-th neighbor rank-%d says "
                        "rank-%d is not %d-th neighbor but %d-th",
                        me, (OH_NEIGHBORS-1)-i, m, me, i, k);
      } else if (n>=0) {
        MPI_Send(&i, 1, MPI_INT, n, 0, MCW);
      }
    }
  }
  NeighborsTemp = nb;
  if (NeighborsShadow && nb!=(int*)NeighborsShadow)
    for (i=0; i<OH_NEIGHBORS; i++)  NeighborsShadow[0][i] = nb[i];

  DstNeighbors = Neighbors[0];
  for (i=0; i<nn; i++) TempArray[i] = 0;
  for (i=0; i<OH_NEIGHBORS; i++) {
    int dst=nb[i],  src=nb[(OH_NEIGHBORS-1)-i];
    if (dst<0)  DstNeighbors[i] = -(nn+1);
    else {
      DstNeighbors[i] = (TempArray[dst]&1) ? -(dst+1) : dst;
      TempArray[dst] |= 1;
    }
    if (src<0)
      SrcNeighbors[i] = -(nn+1);
    else {
      SrcNeighbors[i] = (TempArray[src]&2) ? -(src+1) : src;
      TempArray[src] |= 2;
    }
  }
  statsMode = stats;
  reportIteration = repiter;
  oh1_sync_default_state();
  oh1_reset_step_exchange_state(&OhDefaultState);
  oh1_free_process_loads_state(&OhDefaultState);
  OhDefaultState.particle_accounting_bound = 1;
  OhDefaultState.n_of_particles_local_ownership = nphgram_ownership;
  OhDefaultState.total_particles_next_ownership = totalp_ownership;
  OhDefaultState.particle_base_bound = 0;
  OhDefaultState.particle_base_ownership = OH_PARTICLES_BORROWED;
}
void
init1_state(struct oh_state *state, int **sdid, int nspec, int maxfrac,
            int **nphgram, int **totalp, int **rcounts, int **scounts,
            struct S_mycommc *mycommc, struct S_mycommf *mycommf,
            int **nbor, int *pcoord, int stats, int repiter, int verbose) {
  if (!state)
    local_errstop("init1_state() requires a non-NULL context");
  if (!oh_context_is_default_state(state)) {
    oh_context_init_level1_state(state, sdid, nspec, maxfrac, nphgram,
                                 totalp, rcounts, scounts, mycommc, mycommf,
                                 nbor, pcoord, stats, repiter, verbose);
    return;
  }
  init1(sdid, nspec, maxfrac, nphgram, totalp, rcounts, scounts,
        mycommc, mycommf, nbor, pcoord, stats, repiter, verbose);
}
void
oh1_set_region_weights_(double *weights) {
  oh1_set_region_weights(weights);
}
void
oh1_set_region_weights_state(struct oh_state *state, const double *weights) {
  int i;

  if (weights && (!state || !state->region_weights ||
                  state->n_of_nodes<=0 || state->n_of_species<=0))
    local_errstop("oh_context_set_region_weights(): context has no configured "
                  "regions; call oh_context_configure_particles(), "
                  "oh3_init_raw(), or equivalent before setting region "
                  "weights");
  if (!state || !state->region_weights)
    local_errstop("oh1_set_region_weights() must be called after oh_init()");
  if (!weights) {
    for (i=0; i<state->n_of_nodes; i++) state->region_weights[i] = 1.0;
    update_weighted_mode(state);
    return;
  }
  for (i=0; i<state->n_of_nodes; i++) {
    double w = weights[i];
    if (!oh_region_weight_is_valid(w))
      local_errstop("region weight[%d] must be finite and greater than zero", i);
    state->region_weights[i] = w;
  }
  update_weighted_mode(state);
}
static void
update_weighted_mode(struct oh_state *state) {
  state->weighted_load_balancing =
    state->process_loads != NULL ||
    oh_region_weights_use_weighted_mode(state->region_weights,
                                        state->n_of_nodes);
}
void
oh1_free_process_loads_state(struct oh_state *state) {
  free(state->process_loads);
  state->process_loads = NULL;
  state->unreached_load = 0.0;
}
void
oh1_set_process_loads_state(struct oh_state *state, const double *loads) {
  int i, nn=state->n_of_nodes, all_zero=TRUE;

  if (loads && (!state->region_weights || nn<=0 || state->n_of_species<=0))
    local_errstop("oh_context_set_process_loads_n(): context has no configured "
                  "regions; call oh_context_configure_particles(), "
                  "oh3_init_raw(), or equivalent before setting process loads");
  for (i=0; loads && i<nn; i++) {
    if (!isfinite(loads[i]))
      local_errstop("process load[%d] must be finite", i);
    if (loads[i]!=0.0)  all_zero = FALSE;
  }
  if (all_zero) {
    oh1_free_process_loads_state(state);
    if (state->region_weights)  update_weighted_mode(state);
    return;
  }
  if (!state->process_loads)
    state->process_loads =
      (double*)mem_alloc(sizeof(double), 2*nn, "ProcessLoads");
  for (i=0; i<nn; i++)
    state->process_loads[i] = state->process_loads[nn+i] = loads[i];
  qsort(state->process_loads+nn, nn, sizeof(double), compare_double);
  update_weighted_mode(state);
}
static double
process_load(const struct oh_state *state, int process) {
  return(state->process_loads ? state->process_loads[process] : 0.0);
}
/* The load that every process gets when the particles are spread evenly in terms
   of load. A process whose own load is above it gets no particles. */
static double
common_load_level(const struct oh_state *state) {
  int nn=state->n_of_nodes;

  if (!state->process_loads)  return(state->total_load/nn);
  return(oh_load_fill_level(state->process_loads+nn, nn, state->total_load));
}
/* A process helps one region only, so that with process loads a rebalance can
   leave some processes above the common level. What it could not reach is the
   `excess` (in common levels) to allow while the families stay as they are,
   because rebalancing again right away would not get further. */
static int
exceeds_load_limit(const struct oh_state *state, int process, double load,
                   double common_level, double excess) {
  double base, tolerance;

  if (!state->process_loads)  return(load>state->n_of_local_load_max);
  base = state->process_loads[process];
  if (base<common_level)  base = common_level;
  tolerance = 0.01*state->max_fraction + excess;
  return(load > base + tolerance*(common_level>0.0 ? common_level : 0.0));
}
void
oh1_set_region_weights(const double *weights) {
  struct oh_state *state = oh1_state();

  oh1_set_region_weights_state(state, weights);
  weightedLoadBalancing = state->weighted_load_balancing;
  oh1_sync_default_state();
}
void*
mem_alloc(int esize, int count, char* varname) {
  size_t size;

  if (esize <= 0 || count < 0 ||
      (count > 0 && (size_t)count > ((size_t)-1) / (size_t)esize))
    mem_alloc_invalid_size_error(varname, esize, count);
  size = (size_t)esize*(size_t)count;
  void* ptr = malloc(size);
  if (!ptr) mem_alloc_error(varname, size);
  return(ptr);
}
static void
mem_alloc_invalid_size_error(char *varname, int esize, int count) {
  errstop("invalid allocation size for %s: element size %d, count %d",
          varname, esize, count);
}
void
mem_alloc_error(char* varname, size_t size) {
  errstop("out of virtual memory for %s(%lld)", varname, size);
}
void
errstop(char* format, ...) {
  va_list v;
  va_start(v, format);

  if (oh1_state()->my_rank==0) {
    vfprintf(stderr, format, v);
    fprintf(stderr, "\n");
  }
  va_end(v);
  MPI_Finalize();  exit(1);
}
void
local_errstop(char* format, ...) {
  va_list v;
  va_start(v, format);

  vfprintf(stderr, format, v);
  fprintf(stderr, "\n");
  va_end(v);
  MPI_Abort(MCW, 1);
}
void
oh1_neighbors_(int *nbor) {
  oh1_neighbors(&nbor);
}
void
oh1_neighbors(int **nbor) {
  int *nb = *nbor;
  int i;

  if (!nb)
    nb = *nbor = (int*)mem_alloc(sizeof(int), 3*OH_NEIGHBORS, "Neighbors");
  if (NeighborsTemp && nb!=NeighborsTemp)
    for (i=0; i<OH_NEIGHBORS; i++)  nb[i] = NeighborsTemp[i];
  NeighborsShadow = (int(*)[OH_NEIGHBORS])nb;
}
static int *FamIndex = NULL;
static int *FamMembers = NULL;
void
oh1_families_(int *famindex, int *members) {
  oh1_families(&famindex, &members);
}
void
oh1_families(int **famindex, int **members) {
  int *fidx = *famindex,  *fmem = *members;
  int nn, i;

  MPI_Comm_size(MCW, &nn);
  if (!fidx)
    fidx = *famindex = (int*)mem_alloc(sizeof(int), nn+1, "FamIndex");
  if (!fmem)
    fmem = *members = (int*)mem_alloc(sizeof(int), nn*2, "FamMembers");
  for (i=0; i<nn; i++)  fidx[i] = fmem[i] = i;
  fidx[nn] = nn;
  FamIndex = fidx;  FamMembers = fmem;
}
void
set_total_particles_state(struct oh_state *state) {
  int ns=state->n_of_species, nn=state->n_of_nodes, nnns=nn*ns;
  int cm=(Mode_PS(state->curr_mode))&&(state->region_id[1]>=0);
  int *nofplocal=state->n_of_particles_local;
  int *totalp_next=state->total_particles_next;
  int *totalp=state->total_particles;
  int s, i, j, tpp, tps;

  if (!state->particle_accounting_bound)
    local_errstop("particle accounting is not bound");
  if (!totalp)
    totalp = state->total_particles =
      (int*)mem_alloc(sizeof(int), 2*ns, "TotalP");
  state->primary_parts = 0;
  state->total_parts = 0;
  for (s=0,j=0; s<ns; s++) {
    for (i=0,tpp=0,tps=0; i<nn; i++,j++) {
      tpp += nofplocal[j];  tps += nofplocal[nnns+j];
    }
    if (!cm)  tps = 0;
    totalp[s] = totalp_next[s] = tpp;
    totalp[ns+s] = totalp_next[ns+s] = tps;
    state->primary_parts += tpp;
    state->total_parts += tps;
  }
  state->total_parts += state->primary_parts;
  if (state->n_of_injections) {
    for (s=0; s<ns*2; s++) state->injected_particles[s] = 0;
    state->n_of_injections = 0;
  }
}
int
oh1_transbound_(int *currmode, int *stats) {
  return(transbound1_state(oh1_state(), *currmode, *stats, 1));
}
int
oh1_transbound(int currmode, int stats) {
  return transbound1_state(oh1_state(), currmode, stats, 1);
}
int
transbound1_state(struct oh_state *state, int currmode, int stats, int level) {
  int ret=MODE_NORM_SEC;
  int nn=state->n_of_nodes, ns=state->n_of_species;
  int nnns=nn*ns, nnns2=2*nnns;
  int *nofplocal=state->n_of_particles_local;
  int *nofprimaries=state->n_of_primaries;
  dint *totalp_global=state->total_particles_global;
  double *total_load_global=state->total_load_global;
  double *region_weights=state->region_weights;
  int *neighbors=(int*)state->neighbors;
  int *nofrecv=state->n_of_recv, *nofsend=state->n_of_send;
  int *recvcounts=state->recv_counts, *sendcounts=state->send_counts;
  int *totalp=state->total_particles, *totalp_next=state->total_particles_next;
  int i, j, k, s, p, tp, tpn, *nbor;
  dint nofp;
  struct S_step_exchange *step_exchange;

  Verbose(1,vprint("oh_transbound"));
  if (!state->particle_accounting_bound)
    local_errstop("particle accounting is not bound");
  if ((stats=state->stats_mode&&stats))
    oh1_stats_time_state(state, STATS_TRANSBOUND, 0);
  if (!totalp) {
    set_total_particles_state(state);
    if (oh_context_is_default_state(state)) {
      TotalP = state->total_particles;
      primaryParts = state->primary_parts;
      totalParts = state->total_parts;
      oh1_sync_default_state();
      state = oh1_state();
    }
    totalp = state->total_particles;
    totalp_next = state->total_particles_next;
    nofplocal = state->n_of_particles_local;
    nofprimaries = state->n_of_primaries;
    totalp_global = state->total_particles_global;
    total_load_global = state->total_load_global;
    region_weights = state->region_weights;
    neighbors = (int*)state->neighbors;
    nofrecv = state->n_of_recv;
    nofsend = state->n_of_send;
  }
  currmode = Mode_PS(currmode);
  if (currmode!=Mode_PS(state->curr_mode))
    local_errstop("currmode given to oh_transbound() does not match with "
                  "that the library maintains");

  for (i=0; i<nn; i++) {
    totalp_global[i] = 0;
    total_load_global[i] = 0.0;
  }
  for (p=0,j=0,tp=0,tpn=0; p<=currmode; p++) {
    for (s=0; s<ns; s++) {
      for (i=0; i<nn; i++,j++) {
        int np=nofplocal[j];
        totalp_global[i] += np;
        total_load_global[i] += oh_region_load(np, region_weights[i]);
        tp += np;
      }
    }
    for (i=0,nbor=neighbors+p*OH_NEIGHBORS; i<OH_NEIGHBORS; i++) {
      int n=nbor[i];
      if (n>=0)
        for (s=0,k=(p==0)?n:n+nnns; s<ns; s++,k+=nn)  tpn+= nofplocal[k];
    }
  }
  totalp_global[nn] = (tp==tpn && Mode_Is_Norm(state->curr_mode)) ? 0 : 1;

  step_exchange = step_exchange_state(state);
  if (step_exchange->mode==OH_STEP_LEGACY) {
    MPI_Alltoall(nofplocal, 1, state->histogram_type, nofprimaries, 1,
                 state->histogram_type, state->comm);
#ifndef INTEL_MPI_BUG_FIXED
    for (p=0,k=state->my_rank; p<2; p++)  for (s=0; s<ns; s++,k+=nn)
      nofprimaries[k] = nofplocal[k];
#endif
    MPI_Allreduce(MPI_IN_PLACE, totalp_global, nn+1, MPI_LONG_LONG_INT,
                  MPI_SUM, state->comm);
    MPI_Allreduce(MPI_IN_PLACE, total_load_global, nn, MPI_DOUBLE, MPI_SUM,
                  state->comm);
    step_exchange->stay_valid = 0;
    step_exchange->steps[2]++;
  } else {
    /* The population of a region is the sum of what the processes hold for
       it, which the process of the region has after the exchange. Its load
       follows from the population and the replicated weight, so that every
       process gets the same value whatever order MPI sums in. */
    exchange_histograms_state(state, step_exchange, currmode,
                              (int)totalp_global[nn]);
    for (i=0; i<nn; i++)
      total_load_global[i] = oh_region_load(totalp_global[i],
                                            region_weights[i]);
  }
  if (totalp_global[nn])  currmode = Mode_Set_Any(currmode);

  for (i=0,nofp=0,state->total_load=0.0; i<nn; i++) {
    nofp += totalp_global[i];
    state->total_load += total_load_global[i];
  }
  state->n_of_particles = nofp;
  state->n_of_local_particles_max = nofp*(state->max_fraction+100)/100/nn;
  state->n_of_local_load_max =
    oh_load_limit(state->total_load, state->max_fraction, nn);
  state->unreached_load *= 0.99;        /* the loads change: try again later */
  state->acc_mode = Mode_Is_Any(currmode) ? 1 : 0;
  if (oh_context_is_default_state(state)) {
    nOfLoad = state->total_load;
    nOfParticles = state->n_of_particles;
    nOfLocalPMax = state->n_of_local_particles_max;
    nOfLocalLoadMax = state->n_of_local_load_max;
    accMode = state->acc_mode;
    oh1_sync_default_state();
  }
  if (level>1) return(currmode);
  if (oh_context_is_default_state(state)) state = oh1_state();
  if (try_primary1_state(state, currmode, 1, stats))  ret = MODE_NORM_PRI;
  else if (!Mode_PS(currmode) || !try_stable1_state(state, currmode, 1, stats)) {
    rebalance1_state(state, currmode, 1, stats);  ret = MODE_REB_SEC;
  }
  if (oh_context_is_default_state(state)) state = oh1_state();
  nofplocal = state->n_of_particles_local;
  nofrecv = state->n_of_recv;
  nofsend = state->n_of_send;
  totalp = state->total_particles;
  totalp_next = state->total_particles_next;
  for (i=0; i<nnns2; i++) {
    nofplocal[i] = 0;  recvcounts[i] = nofrecv[i];  sendcounts[i] = nofsend[i];
  }
  for (s=0; s<ns*2; s++) totalp[s] = totalp_next[s];
  state->curr_mode = ret;
  if (oh_context_is_default_state(state)) {
    currMode = ret;
    oh1_sync_default_state();
  }
  return(state->curr_mode);
}
/* Tag of the histogram messages. The particle transfers use the tags below
   2*nOfSpecies and Level 4 those below 3*OH_NEIGHBORS; MPI guarantees tags up
   to 32767. */
#define OH_HISTOGRAM_TAG 32000

void
oh1_reset_step_exchange_state(struct oh_state *state) {
  if (state && state->step_exchange)  state->step_exchange->nn = 0;
}
void
oh1_free_step_exchange_state(struct oh_state *state) {
  struct S_step_exchange *x;

  if (!state || !(x=state->step_exchange))  return;
  free(x->neighbors);  free(x->inverse);  free(x->mark);  free(x->peers);
  free(x->requests);  free(x->mine);  free(x->summed);  free(x->stay);
  free(x);
  state->step_exchange = NULL;
}
/* Tables of the histogram exchange, built by the first transbound after the
   neighbors are set (a collective call, as the transbound is). Every process
   gets the neighbors of every region, so that a sender and its receivers
   derive who talks to whom from the same replicated data. */
static struct S_step_exchange *
step_exchange_state(struct oh_state *state) {
  struct S_step_exchange *x=state->step_exchange;
  int nn=state->n_of_nodes, me=state->my_rank;
  int i, j, mode=OH_STEP_SPARSE;
  const char *env;

  if (x && x->nn==nn)  return(x);
  if (!x) {
    x = (struct S_step_exchange*)mem_alloc(sizeof(struct S_step_exchange), 1,
                                           "StepExchange");
    memset(x, 0, sizeof(struct S_step_exchange));
    state->step_exchange = x;
  }
  free(x->neighbors);  free(x->inverse);  free(x->mark);  free(x->peers);
  free(x->requests);  free(x->mine);  free(x->summed);  free(x->stay);
  x->neighbors = (int(*)[OH_NEIGHBORS])mem_alloc(sizeof(*x->neighbors), nn,
                                                 "StepExchange.neighbors");
  x->inverse = (int*)mem_alloc(sizeof(int), nn, "StepExchange.inverse");
  x->mark = (int*)mem_alloc(sizeof(int), nn, "StepExchange.mark");
  x->peers = (int*)mem_alloc(sizeof(int), nn, "StepExchange.peers");
  x->requests = (MPI_Request*)mem_alloc(sizeof(MPI_Request), 2*nn,
                                        "StepExchange.requests");
  x->mine = (dint*)mem_alloc(sizeof(dint), 2+2*nn, "StepExchange.mine");
  x->summed = (dint*)mem_alloc(sizeof(dint), 2+2*nn, "StepExchange.summed");
  x->stay = (int*)mem_alloc(sizeof(int), 2*nn, "StepExchange.stay");
  x->stay_valid = 0;
  x->epoch = 0;
  for (i=0; i<nn; i++)  x->mark[i] = 0;

  /* OH_STEP_COLLECTIVES=legacy selects the sequence up to v2.6.0, to compare
     timings and results. All processes take the same one. */
  if ((env=getenv("OH_STEP_COLLECTIVES")) && strcmp(env, "legacy")==0)
    mode = OH_STEP_LEGACY;
  MPI_Allreduce(&mode, &x->mode, 1, MPI_INT, MPI_MIN, state->comm);

  MPI_Allgather(state->neighbors[0], OH_NEIGHBORS, MPI_INT,
                x->neighbors, OH_NEIGHBORS, MPI_INT, state->comm);
  for (i=0,x->n_inverse=0; i<nn; i++) {
    for (j=0; j<OH_NEIGHBORS; j++) {
      if (x->neighbors[i][j]==me) {
        x->inverse[x->n_inverse++] = i;  break;
      }
    }
  }
  x->nn = nn;
  return(x);
}
/* Append the regions that are not marked in this epoch to peers[]. */
static void
step_exchange_add_peers(struct S_step_exchange *x, const int *regions, int n,
                        int *npeers) {
  int i, np=*npeers;

  for (i=0; i<n; i++) {
    int r=regions[i];
    if (r>=0 && x->mark[r]!=x->epoch) {
      x->mark[r] = x->epoch;  x->peers[np++] = r;
    }
  }
  *npeers = np;
}
/* Give every process the number of particles each other process holds for
   its region (NOfPrimaries[ps][s][sender] = NOfPLocal[ps][s][me] of the
   sender), and all processes the population of every region, the staying
   particles of every process and whether any particle left the neighborhood
   it was in.

   A process sends its counts for a region only to the processes it can hold
   particles for without the "anywhere" mode: the neighbors of its region and,
   as a helper, those of the region it helps. The process of region m thus
   hears from the regions m is adjacent to and from their helpers. Both sides
   read this from the replicated neighbor table and family tree, so the
   messages match whatever the counts are. A count that such a message does
   not carry (a particle that jumped over regions, or anything unexpected in
   the histogram) is found by its holder, and then all processes fall back to
   the complete MPI_Alltoall. The result is the one of the complete exchange
   in both cases.

   One MPI_Allreduce replaces the two reductions and the two gathers of the
   stay counts. Each process fills its own slots of an array of zeros: the
   population of its region, which it knows once it has the counts, and in
   secondary mode its staying primary and secondary particles packed into one
   64-bit integer. Two more slots count the processes that saw a particle
   outside its neighborhood and those that hold a count the messages did not
   carry. The sums are exact, so every process gets what a gather would give.
   (A gather of these slots took 120 us on 224 processes with Intel MPI
   2021.12, this reduction 17 us.) */
static void
exchange_histograms_state(struct oh_state *state, struct S_step_exchange *x,
                          int sec, int anywhere) {
  int nn=state->n_of_nodes, ns=state->n_of_species, me=state->my_rank;
  int nnns=nn*ns, nnns2=2*nnns;
  int *nofplocal=state->n_of_particles_local;
  int *nofprimaries=state->n_of_primaries;
  dint *totalp_global=state->total_particles_global;
  int parent = sec ? state->nodes[me].parentid : -1;
  int helped=state->region_id[1];
  int i, j, k, s, nsend=0, nrecv=0, nreq=0, incomplete=0, full=0;
  int nsum = 2 + (sec ? 2*nn : nn);
  int *np;
  dint *mine=x->mine, *sum=x->summed, pop;
  unsigned int stay_prime=0, stay_sec=0;
  struct S_node *ch;

  if (x->epoch>=INT_MAX-2) {
    for (i=0; i<nn; i++)  x->mark[i] = 0;
    x->epoch = 0;
  }
  /* Whom the counts go to, and whether that covers every count. */
  x->epoch++;  x->mark[me] = x->epoch;
  step_exchange_add_peers(x, x->neighbors[me], OH_NEIGHBORS, &nsend);
  if (parent>=0)
    step_exchange_add_peers(x, x->neighbors[parent], OH_NEIGHBORS, &nsend);
  for (k=0; k<nnns2 && !incomplete; k+=nn)
    for (j=0; j<nn; j++)
      if (nofplocal[k+j] && x->mark[j]!=x->epoch) {
        incomplete = 1;  break;
      }
  for (i=0; i<nsend; i++)
    MPI_Isend(nofplocal+x->peers[i], 1, state->histogram_type, x->peers[i],
              OH_HISTOGRAM_TAG, state->comm, x->requests+(nreq++));

  /* Whom they come from. peers[] is reused; the sends are already posted. */
  x->epoch++;  x->mark[me] = x->epoch;
  for (i=0; i<x->n_inverse; i++) {
    int q=x->inverse[i];
    step_exchange_add_peers(x, &q, 1, &nrecv);
    if (sec)
      for (ch=state->nodes[q].child; ch; ch=ch->sibling)
        step_exchange_add_peers(x, &ch->id, 1, &nrecv);
  }
  for (k=0; k<nnns2; k++)  nofprimaries[k] = 0;
  for (k=me; k<nnns2; k+=nn)  nofprimaries[k] = nofplocal[k];
  for (i=0; i<nrecv; i++)
    MPI_Irecv(nofprimaries+x->peers[i], 1, state->histogram_type, x->peers[i],
              OH_HISTOGRAM_TAG, state->comm, x->requests+(nreq++));
  MPI_Waitall(nreq, x->requests, MPI_STATUSES_IGNORE);

  for (s=0,np=nofplocal; s<ns; s++,np+=nn)  stay_prime += (unsigned int)np[me];
                                                /* NOfPLocal[0][s][me] */
  if (helped>=0)
    for (s=0,np=nofplocal+nnns; s<ns; s++,np+=nn)
      stay_sec += (unsigned int)np[helped];     /* NOfPLocal[1][s][helped] */
  for (i=0; i<nsum; i++)  mine[i] = 0;
  mine[0] = anywhere;  mine[1] = incomplete;
  if (sec)  mine[2+nn+me] = (dint)(((unsigned long long)stay_prime<<32) |
                                   (unsigned long long)stay_sec);
  for (;;) {
    for (k=0,pop=0; k<(sec+1)*nnns; k++)  pop += nofprimaries[k];
    mine[2+me] = pop;
    MPI_Allreduce(mine, sum, nsum, MPI_LONG_LONG_INT, MPI_SUM, state->comm);
    if (full || !sum[1])  break;
    full = 1;
    MPI_Alltoall(nofplocal, 1, state->histogram_type, nofprimaries, 1,
                 state->histogram_type, state->comm);
#ifndef INTEL_MPI_BUG_FIXED
    for (k=me; k<nnns2; k+=nn)  nofprimaries[k] = nofplocal[k];
#endif
  }
  totalp_global[nn] = sum[0];
  for (i=0; i<nn; i++)  totalp_global[i] = sum[2+i];
  if (sec) {
    for (i=0; i<nn; i++) {
      unsigned long long packed=(unsigned long long)sum[2+nn+i];
      x->stay[i] = (int)(packed>>32);
      x->stay[nn+i] = (int)(packed&0xffffffffULL);
    }
  }
  x->stay_valid = sec;
  x->steps[full]++;
}
int
try_primary1_state(struct oh_state *state, int currmode, int level, int stats) {
  int nn=state->n_of_nodes, ns=state->n_of_species, nnns=nn*ns;
  int me=state->my_rank, nlpmax=state->n_of_local_particles_max;
  int weighted=state->weighted_load_balancing;
  double common_level=weighted ? common_load_level(state) : 0.0;
  dint *totalp_global=state->total_particles_global;
  double *total_load_global=state->total_load_global;
  int *subdomain_id=state->subdomain_id;
  int *region_id=state->region_id;
  int *nofsend=state->n_of_send, *nofrecv=state->n_of_recv;
  int *nofplocal=state->n_of_particles_local;
  int *nofprimaries=state->n_of_primaries;
  int *totalp_next=state->total_particles_next;
  int i, j, s;

  Verbose(2,vprint("try_primary(%s,%s)",
                   Mode_PS(currmode)?"secondary":"primary",
                   Mode_Acc(currmode)?"anywhere":"normal"));
  for (i=0; i<nn; i++) {
    if (weighted) {
      if (exceeds_load_limit(state, i, total_load_global[i]+
                             process_load(state, i), common_level, 0.0))
        return(FALSE);
    } else if (totalp_global[i]>nlpmax) return(FALSE);
  }
  if (stats) stats_primary_comm_state(state, currmode);
  Verbose(2,vprint("try_primary=TRUE"));

  subdomain_id[1] = region_id[1] = -1;
  if (oh_context_is_default_state(state)) oh1_sync_default_state();
  if (Mode_PS(currmode) && state->fam_index && state->fam_members) {
    for (i=0; i<nn; i++)  state->fam_index[i] = state->fam_members[i] = i;
    state->fam_index[nn] = nn;
  } else if (oh_context_is_default_state(state) && Mode_PS(currmode) && FamIndex) {
    for (i=0; i<nn; i++)  FamIndex[i] = FamMembers[i] = i;
    FamIndex[nn] = nn;
  }
  if (level>1) return(TRUE);
  for (i=0,s=0; s<ns; s++) {
    int t = 0;
    for (j=0; j<nn; j++,i++) {
      nofsend[i] = nofplocal[i] + nofplocal[i+nnns];
      t += (nofrecv[i] = nofprimaries[i] + nofprimaries[i+nnns]);
      nofsend[i+nnns] = nofrecv[i+nnns] = 0;
      if (j==me) {
        nofsend[i] -= nofplocal[i];  nofrecv[i] -= nofprimaries[i];
      }
    }
    totalp_next[s] = t;  totalp_next[ns+s] = 0;
  }
  return(TRUE);
}
#define Special_Pexc_Sched(LEVEL) (LEVEL<0)
int
try_stable1_state(struct oh_state *state, int currmode, int level, int stats) {
  int nn=state->n_of_nodes;
  int nlpmax=state->n_of_local_particles_max;
  dint *totalp_global=state->total_particles_global;
  dint *nofp_to_stay=state->n_of_particles_to_stay;
  struct S_node *nodes=state->nodes;
  struct S_node **node_queue=state->node_queue;
  struct S_node *node, *ch;
  int i;

  if (stats) oh1_stats_time_state(state, STATS_TRY_STABLE, 0);
  Verbose(2,vprint("try_stable"));
  count_stay_state(state);

  if (state->weighted_load_balancing) {
    if (!keep_weighted_families(state, level)) return(FALSE);

    Verbose(2,vprint("try_stable=TRUE"));
    if (Special_Pexc_Sched(level)) return(TRUE);
    schedule_particle_exchange_state(state, currmode==MODE_NORM_SEC ? 0 : -1);
    make_comm_count_state(state, currmode, level, 0,
                          nodes[state->my_rank].parentid, stats);
    return(TRUE);
  }

  for (i=0; ; i++) {                    /* bottom up traversal of node tree */
    int nid, stayprime, staysec;
    dint putprimemax, floating, putprime, room, getsec=0;
    struct S_node *parent;
    node = node_queue[i];
    nid = node->id;
    putprimemax = node->get.prime;      /* 0 for leaf, or max number of p's
                                           children can accommodate for non
                                           leaf */
    stayprime = node->stay.prime;
    staysec = node->stay.sec;
    parent = node->parent;
    floating = totalp_global[nid] - nofp_to_stay[nid];
    putprime = putprimemax - floating;
    if (putprime>stayprime)  putprime = stayprime;
    node->get.prime = -putprime;
    room = nlpmax - (stayprime + staysec - putprime);
    if (room<0) {                       /* have to put some secondaries to get
                                           primaries */
      node->get.sec = getsec = room;    /* getsec is negative to mean to put */
      if (room+staysec<0) return(FALSE);
                                        /* nlpmax<stay.prime+getprime */
    }
    if (!parent) break;
    if (getsec) {                       /* getsec is negative to mean to put
                                           and thus number of parant's to-stay
                                           is decremented to make its getprime
                                           larger in the result */
      nofp_to_stay[node->parentid] += getsec;
    } else {                            /* getsec is 0 to mean the node has
                                           some room to get secondaries */
      parent->get.prime += room;
    }
  }
  Verbose(2,vprint("try_stable=TRUE"));

  for (i=nn-1; i>=0; i--) {             /* top down traversal of node tree */
    int nid, k, npfrac, incgp;
    dint nproot, floating, nptotal, npave;
    node = node_queue[i];
    if (!(ch=node->child))  continue;   /* a leaf may reside below some non-
                                           leaves in NodeQueue when its number
                                           of primaries is equal to the
                                           average */
    nid = node->id;
    floating = totalp_global[nid] - nofp_to_stay[nid];
                                        /* # of transboundaries + overflows */
    nproot = node->stay.prime + node->stay.sec + node->get.sec;
    if (nproot>nlpmax) {                /* secondary assignment made primary
                                           overflow */
      dint getprime = nlpmax - nproot;  /* getprime<0 to mean to put */
      node->get.prime = getprime;
      floating -= getprime;
      nproot = nlpmax;
    } else {
      node->get.prime = 0;
    }
    if (floating==0)  continue;
    incgp = 0;
    if ((nptotal=assign_particles_state(state, nproot, floating,
                                        ch, 0, &k))<0) {
                                        /* try to avoid moving primaries of
                                           children to their children */
      incgp = 1;
      if ((nptotal=assign_particles_state(state, nproot, floating,
                                          ch, 1, &k))<0)
                                        /* allow moving primaries of
                                           children to their children */
        errstop("SECONDARY PARTICLE ASSIGNMENT STABILITY CHECK ERROR");
    }
    npave = nptotal / k;
    npfrac = nptotal - npave*k;         /* should be faster than nptotal%k */
    if (npfrac==0) {
      npave--;  npfrac = k;
    }                                   /* npave = ceil(average)-1 */
    if (nproot<=npave) {
      if (npfrac-- > 0)  nproot--;      /* get to have ceil(average) */
      node->get.prime = npave - nproot;
    }
    for (ch=node->child; ch; ch=ch->sibling) {
      int npch = ch->stay.prime + ch->stay.sec + ch->get.sec;
      int gp = ch->get.prime;
      if (gp>0 || incgp)  npch += gp;
      if (npch<=npave) {
        if (npfrac-- > 0)  npch--;
        ch->get.sec = npave - npch;
      }
    }
  }
  if (Special_Pexc_Sched(level)) return(TRUE);
  schedule_particle_exchange_state(state, currmode==MODE_NORM_SEC ? 0 : -1);
  make_comm_count_state(state, currmode, level, 0,
                        nodes[state->my_rank].parentid, stats);
  return(TRUE);
}
/* Weighted counterpart of the count-based traversals in try_stable1_state().
   Keep the secondary tree and hand out the particles of each region that are
   outside its family to the owner and the helpers of the region, the least
   loaded first. Every process computes the same answer from the replicated
   counts and weights. Return FALSE, which leads to a weighted rebalance, if a
   process would exceed the load limit or its particle buffer. */
static int
keep_weighted_families(struct oh_state *state, int level) {
  int nn=state->n_of_nodes;
  double *weights=state->region_weights;
  struct S_node *nodes=state->nodes, *node, *ch;
  double *load, *sorted, common_level=common_load_level(state);
  dint *held;
  int i, n, keep=TRUE;

  load = (double*)mem_alloc(sizeof(double), 2*nn, "WeightedLoad");
  sorted = load + nn;
  held = (dint*)mem_alloc(sizeof(dint), nn, "WeightedHeld");
  for (i=0; i<nn; i++) {
    int parent=nodes[i].parentid;
    held[i] = (dint)nodes[i].stay.prime + nodes[i].stay.sec;
    load[i] = process_load(state, i) +
              oh_region_load(nodes[i].stay.prime, weights[i]);
    if (parent>=0)
      load[i] += oh_region_load(nodes[i].stay.sec, weights[parent]);
  }

  /* Bottom up, so that the load a helper takes in its own region is known
     when the region it helps is handled. */
  for (i=0; i<nn; i++) {
    double weight, fill;
    dint left;
    node = state->node_queue[i];
    weight = weights[node->id];
    left = state->total_particles_global[node->id] -
           state->n_of_particles_to_stay[node->id];
    if (left==0) continue;
    sorted[0] = load[node->id];
    for (n=1,ch=node->child; ch; ch=ch->sibling)  sorted[n++] = load[ch->id];
    qsort(sorted, n, sizeof(double), compare_double);
    fill = oh_load_fill_level(sorted, n, oh_region_load(left, weight));

    for (ch=node; ch; ch=(ch==node ? node->child : ch->sibling)) {
      double room=(fill-load[ch->id])/weight;
      dint get=(room>=(double)left ? left : (room>0.0 ? (dint)room : 0));
      if (ch==node)  ch->get.prime = get;
      else           ch->get.sec = get;
      load[ch->id] += oh_region_load(get, weight);
      held[ch->id] += get;  left -= get;
    }
    /* The counts above are rounded down. Those below the common level take one
       more each; what is left by the rounding of the level goes to the
       owner. */
    for (ch=node; ch && left>0; ch=(ch==node ? node->child : ch->sibling)) {
      if (load[ch->id]>=fill)  continue;
      if (ch==node)  ch->get.prime++;
      else           ch->get.sec++;
      load[ch->id] += weight;  held[ch->id]++;  left--;
    }
    node->get.prime += left;
    load[node->id] += oh_region_load(left, weight);  held[node->id] += left;
  }

  /* A Level 1 context has no particle buffer. */
  for (i=0; i<nn && keep; i++)
    if (exceeds_load_limit(state, i, load[i], common_level,
                           state->unreached_load) ||
        (level!=1 && held[i]>state->n_of_local_particles_limit))
      keep = FALSE;
  free(held);  free(load);
  return(keep);
}
static int
compare_double(const void* x, const void* y) {
  double xx=*((const double*)x), yy=*((const double*)y);

  if (xx<yy)  return(-1);
  if (xx>yy)  return(1);
  return(0);
}
static void
count_stay_state(struct oh_state *state) {
  int nn=state->n_of_nodes, ns=state->n_of_species, me=state->my_rank;
  int *np, *stay=state->temp_array;
  int *nofplocal=state->n_of_particles_local;
  dint *nofp_to_stay=state->n_of_particles_to_stay;
  struct S_node *node, *nodes=state->nodes;
  int i, s, sec;
  struct S_step_exchange *x=state->step_exchange;

  if (x && x->stay_valid) {             /* summed by the transbound */
    for (i=0,node=nodes; i<nn; i++,node++) {
      node->stay.prime = nofp_to_stay[i] = x->stay[i];
      node->get.prime = 0;
    }
    for (i=0,node=nodes; i<nn; i++,node++) {
      sec = node->parentid;
      if (sec>=0)  nofp_to_stay[sec] += (node->stay.sec = x->stay[nn+i]);
      else         node->stay.sec = 0;
      node->get.sec = 0;
    }
    return;
  }
  stay[me] = 0;
  for (s=0,np=nofplocal; s<ns; s++,np+=nn)  stay[me] += np[me];
                                                /* NOfPLocal[0][s][me] */
  MPI_Allgather(MPI_IN_PLACE, 0, MPI_DATATYPE_NULL, stay, 1, MPI_INT,
                state->comm);
  for (i=0,node=nodes; i<nn; i++,node++) {
      node->stay.prime = nofp_to_stay[i] = stay[i];
      node->get.prime = 0;
  }
  sec = state->region_id[1];
  stay[me] = 0;
  np = nofplocal + ns*nn;
  if (sec>=0)                                   /* np=&NOfPLocal[1][0][0] */
    for (s=0; s<ns; s++,np+=nn)  stay[me] += np[sec];
                                                /* NOfPLocal[1][s][me] */
  MPI_Allgather(MPI_IN_PLACE, 0, MPI_DATATYPE_NULL, stay, 1, MPI_INT,
                state->comm);
  for (i=0,node=nodes; i<nn; i++,node++) {
    sec = node->parentid;
    if (sec>=0)  nofp_to_stay[sec] += (node->stay.sec = stay[i]);
    else         node->stay.sec = 0;
    node->get.sec = 0;
  }
}
static dint
assign_particles_state(struct oh_state *state, dint npr, dint npt,
                       struct S_node *ch, int incgp, int *nget) {
  int *np=state->temp_array;    /* used just for temporary sorting buffer */
  int n, i;
  dint nlpmax = state->n_of_local_particles_max;

  np[0] = npr;
  for (n=1; ch; ch=ch->sibling, n++) {
    int gp=ch->get.prime;
    np[n] = ch->stay.prime + ch->stay.sec + ch->get.sec;
    if (gp>0 || incgp)  np[n] += gp;
  }
  qsort(np, n, sizeof(int), compare_int);       /* sort ascendingly */
  for (i=0; i<n; i++) {
    dint npc=np[i];
    if (npt<=npc*i)  break;
    npt += npc;
  }
  *nget = i;
  return(npt>nlpmax*i ? -1 : npt);
}
static int
compare_int(const void* x, const void* y) {
  int xx=*((int*)x), yy=*((int*)y);

  if (xx<yy)  return(-1);
  if (xx>yy)  return(1);
  return(0);
}
static void
schedule_particle_exchange_state(struct oh_state *state, int reb) {
  int me=state->my_rank, nn=state->n_of_nodes;
  int ns=state->n_of_species, nnns=nn*ns;
  int *nofprimaries=state->n_of_primaries;
  int *nofplocal=state->n_of_particles_local;
  int *temp=state->temp_array;
  int *dst_neighbors=state->dst_neighbors;
  int *src_neighbors=state->src_neighbors;
  int *rl_index=state->rl_index;
  int *sl_head_tail=state->sl_head_tail;
  int *sec_sl_head_tail=state->sec_sl_head_tail;
  struct S_commlist *comm_list=state->comm_list;
  struct S_node *nodes=state->nodes, *nodesnext=state->nodes_next;
  struct S_node *mynode, *ch;
  int i, slidx;
  struct S_commsched_context context;

  rl_index[0] = 0;
  context.neighbor = 0;
  context.sender = (reb<0 ||reb==3) ? 0 : dst_neighbors[0];
  context.comidx = 0;
  context.spec = 0;  context.dones = 0;  context.donen = 0;
  for (i=0; i<nn; i++) temp[i] = 0;
  /* Without a first neighbor the sender is negative (-(nn+1) for none,
     -(id+1) for a repeated one) and there is nothing to mark. */
  if (context.sender>=0) temp[context.sender] = 1;
  if (reb>0) {
    mynode = nodesnext + me;
    for (ch=mynode->child; ch; ch=ch->sibling)
      ch->get.sec -=
        (ch->stay.sec =
         count_real_stay_state(state, nofprimaries+nnns+ch->id));
                                                /* NOfPrimaries[1][0][cid] */
    sched_comm_state(state, mynode->get.prime, me, 0, reb, &context);
    for (ch=mynode->child; ch; ch=ch->sibling)
      sched_comm_state(state, ch->get.sec, ch->id, ns, reb, &context);
    if (mynode->parent)
      mynode->get.sec -=
        (mynode->stay.sec =
         count_real_stay_state(state, nofplocal+nnns+mynode->parentid));
                                                /* NOfPLocal[1][0][pid] */
  } else {
    mynode = nodes + me;
    sched_comm_state(state, mynode->get.prime, me, 0, reb, &context);
    for (ch=mynode->child; ch; ch=ch->sibling)
      sched_comm_state(state, ch->get.sec, ch->id, ns, reb, &context);
    if (reb<0)  reb = 3;
  }
  sl_head_tail[0] = slidx = context.comidx;
  if (reb==3) return;

  for (i=context.neighbor+1; i<=OH_NEIGHBORS; i++)  rl_index[i] = slidx;
  for (i=0; i<OH_NEIGHBORS; i++) {
    int dst=dst_neighbors[i];
    int src=src_neighbors[i];
    int rc;
    MPI_Status st;
    if (dst==me) continue;
    if (src>=0) {
      if (dst>=0)
        MPI_Sendrecv(comm_list+rl_index[i], rl_index[i+1]-rl_index[i],
                     state->comm_list_type,
                     dst, 0,
                     comm_list+slidx, nn+nnns, state->comm_list_type, src, 0,
                     state->comm, &st);
      else
        MPI_Recv(comm_list+slidx, nn+nnns, state->comm_list_type, src, 0,
                 state->comm, &st);
      MPI_Get_count(&st, state->comm_list_type, &rc);
      slidx += rc;
    } else if (dst>=0)
      MPI_Send(comm_list+rl_index[i], rl_index[i+1]-rl_index[i],
               state->comm_list_type, dst, 0, state->comm);
  }
  sl_head_tail[1] = slidx;
  if (reb==2) return;

  sec_sl_head_tail[0] = sec_sl_head_tail[1] = 0;
  oh1_broadcast_state(state, sl_head_tail, sec_sl_head_tail, 2, 2,
                      MPI_INT, MPI_INT);
  oh1_broadcast_state(state, comm_list, comm_list+slidx, slidx,
                      sec_sl_head_tail[1], state->comm_list_type,
                      state->comm_list_type);
}
static int
count_real_stay_state(struct oh_state *state, int *np) {
  const int ns=state->n_of_species, nn=state->n_of_nodes;
  int stay, s;

  for (s=0,stay=0; s<ns; s++,np+=nn)  stay += *np;
  return(stay);
}
static void
sched_comm_state(struct oh_state *state, int toget, int rid, int tag, int reb,
                 struct S_commsched_context *context) {
  int neighbor = context->neighbor, sid = context->sender;
  int comidx = context->comidx;
  int s=context->spec, havedones=context->dones, havedonen=context->donen;
  int me=state->my_rank;
  int nn=state->n_of_nodes, ns=state->n_of_species, nnns=nn*ns;
  int *nofprimaries=state->n_of_primaries;
  int *dst_neighbors=state->dst_neighbors;
  int *temp=state->temp_array;
  int *rl_index=state->rl_index;
  struct S_commlist *comm_list=state->comm_list;
  struct S_node *nodesbase=state->nodes;
  struct S_node *nodesnext = reb>0 ? state->nodes_next : state->nodes;
  int i=nn*s+sid;                       /* [0][s][sid] */

  while (toget>0) {
    if (sid<0 || sid>=nn)
      local_errstop("PARTICLE TRANSFER SCHEDULING ERROR");
    struct S_node *snoden=nodesnext+sid;
    int npp = nofprimaries[i], nps = nofprimaries[i+nnns];
                                                        /* [0/1][s][sid] */
    int toput, hdninc = 0;
    int next=1;
    if (sid==me) {
      int nput = snoden->get.prime + havedonen;
      nput = nput<0 ? -nput : 0;
      if (nput<npp) npp = nput;
      hdninc = npp;
    }
    else if (snoden->parentid==me) {
      int nput = snoden->get.sec + havedonen;
      nput = nput<0 ? -nput : 0;
      if (nput<nps) nps = nput;
      hdninc = nps;
    }
    toput = npp + nps - havedones;
    if (toput>0) {
      struct S_commlist *cptr = comm_list+(comidx++);
      if (toput>toget) {
        havedones += toget;
        toput = toget;
        next = 0;
      }
      cptr->rid = rid;  cptr->sid = sid;  cptr->region = me;
      cptr->count = toput;  cptr->tag = tag + s;
      toget -= toput;
    }
    if (next) {
      havedones = 0;  havedonen += hdninc;
      s++;  i += nn;
      if (s==ns) {
        havedonen = 0;
        s = 0;
        if (reb>=0 && reb!=3) {
          struct S_node *nodes = (neighbor<OH_NEIGHBORS ?
                                  nodesbase : state->nodes_next);
          struct S_node *snode = nodes + sid;
          while (sid>=0) {
            if (neighbor==OH_NEIGHBORS) {
              snode = snode->sibling;  sid = snode ? snode - nodes : -1;
            }
            else if (sid==dst_neighbors[neighbor] && reb<2 && snode->child) {
              snode = snode->child;  sid = snode - nodesbase;
            }
            else if (sid!=dst_neighbors[neighbor] && reb<2 && snode->sibling) {
              snode = snode->sibling;  sid = snode - nodesbase;
            }
            else {
              rl_index[++neighbor] = comidx;
              while(neighbor<OH_NEIGHBORS && (sid=dst_neighbors[neighbor])<0)
                rl_index[++neighbor] = comidx;
              if (neighbor==OH_NEIGHBORS) {
                nodes = state->nodes_next;
                snode = nodes[me].child;
                sid = (snode && reb) ? snode - nodes : -1;
              } else {
                snode = nodesbase + sid;
              }
            }
            if (sid>=0 && temp[sid]==0) {
              temp[sid] = 1;  break;
            }
          }
        } else {
          sid++;
        }
        i = sid;
      }
    }
  }
  context->neighbor = neighbor;  context->sender = sid;
  context->comidx = comidx;
  context->spec = s;  context->dones = havedones;  context->donen = havedonen;
}
static void
make_comm_count_state(struct oh_state *state, int currmode, int level, int reb,
                      int oldparent, int stats) {
  int nn=state->n_of_nodes, ns=state->n_of_species, nnns=nn*ns;
  int nnns2=nnns*2, me=state->my_rank;
  int *nofrecv=state->n_of_recv, *nofsend=state->n_of_send;
  int *nofplocal=state->n_of_particles_local;
  int *totalp_next=state->total_particles_next;
  int *sl_head_tail=state->sl_head_tail;
  int *sec_sl_head_tail=state->sec_sl_head_tail;
  int *sec_rl_size=state->sec_rl_size;
  struct S_commlist *comm_list=state->comm_list;
  struct S_commlist *sec_recv_list;
  struct S_node *mynode=state->nodes+me;
  int newparent=mynode->parentid;
  int ps, s, i;

  if (reb || currmode==MODE_ANY_SEC) {
    *sec_rl_size = 0;
    oh1_broadcast_state(state, sl_head_tail, sec_rl_size, 1, 1,
                        MPI_INT, MPI_INT);
    if (currmode==MODE_NORM_PRI)
      sec_recv_list = comm_list + sl_head_tail[1];
    else if (currmode==MODE_NORM_SEC)
      sec_recv_list = comm_list + sl_head_tail[1] + sec_sl_head_tail[1];
    else
      sec_recv_list = comm_list + sl_head_tail[0];
    oh1_broadcast_state(state, comm_list, sec_recv_list, sl_head_tail[0],
                        *sec_rl_size, state->comm_list_type,
                        state->comm_list_type);
  } else {
    sec_recv_list = comm_list + sl_head_tail[1];
    *sec_rl_size = sec_sl_head_tail[0];
  }
  state->sec_recv_list = sec_recv_list;
  if (oh_context_is_default_state(state)) SecRList = sec_recv_list;
  for (s=0; s<ns*2; s++) totalp_next[s] = 0;            /* TotalPNext[p][s] */
  if (level==1 || Mode_Is_Any(currmode) || stats) {
    for (i=0; i<nnns2; i++)  nofrecv[i] = nofsend[i] = 0;
    make_recv_count_state(state, comm_list, sl_head_tail[0]);
    if (newparent>=0)
      make_recv_count_state(state, sec_recv_list, *sec_rl_size);
    if (oldparent!=newparent && oldparent>=0)
      make_recv_count_state(state, comm_list+sl_head_tail[1],
                            sec_sl_head_tail[0]);
    if (Mode_Is_Any(currmode)) {
      MPI_Alltoall(nofrecv, 1, state->histogram_type, nofsend, 1,
                   state->histogram_type, state->comm);
#ifndef INTEL_MPI_BUG_FIXED
      for (ps=0,i=me; ps<2; ps++)  for (s=0; s<ns; s++,i+=nn)
        nofsend[i] = nofrecv[i];
#endif
    } else {
      make_send_count_state(state, comm_list+sl_head_tail[0],
                            sl_head_tail[1]-sl_head_tail[0]);
      if (oldparent>=0)
        make_send_count_state(state,
                              comm_list+sl_head_tail[1]+sec_sl_head_tail[0],
                              sec_sl_head_tail[1]-sec_sl_head_tail[0]);
    }
  } else {
    count_next_particles_state(state, comm_list, sl_head_tail[0]);
    if (newparent>=0)
      count_next_particles_state(state, sec_recv_list, *sec_rl_size);
  }
  if (stats) stats_secondary_comm_state(state, currmode, reb);
  if (level==1) {
    for (ps=0,i=0; ps<(newparent<0?1:2); ps++) {
      int putme = ps==0 ? -mynode->get.prime : -mynode->get.sec;
      int *mynps = ps==0 ? nofplocal+me : nofplocal+nnns+newparent;
      if (putme<0) putme = 0;
      for (s=0; s<ns; s++,i++,mynps+=nn) {
        int stay=*mynps;
        int tpni=totalp_next[i];
        if (putme<stay) {
          totalp_next[i] = tpni + stay - putme;  putme = 0;
        }
        else putme -= stay;
      }
    }
  }
}
static void
make_recv_count_state(struct oh_state *state, struct S_commlist* rlist,
                      int rlsize) {
  int me=state->my_rank, nn=state->n_of_nodes;
  int *nofrecv=state->n_of_recv, *nofsend=state->n_of_send;
  int *totalp_next=state->total_particles_next;
  int i;

  for (i=0; i<rlsize; i++) {
    int rid=rlist[i].rid, sid=rlist[i].sid;
    int tag=rlist[i].tag, count=rlist[i].count;
    if (rid==me) {
      nofrecv[tag*nn+sid] = count;
      totalp_next[tag] += count;
    }
    if (sid==me)
      nofsend[tag*nn+rid] = count;
  }
}
static void
make_send_count_state(struct oh_state *state, struct S_commlist* slist,
                      int slsize) {
  int me=state->my_rank, nn=state->n_of_nodes;
  int *nofsend=state->n_of_send;
  int i;

  for (i=0; i<slsize; i++) {
    if (slist[i].sid==me)
      nofsend[slist[i].tag*nn+slist[i].rid] = slist[i].count;
  }
}
static void
count_next_particles_state(struct oh_state *state, struct S_commlist* rlist,
                           int rlsize) {
  int me=state->my_rank, i;
  int *totalp_next=state->total_particles_next;

  for (i=0; i<rlsize; i++) {
    if (rlist[i].rid==me)
      totalp_next[rlist[i].tag] += rlist[i].count;
  }
}
void
oh1_broadcast_(void* pbuf, void* sbuf, int *pcount, int *scount,
               int *ptype, int *stype) {
  oh1_broadcast(pbuf, sbuf, *pcount, *scount,
                MPI_Type_f2c(*ptype), MPI_Type_f2c(*stype));
}
void
oh1_broadcast(void* pbuf, void* sbuf, int pcount, int scount,
              MPI_Datatype ptype, MPI_Datatype stype) {
  oh1_broadcast_state(oh1_state(), pbuf, sbuf, pcount, scount, ptype, stype);
}
void
oh1_broadcast_state(struct oh_state *state, void* pbuf, void* sbuf,
                    int pcount, int scount,
                    MPI_Datatype ptype, MPI_Datatype stype) {
  struct S_mycommc *mycomm=state->my_comm;

  if (mycomm->black) {
    if (mycomm->prime!=MPI_COMM_NULL && pcount)
      MPI_Bcast(pbuf, pcount, ptype, mycomm->rank, mycomm->prime);
    if (mycomm->sec!=MPI_COMM_NULL && scount)
      MPI_Bcast(sbuf, scount, stype, mycomm->root, mycomm->sec);
  } else {
    if (mycomm->sec!=MPI_COMM_NULL && scount)
      MPI_Bcast(sbuf, scount, stype, mycomm->root, mycomm->sec);
    if (mycomm->prime!=MPI_COMM_NULL && pcount)
      MPI_Bcast(pbuf, pcount, ptype, mycomm->rank, mycomm->prime);
  }
}
void
rebalance1_state(struct oh_state *state, int currmode, int level, int stats) {
  int nn=state->n_of_nodes;
  dint nofp=state->n_of_particles;
  dint npavefloor=nofp/nn;
  dint npfracin=nofp-npavefloor*nn, npfracout=npfracin;
  dint npavein=npavefloor+(npfracin==0 ? 0 : 1), npaveout=npavein;
  int i, j, k, bot, pm=Mode_PS(currmode)-1, me=state->my_rank;
  int weighted=state->weighted_load_balancing;
  dint *totalp_global=state->total_particles_global;
  double *total_load_global=state->total_load_global;
  double *region_weights=state->region_weights;
  int *nofplocal=state->n_of_particles_local;
  struct S_node *nodes=state->nodes, *nodes_next=state->nodes_next;
  struct S_node **node_queue=state->node_queue;
  struct S_heap_key heap_key = {
    totalp_global, total_load_global, weighted
  };
  struct S_heap *less_heap=&state->less_heap;
  struct S_heap *greater_heap=&state->greater_heap;
  struct S_node *node, *mynode=nodes_next+me, *root;

  if (stats) oh1_stats_time_state(state, STATS_REBALANCE, 0);
  Verbose(2,vprint("rebalance"));

  if (weighted) {
    double target = common_load_level(state);
    /* The process with the largest load gives first. With process loads the
       order follows what it can give: what it has above the target, but not
       more than its particles. */
    double *surplus = state->process_loads ?
      (double*)mem_alloc(sizeof(double), nn, "SurplusLoad") : NULL;
    struct S_heap_key giver_key = heap_key;

    less_heap->n = greater_heap->n = 0;
    for (i=0; i<nn; i++) greater_heap->index[i] = 0;
    if (surplus) {
      giver_key.loads = surplus;
      for (i=0; i<nn; i++) {
        double movable = total_load_global[i];
        total_load_global[i] += process_load(state, i);
        surplus[i] = load_to_give(total_load_global[i], target, movable);
      }
    }

    for (i=0,bot=0,node=nodes_next; i<nn; i++,node++) {
      if (total_load_global[i]<target) {
        push_heap(i, less_heap, 0, &heap_key);
        node_queue[bot++] = node;
      } else {
        push_heap(i, greater_heap, 1, &giver_key);
      }
      *node = nodes[i];
      node->child = NULL;
      if (pm) node->parentid = -1;
    }
    while (less_heap->n) {
      struct S_node *parent;
      double moved_load;
      int get, h;
      j = pop_heap(less_heap, 0, &heap_key);
      node = nodes_next + j;
      /* Stay with the region helped so far, if it has enough to give (it
         always has without process loads). */
      if ((k=node->parentid)>=0 && (h=greater_heap->index[k]) &&
          (!surplus || oh_region_load(totalp_global[k], region_weights[k]) >=
                       target-total_load_global[j]))
        remove_heap(greater_heap, 1, h, &giver_key);
      else if (surplus)
        k = pop_giver_with_enough(state, target-total_load_global[j],
                                  &giver_key);
      else
        k = pop_heap(greater_heap, 1, &giver_key);
      get = oh_weighted_transfer_count(target, total_load_global[j],
                                       region_weights[k], totalp_global[k]);
      moved_load = oh_region_load(get, region_weights[k]);
      node->get.sec = get;
      parent = nodes_next + k;
      node->parentid = k;  node->parent = parent;
      node->sibling = parent->child;
      parent->child = node;
      totalp_global[k] -= get;
      if (surplus) {
        double movable = oh_region_load(totalp_global[k], region_weights[k]);
        total_load_global[k] = process_load(state, k) + movable;
        surplus[k] = load_to_give(total_load_global[k], target, movable);
      } else {
        total_load_global[k] = oh_load_after_transfer(total_load_global[k], get,
                                                      region_weights[k]);
      }
      total_load_global[j] += moved_load;
      if (total_load_global[k]<target && greater_heap->n>0) {
        push_heap(k, less_heap, 0, &heap_key);  node_queue[bot++] = parent;
      } else {
        push_heap(k, greater_heap, 1, &giver_key);
      }
    }
    if (surplus) {
      state->unreached_load = 0.0;
      for (i=0; i<nn && target>0.0; i++) {
        double base=process_load(state, i), over;
        over = (total_load_global[i] - (base>target ? base : target)) / target;
        if (over>state->unreached_load)  state->unreached_load = over;
      }
      free(surplus);
    }
    root = nodes_next + greater_heap->node[1];
    root->parentid = -1;  root->parent = root->sibling = NULL;
    root->get.sec = 0;
    k = root->id;
    for (i=2; i<=greater_heap->n; i++) {
      j = greater_heap->node[i];
      node = nodes_next + j;
      node->get.sec = 0;
      node->parentid = k;  node->parent = root;
      node->sibling = root->child;  root->child = node;
      node_queue[bot++] = node;
    }
    node_queue[bot] = root;

    mynode->get.prime = totalp_global[me] -
                        (mynode->stay.prime =
                         count_real_stay_state(state, nofplocal+me));
    if (Special_Pexc_Sched(level)) return;
    schedule_particle_exchange_state(state, currmode==MODE_NORM_SEC ?
                                     1 : (currmode==MODE_NORM_PRI ? 2 : 3));
    build_new_comm_state(state, currmode, level, 1, stats);
    return;
  }

  less_heap->n = greater_heap->n = 0;
  for (i=0; i<nn; i++) greater_heap->index[i] = 0;

  for (i=0,bot=0,node=nodes_next; i<nn; i++,node++) {
    dint npg=totalp_global[i];
    if (npg<npavein) {
      if (--npfracin==0) npavein--;
      push_heap(i, less_heap, 0, &heap_key);
      node_queue[bot++] = node;
    } else {
      push_heap(i, greater_heap, 1, &heap_key);
    }
    *node = nodes[i];
    node->child = NULL;
    if (pm) node->parentid = -1;
  }
  while (less_heap->n) {
    struct S_node *parent;
    dint npg;
    int get, h;
    j = pop_heap(less_heap, 0, &heap_key);
    node = nodes_next + j;
    get = npaveout - totalp_global[j];
    if (--npfracout==0) npaveout--;
    /* A floor-average donor can be in this heap while the receiver still
       needs ceil-average particles. Reuse its old parent only if it can
       supply the entire secondary assignment. */
    if ((k=node->parentid)>=0 && (h=greater_heap->index[k]) &&
        totalp_global[k]>=get)
      remove_heap(greater_heap, 1, h, &heap_key);
    else
      k = pop_heap(greater_heap, 1, &heap_key);
    if (totalp_global[k]<get)
      local_errstop("REBALANCE DONOR PARTICLE COUNT UNDERFLOW");
    node->get.sec = get;
    parent = nodes_next + k;
    node->parentid = k;  node->parent = parent;
    node->sibling = parent->child;
    parent->child = node;
    npg = (totalp_global[k] -= get);
    if (npg<npavein) {
      if (--npfracin==0) npavein--;
      push_heap(k, less_heap, 0, &heap_key);  node_queue[bot++] = parent;
    } else {
      push_heap(k, greater_heap, 1, &heap_key);
    }
  }
  root = nodes_next + greater_heap->node[1];
  root->parentid = -1;  root->parent = root->sibling = NULL;
  root->get.sec = 0;
  k = root->id;
  for (i=2; i<=greater_heap->n; i++) {
    j = greater_heap->node[i];
    node = nodes_next + j;
    node->get.sec = 0;
    node->parentid = k;  node->parent = root;
    node->sibling = root->child;  root->child = node;
    node_queue[bot++] = node;
  }
  node_queue[bot] = root;

  mynode->get.prime = totalp_global[me] -
                      (mynode->stay.prime =
                       count_real_stay_state(state, nofplocal+me));
  if (Special_Pexc_Sched(level)) return;
  schedule_particle_exchange_state(state, currmode==MODE_NORM_SEC ?
                                   1 : (currmode==MODE_NORM_PRI ? 2 : 3));
  build_new_comm_state(state, currmode, level, 1, stats);
}
void
build_new_comm_state(struct oh_state *state, int currmode, int level,
                     int nbridx, int stats) {
  int nn=state->n_of_nodes, bot=nn-1, me=state->my_rank;
  int *region_id=state->region_id, *subdomain_id=state->subdomain_id;
  struct S_node *nodes=state->nodes, *nodes_next=state->nodes_next;
  struct S_node **node_queue=state->node_queue;
  struct S_comms *comms=state->communicators;
  struct S_mycommc *mycomm=state->my_comm;
  struct S_mycommc *mycommc=state->my_comm_c;
  struct S_mycommf *mycommf=state->my_comm_f;
  struct S_node *node, *ch;
  struct S_node *mynode=nodes_next+me, *root=node_queue[bot];
  int oldparent=Mode_PS(currmode) ? nodes[me].parentid : -1;
  int i, j, c, mykey=0;

  node = nodes;
  state->nodes = nodes_next;
  state->nodes_next = node;
  if (oh_context_is_default_state(state)) {
    Nodes = state->nodes;
    NodesNext = state->nodes_next;
  }
  nodes = state->nodes;
  nodes_next = state->nodes_next;

  if (stats) oh1_stats_time_state(state, STATS_REB_COMM, 0);
  for (i=0; i<comms->n; i++) {
    if (comms->body[i] != MPI_COMM_NULL)
      MPI_Comm_free(comms->body+i);
  }
  root->comm.black = 0;  root->comm.sec = -1;
  for (i=0; bot>=0; bot--) {
    int black;
    node = node_queue[bot];
    if (!(ch=node->child))  continue;   /* a leaf may reside below some non-
                                           leaves in NodeQueue when its number
                                           of primaries is equal to the
                                           average */
    node->comm.prime = i;
    node->comm.rank = 0;                /* the family root is listed first */
    black = 1 - node->comm.black;
    for (j=1; ch; ch=ch->sibling, j++) {
      ch->comm.prime = -1;  ch->comm.sec = i;  ch->comm.black = black;
      if (ch->id==me)  mykey = j;       /* my rank in the parent's family */
    }
    i++;
  }
  comms->n = i;

  /* Every family is {root, children in sibling order}. Children have the
     opposite black of their root, so two families whose roots share the same
     black are disjoint: a rank is the root of at most one family (its own,
     with its own black) and a child in at most one (its parent's, with the
     other black). One MPI_Comm_split per black therefore creates all the
     family communicators, with the same members and rank order as one
     MPI_Comm_create per family, in two collectives instead of comms->n.
     MPI_Comm_create also returned MPI_COMM_NULL to the ranks outside a
     family; MPI_Comm_split only hands out the two families a rank is in, so
     clear the other entries here. The next rebalance frees every non-null
     entry, and the default state allocates body[] without initialising it. */
  for (j=0; j<comms->n; j++)  comms->body[j] = MPI_COMM_NULL;
  for (c=0; c<2; c++) {
    int color=MPI_UNDEFINED, key=0;
    MPI_Comm newcomm;
    if (mynode->comm.prime>=0 && mynode->comm.black==c) {
      color = mynode->comm.prime;  key = 0;
    } else if (mynode->comm.sec>=0 && mynode->comm.black!=c) {
      color = mynode->comm.sec;  key = mykey;
    }
    MPI_Comm_split(state->comm, color, key, &newcomm);
    if (color!=MPI_UNDEFINED)  comms->body[color] = newcomm;
  }

  if (state->fam_index && state->fam_members) {
    for (i=0,j=0; i<nn; i++) {
      state->fam_index[i] = j;
      state->fam_members[j++] = i;
      for (ch=nodes[i].child; ch; ch=ch->sibling, j++)  state->fam_members[j] = ch->id;
    }
    state->fam_index[nn] = j;  state->fam_members[j] = root->id;
  } else if (oh_context_is_default_state(state) && FamIndex) {
    for (i=0,j=0; i<nn; i++) {
      FamIndex[i] = j;
      FamMembers[j++] = i;
      for (ch=nodes[i].child; ch; ch=ch->sibling, j++)  FamMembers[j] = ch->id;
    }
    FamIndex[nn] = j;  FamMembers[j] = root->id;
  }
  mycomm->prime =
    mynode->comm.prime<0 ? MPI_COMM_NULL : comms->body[mynode->comm.prime];
  mycomm->sec =
    mynode->comm.sec<0 ? MPI_COMM_NULL : comms->body[mynode->comm.sec];
  mycomm->rank = mynode->comm.prime<0 ? -1 : mynode->comm.rank;
  mycomm->black = mynode->comm.black;
  if ((node=mynode->parent))  mycomm->root = node->comm.rank;
  else mycomm->root = -1;
  if (mycommc) *mycommc = *mycomm;
  if (mycommf) {
    mycommf->prime = MPI_Comm_c2f(mycomm->prime);
    mycommf->sec   = MPI_Comm_c2f(mycomm->sec);
    mycommf->rank  = mycomm->rank;
    mycommf->root  = mycomm->root;
    mycommf->black = mycomm->black;
  }
  oh1_broadcast_state(state, state->neighbors[0], state->neighbors[nbridx],
                      OH_NEIGHBORS, OH_NEIGHBORS, MPI_INT, MPI_INT);
  if (oh_context_is_default_state(state) && NeighborsShadow) {
    int (*nb)[OH_NEIGHBORS] = NeighborsShadow;
    for (i=0; i<OH_NEIGHBORS; i++)  nb[2][i] = nb[1][i];
    oh1_broadcast_state(state, nb[0], nb[1], OH_NEIGHBORS, OH_NEIGHBORS,
                        MPI_INT, MPI_INT);
  }
  subdomain_id[1] = region_id[1] = mynode->parentid;
  if (oh_context_is_default_state(state)) oh1_sync_default_state();

  if (!Special_Pexc_Sched(level))
    make_comm_count_state(state, currmode, level, 1,
                          (Mode_Is_Norm(currmode) ? oldparent : -1), stats);
}
static int
heap_key_greater(const struct S_heap_key *key, int left, int right) {
  if (key->weighted) return key->loads[left] > key->loads[right];
  return key->particles[left] > key->particles[right];
}
static void
push_heap(int r, struct S_heap* heap, int greater,
          const struct S_heap_key *key) {
  int n=heap->n, *hnode=heap->node, *index=heap->index;
  int m, q, g;

  heap->n = ++n;
  for (; n>1; n=m) {
    m = n>>1;  q = hnode[m];
    g = heap_key_greater(key, r, q);
    if (g!=greater) break;
    hnode[n] = q;  index[q] = n;
  }
  hnode[n] = r;  index[r] = n;
}
/* What a process has above the target, but not more than its particles. */
static double
load_to_give(double load, double target, double movable) {
  double excess=load-target;
  return(excess<movable ? excess : movable);
}

/* Of the processes above the target, take the one with the most to spare whose
   particles are enough for the deficit, or the one with the most particles (in
   terms of load) if none has enough. Looking at all of them matters: a process
   left with more particles than it should have can overfill its buffer. */
static int
pop_giver_with_enough(struct oh_state *state, double deficit,
                      const struct S_heap_key *key) {
  struct S_heap *heap=&state->greater_heap;
  int i, giver=0, enough=FALSE;
  double most=-1.0;

  for (i=1; i<=heap->n; i++) {
    int k=heap->node[i];
    double movable=oh_region_load(state->total_particles_global[k],
                                  state->region_weights[k]);
    if (movable>=deficit) {
      if (!enough || heap_key_greater(key, k, heap->node[giver]))  giver = i;
      enough = TRUE;
      if (i==1)  break;                 /* the top of the heap */
    } else if (!enough && movable>most) {
      most = movable;  giver = i;
    }
  }
  i = heap->node[giver];
  remove_heap(heap, 1, giver, key);
  return(i);
}
static int
pop_heap(struct S_heap* heap, int greater, const struct S_heap_key *key) {
  int pop=heap->node[1];

  remove_heap(heap, greater, 1, key);
  return(pop);
}
static void
remove_heap(struct S_heap* heap, int greater, int rem,
            const struct S_heap_key *key) {
  int n=heap->n, *hnode=heap->node, *index=heap->index;
  int id=hnode[n];
  int i;

  heap->n = --n;  index[hnode[rem]] = 0;
  if (rem>n) return;
  /* Replacing an arbitrary removed node with the last item can violate
     either its parent or its children. Repair upwards first when needed. */
  if (rem>1 && heap_key_greater(key, id, hnode[rem>>1])==greater) {
    for (i=rem; i>1; i>>=1) {
      int parent=i>>1, parent_id=hnode[parent];
      if (heap_key_greater(key, id, parent_id)!=greater) break;
      hnode[i]=parent_id; index[parent_id]=i;
    }
    hnode[i]=id; index[id]=i;
    return;
  }
  for (i=rem; ; ) {
    int left=(i<<1), right=left+1;
    if (right<=n) {
      int lid=hnode[left], rid=hnode[right];
      int cgl=heap_key_greater(key, id, lid);
      int cgr=heap_key_greater(key, id, rid);
      int lgr=heap_key_greater(key, lid, rid);
      if (cgl==greater) {
        if (cgr==greater) {
          hnode[i] = id;  index[id] = i;  return;
        } else {
          hnode[i] = rid;  index[rid] = i;  i = right;
        }
      } else if (lgr==greater) {
        hnode[i] = lid;  index[lid] = i;  i = left;
      } else {
        hnode[i] = rid;  index[rid] = i;  i = right;
      }
    } else {
      if (left<=n) {
        int lid=hnode[left];
        int cgl=heap_key_greater(key, id, lid);
        if (cgl==greater) {
          hnode[i] = id;  index[id] = i;
        } else {                /* we know left node has no children. */
          hnode[i] = lid;  index[lid] = i;
          hnode[left] = id;  index[id] = left;
        }
      } else {
        hnode[i] = id;  index[id] = i;
      }
      return;
    }
  }
}
int
oh1_accom_mode_() {
  return oh1_accom_mode();
}
int
oh1_accom_mode() {
  return oh1_state()->acc_mode;
}
void
oh1_all_reduce_(void *pbuf, void *sbuf, int *pcount, int *scount,
                int *ptype, int *stype, int *pop, int *sop) {
  oh1_all_reduce(pbuf, sbuf, *pcount, *scount,
                 MPI_Type_f2c(*ptype), MPI_Type_f2c(*stype),
                 MPI_Op_f2c(*pop), MPI_Op_f2c(*sop));
}
void
oh1_all_reduce(void *pbuf, void *sbuf, int pcount, int scount,
               MPI_Datatype ptype, MPI_Datatype stype,
               MPI_Op pop, MPI_Op sop) {
  oh1_all_reduce_state(oh1_state(), pbuf, sbuf, pcount, scount,
                       ptype, stype, pop, sop);
}
void
oh1_all_reduce_state(struct oh_state *state, void *pbuf, void *sbuf,
                     int pcount, int scount,
                     MPI_Datatype ptype, MPI_Datatype stype,
                     MPI_Op pop, MPI_Op sop) {
  struct S_mycommc *mycomm=state->my_comm;

  if (mycomm->black) {
    if (mycomm->prime!=MPI_COMM_NULL)
      MPI_Allreduce(MPI_IN_PLACE, pbuf, pcount, ptype, pop, mycomm->prime);
    if (mycomm->sec!=MPI_COMM_NULL)
      MPI_Allreduce(MPI_IN_PLACE, sbuf, scount, stype, sop, mycomm->sec);
  } else {
    if (mycomm->sec!=MPI_COMM_NULL)
      MPI_Allreduce(MPI_IN_PLACE, sbuf, scount, stype, sop, mycomm->sec);
    if (mycomm->prime!=MPI_COMM_NULL)
      MPI_Allreduce(MPI_IN_PLACE, pbuf, pcount, ptype, pop, mycomm->prime);
  }
}
void
oh1_reduce_(void *pbuf, void *sbuf, int *pcount, int *scount,
            int *ptype, int *stype, int *pop, int *sop) {
  oh1_reduce(pbuf, sbuf, *pcount, *scount,
             MPI_Type_f2c(*ptype), MPI_Type_f2c(*stype),
             MPI_Op_f2c(*pop), MPI_Op_f2c(*sop));
}
void
oh1_reduce(void *pbuf, void *sbuf, int pcount, int scount,
           MPI_Datatype ptype, MPI_Datatype stype, MPI_Op pop, MPI_Op sop) {
  oh1_reduce_state(oh1_state(), pbuf, sbuf, pcount, scount,
                   ptype, stype, pop, sop);
}
void
oh1_reduce_state(struct oh_state *state, void *pbuf, void *sbuf,
                 int pcount, int scount,
                 MPI_Datatype ptype, MPI_Datatype stype,
                 MPI_Op pop, MPI_Op sop) {
  struct S_mycommc *mycomm=state->my_comm;

  if (mycomm->black) {
    if (mycomm->prime!=MPI_COMM_NULL)
      MPI_Reduce(MPI_IN_PLACE, pbuf, pcount, ptype, pop, mycomm->rank,
                 mycomm->prime);
    if (mycomm->sec!=MPI_COMM_NULL)
      MPI_Reduce(sbuf, NULL, scount, stype, sop, mycomm->root, mycomm->sec);
  } else {
    if (mycomm->sec!=MPI_COMM_NULL)
      MPI_Reduce(sbuf, NULL, scount, stype, sop, mycomm->root, mycomm->sec);
    if (mycomm->prime!=MPI_COMM_NULL)
      MPI_Reduce(MPI_IN_PLACE, pbuf, pcount, ptype, pop, mycomm->rank,
                 mycomm->prime);
  }
}
void
oh1_init_stats_(int *key, int *ps) {
  struct oh_state *state = oh1_state();

  if (state->stats_mode) oh1_init_stats_state(state, *key, *ps);
}
void
oh1_init_stats(int key, int ps) {
  oh1_init_stats_state(oh1_state(), key, ps);
}
static void
oh1_init_stats_state(struct oh_state *state, int key, int ps) {
  struct S_stats *stats=state->stats;
  int i;

  if (!state->stats_mode)  return;
  clear_stats(&stats->subtotal);
  clear_stats(&stats->total);
  stats->curr.time.key = (key<<1) + ps;
  stats->curr.time.value = MPI_Wtime();
  for (i=0; i<(STATS_TIMINGS<<1)+1; i++) stats->curr.time.ev[i] = 0;
  MPI_Type_contiguous(sizeof(struct S_statstime), MPI_BYTE,
                      state->stats_time_type);
  MPI_Type_commit(state->stats_time_type);
  MPI_Op_create(stats_reduce_time, 1, state->stats_time_op);
  MPI_Op_create(stats_reduce_part, 1, state->stats_part_op);
}
static void
clear_stats(struct S_statstotal *stotal) {
  int i;
  struct S_statstime *st = stotal->time;
  struct S_statspart *sp = stotal->part;

  for (i=0; i<STATS_TIMINGS<<1; i++) {
    st[i].ev = 0;
    st[i].min = DBL_MAX;
    st[i].max = 0.0;
    st[i].total = 0.0;
  }
  for (i=0; i<STATS_PARTS; i++) {
    sp[i].min = INT_MAX;
    sp[i].max = 0;
    sp[i].total = 0;
  }
  sp[STATS_PART_PRIMARY].min = sp[STATS_PART_SECONDARY].min = 0;
}
void
oh1_stats_time_(int *key, int *ps) {
  struct oh_state *state = oh1_state();

  if (state->stats_mode) oh1_stats_time_state(state, *key, *ps);
}
void
oh1_stats_time(int key, int ps) {
  oh1_stats_time_state(oh1_state(), key, ps);
}
void
oh1_stats_time_state(struct oh_state *state, int key, int ps) {
  struct S_stats *stats=state->stats;
  double t;
  int k=stats->curr.time.key;

  if (!state->stats_mode)  return;
  t = MPI_Wtime();
  stats->curr.time.val[k] = t - stats->curr.time.value;
  stats->curr.time.ev[k] = 1;
  stats->curr.time.value = t;
  stats->curr.time.key = (key<<1) + ps;
}
static void
stats_primary_comm_state(struct oh_state *state, int currmode) {
  struct S_stats *stats=state->stats;

  stats_comm_state(state, state->n_of_primaries, state->n_of_particles_local,
                   stats->curr.part, state->n_of_species*2);
  stats->curr.part[STATS_PART_PRIMARY] =
    (currmode==MODE_ANY_PRI) ? 3 : Mode_PS(currmode)+1;
}
static void
stats_secondary_comm_state(struct oh_state *state, int currmode, int reb) {
  int ns=state->n_of_species, nnns=state->n_of_nodes*ns;
  struct S_stats *stats=state->stats;

  stats_comm_state(state, state->n_of_recv, state->n_of_send,
                   stats->curr.part, ns);
  stats_comm_state(state, state->n_of_recv+nnns, state->n_of_send+nnns,
                   stats->curr.part+STATS_PART_MOVE_SEC_MIN, ns);
  stats->curr.part[STATS_PART_SECONDARY] =
    Mode_PS(currmode) ? (reb ? 3 : 2) : 1;
}
static void
stats_comm_state(struct oh_state *state, int* nrecv, int* nsend, dint* scp,
                 int ns) {
  int i, s, nn=state->n_of_nodes, me=state->my_rank;
  int get=0, put=0, minmove=INT_MAX, maxmove=0, nmove=0;

  for (i=0; i<nn; i++) {
    int g=0, p=0, *npr=nrecv, *nps=nsend;
    for (s=0; s<ns; s++,npr+=nn,nps+=nn) {
      g += nrecv[i];                            /* nrecv[s][i] */
      p += nsend[i];                            /* nsend[s][i] */
    }
    if (i!=me) {
      get += g;  put += p;
      if (g>0) {
        if (g<minmove) minmove = g;
        if (g>maxmove) maxmove = g;
        nmove++;
      }
    }
    if (minmove>maxmove) minmove = 0;
    scp[STATS_PART_MOVE_PRI_MIN] = minmove;
    scp[STATS_PART_MOVE_PRI_MAX] = maxmove;
    scp[STATS_PART_MOVE_PRI_AVE] = nmove;
    scp[STATS_PART_GET_PRI_MIN] = scp[STATS_PART_GET_PRI_MAX]
                                = scp[STATS_PART_PG_PRI_AVE] = get;
    scp[STATS_PART_PUT_PRI_MIN] = scp[STATS_PART_PUT_PRI_MAX] = put;
  }
}
void
oh1_show_stats_(int *step, int *currmode) {
  struct oh_state *state = oh1_state();

  if (state->stats_mode) oh1_show_stats_state(state, *step, *currmode);
}
void
oh1_show_stats(int step, int currmode) {
  oh1_show_stats_state(oh1_state(), step, currmode);
}
static void
oh1_show_stats_state(struct oh_state *state, int step, int currmode) {
  struct S_stats *stats=state->stats;

  if (!state->stats_mode)  return;
  oh1_stats_time_state(state, STATS_TIMINGS, 0);
  MPI_Barrier(state->comm);
  if (state->stats_mode==2) {
    update_stats_state(state, &stats->subtotal, step, currmode);
    if (step%state->report_iteration == 0) {
      print_stats_state(state, &stats->subtotal, step,
                        state->report_iteration);
      clear_stats(&stats->subtotal);
    }
  }
  update_stats_state(state, &stats->total, step, currmode);
  MPI_Barrier(state->comm);
}
#define Round(NUM,DEN) (DEN ? (NUM+(DEN>>1))/DEN : 0)

static void
update_stats_state(struct oh_state *state, struct S_statstotal *stotal,
                   int step, int currmode) {
  struct S_stats *stats=state->stats;
  int i, j, k, nn=state->n_of_nodes;
  int evclr = stotal==&stats->total, reduce = state->stats_mode==1 || !evclr;
  struct S_statstime *st = stotal->time;
  struct S_statspart *sp = stotal->part;
  int pm=Mode_PS(currmode)-1;
  int transkey=pm?STATS_PART_PRIMARY:STATS_PART_SECONDARY;
  dint trans=stats->curr.part[transkey];

  for (i=0; i<STATS_TIMINGS<<1; i++) {
    if (stats->curr.time.ev[i]) {
      double t = stats->curr.time.val[i];
      st[i].ev++;
      if (t<st[i].min) st[i].min = t;
      if (t>st[i].max) st[i].max = t;
      st[i].total += t;
      if (evclr) stats->curr.time.ev[i] = 0;
    }
  }
  if (step<=0) return;
  if (state->my_rank!=0) {
    if (reduce)
      MPI_Reduce(st, NULL, STATS_PART_PRIMARY, MPI_LONG_LONG_INT,
                 *state->stats_part_op, 0, state->comm);
    return;
  }
  if (reduce)
    MPI_Reduce(MPI_IN_PLACE, st, STATS_PART_PRIMARY, MPI_LONG_LONG_INT,
               *state->stats_part_op, 0, state->comm);
  for (i=0,j=0; i<(pm?1:2); i++,j+=STATS_PART_MOVE_SEC_MIN) {
    dint *scp=stats->curr.part+j;
    struct S_statspart *spps=sp+j;
    if (reduce) {
      scp[STATS_PART_MOVE_PRI_AVE] = Round(scp[STATS_PART_PG_PRI_AVE],
                                           scp[STATS_PART_MOVE_PRI_AVE]);
      scp[STATS_PART_PG_PRI_AVE] = Round(scp[STATS_PART_PG_PRI_AVE], nn);
    }
    for (k=0; k<STATS_PART_MOVE_SEC_MIN; k++) {
      dint n = scp[k];
      if (n<spps[k].min) spps[k].min = n;
      if (n>spps[k].max) spps[k].max = n;
      spps[k].total += n;
    }
  }
  if      (trans==1) sp[transkey].min++;
  else if (trans==2) sp[transkey].max++;
  else if (trans==3) sp[transkey].total++;
}
#define Stats_Reduce_Part_Min(KEY) { if (io[KEY]<in[KEY]) io[KEY] = in[KEY]; }
#define Stats_Reduce_Part_Max(KEY) { if (io[KEY]>in[KEY]) io[KEY] = in[KEY]; }
#define Stats_Reduce_Part_Sum(KEY) { io[KEY] += in[KEY]; }

static void
stats_reduce_part(void* inarg, void* ioarg, int* len, MPI_Datatype* type) {
  dint *in=(dint*)inarg, *io=(dint*)ioarg;
  int ps, statsbase=0;

  for (ps=0; ps<2; ps++,statsbase+=STATS_PART_MOVE_SEC_MIN) {
    Stats_Reduce_Part_Min(statsbase+STATS_PART_MOVE_PRI_MIN);
    Stats_Reduce_Part_Max(statsbase+STATS_PART_MOVE_PRI_MAX);
    Stats_Reduce_Part_Sum(statsbase+STATS_PART_MOVE_PRI_AVE);
    Stats_Reduce_Part_Min(statsbase+STATS_PART_GET_PRI_MIN);
    Stats_Reduce_Part_Max(statsbase+STATS_PART_GET_PRI_MAX);
    Stats_Reduce_Part_Min(statsbase+STATS_PART_PUT_PRI_MIN);
    Stats_Reduce_Part_Max(statsbase+STATS_PART_PUT_PRI_MAX);
    Stats_Reduce_Part_Sum(statsbase+STATS_PART_PG_PRI_AVE);
  }
}
static void
print_stats_state(struct oh_state *state, struct S_statstotal *stotal,
                  int step, int nstep) {
  int i;
  struct S_stats *stats=state->stats;
  struct S_statstime *st = stotal->time;
  struct S_statspart *sp = stotal->part;

  if (state->my_rank!=0) {
    MPI_Reduce(st, NULL, STATS_TIMINGS<<1, *state->stats_time_type,
               *state->stats_time_op, 0, state->comm);
    return;
  }
  MPI_Reduce(MPI_IN_PLACE, st, STATS_TIMINGS<<1, *state->stats_time_type,
             *state->stats_time_op, 0, state->comm);
  printf("\n");
  if (stotal==&stats->subtotal)
    printf("# Subtotal Statistics for %d..%d\n",  step-nstep+1, step);
  else
    printf("# Total Statistics\n");
  printf("## Execution Times (sec)\n");
  for (i=0; i<STATS_TIMINGS<<1; i++) {
    if (st[i].ev==0)
      printf("  %-29s = -------- / -------- / -------- / ------------\n",
             StatsTimeStrings[i]);
    else
      printf("  %-29s = %8.3f / %8.3f / %8.3f / %12.3f\n",
             StatsTimeStrings[i],
             st[i].min, st[i].max, st[i].total/st[i].ev, st[i].total);
  }
  printf("## Particle Movements\n");
  for (i=0; i<STATS_PARTS; i++) {
    if (i<STATS_PART_PRIMARY && sp[i].min>sp[i].max)
      printf("  %-29s = -------- / -------- / -------- / ------------\n",
             StatsPartStrings[i]);
    else if (i<STATS_PART_PRIMARY)
      printf("  %-29s = %8lld / %8lld / %8lld / %12lld\n",
             StatsPartStrings[i],
             sp[i].min, sp[i].max, Round(sp[i].total,nstep), sp[i].total);
    else
      printf("  %-29s = %8lld / %8lld / %8lld / %12lld\n",
             StatsPartStrings[i],
             sp[i].min, sp[i].max, sp[i].total,
             sp[i].min+sp[i].max+sp[i].total);
  }
}
static void
stats_reduce_time(void* inarg, void* ioarg, int* len, MPI_Datatype* type) {
  struct S_statstime *in=(struct S_statstime*)inarg;
  struct S_statstime *io=(struct S_statstime*)ioarg;
  int n=*len, i;

  for (i=0; i<n; i++) {
    if (in[i].ev>0) {
      io[i].ev += in[i].ev;
      if (in[i].min<io[i].min) io[i].min = in[i].min;
      if (in[i].max>io[i].max) io[i].max = in[i].max;
      io[i].total += in[i].total;
    }
  }
}
void
oh1_print_stats_(int *nstep) {
  struct oh_state *state = oh1_state();

  if (state->stats_mode) print_stats_state(state, &state->stats->total, 0,
                                           *nstep);
}
void
oh1_print_stats(int nstep) {
  struct oh_state *state = oh1_state();

  if (state->stats_mode) print_stats_state(state, &state->stats->total, 0,
                                           nstep);
}
void
oh1_verbose_(char *message) {
  Verbose(1, vprint(message));
}
void
oh1_verbose(char *message) {
  Verbose(1, vprint(message));
}
#define Vprint(FORMAT, RANKFORMAT) {\
  char buf[1024];\
  va_list v;\
  sprintf(buf, RANKFORMAT, oh1_state()->my_rank);\
  strcat(buf, FORMAT);\
  strcat(buf, "\n");\
  va_start(v, FORMAT);\
  vprintf(buf, v);\
  fflush(stdout);\
  va_end(v);\
}
#define Vprint_Norank(FORMAT, RANKFORMAT) {\
  char buf[1024];\
  va_list v;\
  sprintf(buf, RANKFORMAT);\
  strcat(buf, FORMAT);\
  strcat(buf, "\n");\
  va_start(v, FORMAT);\
  vprintf(buf, v);\
  fflush(stdout);\
  va_end(v);\
}
void
vprint(char* format, ...) {

  if (verboseMode>=3) { Vprint(format, "*Starting[%d] "); }
  else                { Vprint_Norank(format, "*Starting "); }
}
void
dprint(char* format, ...) {
  int nodes = oh1_state()->n_of_nodes;

  if (nodes>=1000)     { Vprint(format, "#Debug[%04d] "); }
  else if (nodes>=100) { Vprint(format, "#Debug[%03d] "); }
  else if (nodes>=10)  { Vprint(format, "#Debug[%02d] "); }
  else                    { Vprint(format, "#Debug[%d] "); }
}
