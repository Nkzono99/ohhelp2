/* File: ohhelp2.c
   Version 1.1.1 (2015/10/23)
   Copyright (C) 2009-2015  Hiroshi Nakashima <h.nakashima@media.kyoto-u.ac.jp>
                            (ACCMS, Kyoto University)
   This program can be freely used, redistributed and modified for non-
   commercial purpose providing that the copyright notice above remains
   unchanged.
*/
#include <stdlib.h>

#define EXTERN extern
#include "ohhelp1.h"
#include "ohhelp1_internal.h"
#undef  EXTERN
#define EXTERN
#include "ohhelp2_internal.h"
#include "oh_context_internal.h"
#include "oh_particle_buffer.h"

/* Prototypes for private functions. */
static int state_local_subdomain(struct oh_state *state, int index, int ps);
static int state_local_species(struct oh_state *state, int index);
static int state_local_injected_destination(struct oh_state *state, int index);
static int state_injection_is_removed(struct oh_state *state, int index);
static void state_set_injection_removed(struct oh_state *state, int index,
                                        int removed);
static void state_clear_removed_injections(struct oh_state *state);
static void check_transbound_capacity(struct oh_state *state, dint count);
static int state_injected_side(struct oh_state *state, int region);
static int injected_side(int region, int primary, int secondary,
                         const int *beside_primary, const int *beside_secondary);
static void state_pack_send(struct oh_state *state, int dst, int src);
static void state_move_local(struct oh_state *state, int dst, int src);
static void state_receive_from_send(struct oh_state *state, void *dst,
                                    const void *src, int count);
static MPI_Datatype state_wire_type(struct oh_state *state);

static int   try_primary2_state(struct oh_state *state, int currmode,
                                int level, int stats);
static int   try_stable2_state(struct oh_state *state, int currmode,
                               int level, int stats);
static void  rebalance2_state(struct oh_state *state, int currmode, int level,
                              int stats);
static void  init_particle_adapter(void);
static void  allocate_particle_storage(struct oh_state *state, void **pbuf,
                                       int maxlocalp);
static int   particle_buffer_ownership_is_valid(int ownership);
static void  allocate_particle_base(struct oh_state *state, int **pbase);
static void  allocate_level2_work_buffers(struct oh_state *state, int ns,
                                          int nn, int nnns,
                                          int maxlocalp);
static int   finish_transbound2_state(struct oh_state *state, int ret);
static void  move_to_sendbuf_secondary_state(struct oh_state *state,
                                             int secondary, int stats);
static void  move_to_sendbuf_uw(struct oh_state *state, int ps, int me,
                                int *putmes, int cbase, int *ctp, int nbase,
                                int *ntp, void **rbb);
static void  move_to_sendbuf_dw(struct oh_state *state, int ps, int me,
                                int *putmes, int ctail, int *ctp, int ntail,
                                int *ntp);
static int   compact_upward(struct oh_state *state, int ps, int me,
                            int *sbd, int i, int iend, int j);
static int   compact_downward(struct oh_state *state, int ps, int me,
                              int *sbd, int i, int ilow, int j);
static int   compact_unordered(struct oh_state *state, int me, int *sbd,
                               int lo, int hi, int anchor, int downward);
static void  move_injected_to_sendbuf(struct oh_state *state);
static void  move_injected_from_sendbuf(struct oh_state *state,
                                        int *injected, int mysd,
                                        void **rbb);
static void  receive_particles(struct oh_state *state,
                               struct S_commlist *rlist, int rlsize,
                               int *req);
static void  send_particles(struct oh_state *state,
                            struct S_commlist *slist, int slsize,
                            int myregion, int parentregion, int *req);
static void  state_update_injected_particle_count(struct oh_state *state,
                                                  void *part, int delta);
static OH_nid_t state_particle_region(struct oh_state *state,
                                      const void *part,
                                      int primary_or_secondary);
static void  state_set_particle_region(struct oh_state *state,
                                       void *part,
                                       OH_nid_t region,
                                       int primary_or_secondary);
static void  state_mark_particle_removed(struct oh_state *state,
                                         void *part,
                                         int primary_or_secondary);
static int   state_particle_species(struct oh_state *state,
                                    const void *part);
static int   state_particle_subdomain(struct oh_state *state,
                                      void *part,
                                      int primary_or_secondary);
static int   state_map_injected_particle_to_subdomain(struct oh_state *state,
                                                      void *part);
static int   state_checked_particle_destination(struct oh_state *state,
                                                oh_particle_region_t dst,
                                                const char *source);
static oh_particle_region_t state_region_subdomain(struct oh_state *state,
                                                   OH_nid_t region,
                                                   int primary_or_secondary);
#ifdef OH_POS_AWARE
static oh_particle_region_t state_primarize_particle(struct oh_state *state,
                                                     void *part);
#endif
static size_t particle_stride_state(struct oh_state *state);
static void  *state_particle_at(struct oh_state *state, void *base, int index);
static void  free_owned_particle_mpi_type_state(struct oh_state *state);
static void  free_owned_default_particle_mpi_type(void);
static void  free_owned_default_custom_particle_mpi_type(void);
static int   state_injected_particle_index(struct oh_state *state,
                                           const void *part);
static void  state_copy_particle(struct oh_state *state,
                                 void *dst,
                                 const void *src);
static void  state_copy_particles(struct oh_state *state,
                                  void *dst, const void *src, int count);
static void  finalize_injected_particles_state(struct oh_state *state);

void
oh2_init_(int *sdid, int *nspec, int *maxfrac, int *nphgram,
          int *totalp, struct S_particle *pbuf, int *pbase, int *maxlocalp,
          struct S_mycommf *mycomm, int *nbor, int *pcoord,
          int *stats, int *repiter, int *verbose) {
  void *raw_pbuf = pbuf;

  specBase = 1;
  init2(&sdid, *nspec, *maxfrac, &nphgram, &totalp,
        &raw_pbuf, &pbase, *maxlocalp, NULL, mycomm, &nbor, pcoord,
        *stats, *repiter, *verbose);
}
void
oh2_set_particle_mpi_type_(int *type) {
  oh2_set_particle_mpi_type(MPI_Type_f2c(*type));
}
void
oh2_refresh_particle_adapter_fast_path(struct oh_state *state) {
  const oh_particle_adapter *adapter;

  if (!state) state = &OhDefaultState;
  adapter = state->particle_adapter;
  state->particle_region_access =
    oh_particle_adapter_region_access(adapter);
  state->particle_species_access =
    oh_particle_adapter_species_access(adapter);
  state->particle_map_to_neighbor_access =
    oh_particle_adapter_map_to_neighbor_access(adapter);
  state->particle_map_to_subdomain_access =
    oh_particle_adapter_map_to_subdomain_access(adapter);
}

