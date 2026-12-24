/* Exercise the actual weighted schedule on up to 256 processes without
   communication: a weighted rebalance builds the secondary tree, particles
   then cross between regions, and keep_weighted_families() has to hand out
   exactly the particles that left their family.

     - a region never gives or receives particles it does not have,
     - the resulting loads and counts respect the limits whenever the families
       are kept, and the families are kept whenever the arrivals fit,
     - a helper that receives arrivals does not end up above another helper of
       the same region by more than two particles (one is rounded up, the
       other down). */
#ifndef OHHELP1_SOURCE
#define OHHELP1_SOURCE "../src/c/ohhelp1.c"
#endif
#include OHHELP1_SOURCE
#include <assert.h>

enum { MAX_NODES = 256 };

static unsigned rng = 20261224;
static unsigned draw(unsigned m) {
  rng = rng * 1664525u + 1013904223u;
  return (rng >> 8) % m;
}

static int kept, rebuilt;

static void
trial(int nn, int maxfrac, int crossing, int level, int limit) {
  static struct S_node nodes[MAX_NODES], next[MAX_NODES], *queue[MAX_NODES];
  static dint counts[MAX_NODES], staying[MAX_NODES], arriving[MAX_NODES];
  static double loads[MAX_NODES], weights[MAX_NODES], final_load[MAX_NODES];
  static dint final_count[MAX_NODES];
  static int local[2*MAX_NODES], less[2*MAX_NODES+2], greater[2*MAX_NODES+2];
  struct oh_state state;
  double total_load=0.0, load_limit, heaviest=0.0;
  int i, k, fits=TRUE, result;

  memset(&state, 0, sizeof(state));
  memset(nodes, 0, sizeof(nodes));  memset(next, 0, sizeof(next));
  memset(local, 0, sizeof(local));
  state.n_of_nodes=nn; state.n_of_species=1; state.my_rank=0;
  state.nodes=nodes; state.nodes_next=next; state.node_queue=queue;
  state.total_particles_global=counts; state.total_load_global=loads;
  state.n_of_particles_to_stay=staying;
  state.region_weights=weights; state.n_of_particles_local=local;
  state.less_heap.node=less; state.less_heap.index=less+nn+1;
  state.greater_heap.node=greater; state.greater_heap.index=greater+nn+1;
  state.weighted_load_balancing=TRUE;
  for (i=0; i<nn; i++) {
    counts[i] = draw(4)==0 ? draw(20000) : draw(500);
    weights[i] = 0.5 + 0.01*draw(250);
    loads[i] = oh_region_load(counts[i], weights[i]);
    total_load += loads[i];
    nodes[i].id = i;  nodes[i].parentid = -1;
  }
  state.total_load = total_load;
  rebalance1_state(&state, MODE_NORM_PRI, -4, 0);

  /* The tree and what each process holds after the rebalance: counts[i] of
     its own region and get.sec of the region it helps. */
  state.nodes = next;  state.nodes_next = nodes;
  for (i=0; i<nn; i++) {
    next[i].stay.prime = (int)counts[i];
    next[i].stay.sec = next[i].parentid<0 ? 0 : (int)next[i].get.sec;
    next[i].get.prime = next[i].get.sec = 0;
  }
  /* Some particles of each holder cross to another region. */
  for (i=0; i<nn; i++)  arriving[i] = 0;
  for (i=0; i<nn; i++) {
    int *hold[2] = {&next[i].stay.prime, &next[i].stay.sec};
    for (k=0; k<2; k++) {
      int moving = (int)draw((unsigned)(*hold[k]*crossing/100 + 1));
      *hold[k] -= moving;  arriving[draw((unsigned)nn)] += moving;
    }
  }
  for (i=0; i<nn; i++)  staying[i] = next[i].stay.prime;
  for (i=0; i<nn; i++)
    if (next[i].parentid>=0)  staying[next[i].parentid] += next[i].stay.sec;
  for (i=0,total_load=0.0; i<nn; i++) {
    counts[i] = staying[i] + arriving[i];
    total_load += oh_region_load(counts[i], weights[i]);
    if (weights[i]>heaviest)  heaviest = weights[i];
  }
  load_limit = state.n_of_local_load_max =
    oh_load_limit(total_load, maxfrac, nn);
  state.n_of_local_particles_limit = limit;

  result = keep_weighted_families(&state, level);

  for (i=0; i<nn; i++) {
    dint received = next[i].get.prime;
    struct S_node *ch;
    assert(next[i].get.prime>=0 && next[i].get.sec>=0);
    assert(next[i].parentid>=0 || next[i].get.sec==0);
    for (ch=next[i].child; ch; ch=ch->sibling)  received += ch->get.sec;
    assert(received==arriving[i]);
  }
  for (i=0; i<nn; i++) {
    const int p = next[i].parentid;
    final_count[i] = next[i].stay.prime + next[i].get.prime +
                     next[i].stay.sec + next[i].get.sec;
    final_load[i] = (next[i].stay.prime + next[i].get.prime)*weights[i] +
      (p>=0 ? (next[i].stay.sec + next[i].get.sec)*weights[p] : 0.0);
    if (final_load[i]>load_limit*(1.0+1.0e-12))  fits = FALSE;
    if (level!=1 && final_count[i]>limit)  fits = FALSE;
  }
  /* Away from the rounding of the limit, the answer is exactly "it fits". */
  for (i=0; i<nn; i++)
    if (final_load[i]>load_limit*(1.0-1.0e-12) &&
        final_load[i]<load_limit*(1.0+1.0e-12))  fits = result;
  assert(result==fits);
  if (result)  kept++;
  else         rebuilt++;
  /* What a helper takes in the region it helps comes last, so the final loads
     are the ones the schedule leveled. */
  for (i=0; i<nn; i++) {
    struct S_node *ch, *other;
    for (ch=next[i].child; ch; ch=ch->sibling) {
      if (ch->get.sec==0)  continue;
      for (other=next[i].child; other; other=other->sibling)
        assert(final_load[ch->id] <=
               final_load[other->id] + 2.0*weights[i]*(1.0+1.0e-9));
    }
  }
}

int
main(int argc, char **argv) {
  int t;

  MPI_Init(&argc, &argv);
  for (t=0; t<4000; t++) {
    const int nn = 2 + t%(MAX_NODES-1);
    trial(nn, 10, 2, 3, INT_MAX);           /* small crossings: mostly kept */
    trial(nn, 10, 60, 3, INT_MAX);          /* large ones */
    trial(nn, 50, 5, 3, 1500);              /* a tight particle buffer */
    trial(nn, 10, 2, 1, 0);                 /* Level 1 has no buffer */
  }
  assert(kept>1000 && rebuilt>1000);
  printf("PASS: weighted families kept in %d and given up in %d of %d trees\n",
         kept, rebuilt, kept+rebuilt);
  MPI_Finalize();
  return 0;
}
