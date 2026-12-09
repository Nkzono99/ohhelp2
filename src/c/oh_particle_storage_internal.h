#ifndef OH_PARTICLE_STORAGE_INTERNAL_H
#define OH_PARTICLE_STORAGE_INTERNAL_H

#include "oh_particle_storage.h"
#include "oh_particle_adapter.h"

struct oh_soa_bank;
struct oh_soa_storage {
  int level4;
  struct oh_soa_bank *banks[3];
  MPI_Datatype cursor_type;
  /* Level 4's private adapter must not replace the application's AoS setup. */
  oh_particle_adapter saved_aos_adapter;
  MPI_Datatype saved_aos_type;
  int saved_aos_kind;
  MPI_Comm comm;
  int nfields;
  oh_particle_field *fields;
  size_t *offsets;
  void **bases;
  int region_field;
  int species_field;
  int species_base;
  size_t record_size;
  int capacity;
  int ownership;
  MPI_Datatype wire_type;
  void *receive_buffer;
  void **receive_starts;
  int *compact_src;
  int *compact_dst;
  int *compact_len;
  int *compact_out_src;
  int *compact_out_slot;
  int compact_cap;
  /* Unordered compaction: slots of a block that hold no staying particle,
     and the (destination, source) slots of the particles to move. */
  int *compact_holes;
  int compact_holes_cap;
  int *compact_move_dst;
  int *compact_move_src;
  int compact_move_cap;
};

void oh_soa_destroy(struct oh_soa_storage *storage);
void oh_soa_unbind(struct oh_soa_storage *storage);
int oh_soa_bind(struct oh_soa_storage *storage, void *const *bases,
                int capacity, int ownership);
void oh_storage_require_aos(struct oh_state *state, const char *api);
void oh_storage_advance_generation(struct oh_state *state);
void oh_storage_preflight(struct oh_state *state, int level);
void oh_soa_check_capacity(struct oh_state *state, long long count);
long long oh_soa_region(struct oh_soa_storage *storage, int index);
int oh_soa_species(struct oh_state *state, int index);
void oh_soa_set_region(struct oh_soa_storage *storage, int index,
                       long long region);
void oh_soa_copy(struct oh_soa_storage *storage, int dst, int src, int count);
void oh_soa_pack(struct oh_soa_storage *storage, void *records,
                 int src, int count);
void oh_soa_pack_one(struct oh_soa_storage *storage, void *records_base,
                     int dst_slot, int src_idx);
void oh_soa_pack_indexed(struct oh_soa_storage *storage, void *records_base,
                         const int *dst_slots, const int *src_indices,
                         int count);
void oh_soa_compact_runs(struct oh_soa_storage *storage, const int *run_dst,
                         const int *run_src, const int *run_len, int n_runs,
                         int n_moved);
int  oh_soa_ensure_compact_scratch(struct oh_soa_storage *storage, int cap);
/* Copy particle src[k] to slot dst[k] for k = 0, ..., n-1. No slot may be
   both a source and a destination. */
void oh_soa_move_indexed(struct oh_soa_storage *storage, const int *dst,
                         const int *src, int n);
/* Make room for cap entries in compact_holes, keeping its contents, or in
   compact_move_dst and compact_move_src. Return 0 when out of memory. */
int  oh_soa_ensure_hole_scratch(struct oh_soa_storage *storage, int cap);
int  oh_soa_ensure_move_scratch(struct oh_soa_storage *storage, int cap);

/* Number of region ids that the two scans below test with one branch. */
#define OH_SOA_REGION_SCAN_BLOCK 32
/* First index in [k, kend) whose region id is not me, or kend when all are.
   Almost every particle stays in its subdomain, so a block of ids is first
   tested as a whole (a loop without an exit, which compilers vectorize), and
   only a block that holds another id is searched one by one. */
static inline int
oh_soa_first_other_region(const int *nid, int k, int kend, int me) {
  if (k < kend && nid[k] != me) return k;
  while (kend - k >= OH_SOA_REGION_SCAN_BLOCK) {
    int t, differ = 0;
    for (t = 0; t < OH_SOA_REGION_SCAN_BLOCK; t++) differ |= nid[k + t] ^ me;
    if (differ) break;
    k += OH_SOA_REGION_SCAN_BLOCK;
  }
  while (k < kend && nid[k] == me) k++;
  return k;
}
/* Last index in [klow, k] whose region id is not me, or klow - 1 when all
   are. Mirror of oh_soa_first_other_region(). */
static inline int
oh_soa_last_other_region(const int *nid, int k, int klow, int me) {
  if (k >= klow && nid[k] != me) return k;
  while (k - klow + 1 >= OH_SOA_REGION_SCAN_BLOCK) {
    const int *block = nid + (k - OH_SOA_REGION_SCAN_BLOCK + 1);
    int t, differ = 0;
    for (t = 0; t < OH_SOA_REGION_SCAN_BLOCK; t++) differ |= block[t] ^ me;
    if (differ) break;
    k -= OH_SOA_REGION_SCAN_BLOCK;
  }
  while (k >= klow && nid[k] == me) k--;
  return k;
}
void oh_soa_unpack(struct oh_soa_storage *storage, int dst,
                   const void *records, int count);
void oh_soa_gather(struct oh_soa_storage *storage, const int *indices, int count);
void *oh_storage_receive_at(struct oh_state *state, int index);
int oh_storage_receive_index(struct oh_state *state, void *records, int count);
void oh_storage_unpack_received(struct oh_state *state, void *records, int count);

/* Level 4's legacy cursors refer to metadata slots (bank + index), never to
   particle records. Payloads stay in native columns in all three banks. */
int oh_soa_is_level4(const struct oh_state *state);
void oh_soa_level4_init(struct oh_state *state, int kind);
void *oh_soa_level4_bank(struct oh_state *state, int bank, int capacity);
void oh_soa_level4_finish(struct oh_state *state);
void oh_soa_level4_release(struct oh_soa_storage *s);
void oh_soa_level4_restore_adapter(struct oh_state *state);
void oh_soa_cursor_copy(struct oh_state *state, void *dst, const void *src, int count);
double *oh_soa_cursor_position(struct oh_state *state, void *cursor, int dim);
void *oh_soa_level4_slot(struct oh_state *state, int index);
int oh_soa_append(struct oh_state *state, const void *const *values, int nfields,
                  oh_particle_ref *ref);
double *oh_soa_position(struct oh_state *state, int index, int dim);
int oh_storage_isend(struct oh_state *state, const void *buf, int count,
                     MPI_Datatype type, int peer, int tag, MPI_Comm comm, MPI_Request *req);
int oh_storage_irecv(struct oh_state *state, void *buf, int count,
                     MPI_Datatype type, int peer, int tag, MPI_Comm comm, MPI_Request *req);
int oh_storage_send(struct oh_state *state, const void *buf, int count,
                    MPI_Datatype type, int peer, int tag, MPI_Comm comm);
int oh_storage_recv(struct oh_state *state, void *buf, int count,
                    MPI_Datatype type, int peer, int tag, MPI_Comm comm, MPI_Status *status);
int oh_storage_sendrecv(struct oh_state *state, const void *sbuf, int scount,
                        MPI_Datatype stype, int dst, int stag, void *rbuf, int rcount,
                        MPI_Datatype rtype, int src, int rtag, MPI_Comm comm, MPI_Status *status);
int oh_storage_alltoallv(struct oh_state *state, const void *sbuf, const int *scount,
                         const int *sdisp, MPI_Datatype stype, void *rbuf,
                         const int *rcount, const int *rdisp, MPI_Datatype rtype, MPI_Comm comm);
#endif