void
oh2_set_particle_mpi_type(MPI_Datatype type) {
  oh_storage_require_aos(&OhDefaultState,"oh2_set_particle_mpi_type()");
  oh2_set_particle_mpi_type_state(&OhDefaultState, type);
}
void
oh2_set_particle_mpi_type_state(struct oh_state *state, MPI_Datatype type) {
  if (!state) state = &OhDefaultState;
  if (state != &OhDefaultState) {
    int err;

    free_owned_particle_mpi_type_state(state);
    if (type == MPI_DATATYPE_NULL) {
      err = oh_particle_adapter_make_byte_type(sizeof(struct S_particle),
                                               &type);
      if (err != MPI_SUCCESS)
        local_errstop("failed to create default particle MPI datatype");
    } else {
      MPI_Datatype duplicated = MPI_DATATYPE_NULL;
      err = MPI_Type_dup(type, &duplicated);
      if (err != MPI_SUCCESS)
        local_errstop("failed to duplicate particle MPI datatype");
      type = duplicated;
    }
    state->owns_particle_mpi_type = 1;
    state->owned_particle_adapter = oh_default_particle_adapter(type);
    if (!oh_particle_adapter_validate(&state->owned_particle_adapter)) {
      free_owned_particle_mpi_type_state(state);
      local_errstop("particle MPI datatype extent must match particle stride");
    }
    state->particle_adapter = &state->owned_particle_adapter;
    state->particle_mpi_type = type;
    state->custom_particle_mpi_type = MPI_DATATYPE_NULL;
    state->use_custom_particle_mpi_type = 0;
    state->use_custom_particle_adapter = 0;
    oh2_refresh_particle_adapter_fast_path(state);
    return;
  }
  if (type == MPI_DATATYPE_NULL) {
    free_owned_default_particle_mpi_type();
    free_owned_default_custom_particle_mpi_type();
    state->use_custom_particle_mpi_type = 0;
    state->custom_particle_mpi_type = MPI_DATATYPE_NULL;
    state->use_custom_particle_adapter = 0;
    state->particle_adapter = &ParticleAdapter;
    state->particle_mpi_type = T_Particle;
  } else {
    free_owned_default_particle_mpi_type();
    free_owned_default_custom_particle_mpi_type();
    state->custom_particle_mpi_type = type;
    state->use_custom_particle_mpi_type = 1;
    state->use_custom_particle_adapter = 0;
    state->particle_adapter = &ParticleAdapter;
    state->particle_mpi_type = type;
  }
  useCustomParticleAdapter = state->use_custom_particle_adapter;
  CustomTParticle = state->custom_particle_mpi_type;
  useCustomTParticle = state->use_custom_particle_mpi_type;
  oh2_refresh_particle_adapter_fast_path(state);
}
void
oh2_set_particle_adapter(const oh_particle_adapter *adapter) {
  oh_storage_require_aos(&OhDefaultState,"oh2_set_particle_adapter()");
  oh2_set_particle_adapter_state(&OhDefaultState, adapter);
}
void
oh2_set_particle_adapter_state(struct oh_state *state,
                               const oh_particle_adapter *adapter) {
  if (!state) state = &OhDefaultState;
  if (state != &OhDefaultState) {
    oh_particle_adapter normalized_adapter;
    int err;

    free_owned_particle_mpi_type_state(state);
    if (!adapter) {
      MPI_Datatype type = MPI_DATATYPE_NULL;
      err = oh_particle_adapter_make_byte_type(sizeof(struct S_particle),
                                               &type);
      if (err != MPI_SUCCESS)
        local_errstop("failed to create default particle MPI datatype");
      state->owned_particle_adapter = oh_default_particle_adapter(type);
      state->particle_adapter = &state->owned_particle_adapter;
      state->particle_mpi_type = type;
      state->custom_particle_mpi_type = MPI_DATATYPE_NULL;
      state->use_custom_particle_mpi_type = 0;
      state->use_custom_particle_adapter = 0;
      state->owns_particle_mpi_type = 1;
      oh2_refresh_particle_adapter_fast_path(state);
      return;
    }
    normalized_adapter = *adapter;
    if (!oh_particle_adapter_validate(&normalized_adapter))
      local_errstop("invalid oh_particle_adapter");
    err = MPI_Type_dup(normalized_adapter.mpi_type,
                       &state->custom_particle_mpi_type);
    if (err != MPI_SUCCESS)
      local_errstop("failed to duplicate custom particle MPI datatype");
    state->owned_custom_particle_adapter = normalized_adapter;
    state->owned_custom_particle_adapter.mpi_type =
      state->custom_particle_mpi_type;
    state->custom_particle_adapter = &state->owned_custom_particle_adapter;
    state->particle_adapter = &state->owned_custom_particle_adapter;
    state->particle_mpi_type = state->custom_particle_mpi_type;
    state->use_custom_particle_mpi_type = 1;
    state->use_custom_particle_adapter = 1;
    state->owns_particle_mpi_type = 1;
    oh2_refresh_particle_adapter_fast_path(state);
    return;
  }
  if (!adapter) {
    free_owned_default_particle_mpi_type();
    free_owned_default_custom_particle_mpi_type();
    state->use_custom_particle_adapter = 0;
    state->custom_particle_mpi_type = MPI_DATATYPE_NULL;
    state->use_custom_particle_mpi_type = 0;
    state->particle_adapter = &ParticleAdapter;
    state->particle_mpi_type = T_Particle;
    ownsCustomTParticle = 0;
    useCustomParticleAdapter = state->use_custom_particle_adapter;
    CustomTParticle = state->custom_particle_mpi_type;
    useCustomTParticle = state->use_custom_particle_mpi_type;
    oh2_refresh_particle_adapter_fast_path(state);
    return;
  }
  {
    oh_particle_adapter normalized_adapter = *adapter;
    if (!oh_particle_adapter_validate(&normalized_adapter))
      local_errstop("invalid oh_particle_adapter");
    free_owned_default_particle_mpi_type();
    free_owned_default_custom_particle_mpi_type();
    if (MPI_Type_dup(normalized_adapter.mpi_type, &CustomTParticle) !=
        MPI_SUCCESS)
      local_errstop("failed to duplicate custom particle MPI datatype");
    CustomParticleAdapter = normalized_adapter;
  }
  CustomParticleAdapter.mpi_type = CustomTParticle;
  state->custom_particle_adapter = &CustomParticleAdapter;
  state->particle_adapter = &CustomParticleAdapter;
  state->use_custom_particle_adapter = 1;
  state->particle_mpi_type = CustomTParticle;
  state->custom_particle_mpi_type = CustomTParticle;
  state->use_custom_particle_mpi_type = 1;
  ownsCustomTParticle = 1;
  useCustomParticleAdapter = state->use_custom_particle_adapter;
  CustomTParticle = state->custom_particle_mpi_type;
  useCustomTParticle = state->use_custom_particle_mpi_type;
  oh2_refresh_particle_adapter_fast_path(state);
}
static void
free_owned_particle_mpi_type_state(struct oh_state *state) {
  MPI_Datatype owned;

  if (!state || !state->owns_particle_mpi_type ||
      state->particle_mpi_type == MPI_DATATYPE_NULL)
    return;

  owned = state->particle_mpi_type;
  MPI_Type_free(&state->particle_mpi_type);
  if (state->owned_particle_adapter.mpi_type == owned)
    state->owned_particle_adapter.mpi_type = MPI_DATATYPE_NULL;
  if (state->owned_custom_particle_adapter.mpi_type == owned)
    state->owned_custom_particle_adapter.mpi_type = MPI_DATATYPE_NULL;
  if (state->custom_particle_mpi_type == owned)
    state->custom_particle_mpi_type = MPI_DATATYPE_NULL;
  state->owns_particle_mpi_type = 0;
}
static void
free_owned_default_particle_mpi_type(void) {
  MPI_Datatype owned;
  int initialized = 0;
  int finalized = 0;

  if (!ownsTParticle || T_Particle == MPI_DATATYPE_NULL) {
    ownsTParticle = 0;
    return;
  }

  owned = T_Particle;
  MPI_Initialized(&initialized);
  if (initialized) MPI_Finalized(&finalized);
  if (initialized && !finalized)
    MPI_Type_free(&T_Particle);
  else
    T_Particle = MPI_DATATYPE_NULL;
  if (ParticleAdapter.mpi_type == owned)
    ParticleAdapter.mpi_type = MPI_DATATYPE_NULL;
  if (OhDefaultState.particle_mpi_type == owned)
    OhDefaultState.particle_mpi_type = MPI_DATATYPE_NULL;
  OhDefaultState.owns_particle_mpi_type = 0;
  ownsTParticle = 0;
}
static void
free_owned_default_custom_particle_mpi_type(void) {
  MPI_Datatype owned;
  int initialized = 0;
  int finalized = 0;

  if (!ownsCustomTParticle || CustomTParticle == MPI_DATATYPE_NULL) {
    ownsCustomTParticle = 0;
    return;
  }

  owned = CustomTParticle;
  MPI_Initialized(&initialized);
  if (initialized) MPI_Finalized(&finalized);
  if (initialized && !finalized)
    MPI_Type_free(&CustomTParticle);
  else
    CustomTParticle = MPI_DATATYPE_NULL;
  if (CustomParticleAdapter.mpi_type == owned)
    CustomParticleAdapter.mpi_type = MPI_DATATYPE_NULL;
  if (ParticleAdapter.mpi_type == owned)
    ParticleAdapter.mpi_type = MPI_DATATYPE_NULL;
  if (T_Particle == owned)
    T_Particle = MPI_DATATYPE_NULL;
  if (OhDefaultState.custom_particle_mpi_type == owned)
    OhDefaultState.custom_particle_mpi_type = MPI_DATATYPE_NULL;
  if (OhDefaultState.particle_mpi_type == owned)
    OhDefaultState.particle_mpi_type = MPI_DATATYPE_NULL;
  ownsCustomTParticle = 0;
}
void
oh2_init(int **sdid, int nspec, int maxfrac, int **nphgram,
         int **totalp, void **pbuf, int **pbase, int maxlocalp,
         void *mycomm, int **nbor, int *pcoord,
         int stats, int repiter, int verbose) {
  specBase = 0;
  init2(sdid, nspec, maxfrac, nphgram, totalp, pbuf, pbase, maxlocalp,
        (struct S_mycommc*)mycomm, NULL, nbor, pcoord, stats, repiter,
        verbose);
}
void
init2(int **sdid, int nspec, int maxfrac, int **nphgram,
      int **totalp, void **pbuf, int **pbase, int maxlocalp,
      struct S_mycommc *mycommc, struct S_mycommf *mycommf,
      int **nbor, int *pcoord, int stats, int repiter, int verbose) {
  struct oh_state *state;
  int ns, nn, nnns;

  if (OhDefaultState.particle_storage == OH_PARTICLE_STORAGE_SOA &&
      !oh_soa_is_level4(&OhDefaultState))
    local_errstop("default-context SoA requires Level 4 initialization");
  if (!pbuf) local_errstop("oh2_init() requires a particle pointer slot");
  if (!pbase) local_errstop("oh2_init() requires a particle base slot");

  init1_state(&OhDefaultState, sdid, nspec, maxfrac, nphgram, totalp, NULL,
              NULL, mycommc, mycommf, nbor, pcoord, stats, repiter, verbose);

  init_particle_adapter();
  oh1_sync_default_state();
  state = &OhDefaultState;

  ns = state->n_of_species;  nn = state->n_of_nodes;  nnns = nn * ns;
  nOfLocalPLimit = totalParts = maxlocalp;
  state->n_of_local_particles_limit = nOfLocalPLimit;
  state->total_parts = totalParts;
  if (!oh_soa_is_level4(state)) allocate_particle_storage(state, pbuf, maxlocalp);
  allocate_particle_base(state, pbase);
  allocate_level2_work_buffers(state, ns, nn, nnns, maxlocalp);
  oh1_sync_default_state();
}
static void
init_particle_adapter(void) {
  free_owned_default_particle_mpi_type();
  if (useCustomParticleAdapter) {
    ParticleAdapter = CustomParticleAdapter;
    T_Particle = ParticleAdapter.mpi_type;
    ownsTParticle = 0;
  } else if (useCustomTParticle) {
    T_Particle = CustomTParticle;
    ParticleAdapter = oh_default_particle_adapter(T_Particle);
    ownsTParticle = 0;
  } else {
    if (oh_particle_adapter_make_byte_type(sizeof(struct S_particle),
                                           &T_Particle) != MPI_SUCCESS)
      local_errstop("failed to create default particle MPI datatype");
    ownsTParticle = 1;
    ParticleAdapter = oh_default_particle_adapter(T_Particle);
  }
  if (!useCustomParticleAdapter)
    ParticleAdapter.species_base = specBase;
  if (!oh_particle_adapter_validate(&ParticleAdapter))
    local_errstop("particle MPI datatype extent must match particle stride");
  oh2_refresh_particle_adapter_fast_path(&OhDefaultState);
}
static void
allocate_particle_storage(struct oh_state *state, void **pbuf, int maxlocalp) {
  const int ownership = *pbuf ? OH_PARTICLES_BORROWED : OH_PARTICLES_OWNED;

  *pbuf = oh2_bind_particle_buffer_state(state, *pbuf, maxlocalp, ownership);
}
void *
oh2_bind_particle_buffer_state(struct oh_state *state, void *particles,
                               int maxlocalp, int ownership) {
  if (!state) state = &OhDefaultState;
  if (maxlocalp<0)
    local_errstop("negative maxlocalp for particle buffer binding");
  if (!particle_buffer_ownership_is_valid(ownership))
    local_errstop("invalid particle buffer ownership flag");
  if (ownership==OH_PARTICLES_BORROWED && !particles && maxlocalp>0)
    local_errstop("borrowed particle buffer binding requires a non-NULL buffer");
  if (ownership==OH_PARTICLES_OWNED && particles)
    local_errstop("owned particle buffer binding requires a NULL buffer");
  if (state->particle_buffer_bound &&
      state->particle_buffer_ownership==OH_PARTICLES_OWNED &&
      state->particles)
    free(state->particles);
  if (ownership==OH_PARTICLES_OWNED && maxlocalp>0)
    particles = mem_alloc(particle_stride_state(state), maxlocalp,
                          "Particles");

  if (state == &OhDefaultState) {
    Particles = particles;
    nOfLocalPLimit = maxlocalp;
    totalParts = maxlocalp;
  }
  state->particles = particles;
  state->n_of_local_particles_limit = maxlocalp;
  state->total_parts = maxlocalp;
  state->particle_buffer_bound = particles!=NULL || maxlocalp==0;
  state->particle_buffer_ownership = ownership;
  return particles;
}
void
oh2_unbind_particle_buffer_state(struct oh_state *state) {
  if (!state) state = &OhDefaultState;
  if (state->particle_buffer_ownership==OH_PARTICLES_OWNED &&
      state->particles)
    free(state->particles);
  if (state == &OhDefaultState) {
    Particles = NULL;
    nOfLocalPLimit = 0;
    totalParts = 0;
  }
  state->particles = NULL;
  state->n_of_local_particles_limit = 0;
  state->total_parts = 0;
  state->particle_buffer_bound = 0;
  state->particle_buffer_ownership = OH_PARTICLES_BORROWED;
}
static int
particle_buffer_ownership_is_valid(int ownership) {
  return ownership==OH_PARTICLES_BORROWED || ownership==OH_PARTICLES_OWNED;
}
static void
allocate_particle_base(struct oh_state *state, int **pbase) {
  const int ownership = *pbase ? OH_PARTICLES_BORROWED : OH_PARTICLES_OWNED;

  if (!*pbase)  *pbase = (int*)mem_alloc(sizeof(int), 3, "ParticleBase");
  (*pbase)[0] = (*pbase)[1] = (*pbase)[2] = 0;
  secondaryBase = *pbase + 1;  totalLocalParticles = *pbase + 2;
  state->secondary_base = secondaryBase;
  state->total_local_particles = totalLocalParticles;
  state->particle_base_bound = 1;
  state->particle_base_ownership = ownership;
}
static void
allocate_level2_work_buffers(struct oh_state *state, int ns, int nn, int nnns,
                             int maxlocalp) {
  long long request_slots_wide = 4LL * nnns + 2LL * OH_NEIGHBORS;
  int request_slots;

  if (request_slots_wide > INT_MAX) mem_alloc_error("Requests", 0);
  request_slots = (int)request_slots_wide;
#ifndef OH_POS_AWARE
  SendBuf = mem_alloc(particle_stride_state(state), maxlocalp, "SendBuf");
  state->send_buffer = SendBuf;
#endif
  RecvBufBases = mem_alloc(sizeof(void*), 2*ns+1, "RecvBufBases");
  SendBufDisps = (int*)mem_alloc(sizeof(int),  nnns, "SendBufDisps");
  RecvBufDisps = (int*)mem_alloc(sizeof(int),  nn, "RecvBufDisps");
  nOfInjections = 0;
  state->recv_buffer_bases = RecvBufBases;
  state->send_buffer_disps = SendBufDisps;
  state->recv_buffer_disps = RecvBufDisps;
  state->n_of_injections = nOfInjections;

  Requests = (MPI_Request*)mem_alloc(sizeof(MPI_Request), request_slots,
                                     "Requests");
  Statuses = (MPI_Status*) mem_alloc(sizeof(MPI_Status), request_slots,
                                     "Statuses");
  state->requests = Requests;
  state->statuses = Statuses;
  if (!state->fresh_starts) {
    int nslots = 2 * ns + 1;
    state->fresh_starts = (int*)calloc((size_t)nslots, sizeof(int));
    state->fresh_counts = (int*)calloc((size_t)nslots, sizeof(int));
  }
}
int
oh2_transbound_(int *currmode, int *stats) {
  return(transbound2_state(oh1_state(), *currmode, *stats, 2));
}
int
oh2_transbound(int currmode, int stats) {
  return transbound2_state(oh1_state(), currmode, stats, 2);
}
int
transbound2_state(struct oh_state *state, int currmode, int stats, int level) {
  int ret=MODE_NORM_SEC;

  if (!state->particle_buffer_bound)
    local_errstop("particle buffer is not bound");
  if (!state->particle_accounting_bound || !state->particle_base_bound)
    local_errstop("particle accounting is not bound");

  oh_storage_preflight(state, level);
  stats = stats && state->stats_mode;
  currmode = transbound1_state(state, currmode, stats, level);

  if (try_primary2_state(state, currmode, level, stats)) {
    ret = MODE_NORM_PRI;
  } else if (!Mode_PS(currmode) ||
           !try_stable2_state(state, currmode, level, stats)) {
    rebalance2_state(state, currmode, level, stats);  ret = MODE_REB_SEC;
  }
  return finish_transbound2_state(state, ret);
}
static int
finish_transbound2_state(struct oh_state *state, int ret) {
  int ns=state->n_of_species, nn=state->n_of_nodes, nnns2=2*nn*ns;
  int *n_of_particles_local=state->n_of_particles_local;
  int *total_particles=state->total_particles;
  int *total_particles_next=state->total_particles_next;
  int *injected_particles=state->injected_particles;
  int i, s, tp;

  for (i=0; i<nnns2; i++) n_of_particles_local[i] = 0;
  for (s=0,tp=0; s<ns*2; s++) {
    total_particles[s] = total_particles_next[s];
    tp += total_particles_next[s];
  }
  for (s=0; s<ns*2; s++)  injected_particles[s] = 0;
  state->total_parts = tp;
  *state->total_local_particles = tp;
  state->n_of_injections = 0;
  state_clear_removed_injections(state);
  state->curr_mode = ret;
  if (oh_context_is_default_state(state)) {
    totalParts = tp;
    nOfInjections = 0;
    currMode = ret;
  }
  return ret;
}
static int
try_primary2_state(struct oh_state *state, int currmode, int level, int stats) {

  if (!try_primary1_state(state, currmode, level, stats))  return(FALSE);
  move_to_sendbuf_primary_state(state, Mode_PS(currmode), stats);
  exchange_primary_particles_state(state, currmode, stats);
  state->primary_parts = state->total_particles_global[state->my_rank];
  if (oh_context_is_default_state(state)) primaryParts = state->primary_parts;
  *state->secondary_base = state->primary_parts;
  return(TRUE);
}
void
exchange_primary_particles_state(struct oh_state *state, int currmode,
                                 int stats) {
  int i, s, nn=state->n_of_nodes, ns=state->n_of_species, nnns=nn*ns;
  int me=state->my_rank;
  int *np, *rnp, *sbd;
  MPI_Comm comm=state->comm;
  MPI_Datatype particle_type=state_wire_type(state);
  void *sendbuf=state->send_buffer;
  void **recvbuf_bases=state->recv_buffer_bases;
  int *recvbuf_disps=state->recv_buffer_disps;

  if (stats) oh1_stats_time_state(state, STATS_TB_COMM, 0);
  np = state->n_of_particles_local;     /* &NOfPLocal[0][0][0] */
  rnp = state->n_of_primaries;          /* &NOfPrimaries[0][0][0] */
  sbd = state->send_buffer_disps;       /* SendBufDisps[0][0] */
  if (currmode==MODE_NORM_PRI) {
    for (s=0; s<ns; s++,np+=nn,rnp+=nn,sbd+=nn) {
                                        /* np=&NOfPLocal[0][s][0] */
                                        /* rnp=&NOfPrimaries[0][s][0] */
                                        /* sbd=&SendBufDisps[s][0] */
      void *rb;
      rb = recvbuf_bases[s];            /* RecvBufBases[0][s] */
      for (i=0; i<OH_NEIGHBORS; i++) {
        int dst=state->dst_neighbors[i];
        int src=state->src_neighbors[i];
        int rc;
        MPI_Status st;
        if (dst==me) continue;
        if (src>=0) {
          rc = rnp[src];                /* NOfPrimaries[0][s][src] */
          (void)oh_storage_receive_index(state, rb, rc);
          if (dst>=0)
            oh_storage_sendrecv(state, state_particle_at(state, sendbuf, sbd[dst]), np[dst],
                         particle_type, dst, 0,
                         rb, rc, particle_type, src, 0, comm, &st);
          else
            oh_storage_recv(state, rb, rc, particle_type, src, 0, comm, &st);
          oh_storage_unpack_received(state, rb, rc);
          rb = state_particle_at(state, rb, rc);
        } else if (dst>=0)
          oh_storage_send(state, state_particle_at(state, sendbuf, sbd[dst]), np[dst],
                   particle_type, dst, 0, comm);
      }
    }
  } else {
    for (s=0; s<ns; s++,np+=nn,rnp+=nn,sbd+=nn) {
                                        /* np=&NOfPLocal[0][s][0] */
                                        /* sbd=&SendBufDisps[s][0] */
                                        /* rnp=&NOfPrimaries[0][s][0] */
      int rdisp=0;
      rnp[me] = 0;                      /* &NOfPrimaries[0][s][me] */
      for (i=0; i<nn; i++) {
        int rc = rnp[i] + rnp[i+nnns];
                        /* NOfPrimaries[0][s][i]+ NofPrimaries[1][s][i] */
        state->temp_array[i] = rc;
        recvbuf_disps[i] = rdisp;
        rdisp += rc;
        np[i] += np[i+nnns];            /* += NOfPLocal[1][s][i] */
      }
      (void)oh_storage_receive_index(state, recvbuf_bases[s], rdisp);
      oh_storage_alltoallv(state, sendbuf, np, sbd, particle_type,
                    recvbuf_bases[s], state->temp_array, recvbuf_disps,
                    particle_type, comm);
      oh_storage_unpack_received(state, recvbuf_bases[s], rdisp);
    }
  }
}
static int
try_stable2_state(struct oh_state *state, int currmode, int level, int stats) {

  if (!try_stable1_state(state, currmode, level, stats)) return(FALSE);
  exchange_particles_state(state, state->comm_list+state->sl_head_tail[1],
                           state->sec_sl_head_tail[0],
                           state->nodes[state->my_rank].parentid,
                           currmode==MODE_NORM_SEC, currmode, stats);
  return(TRUE);
}
static void
rebalance2_state(struct oh_state *state, int currmode, int level, int stats) {
  int me, ns, s, i, oldp, newp;
  int helped=state->region_id[1], beside_helped[OH_NEIGHBORS];

  /* rebalance1_state() replaces the helped region and its neighbors. */
  for (i=0; i<OH_NEIGHBORS; i++)  beside_helped[i] = state->neighbors[1][i];
  rebalance1_state(state, currmode, level, stats);
  me=state->my_rank;  ns=state->n_of_species;
  oldp = state->nodes_next[me].parentid;
  newp = state->nodes[me].parentid;
  if (state->n_of_injections && oldp>=0 && oldp!=newp) {
    for (s=0; s<ns; s++)  state->injected_particles[ns+s] = 0;
    /* The process may help from now on a region beside the one it helped, into
       which it has injected particles. NOfPLocal[1][s][newp] counts them, so
       they stay here, but they are still in the injection area: without the
       count of them below, their slots in the block of the secondary particles
       would be left unfilled. */
    if (injected_side(newp, me, helped, state->neighbors[0], beside_helped))
      for (i=0; i<state->n_of_injections; i++) {
        int part=state->total_parts+i;
        if (state_local_injected_destination(state, part)==newp)
          state->injected_particles[ns+state_local_species(state, part)]++;
      }
  }
  if (Mode_Is_Norm(currmode))
    exchange_particles_state(state, state->sec_recv_list, *state->sec_rl_size,
                             Mode_PS(currmode) ? oldp : -1,
                             1, currmode, stats);
  else
    exchange_particles_state(state, state->sec_recv_list, *state->sec_rl_size,
                             -1, 0, currmode, stats);
}
void
move_to_sendbuf_primary_state(struct oh_state *state, int secondary,
                              int stats) {
  int me=state->my_rank, ns=state->n_of_species, nn=state->n_of_nodes;
  int nnns=nn*ns;
  int *n_of_particles_local=state->n_of_particles_local;
  int *n_of_primaries=state->n_of_primaries;
  int *total_particles=state->total_particles;
  int *total_particles_next=state->total_particles_next;
  int s, i, j, *pp;

  if (stats) oh1_stats_time_state(state, STATS_TB_MOVE, 0);
  for (s=0,i=me,pp=n_of_primaries; s<ns; s++,i+=nn,pp+=nn) {
    int t = 0;
    n_of_particles_local[i] = 0;                /* NOfPLocal[0][s][me] */
    for (j=0; j<nn; j++) t += pp[j] + pp[j+nnns];
                            /* NOfPrimaries[0][s][j] + NOfPrimaries[1][s][j] */
    total_particles_next[s] = t;                /* TotalPNext[0][s] */
    total_particles_next[ns+s] = 0;             /* TotalPNext[1][s] */
  }
  check_transbound_capacity(state, state->total_particles_global[me]);
  set_sendbuf_disps_state(state, secondary, -1);
  if (state->n_of_injections)  move_injected_to_sendbuf(state);

  move_to_sendbuf_uw(state, 0, me, n_of_particles_local+me, 0,
                     total_particles, 0, total_particles_next,
                     state->recv_buffer_bases);

  if (secondary) move_to_sendbuf_uw(state, 1, -1, NULL, state->primary_parts,
                                    total_particles+ns, 0,
                                    total_particles_next+ns,
                                    state->recv_buffer_bases+ns);
  else if (state->fresh_starts && state->fresh_counts) {
    for (s=0; s<ns; s++) {
      state->fresh_starts[ns+s] = 0;
      state->fresh_counts[ns+s] = 0;
    }
  }

  move_to_sendbuf_dw(state, 0, me, n_of_particles_local+me,
                     state->primary_parts, total_particles,
                     state->total_particles_global[me], total_particles_next);

  set_sendbuf_disps_state(state, secondary, -1);
  if (state->n_of_injections)
    move_injected_from_sendbuf(state, state->injected_particles, me,
                               state->recv_buffer_bases);
}
static void
move_to_sendbuf_secondary_state(struct oh_state *state, int secondary,
                                int stats) {
  int me=state->my_rank, ns=state->n_of_species, ns2=ns<<1;
  int nn=state->n_of_nodes;
  struct S_node *node = state->nodes+me;
  int put[2]={-node->get.prime, -node->get.sec}, pnext[2];
  int sec=node->parentid;
  int nnns=nn*ns;
  int *n_of_particles_local=state->n_of_particles_local;
  int *total_particles=state->total_particles;
  int *total_particles_next=state->total_particles_next;
  int *injected_particles=state->injected_particles;
  int *mynp[2]={n_of_particles_local+me, /* &NOfPLocal[0][0][me] */
                sec<0 ? NULL : n_of_particles_local+nnns+sec};
                                        /* &NOfPLocal[1][0][sec] */
  int *mynps;
  int ps, s, i;

  if (stats) oh1_stats_time_state(state, STATS_TB_MOVE, 1);
  for (ps=0,i=0; ps<2; ps++) {
    int putme=put[ps], npnext=0;
    mynps=mynp[ps];
    if (mynps==NULL) {
      pnext[ps] = 0;  break;
    }
    if (putme<0) putme = 0;
    for (s=0; s<ns; s++,i++,mynps+=nn) {        /* i=ps*ns+s */
      int stay=*mynps;                          /* NofPLocal[ps][s][me/sec] */
      int tpni=total_particles_next[i];         /* TotalPNext[ps][s] */
      int inj=injected_particles[i];            /* InjectedParticles[ps][s] */
      if (putme<stay) {
        if ((state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state)))
          oh_soa_check_capacity(state, (long long)tpni + stay - putme);
        total_particles_next[i] = tpni = (int)((long long)tpni + stay - putme);
        stay = putme;
        putme = 0;
      } else
        putme -= stay;
      if (stay>inj) {
        injected_particles[ns2+i] = 0;  *mynps = stay - inj;
      } else {
        injected_particles[ns2+i] = inj - stay;  *mynps = 0;
      }
      oh_soa_check_capacity(state, (long long)npnext + tpni);
      npnext += tpni;
    }
    pnext[ps] = npnext;
  }
  check_transbound_capacity(state, (dint)pnext[0] + pnext[1]);
  set_sendbuf_disps_state(state, secondary, sec);
  if (state->n_of_injections)  move_injected_to_sendbuf(state);

  move_to_sendbuf_uw(state, 0, me, mynp[0],     /* &NOfPLocal[0][0][me] */
                     0, total_particles, 0, total_particles_next,
                     state->recv_buffer_bases);

  if (secondary) {
    move_to_sendbuf_uw(state, 1, sec, mynp[1],  /* &NOfPLocal[1][0][sec] */
                       state->primary_parts, total_particles+ns, pnext[0],
                       total_particles_next+ns,
                       state->recv_buffer_bases+ns);
    move_to_sendbuf_dw(state, 1, sec, mynp[1], state->total_parts,
                       total_particles+ns, pnext[0]+pnext[1],
                       total_particles_next+ns);
  } else {
    void *rbb=oh_storage_receive_at(state, pnext[0]);
    int fidx = pnext[0];
    for (s=0; s<ns; s++) {
      int n = total_particles_next[ns+s];
      state->recv_buffer_bases[ns+s] = rbb;     /* RecvBufBases[1][s] */
      if (state->fresh_starts && state->fresh_counts) {
        state->fresh_starts[ns+s] = fidx;
        state->fresh_counts[ns+s] = n;
      }
      fidx += n;
      rbb = state_particle_at(state, rbb, n);   /* TotalPNext[1][s] */
    }
  }
  move_to_sendbuf_dw(state, 0, me, mynp[0], state->primary_parts,
                     total_particles, pnext[0], total_particles_next);

  set_sendbuf_disps_state(state, secondary, sec);
  if (state->n_of_injections) {
    move_injected_from_sendbuf(state, injected_particles+ns2, me,
                               state->recv_buffer_bases);
    if (sec>=0)
      move_injected_from_sendbuf(state, injected_particles+ns2+ns, sec,
                                 state->recv_buffer_bases+ns);
  }
  state->primary_parts = pnext[0];
  if (oh_context_is_default_state(state)) primaryParts = pnext[0];
  *state->secondary_base = pnext[0];
}
/* The schedule balances the load and does not always respect the buffer size: a
   process with light regions can get more particles than the average. Called
   before the first particle moves, so that nothing is written past the end. */
