/* Exercise the weighted schedule with loads that belong to the processes,
   without communication: a rebalance builds the tree, and
   keep_weighted_families() then judges the result.

     - a region never gives particles it does not have, none is lost, and the
       tree has one root and no cycle,
     - with the same load on every process the tree is the one without process
       loads, bit for bit,
     - what the rebalance could not even out is what it reports, and a
       rebalance is not asked for again when nothing has moved,
     - the slowest process ends up faster than with a schedule that does not
       know the process loads. */
#ifndef OHHELP1_SOURCE
#define OHHELP1_SOURCE "../src/c/ohhelp1.c"
#endif
#include OHHELP1_SOURCE
#include <assert.h>
#include <math.h>

enum { MAX_NODES = 256 };

static unsigned rng = 20261227;
static unsigned draw(unsigned m) {
  rng = rng * 1664525u + 1013904223u;
  return (rng >> 8) % m;
}

struct plan {
  struct S_node nodes[MAX_NODES], next[MAX_NODES], *queue[MAX_NODES];
  dint counts[MAX_NODES], staying[MAX_NODES];
  double loads[MAX_NODES];
  int local[2*MAX_NODES], less[2*MAX_NODES+2], greater[2*MAX_NODES+2];
  struct oh_state state;
};

/* Rebalance `initial` particles, from primary mode or (`old`) from a tree in
   which process i helped region old[i]; returns the largest load of a process,
   its own load `own` included whether the schedule knows it or not. */
static double
rebalance(struct plan *p, int nn, const dint *initial, double *weights,
          const double *own, const double *given, const int *old) {
  struct oh_state *state=&p->state;
  double slowest=0.0;
  dint before=0, after=0;
  int i, roots=0;

  memset(p, 0, sizeof(*p));
  state->n_of_nodes=nn; state->n_of_species=1; state->max_fraction=10;
  state->nodes=p->nodes; state->nodes_next=p->next; state->node_queue=p->queue;
  state->total_particles_global=p->counts; state->total_load_global=p->loads;
  state->n_of_particles_to_stay=p->staying;
  state->region_weights=weights; state->n_of_particles_local=p->local;
  state->less_heap.node=p->less; state->less_heap.index=p->less+nn+1;
  state->greater_heap.node=p->greater;
  state->greater_heap.index=p->greater+nn+1;
  oh1_set_process_loads_state(state, given);
  state->weighted_load_balancing=TRUE;
  for (i=0; i<nn; i++) {
    p->counts[i]=initial[i];  before+=initial[i];
    p->loads[i]=oh_region_load(initial[i], weights[i]);
    state->total_load+=p->loads[i];
    p->nodes[i].id=i;  p->nodes[i].parentid=old ? old[i] : -1;
  }
  rebalance1_state(state, old ? MODE_NORM_SEC : MODE_NORM_PRI, -4, 0);

  for (i=0; i<nn; i++) {
    int parent=p->next[i].parentid, steps=0, q;
    double load=own[i]+oh_region_load(p->counts[i], weights[i]);
    assert(p->counts[i]>=0);
    after+=p->counts[i];
    if (parent<0)  roots++;
    else {
      assert(p->next[i].get.sec>=0);
      after+=p->next[i].get.sec;
      load+=oh_region_load(p->next[i].get.sec, weights[parent]);
    }
    for (q=i; p->next[q].parentid>=0; q=p->next[q].parentid)
      assert(++steps<nn);
    if (load>slowest)  slowest=load;
  }
  assert(roots==1);
  assert(before==after);
  return(slowest);
}

/* The state after the rebalance, with every particle where it was sent. */
static int
keeps_families(struct plan *p, double *total) {
  struct oh_state *state=&p->state;
  int i, nn=state->n_of_nodes;

  state->nodes=p->next;  state->nodes_next=p->nodes;
  for (i=0; i<nn; i++) {
    p->next[i].stay.prime=(int)p->counts[i];
    p->next[i].stay.sec=p->next[i].parentid<0 ? 0 : (int)p->next[i].get.sec;
    p->next[i].get.prime=p->next[i].get.sec=0;
  }
  for (i=0; i<nn; i++)  p->staying[i]=p->next[i].stay.prime;
  for (i=0; i<nn; i++)
    if (p->next[i].parentid>=0)
      p->staying[p->next[i].parentid]+=p->next[i].stay.sec;
  for (i=0; i<nn; i++)  p->counts[i]=p->staying[i];
  state->total_load=*total;
  state->n_of_local_load_max=oh_load_limit(*total, state->max_fraction, nn);
  state->n_of_local_particles_limit=INT_MAX;
  return(keep_weighted_families(state, 3));
}

