/* File: oh_load_balance.h
   v2 load-balance helpers independent of MPI and particle layout.
*/
#ifndef OH_LOAD_BALANCE_H
#define OH_LOAD_BALANCE_H

#ifdef __cplusplus
extern "C" {
#endif

double oh_region_load(long long particle_count, double region_weight);
double oh_load_limit(double total_load, int max_fraction, int node_count);
int oh_particles_for_load(double load, double region_weight,
                          long long max_available);
double oh_load_after_transfer(double current_load, long long particle_count,
                              double region_weight);
int oh_weighted_transfer_count(double target_load, double receiver_load,
                               double donor_region_weight,
                               long long donor_particles);
/* The common load that members with the given loads (ascending order) reach
   when added_load is spread over the least loaded of them. */
double oh_load_fill_level(const double *sorted_loads, int member_count,
                          double added_load);
int oh_region_weight_is_valid(double region_weight);
int oh_region_weights_use_weighted_mode(const double *region_weights,
                                        int region_count);

#ifdef __cplusplus
}
#endif

#endif