static void
check_transbound_capacity(struct oh_state *state, dint count) {
  oh_soa_check_capacity(state, count);
  if (count<0 || count>state->n_of_local_particles_limit)
    local_errstop("transbound: local particle buffer overflow on rank %d: "
                  "%lld particles after the transbound, limit=%d, nspec=%d, "
                  "adapter=%s",
                  state->my_rank, (long long)count,
                  state->n_of_local_particles_limit, state->n_of_species,
                  state->use_custom_particle_adapter ? "custom" : "default");
}
void
set_sendbuf_disps_state(struct oh_state *state, int secondary, int parent) {
  int nn=state->n_of_nodes, ns=state->n_of_species, me=state->my_rank;
  int *sendbuf_disps=state->send_buffer_disps;
  int *n_of_particles_local=state->n_of_particles_local;
  int *injected_particles=state->injected_particles;
  int i, j, k, s, disp;

  for (s=0,i=0,disp=0; s<ns; s++) {
    for (k=0; k<nn; k++,i++) {
      sendbuf_disps[i] = disp;                  /* SendBufDisps[s][k] */
      disp += n_of_particles_local[i];          /* NOfPLocal[0][s][k] */
      if (k==me)  disp += injected_particles[s];/* InjectedParticles[0][s] */
    }
  }
  if (secondary) {
    for (s=0,j=0,disp=0; s<ns; s++) {
      for (k=0; k<nn; k++,i++,j++) {
        sendbuf_disps[j] += disp;               /* SendBufDisps[s][k] */
        disp += n_of_particles_local[i];        /* NOfPLocal[1][s][k] */
        if (k==parent)  disp += injected_particles[ns+s];
      }                                         /* InjectedParticles[1][s] */
    }
  }
}
void
exchange_particles_state(struct oh_state *state, struct S_commlist *secrlist,
                         int secrlsize, int oldparent, int neighboring,
                         int currmode, int stats) {
  int me, nn, ns;
  int newparent;
  int s, i, req;

  move_to_sendbuf_secondary_state(state, Mode_PS(currmode), stats);
  me=state->my_rank;  nn=state->n_of_nodes;  ns=state->n_of_species;
  newparent=state->nodes[me].parentid;
  if (stats) oh1_stats_time_state(state, STATS_TB_COMM, 1);
  if (neighboring) {
    if ((state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state)))
      for (i=0; i<2*ns; ++i)
        state->soa->receive_starts[i] = state->recv_buffer_bases[i];
    req = 0;
    receive_particles(state, state->comm_list, state->sl_head_tail[0], &req);
    if (newparent>=0)
      receive_particles(state, secrlist, secrlsize, &req);
    if (oldparent!=newparent && oldparent>=0)
      receive_particles(state, state->comm_list+state->sl_head_tail[1],
                        state->sec_sl_head_tail[0], &req);
    send_particles(state, state->comm_list+state->sl_head_tail[0],
                   state->sl_head_tail[1]-state->sl_head_tail[0], newparent,
                   oldparent, &req);
    if (oldparent>=0)
      send_particles(state,
                     state->comm_list+state->sl_head_tail[1]+
                     state->sec_sl_head_tail[0],
                     state->sec_sl_head_tail[1]-state->sec_sl_head_tail[0],
                     me, newparent, &req);
    MPI_Waitall(req, state->requests, state->statuses);
    if ((state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state)))
      for (i=0; i<2*ns; ++i) {
        void *start = state->soa->receive_starts[i];
        int count = (int)(((char*)state->recv_buffer_bases[i] - (char*)start) /
                          state->soa->record_size);
        oh_storage_unpack_received(state, start, count);
      }
  }
  else {
    int ps;
    int *rcount=state->n_of_recv;
    int *scount=state->n_of_send;
    void **rbb=state->recv_buffer_bases;
    for (ps=0; ps<2; ps++,rbb+=ns) {            /* rbb=&RecvBufBases[p][0] */
      int *sbd0=state->send_buffer_disps, *sbd;
      for (s=0; s<ns; s++,rcount+=nn,scount+=nn,sbd0+=nn) {
                                        /* rcount=&NOfRecv[ps][s][0] */
                                        /* sbd0=&SendBufDisps[s][0] */
        int rdisp=0;
        for (i=0; i<nn; i++) {
          state->recv_buffer_disps[i] = rdisp;  rdisp += rcount[i];
        }
        if (ps==0) sbd = sbd0;                  /* &SendBufDisps[s][0] */
        else {
          sbd = state->temp_array;
          for (i=0; i<nn; i++) {
            int r=state->nodes[i].parentid;
            if (r>=0) {
              sbd[i] = sbd0[r];
              sbd0[r] += scount[i];
            }
            else sbd[i] = 0;            /* not necessary becasuse scount[i]=0
                                           but ... */
          }
        }
        (void)oh_storage_receive_index(state, rbb[s], rdisp);
        oh_storage_alltoallv(state, state->send_buffer, scount, sbd,
                      state_wire_type(state), rbb[s], rcount,
                      state->recv_buffer_disps, state_wire_type(state),
                      state->comm);
        oh_storage_unpack_received(state, rbb[s], rdisp);
        if (ps==0)
          for (i=0; i<nn; i++) sbd0[i] += scount[i];
      }
    }
  }
}
static void
move_to_sendbuf_uw(struct oh_state *state, int ps, int me, int *putmes,
                   int cbase, int *ctp, int nbase, int *ntp,
                   void **rbb) {
  int i, in, j, jn, k, s;
  int ns=state->n_of_species, nn=state->n_of_nodes;
  int *sbd=state->send_buffer_disps;

  for (s=0,i=cbase,j=nbase,k=0; s<ns; s++,i=in,j=jn,sbd+=nn,k+=nn) {
    int putme = putmes ? putmes[k] : 0; /* NOfPLocal[0/1][s][me/sec] */
    in = i + ctp[s];  jn = j + ntp[s];
    if (j<=i) {                         /* upward move only */
      for (; putme>0; i++) {            /* throw my particles to send buf */
        int part=i;
        int dst=state_local_subdomain(state, part, ps);
        if (dst<0) continue;
        state_pack_send(state, sbd[dst]++, part);
        if (dst==me) putme--;
      }
      j = compact_upward(state, ps, me, sbd, i, in, j);
      i = in;                           /* move upward */
      if (state->fresh_starts && state->fresh_counts) {
        state->fresh_starts[ps*ns+s] = j;
        state->fresh_counts[ps*ns+s] = jn - j;
      }
      rbb[s] = oh_storage_receive_at(state, j); /* receive to bottom */
    } else if (jn>in) {                 /* downward only and thus skip */
      rbb[s] = oh_storage_receive_at(state, j); /* receive to top */
    } else {                            /* downward and upward */
      int ib, im, jm;
      for (; putme>0; i++) {            /* throw my particles to send buf */
        int part=i;
        int dst=state_local_subdomain(state, part, ps);
        if (dst<0) continue;
        state_pack_send(state, sbd[dst]++, part);
        if (dst==me) putme--;
      }
      ib = i;
      for (; i<j; i++) {                 /* skip downward movers if any */
        int dst=state_local_subdomain(state, i, ps);
        if (dst==me && dst>=0)  j++;
      }
      im = i-1; jm = j-1;
      /* move remainders upward */
      j = compact_upward(state, ps, me, sbd, i, in, j);
      if (state->fresh_starts && state->fresh_counts) {
        state->fresh_starts[ps*ns+s] = j;
        state->fresh_counts[ps*ns+s] = jn - j;
      }
      rbb[s] = oh_storage_receive_at(state, j); /* receive to bottom */
      /* move first half downward if any */
      compact_downward(state, ps, me, sbd, im, ib, jm);
    }
  }
}
static void
move_to_sendbuf_dw(struct oh_state *state, int ps, int me, int *putmes,
                   int ctail, int *ctp, int ntail, int *ntp) {
  int i, in, j, jn, k, s;
  int ns=state->n_of_species, nn=state->n_of_nodes, nnnsm1=nn*(ns-1);
  int *sbd=state->send_buffer_disps+nnnsm1;

  in = ctail;  jn = ntail;
  for (s=ns-1,i=in-1,j=jn-1,k=nnnsm1; s>=0; s--,i=in-1,j=jn-1,sbd-=nn,k-=nn) {
    int putme = putmes ? putmes[k] : 0; /* NOfPLocal[0/1][s][me/sec] */
    in -= ctp[s];  jn -= ntp[s];
    if (i>=j || in>=jn) continue;       /* not downward only and thus skip */
    for (; putme>0; i--) {              /* throw my particles to send buf */
      int part=i;
      int dst=state_local_subdomain(state, part, ps);
      if (dst<0) continue;
      state_pack_send(state, sbd[dst]++, part);
      if (dst==me) putme--;
    }
    /* move downward */
    j = compact_downward(state, ps, me, sbd, i, in, j);
    if (state->fresh_starts && state->fresh_counts) {
      state->fresh_starts[ps*ns+s] = jn;
      state->fresh_counts[ps*ns+s] = (j + 1) - jn;
    }
  }
}
/* First index of the ascending array a[0..n) whose value is not below v. */
static int
lower_bound_int(const int *a, int n, int v) {
  int lo = 0, hi = n;
  while (lo < hi) {
    int mid = lo + (hi - lo) / 2;
    if (a[mid] < v) lo = mid + 1; else hi = mid;
  }
  return lo;
}
/* Slots of [a, b) that are not in the ascending list holes[0..nh), in
   ascending order. Returns their number. */