static int trials, helped, unreached;
static double sum_known, sum_unknown;

static void
trial(int nn, int kind) {
  static struct plan known, unknown;
  static double weights[MAX_NODES], own[MAX_NODES], same[MAX_NODES];
  dint initial[MAX_NODES];
  int tree[MAX_NODES], *old=draw(2) ? tree : NULL;
  double total=0.0, mean, level, fast, slow, over=0.0;
  int i;

  for (i=0; i<nn; i++) {
    initial[i]=draw(4)==0 ? draw(20000) : draw(500);
    weights[i]=0.5+0.25*draw(10);       /* exact in binary */
    total+=oh_region_load(initial[i], weights[i]);
  }
  mean=total/nn;
  for (i=0; i<nn; i++) {
    same[i]=1024.0;
    tree[i]=i==0 ? -1 : (int)draw(i);
    own[i]=0.0;
    if (kind==0 && draw(10)==0)  own[i]=mean*0.01*draw(60);    /* emission */
    if (kind==1 && i==nn/2)  own[i]=mean*0.05*draw(100);       /* one, large */
    if (kind==2)  own[i]=mean*0.01*((int)draw(41)-20);         /* both signs */
    if (kind==3)  own[i]=mean*0.01*draw(300);                  /* everywhere */
  }

  /* A load that all processes share changes nothing. */
  rebalance(&unknown, nn, initial, weights, own, NULL, old);
  rebalance(&known, nn, initial, weights, own, same, old);
  for (i=0; i<nn; i++) {
    assert(known.counts[i]==unknown.counts[i]);
    assert(known.next[i].parentid==unknown.next[i].parentid);
    assert(known.next[i].get.sec==unknown.next[i].get.sec);
  }
  oh1_free_process_loads_state(&known.state);

  slow=rebalance(&unknown, nn, initial, weights, own, NULL, old);
  fast=rebalance(&known, nn, initial, weights, own, own, old);
  if (known.state.process_loads) {
    level=common_load_level(&known.state);
    for (i=0; i<nn; i++) {
      int parent=known.next[i].parentid;
      double base=own[i]>level ? own[i] : level;
      double load=own[i]+oh_region_load(known.counts[i], weights[i]);
      if (parent>=0)
        load+=oh_region_load(known.next[i].get.sec, weights[parent]);
      if (level>0.0 && (load-base)/level>over)  over=(load-base)/level;
    }
    assert(fabs(over-known.state.unreached_load)<=1.0e-9*(1.0+over));
    if (over>0.1)  unreached++;
    assert(keeps_families(&known, &total));
    if (fast<slow)  helped++;
    sum_known+=fast/mean;  sum_unknown+=slow/mean;
    trials++;
  }
  oh1_free_process_loads_state(&known.state);
}

static void
corner_cases(void) {
  static struct plan p;
  double weights[4]={1.0, 2.0, 1.0, 1.0};
  double huge[4]={0.0, 1.0e6, 0.0, 0.0}, all[4]={5.0e5, 1.0e6, 7.0e5, 6.0e5};
  dint particles[4]={100, 400, 0, 0}, none[4]={0, 0, 0, 0};

  /* The process of region 1 is busy: all its particles go to the others. */
  rebalance(&p, 4, particles, weights, huge, huge, NULL);
  assert(p.counts[1]==0);
  oh1_free_process_loads_state(&p.state);
  /* The common level is then the load of the least loaded process. */
  rebalance(&p, 4, particles, weights, all, all, NULL);
  assert(common_load_level(&p.state)>=5.0e5);
  oh1_free_process_loads_state(&p.state);
  rebalance(&p, 4, none, weights, huge, huge, NULL);
  oh1_free_process_loads_state(&p.state);
  /* Zeros only mean no process loads. */
  oh1_set_process_loads_state(&p.state, (double[4]){0.0, 0.0, 0.0, 0.0});
  assert(!p.state.process_loads);
}

int
main(int argc, char **argv) {
  int t;

  MPI_Init(&argc, &argv);
  corner_cases();
  for (t=0; t<6000; t++)  trial(2 + t%(MAX_NODES-1), t%4);
  printf("process loads: slowest process %.3f of the mean when they are known, "
         "%.3f when not; better in %d of %d trees, more than 10%% above the "
         "level in %d\n", sum_known/trials, sum_unknown/trials, helped, trials,
         unreached);
  assert(sum_known<sum_unknown);
  assert(helped>trials/2);
  puts("PASS: trees with process loads");
  MPI_Finalize();
  return 0;
}
