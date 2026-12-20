// Inside a13_rows. The same 1-based group index is derived independently
// at the producer and at the last consumer. Never read a mutable group
// variable across those two threads.
static bool a21_on(){return a16_on() && a16_flag("ASTRA_A21");}
static bool a21_trial(L g) {
  return a21_on() && g>1 && (!a16_flag("ASTRA_A21_ABBA") || (g-2)%4==1 || (g-2)%4==2);
}
static bool a21_pair_requested(){return a21_on() && a16_flag("ASTRA_A21_PAIR",true);}
static bool a21_pair_build=false; // producer only
static bool a21_pair(){return a21_pair_build;}