static int
collect_staying_slots(const int *holes, int nh, int a, int b, int *out) {
  int n = 0, p, hp;
  if (b <= a) return 0;
  hp = lower_bound_int(holes, nh, a);
  for (p = a; p < b; p++) {
    if (hp < nh && holes[hp] == p) { hp++; continue; }
    out[n++] = p;
  }
  return n;
}
/* Compaction that does not keep the buffer order, for SoA storage with an
   int region column (oh_context_set_stable_compaction(context, 0)).
   The block is [lo, hi). A particle bound for another subdomain goes to its
   send buffer slot and a removed one (region id < 0) is dropped, as in
   compact_upward(). The nstay staying particles end up in the target range,
   [anchor, anchor + nstay) or, with downward set, [anchor - nstay + 1,
   anchor]. A target slot that holds no staying particle, because its
   particle leaves or because it lies outside the block, receives a staying
   particle from a slot outside the target; all other particles stay where
   they are. The number of copied particles is therefore the number of such
   slots, and not the number of particles behind the first freed slot.
   me < 0 keeps nothing. Returns nstay. */
static int
compact_unordered(struct oh_state *state, int me, int *sbd,
                  int lo, int hi, int anchor, int downward) {
  struct oh_soa_storage *s = state->soa;
  const int CHUNK = 65536;
  const int *nid = (const int*)s->bases[s->region_field];
  const int nn = state->n_of_nodes;
  void *sendbuf = state->send_buffer;
  int *out_src = s->compact_out_src;
  int *out_slot = s->compact_out_slot;
  int *holes, *move_dst, *move_src;
  int nh = 0, c, k, nstay, tlo, thi, nmove, nd, nsrc;
  int front_end, back_begin, hlo, hhi;

  /* Send the leaving particles and list the slots without a staying one. */
  for (c = lo; c < hi; c += CHUNK) {
    int cend = (hi - c > CHUNK) ? c + CHUNK : hi;
    int n_out = 0, max_slot = -1;
    for (k = c; ; k++) {
      int dst;
      if (me >= 0) k = oh_soa_first_other_region(nid, k, cend, me);
      if (k >= cend) break;
      dst = nid[k];
      if (nh == s->compact_holes_cap &&
          !oh_soa_ensure_hole_scratch(s, nh + 1))
        local_errstop("out of memory in the compaction of SoA particles");
      s->compact_holes[nh++] = k;
      if (dst >= 0) {
        int slot;
        if (dst >= nn)
          (void)state_checked_particle_destination(state, dst, "SoA region");
        slot = sbd[dst]++;
        if (slot > max_slot) max_slot = slot;
        out_src[n_out] = k;
        out_slot[n_out] = slot;
        n_out++;
      }
    }
    if (n_out > 0) {
      oh_soa_check_capacity(state, (long long)max_slot + 1);
      oh_soa_pack_indexed(s, sendbuf, out_slot, out_src, n_out);
    }
  }
  holes = s->compact_holes;
  nstay = (hi - lo) - nh;
  if (nstay == 0) return 0;
  if (downward) { thi = anchor + 1;  tlo = thi - nstay; }
  else          { tlo = anchor;      thi = tlo + nstay; }

  /* Target slots to fill: those in front of the block, the listed slots
     inside both the block and the target, and those behind the block. */
  front_end = thi < lo ? thi : lo;
  back_begin = tlo > hi ? tlo : hi;
  hlo = lower_bound_int(holes, nh, tlo > lo ? tlo : lo);
  hhi = lower_bound_int(holes, nh, thi < hi ? thi : hi);
  nmove = 0;
  if (front_end > tlo) nmove += front_end - tlo;
  if (hhi > hlo) nmove += hhi - hlo;
  if (thi > back_begin) nmove += thi - back_begin;
  if (nmove == 0) return nstay;
  if (!oh_soa_ensure_move_scratch(s, nmove))
    local_errstop("out of memory in the compaction of SoA particles");
  move_dst = s->compact_move_dst;
  move_src = s->compact_move_src;
  nd = 0;
  for (k = tlo; k < front_end; k++) move_dst[nd++] = k;
  for (k = hlo; k < hhi; k++) move_dst[nd++] = holes[k];
  for (k = back_begin; k < thi; k++) move_dst[nd++] = k;
  /* Staying particles outside the target: in front of it and behind it. */
  nsrc = collect_staying_slots(holes, nh, lo, hi < tlo ? hi : tlo, move_src);
  nsrc += collect_staying_slots(holes, nh, lo > thi ? lo : thi, hi,
                                move_src + nsrc);
  if (nd != nmove || nsrc != nmove)
    local_errstop("inconsistent move lists in the compaction of SoA particles");
  oh_soa_move_indexed(s, move_dst, move_src, nmove);
  return nstay;
}
/* Move particles i, i+1, ..., iend-1 in buffer order. A particle staying in
   subdomain me goes to the next slot from j (j <= i), one bound for another
   subdomain to its send buffer slot, and a removed one (dst < 0) is dropped.
   The result equals moving one particle at a time; consecutive staying
   particles move as one block, which is a no-op while nothing has left yet.
   me < 0 (secondary without a family) keeps nothing. Returns the next j.
   With oh_context_set_stable_compaction(context, 0), SoA storage with an int
   region column uses compact_unordered() instead: the staying particles
   occupy the same slots, in another order. */
static int
compact_upward(struct oh_state *state, int ps, int me, int *sbd,
               int i, int iend, int j) {
  if (state->particle_storage == OH_PARTICLE_STORAGE_SOA &&
      !oh_soa_is_level4(state)) {
    struct oh_soa_storage *s = state->soa;
    const int CHUNK = 65536;
    if (i >= iend) return j;
    if (s->fields[s->region_field].type == OH_PARTICLE_FIELD_INT &&
        oh_soa_ensure_compact_scratch(s, CHUNK)) {
      const int *nid = (const int*)s->bases[s->region_field];
      const int nn = state->n_of_nodes;
      void *sendbuf = state->send_buffer;
      int *run_src = s->compact_src;
      int *run_dst = s->compact_dst;
      int *run_len = s->compact_len;
      int *out_src = s->compact_out_src;
      int *out_slot = s->compact_out_slot;
      int c;
      if (state->unordered_compaction)
        return j + compact_unordered(state, me, sbd, i, iend, j, 0);
      for (c = i; c < iend; c += CHUNK) {
        int cend = c + CHUNK;
        int k, run = c, n_runs = 0, n_moved = 0, n_out = 0, max_slot = -1;
        if (cend > iend) cend = iend;
        for (k = c; ; k++) {
          int dst;
          /* With me < 0 no particle stays, and a removed one (-1) must not
             be taken for one that does. */
          if (me >= 0) k = oh_soa_first_other_region(nid, k, cend, me);
          if (k >= cend) break;
          dst = nid[k];
          if (k > run) {
            int len = k - run;
            if (j != run) {
              run_dst[n_runs] = j;
              run_src[n_runs] = run;
              run_len[n_runs] = len;
              n_runs++;
              n_moved += len;
            }
            j += len;
          }
          if (dst >= 0) {
            int slot;
            if (dst >= nn)
              (void)state_checked_particle_destination(state, dst, "SoA region");
            slot = sbd[dst]++;
            if (slot > max_slot) max_slot = slot;
            out_src[n_out] = k;
            out_slot[n_out] = slot;
            n_out++;
          }
          run = k + 1;
        }
        if (cend > run) {
          int len = cend - run;
          if (j != run) {
            run_dst[n_runs] = j;
            run_src[n_runs] = run;
            run_len[n_runs] = len;
            n_runs++;
            n_moved += len;
          }
          j += len;
        }
        if (n_out > 0) {
          oh_soa_check_capacity(state, (long long)max_slot + 1);
          oh_soa_pack_indexed(s, sendbuf, out_slot, out_src, n_out);
        }
        if (n_runs > 0)
          oh_soa_compact_runs(s, run_dst, run_src, run_len, n_runs, n_moved);
      }
      return j;
    }
    /* Generic SoA fallback (e.g. 64-bit region column or scratch OOM). */
    {
      int run = i;
      for (; i < iend; i++) {
        int dst = state_local_subdomain(state, i, ps);
        if (dst >= 0 && dst == me) continue;
        if (i > run) {
          if (j != run) oh_soa_copy(s, j, run, i - run);
          j += i - run;
        }
        if (dst >= 0) state_pack_send(state, sbd[dst]++, i);
        run = i + 1;
      }
      if (iend > run) {
        if (j != run) oh_soa_copy(s, j, run, iend - run);
        j += iend - run;
      }
      return j;
    }
  }
  {
    void *particles = state->particles;
    void *sendbuf = state->send_buffer;
    int run = i;                        /* first particle of pending block */
    for (; i<iend; i++) {
      void *part=state_particle_at(state, particles, i);
      int dst=state_particle_subdomain(state, part, ps);
      if (dst>=0 && dst==me) continue;
      if (i>run) {
        if (j!=run)
          state_copy_particles(state, state_particle_at(state, particles, j),
                               state_particle_at(state, particles, run), i-run);
        j += i-run;
      }
      if (dst>=0)
        state_copy_particle(state, state_particle_at(state, sendbuf, sbd[dst]++),
                            part);
      run = i+1;
    }
    if (iend>run) {
      if (j!=run)
        state_copy_particles(state, state_particle_at(state, particles, j),
                             state_particle_at(state, particles, run), iend-run);
      j += iend-run;
    }
    return j;
  }
}
/* Mirror of compact_upward for particles i, i-1, ..., ilow, filling slots
   downward from j (j >= i). Returns the next (lower) j. */
static int
compact_downward(struct oh_state *state, int ps, int me, int *sbd,
                 int i, int ilow, int j) {
  if (state->particle_storage == OH_PARTICLE_STORAGE_SOA &&
      !oh_soa_is_level4(state)) {
    struct oh_soa_storage *s = state->soa;
    const int CHUNK = 65536;
    if (i < ilow) return j;
    if (s->fields[s->region_field].type == OH_PARTICLE_FIELD_INT &&
        oh_soa_ensure_compact_scratch(s, CHUNK)) {
      const int *nid = (const int*)s->bases[s->region_field];
      const int nn = state->n_of_nodes;
      void *sendbuf = state->send_buffer;
      int *run_src = s->compact_src;
      int *run_dst = s->compact_dst;
      int *run_len = s->compact_len;
      int *out_src = s->compact_out_src;
      int *out_slot = s->compact_out_slot;
      int c;
      if (state->unordered_compaction)
        return j - compact_unordered(state, me, sbd, ilow, i + 1, j, 1);
      for (c = i; c >= ilow; c -= CHUNK) {
        int clow = c - CHUNK + 1;
        int k, top = c, n_runs = 0, n_moved = 0, n_out = 0, max_slot = -1;
        if (clow < ilow) clow = ilow;
        for (k = c; ; k--) {
          int dst, n;
          if (me >= 0) k = oh_soa_last_other_region(nid, k, clow, me);
          if (k < clow) break;
          dst = nid[k];
          n = top - k;
          if (n > 0) {
            if (j != top) {
              run_dst[n_runs] = j - n + 1;
              run_src[n_runs] = k + 1;
              run_len[n_runs] = n;
              n_runs++;
              n_moved += n;
            }
            j -= n;
          }
          if (dst >= 0) {
            int slot;
            if (dst >= nn)
              (void)state_checked_particle_destination(state, dst, "SoA region");
            slot = sbd[dst]++;
            if (slot > max_slot) max_slot = slot;
            out_src[n_out] = k;
            out_slot[n_out] = slot;
            n_out++;
          }
          top = k - 1;
        }
        if (top >= clow) {
          int n = top - clow + 1;
          if (j != top) {
            run_dst[n_runs] = j - n + 1;
            run_src[n_runs] = clow;
            run_len[n_runs] = n;
            n_runs++;
            n_moved += n;
          }
          j -= n;
        }
        if (n_out > 0) {
          oh_soa_check_capacity(state, (long long)max_slot + 1);
          oh_soa_pack_indexed(s, sendbuf, out_slot, out_src, n_out);
        }
        if (n_runs > 0)
          oh_soa_compact_runs(s, run_dst, run_src, run_len, n_runs, n_moved);
      }
      return j;
    }
    /* Generic SoA fallback. */
    {
      int top = i;
      for (; i >= ilow; i--) {
        int dst = state_local_subdomain(state, i, ps);
        int n = top - i;
        if (dst >= 0 && dst == me) continue;
        if (n > 0) {
          if (j != top) oh_soa_copy(s, j - n + 1, i + 1, n);
          j -= n;
        }
        if (dst >= 0) state_pack_send(state, sbd[dst]++, i);
        top = i - 1;
      }
      if (top >= ilow) {
        int n = top - ilow + 1;
        if (j != top) oh_soa_copy(s, j - n + 1, ilow, n);
        j -= n;
      }
      return j;
    }
  }
  {
    void *particles = state->particles;
    void *sendbuf = state->send_buffer;
    int top = i;                        /* last particle of pending block */
    for (; i>=ilow; i--) {
      void *part=state_particle_at(state, particles, i);
      int dst=state_particle_subdomain(state, part, ps);
      int n=top-i;
      if (dst>=0 && dst==me) continue;
      if (n>0) {
        if (j!=top)
          state_copy_particles(state, state_particle_at(state, particles, j-n+1),
                               state_particle_at(state, particles, i+1), n);
        j -= n;
      }
      if (dst>=0)
        state_copy_particle(state, state_particle_at(state, sendbuf, sbd[dst]++),
                            part);
      top = i-1;
    }
    if (top>=ilow) {
      int n=top-ilow+1;
      if (j!=top)
        state_copy_particles(state, state_particle_at(state, particles, j-n+1),
                             state_particle_at(state, particles, ilow), n);
      j -= n;
    }
    return j;
  }
}
static void
move_injected_to_sendbuf(struct oh_state *state) {
  int ninj=state->n_of_injections, nn=state->n_of_nodes;
  int i;

  for (i=0; i<ninj; i++) {
    int part=state->total_parts+i;
    int dst = state_local_injected_destination(state, part);
    int s = state_local_species(state, part);
    if (dst<0) continue;
    state_pack_send(state, state->send_buffer_disps[dst+s*nn]++, part);
  }
}
static void
move_injected_from_sendbuf(struct oh_state *state, int *injected, int mysd,
                           void **rbb) {
  int nn=state->n_of_nodes, ns=state->n_of_species;
  int *sdisp=state->send_buffer_disps+mysd;
  int s;

  for (s=0; s<ns; s++,sdisp+=nn) {
    void *rbuf=rbb[s];
    void *sbuf=state_particle_at(state, state->send_buffer, *sdisp);
    int inj=injected[s];
    state_receive_from_send(state, rbuf, sbuf, inj);
    rbb[s] = state_particle_at(state, rbb[s], inj);  *sdisp += inj;
  }
}
static void
receive_particles(struct oh_state *state, struct S_commlist *rlist,
                  int rlsize, int *req) {
  int me=state->my_rank, i, r=*req, nn=state->n_of_nodes;
  int ns=state->n_of_species, sdisp;
  void *rbuf;

  for (i=0; i<rlsize; i++) {
    if (rlist[i].rid==me) {
      int count=rlist[i].count, tag=rlist[i].tag;
      rbuf = state->recv_buffer_bases[tag];
      (void)oh_storage_receive_index(state, rbuf, count);
      state->recv_buffer_bases[tag] = state_particle_at(state, rbuf, count);
      oh_storage_irecv(state, rbuf, count, state_wire_type(state), rlist[i].sid, tag,
                state->comm, state->requests+(r++));
    }
    if (rlist[i].sid==me) {
      int count=rlist[i].count, tag=rlist[i].tag, region=rlist[i].region;
      region += nn * (tag<ns ? tag : tag-ns);
      sdisp = state->send_buffer_disps[region];
      state->send_buffer_disps[region] = sdisp + count;
                                                /* SendBufDisps[s][region] */
      oh_storage_isend(state, state_particle_at(state, state->send_buffer, sdisp), count,
                state_wire_type(state), rlist[i].rid, tag, state->comm,
                state->requests+(r++));
    }
  }
  *req = r;
}
static void
send_particles(struct oh_state *state, struct S_commlist *slist, int slsize,
               int myregion, int parentregion, int *req) {
  int me=state->my_rank, i, r=*req, nn=state->n_of_nodes;
  int ns=state->n_of_species, sdisp, region;

  for (i=0; i<slsize; i++) {
    if (slist[i].sid==me && (region=slist[i].region)!=myregion &&
                            region != parentregion) {
      int count=slist[i].count, tag=slist[i].tag;
      region += nn * (tag<ns ? tag : tag-ns);
      sdisp = state->send_buffer_disps[region];
      state->send_buffer_disps[region] = sdisp + count;
                                                /* SendBufDisps[s][region] */
      oh_storage_isend(state, state_particle_at(state, state->send_buffer, sdisp), count,
                state_wire_type(state), slist[i].rid, tag, state->comm,
                state->requests+(r++));
    }
  }
  *req = r;
}
void
oh2_inject_particle_(struct S_particle *part) {
  oh2_inject_particle(part);
}
void
oh2_inject_particle(void *part) {
  (void)oh2_inject_particle_state(oh1_state(), part);
}
void *
oh2_inject_particle_get(void *part) {
  return oh2_inject_particle_state(oh1_state(), part);
}
void *
oh2_inject_particle_state(struct oh_state *state, void *part) {
  dint inj = (dint)state->total_parts + state->n_of_injections;
  void *copy;

  oh_storage_require_aos(state, "oh2_inject_particle()");

#ifndef OH_HAS_SPEC
  if (!state->use_custom_particle_adapter && state->n_of_species!=1)
    local_errstop("particles cannot be injected when S_particle does not "
                  "have 'spec' element and you have two or more species");
#endif
  if (inj<0 || inj>INT_MAX || inj>=state->n_of_local_particles_limit)
    oh2_errstop_injection_overflow_state(state, "oh2_inject_particle_state",
                                         inj, -1);
  state->n_of_injections++;
  if (oh_context_is_default_state(state))
    nOfInjections = state->n_of_injections;
  copy = state_particle_at(state, state->particles, (int)inj);
  state_copy_particle(state, copy, part);
  state_set_injection_removed(state, (int)inj, 0);
  state_update_injected_particle_count(state, copy, 1);
  return copy;
}

void
oh2_errstop_injection_overflow_state(struct oh_state *state, const char *api,
                                     dint inj, int species) {
  const char *adapter = state && state->use_custom_particle_adapter
                          ? "custom" : "default";
  int rank = state ? state->my_rank : -1;
  int total = state ? state->total_parts : -1;
  int pending = state ? state->n_of_injections : -1;
  int limit = state ? state->n_of_local_particles_limit : -1;
  int nspec = state ? state->n_of_species : -1;

  if (species >= 0)
    local_errstop("%s: local particle buffer overflow on rank %d: "
                  "total_parts=%d, pending_injections=%d, inj=%lld, "
                  "limit=%d, nspec=%d, injected_species=%d, adapter=%s",
                  (char*)api, rank, total, pending, (long long)inj, limit,
                  nspec, species, (char*)adapter);
  local_errstop("%s: local particle buffer overflow on rank %d: "
                "total_parts=%d, pending_injections=%d, inj=%lld, "
                "limit=%d, nspec=%d, adapter=%s",
                (char*)api, rank, total, pending, (long long)inj, limit,
                nspec, (char*)adapter);
}

void
oh2_remap_injected_particle_(struct S_particle *part) {
  oh2_remap_injected_particle(part);
}
void
oh2_remap_injected_particle(void *part) {
  oh2_remap_injected_particle_state(oh1_state(), part);
}
void
oh2_remap_injected_particle_state(struct oh_state *state, void *part) {
  int pidx;
  oh_storage_require_aos(state, "injected particle pointer API");
  pidx = state_injected_particle_index(state, part);
  const dint injected_end = (dint)state->total_parts + state->n_of_injections;

  if ((dint)pidx<state->total_parts || (dint)pidx>=injected_end)
    local_errstop("'part' argument pointing %c%d%c of the particle buffer is "\
                  "not for injected particles",
                  state->spec_base?'(':'[', pidx+state->spec_base,
                  state->spec_base?')':']');
#ifndef OH_HAS_SPEC
  if (!state->use_custom_particle_adapter && state->n_of_species!=1)
    local_errstop("particles cannot be injected when S_particle does not "
                  "have 'spec' element and you have two or more species");
#endif
  state_set_injection_removed(state, pidx, 0);
  state_update_injected_particle_count(state, part, 1);
}
void
oh2_remove_injected_particle_(struct S_particle *part) {
  oh2_remove_injected_particle(part);
}
void
oh2_remove_injected_particle(void *part) {
  oh2_remove_injected_particle_state(oh1_state(), part);
}
void
oh2_remove_injected_particle_state(struct oh_state *state, void *part) {
  int pidx;
  oh_storage_require_aos(state, "injected particle pointer API");
  pidx = state_injected_particle_index(state, part);
  const dint injected_end = (dint)state->total_parts + state->n_of_injections;

  if ((dint)pidx<state->total_parts || (dint)pidx>=injected_end)
    local_errstop("'part' argument pointing %c%d%c of the particle buffer is "\
                  "not for injected particles",
                  state->spec_base?'(':'[', pidx+state->spec_base,
                  state->spec_base?')':']');
#ifndef OH_HAS_SPEC
  if (!state->use_custom_particle_adapter && state->n_of_species!=1)
    local_errstop("particles cannot be injected when S_particle does not "
                  "have 'spec' element and you have two or more species");
#endif
  if (state_injection_is_removed(state, pidx))  return;
  state_update_injected_particle_count(state, part, -1);
  state_mark_particle_removed(state, part, 0);
  state_set_injection_removed(state, pidx, 1);
}
/* A removed particle stays in the injection area until the next transbound. Its
   region field says -1, but an adapter that maps by the position does not read
   the field, and the field of a particle that was not removed can hold anything
   then. So the removal is recorded by the slot. A region that is not negative
   shows that Level 4 has mapped (and counted) the particle again. */
static int
state_injection_is_removed(struct oh_state *state, int index) {
  int slot=index-state->total_parts;

  return(state->n_of_removed_injections && slot>=0 &&
         slot<state->removed_injections_size &&
         state->removed_injections[slot] &&
         state_particle_region(state,
                               state_particle_at(state, state->particles,
                                                 index), 0)<0);
}
static void
state_set_injection_removed(struct oh_state *state, int index, int removed) {
  int slot=index-state->total_parts, size=state->removed_injections_size;

  if (slot>=size) {
    unsigned char *flags;
    dint grown=2*(dint)size;
    if (!removed)  return;
    if (grown<(dint)slot+1)  grown = (dint)slot+1;
    if (grown<64)  grown = 64;
    if (grown>INT_MAX)  grown = INT_MAX;
    flags = (unsigned char*)realloc(state->removed_injections, (size_t)grown);
    if (!flags)  local_errstop("out of memory for removed injected particles");
    memset(flags+size, 0, (size_t)(grown-size));
    state->removed_injections = flags;
    state->removed_injections_size = (int)grown;
  }
  state->n_of_removed_injections += removed-state->removed_injections[slot];
  state->removed_injections[slot] = (unsigned char)removed;
}
static void
state_clear_removed_injections(struct oh_state *state) {
  if (!state->n_of_removed_injections)  return;
  memset(state->removed_injections, 0, (size_t)state->removed_injections_size);
  state->n_of_removed_injections = 0;
}
static void
state_update_injected_particle_count(struct oh_state *state, void *part,
                                     int delta) {
  const int ns=state->n_of_species, nn=state->n_of_nodes;
  int s, n;

  s = state_particle_species(state, part);
  n = state_map_injected_particle_to_subdomain(state, part);
  if (n<0)  return;
  if (state_injected_side(state, n))  s += ns;
  state->n_of_particles_local[nn*s+n] += delta;
  if (n==state->my_rank || n==state->region_id[1])
    state->injected_particles[s] += delta;
}
static OH_nid_t
state_particle_region(struct oh_state *state, const void *part,
                      int primary_or_secondary) {
  const oh_particle_adapter *adapter = state->particle_adapter;
  oh_particle_region_t region;

  if (state->particle_region_access ==
      OH_PARTICLE_ADAPTER_ACCESS_INTEGER_FIELD)
    region = oh_particle_adapter_read_region_field(adapter, part);
  else
    region = adapter->get_region(adapter, part, primary_or_secondary);
  return (OH_nid_t)region;
}
static void
state_set_particle_region(struct oh_state *state, void *part,
                          OH_nid_t region, int primary_or_secondary) {
  const oh_particle_adapter *adapter = state->particle_adapter;

  if (state->particle_region_access ==
      OH_PARTICLE_ADAPTER_ACCESS_INTEGER_FIELD) {
    oh_particle_adapter_write_region_field(adapter, part, region);
    return;
  }
  adapter->set_region(adapter, part, region, primary_or_secondary);
}
static void
state_mark_particle_removed(struct oh_state *state, void *part,
                            int primary_or_secondary) {
  state_set_particle_region(state, part, (OH_nid_t)-1, primary_or_secondary);
}
static int
state_particle_species(struct oh_state *state, const void *part) {
  const oh_particle_adapter *adapter = state->particle_adapter;
  int raw_species, species;
  int species_base = adapter->species_base;

  if (state->particle_species_access ==
      OH_PARTICLE_ADAPTER_ACCESS_SINGLE_SPECIES) {
    raw_species = 0;
    species = 0;
  } else if (state->particle_species_access ==
             OH_PARTICLE_ADAPTER_ACCESS_INTEGER_FIELD) {
    raw_species = species = oh_particle_adapter_read_species_field(adapter,
                                                                   part);
  } else {
    raw_species = species = adapter->get_species(adapter, part);
  }

  if (!adapter->single_species)
    species -= species_base;

#ifdef OH_HAS_SPEC
  species = Particle_Spec(species);
#else
  if (!state->use_custom_particle_adapter) return 0;
#endif
  if (species<0 || species>=state->n_of_species)
    local_errstop("particle species %d is outside configured range [%d,%d)",
                  raw_species, species_base,
                  species_base + state->n_of_species);
  return species;
}
static int
state_particle_subdomain(struct oh_state *state, void *part,
                         int primary_or_secondary) {
  const oh_particle_adapter *adapter = state->particle_adapter;
  oh_particle_region_t dst;

  if (state->particle_map_to_subdomain_access ==
      OH_PARTICLE_ADAPTER_MAP_REGION_FIELD) {
    dst = oh_particle_adapter_read_region_field(adapter, part);
    return state_checked_particle_destination(state, dst,
                                             "particle adapter map_to_subdomain()");
  }
  if (adapter->map_to_subdomain) {
    dst = adapter->map_to_subdomain(adapter, part, primary_or_secondary);
    return state_checked_particle_destination(state, dst,
                                             "particle adapter map_to_subdomain()");
  }
  dst = state_region_subdomain(
    state, state_particle_region(state, part, primary_or_secondary),
    primary_or_secondary);
  return state_checked_particle_destination(state, dst, "particle region");
}
static int
state_map_injected_particle_to_subdomain(struct oh_state *state, void *part) {
  const oh_particle_adapter *adapter = state->particle_adapter;
  oh_particle_region_t dst;
  int used_region_mapping = 0;

  if (state->particle_map_to_subdomain_access ==
      OH_PARTICLE_ADAPTER_MAP_REGION_FIELD) {
    dst = oh_particle_adapter_read_region_field(adapter, part);
  } else if (adapter->map_to_subdomain) {
    dst = adapter->map_to_subdomain(adapter, part, 0);
  } else {
    dst = state_region_subdomain(state, state_particle_region(state, part, 0),
                                 0);
    used_region_mapping = 1;
  }
#ifdef OH_POS_AWARE
  if (used_region_mapping && dst>=state->n_of_nodes)
    dst = state_primarize_particle(state, part);
#endif
  return state_checked_particle_destination(
    state, dst, used_region_mapping ? "particle region" :
                                      "particle adapter map_to_subdomain()");
}
static int
state_checked_particle_destination(struct oh_state *state,
                                   oh_particle_region_t dst,
                                   const char *source) {
  if (dst<0) return -1;
  if (dst>=state->n_of_nodes)
    local_errstop("%s returned destination %lld outside node range [0,%d)",
                  source, (long long)dst, state->n_of_nodes);
  return (int)dst;
}
static oh_particle_region_t
state_region_subdomain(struct oh_state *state, OH_nid_t region,
                       int primary_or_secondary) {
#ifdef OH_POS_AWARE
  OH_nid_t subdomain;

  if (region<0) return -1;
  subdomain = region >> state->log_grid;
  if (subdomain<OH_NEIGHBORS)
    return state->abs_neighbors[primary_or_secondary][(int)subdomain];
  return (int)(subdomain - OH_NEIGHBORS);
#else
  (void)state;
  (void)primary_or_secondary;
  return region;
#endif
}
#ifdef OH_POS_AWARE
static oh_particle_region_t
state_primarize_particle(struct oh_state *state, void *part) {
  const OH_nid_t region =
    (OH_nid_t)state->particle_adapter->get_region(
      state->particle_adapter, part, 1) -
    ((OH_nid_t)(state->n_of_nodes + OH_NEIGHBORS) << state->log_grid);

  state->particle_adapter->set_region(state->particle_adapter, part, region,
                                      1);
  return state_region_subdomain(state, region, 1);
}
#endif
static size_t
particle_stride_state(struct oh_state *state) {
  return (state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state))
           ? state->soa->record_size
           : oh_particle_buffer_stride(state->particle_adapter);
}
static void *
state_particle_at(struct oh_state *state, void *base, int index) {
  return (char*)base + (size_t)index * particle_stride_state(state);
}
static int
state_injected_particle_index(struct oh_state *state, const void *part) {
  dint injected_end;

  if (!state || !state->particle_buffer_bound || !state->particles || !part)
    return -1;
  injected_end = (dint)state->total_parts + state->n_of_injections;
  if (injected_end < 0 || injected_end > INT_MAX) return -1;
  return oh_particle_buffer_index_bounded(state->particle_adapter,
                                          state->particles,
                                          (int)injected_end, part);
}
static void
state_copy_particle(struct oh_state *state, void *dst, const void *src) {
  if (oh_soa_is_level4(state)) oh_soa_cursor_copy(state,dst,src,1);
  else oh_particle_buffer_copy(state->particle_adapter, dst, src);
}
static void
state_copy_particles(struct oh_state *state, void *dst, const void *src,
                     int count) {
  if (oh_soa_is_level4(state)) oh_soa_cursor_copy(state,dst,src,count);
  else oh_particle_buffer_copy_n(state->particle_adapter, dst, src, count);
}
void
oh2_set_total_particles_() {
  oh2_set_total_particles();
}
void
oh2_set_total_particles() {
  oh2_set_total_particles_state(oh1_state());
}
void
oh2_set_total_particles_state(struct oh_state *state) {
  if (!state) state = oh1_state();
  /* Regrouping the buffer moves the particles of the last transbound. */
  state->fresh_ranges_valid = 0;
  if (state->n_of_injections) finalize_injected_particles_state(state);
  if (state->particle_storage == OH_PARTICLE_STORAGE_SOA)
    oh_storage_advance_generation(state);
  set_total_particles_state(state);
  oh_soa_check_capacity(state, state->total_parts);
  if (state->particle_base_bound) {
    *state->secondary_base = state->primary_parts;
    *state->total_local_particles = state->total_parts;
  }
  if (oh_context_is_default_state(state)) {
    TotalP = state->total_particles;
    primaryParts = state->primary_parts;
    totalParts = state->total_parts;
    nOfInjections = state->n_of_injections;
    oh1_sync_default_state();
  }
}
static void
finalize_injected_particles_state(struct oh_state *state) {
  const int ns=state->n_of_species, nn=state->n_of_nodes;
  const int old_primary=state->primary_parts;
  const int old_total=state->total_parts;
  const int ninj=state->n_of_injections;
  const dint scan_total_wide=(dint)old_total+ninj;
  const int nclass=ns*2, nhist=nclass*nn;
  int scan_total;
  int *counts, *hist, *cursor, *order = NULL;
  int i, s, t, ps, dst, total;

  if (!state->particle_buffer_bound)
    local_errstop("particle buffer is not bound");
  if (!state->particle_accounting_bound || !state->particle_base_bound)
    local_errstop("particle accounting is not bound");
  if (!state->send_buffer)
    local_errstop("particle work buffer is not allocated");
  if (scan_total_wide<0 || scan_total_wide>INT_MAX ||
      scan_total_wide>state->n_of_local_particles_limit)
    oh2_errstop_injection_overflow_state(state, "set_total_particles_state",
                                         scan_total_wide, -1);
  scan_total = (int)scan_total_wide;
  if ((state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state)) && scan_total)
    order = (int*)mem_alloc(sizeof(int), scan_total, "SoAFinalizeOrder");

  counts = (int*)mem_alloc(sizeof(int), nclass, "FinalizeCounts");
  hist = (int*)mem_alloc(sizeof(int), nhist, "FinalizeNOfPLocal");
  cursor = (int*)mem_alloc(sizeof(int), nclass, "FinalizeCursor");
  for (i=0; i<nclass; i++) counts[i] = cursor[i] = 0;
  for (i=0; i<nhist; i++) hist[i] = 0;

  for (i=0; i<scan_total; i++) {
    int part=i;
    if (i<old_total) {
      ps = i<old_primary ? 0 : 1;
      dst = state_local_subdomain(state, part, ps);
    } else {
      dst = state_local_injected_destination(state, part);
      ps = state_injected_side(state, dst);
    }
    if (dst<0) continue;
    s = state_local_species(state, part);
    t = ps*ns+s;
    counts[t]++;
    hist[t*nn+dst]++;
  }

  total = 0;
  for (s=0; s<ns; s++) {
    cursor[s] = total;
    total += counts[s];
  }
  state->primary_parts = total;
  for (s=0; s<ns; s++) {
    t = ns+s;
    cursor[t] = total;
    total += counts[t];
  }
  if (total>state->n_of_local_particles_limit)
    oh2_errstop_injection_overflow_state(state, "set_total_particles_state",
                                         total, -1);

  for (i=0; i<scan_total; i++) {
    int part=i;
    if (i<old_total) {
      ps = i<old_primary ? 0 : 1;
      dst = state_local_subdomain(state, part, ps);
    } else {
      dst = state_local_injected_destination(state, part);
      ps = state_injected_side(state, dst);
    }
    if (dst<0) continue;
    s = state_local_species(state, part);
    t = ps*ns+s;
    if (order) order[cursor[t]++] = part;
    else state_pack_send(state, cursor[t]++, part);
  }

  if ((state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state)))
    oh_soa_gather(state->soa, order, total);
  else
    state_copy_particles(state, state->particles, state->send_buffer, total);
  free(order);
  for (i=0; i<nhist; i++) state->n_of_particles_local[i] = hist[i];
  for (i=0; i<nclass; i++) state->injected_particles[i] = 0;
  state->total_parts = total;
  state->n_of_injections = 0;
  state_clear_removed_injections(state);
  *state->secondary_base = state->primary_parts;
  *state->total_local_particles = total;

  free(cursor);
  free(hist);
  free(counts);
}
int
oh2_max_local_particles_(dint *npmax, int *maxfrac, int *minmargin) {
  return(oh2_max_local_particles(*npmax, *maxfrac, *minmargin));
}
int
oh2_max_local_particles(dint npmax, int maxfrac, int minmargin) {
  int nn, nplint;
  dint npl, npmargin, margin;

  MPI_Comm_size(MCW, &nn);
  if (npmax<=0) errstop("max # of particles should be greater than 0");
  if (maxfrac<=0 || maxfrac>100)
    errstop("load imbalance factor (%d) should be in the range [1..100]",
            maxfrac);
  if (minmargin<0)
    errstop("minimum particle buffer margin (%d) should be non-negative",
            minmargin);
  npl = (npmax-1)/nn + 1; /* ceil(npmax/nn) */
  if (npl>INT_MAX) mem_alloc_error("Particles", 0);
  npmargin = (npl/100) * maxfrac;
  if (npl%100)
    npmargin += (((npl%100) * maxfrac - 1) / 100) + 1;
  margin = (npmargin<minmargin) ? minmargin : npmargin;
  if (margin>INT_MAX || npl>(dint)INT_MAX-margin)
    mem_alloc_error("Particles", 0);
  npl += margin;
  if (npl>INT_MAX) mem_alloc_error("Particles", 0);
  nplint = npl;
  return(nplint);
}

/* Indexed local movement. Only the AoS branch materializes particle pointers;
   the send buffer is either existing AoS storage or packed SoA wire records. */
static MPI_Datatype
state_wire_type(struct oh_state *state) {
  return (state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state))
           ? state->soa->wire_type : state->particle_mpi_type;
}

static int
state_local_subdomain(struct oh_state *state, int index, int ps) {
  if ((state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state)))
    return state_checked_particle_destination(state,
      oh_soa_region(state->soa, index), "SoA region");
  return state_particle_subdomain(state,
    state_particle_at(state, state->particles, index), ps);
}

static int
state_local_species(struct oh_state *state, int index) {
  if ((state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state)))
    return oh_soa_species(state, index);
  return state_particle_species(state,
    state_particle_at(state, state->particles, index));
}

static int
state_local_injected_destination(struct oh_state *state, int index) {
  if ((state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state)))
    return state_local_subdomain(state, index, 0);
  if (state_injection_is_removed(state, index))  return(-1);
  return state_map_injected_particle_to_subdomain(state,
    state_particle_at(state, state->particles, index));
}

/* Whether an injected particle in `region` is counted with the particles of the
   secondary (1) or the primary (0) region. A secondary particle may leave the
   region it is in for an adjacent one, and so may an injected one: a process
   that helps a region emits particles into the regions around it. Counted as
   primary, such a particle would look like one that jumped over regions, and
   a single one makes every process exchange the particles of this step
   globally. A region adjacent to both stays on the primary side. */
static int
state_injected_side(struct oh_state *state, int region) {
  return(injected_side(region, state->my_rank, state->region_id[1],
                       state->neighbors[0], state->neighbors[1]));
}
static int
injected_side(int region, int primary, int secondary,
              const int *beside_primary, const int *beside_secondary) {
  int i;

  if (region<0 || secondary<0)  return(0);
  if (region==secondary)  return(1);
  if (region==primary)  return(0);
  for (i=0; i<OH_NEIGHBORS; i++)
    if (beside_primary[i]==region)  return(0);
  for (i=0; i<OH_NEIGHBORS; i++)
    if (beside_secondary[i]==region)  return(1);
  return(0);
}

static void
state_pack_send(struct oh_state *state, int dst, int src) {
  oh_soa_check_capacity(state, dst);
  oh_soa_check_capacity(state, (long long)dst + 1);
  if ((state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state))) {
    oh_soa_pack(state->soa, state_particle_at(state, state->send_buffer, dst),
                src, 1);
    return;
  }
  state_copy_particle(state, state_particle_at(state, state->send_buffer, dst),
                       state_particle_at(state, state->particles, src));
}

static void
state_move_local(struct oh_state *state, int dst, int src) {
  if ((state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state))) {
    oh_soa_copy(state->soa, dst, src, 1);
    return;
  }
  state_copy_particle(state, state_particle_at(state, state->particles, dst),
                       state_particle_at(state, state->particles, src));
}

static void
state_receive_from_send(struct oh_state *state, void *dst, const void *src,
                         int count) {
  if ((state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state))) {
    int index = oh_storage_receive_index(state, dst, count);
    oh_soa_unpack(state->soa, index, src, count);
    return;
  }
  state_copy_particles(state, dst, src, count);
}

static int
valid_soa_injected_ref(struct oh_state *state, oh_particle_ref ref) {
  return state && (state->particle_storage == OH_PARTICLE_STORAGE_SOA && !oh_soa_is_level4(state)) &&
    state->particle_buffer_bound && state->particle_accounting_bound &&
    ref.context == state && ref.generation == state->particle_generation &&
    ref.index >= state->total_parts &&
    (long long)ref.index < (long long)state->total_parts + state->n_of_injections;
}

static int
update_soa_injected_count(struct oh_state *state, int index, int delta) {
  int region, species, slot;
  long long raw = oh_soa_region(state->soa, index);
  if (raw < 0) return MPI_SUCCESS;
  if (raw >= state->n_of_nodes) return MPI_ERR_ARG;
  region = (int)raw;
  species = 0;
  if (state->soa->species_field >= 0) {
    int f = state->soa->species_field;
    size_t size = state->soa->fields[f].size;
    long long value = oh_particle_adapter_read_integer_value(
      (char*)state->soa->bases[f] + (size_t)index*size, size);
    if (value < state->soa->species_base ||
        value >= (long long)state->soa->species_base + state->n_of_species)
      return MPI_ERR_ARG;
    species = (int)(value - state->soa->species_base);
  }
  slot = (state_injected_side(state, region) ? state->n_of_species : 0) + species;
  state->n_of_particles_local[slot * state->n_of_nodes + region] += delta;
  if (region == state->my_rank || region == state->region_id[1])
    state->injected_particles[slot] += delta;
  return MPI_SUCCESS;
}

int
oh_context_inject_soa_particle(oh_context *state, const void *const *values,
                               int nfields, oh_particle_ref *result) {
  struct oh_soa_storage *s;
  long long index, region, species;
  unsigned char stack_rec[256];
  void *record;
  int f;
  if (!state || oh_soa_is_level4(state) || state->particle_storage != OH_PARTICLE_STORAGE_SOA ||
      !state->particle_buffer_bound || !state->particle_accounting_bound ||
      !state->particle_base_bound || !state->total_particles || !values || !result)
    return MPI_ERR_ARG;
  s = state->soa;
  if (nfields != s->nfields) return MPI_ERR_ARG;
  index = (long long)state->total_parts + state->n_of_injections;
  if (index < 0 || index >= s->capacity) return MPI_ERR_COUNT;
  for (f=0; f<s->nfields; ++f)
    if (!values[f]) return MPI_ERR_ARG;
  f = s->region_field;
  region = oh_particle_adapter_read_integer_value(values[f], s->fields[f].size);
  if (!state->owns_level3_storage && region >= state->n_of_nodes) return MPI_ERR_ARG;
  if (s->species_field >= 0) {
    f = s->species_field;
    species = oh_particle_adapter_read_integer_value(values[f], s->fields[f].size);
    if (species < s->species_base ||
        species >= (long long)s->species_base + state->n_of_species)
      return MPI_ERR_ARG;
  }
  record = s->record_size <= sizeof(stack_rec) ? (void*)stack_rec : malloc(s->record_size);
  if (!record) return MPI_ERR_NO_MEM;
  for (f=0; f<s->nfields; ++f)
    memcpy((char*)record + s->offsets[f], values[f], s->fields[f].size);
  oh_soa_unpack(s, (int)index, record, 1);
  if (record != (void*)stack_rec) free(record);
  ++state->n_of_injections;
  if (state->owns_level3_storage)
    (void)oh_context_map_soa_particle_to_subdomain(state,(int)index);
  (void)update_soa_injected_count(state, (int)index, 1);
  result->context = state;
  result->generation = state->particle_generation;
  result->index = (int)index;
  return MPI_SUCCESS;
}

int
oh_context_remap_injected_particle_ref(oh_context *state, oh_particle_ref ref) {
  if (!valid_soa_injected_ref(state, ref)) return MPI_ERR_ARG;
  if (state->owns_level3_storage)
    (void)oh_context_map_soa_particle_to_subdomain(state,ref.index);
  return update_soa_injected_count(state, ref.index, 1);
}

int
oh_context_remove_injected_particle_ref(oh_context *state, oh_particle_ref ref) {
  int err;
  if (!valid_soa_injected_ref(state, ref)) return MPI_ERR_ARG;
  err = update_soa_injected_count(state, ref.index, -1);
  if (err == MPI_SUCCESS) oh_soa_set_region(state->soa, ref.index, -1);
  return err;
}
