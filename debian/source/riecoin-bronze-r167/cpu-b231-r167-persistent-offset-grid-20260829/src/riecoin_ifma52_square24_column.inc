// Column-scanned symmetric square plus Montgomery REDC, N=24.
// Own construction: coefficient k combines carry, square terms i+j=k,
// and already computed q[i]*m[j] with i+j=k. Low coefficients determine
// q[k]; high coefficients are emitted directly. Four independent chains
// reduce IFMA dependency pressure, without a 49-vector accumulator array.
// All radix digits are normalized. Bounds/conditional subtraction match square().
template<bool Lazy=false>
RI_IFMA __attribute__((noinline)) void square24_column(__m512i* a,const __m512i* m,__m512i inverse) {
 const auto z=_mm512_setzero_si512(), mask=_mm512_set1_epi64(mask52);
 auto carry=z;
 __m512i q0;
 __m512i q1;
 __m512i q2;
 __m512i q3;
 __m512i q4;
 __m512i q5;
 __m512i q6;
 __m512i q7;
 __m512i q8;
 __m512i q9;
 __m512i q10;
 __m512i q11;
 __m512i q12;
 __m512i q13;
 __m512i q14;
 __m512i q15;
 __m512i q16;
 __m512i q17;
 __m512i q18;
 __m512i q19;
 __m512i q20;
 __m512i q21;
 __m512i q22;
 __m512i q23;
 // Radix coefficient 0
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[0],a[0]); h0=_mm512_madd52hi_epu64(h0,a[0],a[0]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q0=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q0,m[0]); hi=_mm512_madd52hi_epu64(hi,q0,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 1
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[1]); h0=_mm512_madd52hi_epu64(h0,a[0],a[1]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q0,m[1]); h0=_mm512_madd52hi_epu64(h0,q0,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q1=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q1,m[0]); hi=_mm512_madd52hi_epu64(hi,q1,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 2
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[2]); h0=_mm512_madd52hi_epu64(h0,a[0],a[2]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[1],a[1]); h0=_mm512_madd52hi_epu64(h0,a[1],a[1]);
 l0=_mm512_madd52lo_epu64(l0,q0,m[2]); h0=_mm512_madd52hi_epu64(h0,q0,m[2]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[1]); h1=_mm512_madd52hi_epu64(h1,q1,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q2=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q2,m[0]); hi=_mm512_madd52hi_epu64(hi,q2,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 3
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[3]); h0=_mm512_madd52hi_epu64(h0,a[0],a[3]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[2]); h1=_mm512_madd52hi_epu64(h1,a[1],a[2]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q0,m[3]); h0=_mm512_madd52hi_epu64(h0,q0,m[3]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[2]); h1=_mm512_madd52hi_epu64(h1,q1,m[2]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[1]); h2=_mm512_madd52hi_epu64(h2,q2,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q3=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q3,m[0]); hi=_mm512_madd52hi_epu64(hi,q3,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 4
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[4]); h0=_mm512_madd52hi_epu64(h0,a[0],a[4]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[3]); h1=_mm512_madd52hi_epu64(h1,a[1],a[3]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[2],a[2]); h0=_mm512_madd52hi_epu64(h0,a[2],a[2]);
 l0=_mm512_madd52lo_epu64(l0,q0,m[4]); h0=_mm512_madd52hi_epu64(h0,q0,m[4]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[3]); h1=_mm512_madd52hi_epu64(h1,q1,m[3]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[2]); h2=_mm512_madd52hi_epu64(h2,q2,m[2]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[1]); h3=_mm512_madd52hi_epu64(h3,q3,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q4=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q4,m[0]); hi=_mm512_madd52hi_epu64(hi,q4,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 5
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[5]); h0=_mm512_madd52hi_epu64(h0,a[0],a[5]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[4]); h1=_mm512_madd52hi_epu64(h1,a[1],a[4]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[3]); h2=_mm512_madd52hi_epu64(h2,a[2],a[3]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q0,m[5]); h0=_mm512_madd52hi_epu64(h0,q0,m[5]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[4]); h1=_mm512_madd52hi_epu64(h1,q1,m[4]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[3]); h2=_mm512_madd52hi_epu64(h2,q2,m[3]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[2]); h3=_mm512_madd52hi_epu64(h3,q3,m[2]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[1]); h0=_mm512_madd52hi_epu64(h0,q4,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q5=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q5,m[0]); hi=_mm512_madd52hi_epu64(hi,q5,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 6
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[6]); h0=_mm512_madd52hi_epu64(h0,a[0],a[6]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[5]); h1=_mm512_madd52hi_epu64(h1,a[1],a[5]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[4]); h2=_mm512_madd52hi_epu64(h2,a[2],a[4]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[3],a[3]); h0=_mm512_madd52hi_epu64(h0,a[3],a[3]);
 l0=_mm512_madd52lo_epu64(l0,q0,m[6]); h0=_mm512_madd52hi_epu64(h0,q0,m[6]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[5]); h1=_mm512_madd52hi_epu64(h1,q1,m[5]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[4]); h2=_mm512_madd52hi_epu64(h2,q2,m[4]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[3]); h3=_mm512_madd52hi_epu64(h3,q3,m[3]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[2]); h0=_mm512_madd52hi_epu64(h0,q4,m[2]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[1]); h1=_mm512_madd52hi_epu64(h1,q5,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q6=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q6,m[0]); hi=_mm512_madd52hi_epu64(hi,q6,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 7
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[7]); h0=_mm512_madd52hi_epu64(h0,a[0],a[7]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[6]); h1=_mm512_madd52hi_epu64(h1,a[1],a[6]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[5]); h2=_mm512_madd52hi_epu64(h2,a[2],a[5]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[4]); h3=_mm512_madd52hi_epu64(h3,a[3],a[4]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q0,m[7]); h0=_mm512_madd52hi_epu64(h0,q0,m[7]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[6]); h1=_mm512_madd52hi_epu64(h1,q1,m[6]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[5]); h2=_mm512_madd52hi_epu64(h2,q2,m[5]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[4]); h3=_mm512_madd52hi_epu64(h3,q3,m[4]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[3]); h0=_mm512_madd52hi_epu64(h0,q4,m[3]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[2]); h1=_mm512_madd52hi_epu64(h1,q5,m[2]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[1]); h2=_mm512_madd52hi_epu64(h2,q6,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q7=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q7,m[0]); hi=_mm512_madd52hi_epu64(hi,q7,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 8
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[8]); h0=_mm512_madd52hi_epu64(h0,a[0],a[8]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[7]); h1=_mm512_madd52hi_epu64(h1,a[1],a[7]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[6]); h2=_mm512_madd52hi_epu64(h2,a[2],a[6]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[5]); h3=_mm512_madd52hi_epu64(h3,a[3],a[5]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[4]); h0=_mm512_madd52hi_epu64(h0,a[4],a[4]);
 l0=_mm512_madd52lo_epu64(l0,q0,m[8]); h0=_mm512_madd52hi_epu64(h0,q0,m[8]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[7]); h1=_mm512_madd52hi_epu64(h1,q1,m[7]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[6]); h2=_mm512_madd52hi_epu64(h2,q2,m[6]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[5]); h3=_mm512_madd52hi_epu64(h3,q3,m[5]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[4]); h0=_mm512_madd52hi_epu64(h0,q4,m[4]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[3]); h1=_mm512_madd52hi_epu64(h1,q5,m[3]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[2]); h2=_mm512_madd52hi_epu64(h2,q6,m[2]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[1]); h3=_mm512_madd52hi_epu64(h3,q7,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q8=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q8,m[0]); hi=_mm512_madd52hi_epu64(hi,q8,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 9
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[9]); h0=_mm512_madd52hi_epu64(h0,a[0],a[9]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[8]); h1=_mm512_madd52hi_epu64(h1,a[1],a[8]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[7]); h2=_mm512_madd52hi_epu64(h2,a[2],a[7]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[6]); h3=_mm512_madd52hi_epu64(h3,a[3],a[6]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[5]); h0=_mm512_madd52hi_epu64(h0,a[4],a[5]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q0,m[9]); h0=_mm512_madd52hi_epu64(h0,q0,m[9]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[8]); h1=_mm512_madd52hi_epu64(h1,q1,m[8]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[7]); h2=_mm512_madd52hi_epu64(h2,q2,m[7]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[6]); h3=_mm512_madd52hi_epu64(h3,q3,m[6]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[5]); h0=_mm512_madd52hi_epu64(h0,q4,m[5]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[4]); h1=_mm512_madd52hi_epu64(h1,q5,m[4]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[3]); h2=_mm512_madd52hi_epu64(h2,q6,m[3]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[2]); h3=_mm512_madd52hi_epu64(h3,q7,m[2]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[1]); h0=_mm512_madd52hi_epu64(h0,q8,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q9=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q9,m[0]); hi=_mm512_madd52hi_epu64(hi,q9,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 10
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[10]); h0=_mm512_madd52hi_epu64(h0,a[0],a[10]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[9]); h1=_mm512_madd52hi_epu64(h1,a[1],a[9]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[8]); h2=_mm512_madd52hi_epu64(h2,a[2],a[8]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[7]); h3=_mm512_madd52hi_epu64(h3,a[3],a[7]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[6]); h0=_mm512_madd52hi_epu64(h0,a[4],a[6]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[5],a[5]); h0=_mm512_madd52hi_epu64(h0,a[5],a[5]);
 l0=_mm512_madd52lo_epu64(l0,q0,m[10]); h0=_mm512_madd52hi_epu64(h0,q0,m[10]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[9]); h1=_mm512_madd52hi_epu64(h1,q1,m[9]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[8]); h2=_mm512_madd52hi_epu64(h2,q2,m[8]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[7]); h3=_mm512_madd52hi_epu64(h3,q3,m[7]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[6]); h0=_mm512_madd52hi_epu64(h0,q4,m[6]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[5]); h1=_mm512_madd52hi_epu64(h1,q5,m[5]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[4]); h2=_mm512_madd52hi_epu64(h2,q6,m[4]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[3]); h3=_mm512_madd52hi_epu64(h3,q7,m[3]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[2]); h0=_mm512_madd52hi_epu64(h0,q8,m[2]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[1]); h1=_mm512_madd52hi_epu64(h1,q9,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q10=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q10,m[0]); hi=_mm512_madd52hi_epu64(hi,q10,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 11
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[11]); h0=_mm512_madd52hi_epu64(h0,a[0],a[11]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[10]); h1=_mm512_madd52hi_epu64(h1,a[1],a[10]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[9]); h2=_mm512_madd52hi_epu64(h2,a[2],a[9]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[8]); h3=_mm512_madd52hi_epu64(h3,a[3],a[8]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[7]); h0=_mm512_madd52hi_epu64(h0,a[4],a[7]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[6]); h1=_mm512_madd52hi_epu64(h1,a[5],a[6]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q0,m[11]); h0=_mm512_madd52hi_epu64(h0,q0,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[10]); h1=_mm512_madd52hi_epu64(h1,q1,m[10]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[9]); h2=_mm512_madd52hi_epu64(h2,q2,m[9]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[8]); h3=_mm512_madd52hi_epu64(h3,q3,m[8]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[7]); h0=_mm512_madd52hi_epu64(h0,q4,m[7]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[6]); h1=_mm512_madd52hi_epu64(h1,q5,m[6]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[5]); h2=_mm512_madd52hi_epu64(h2,q6,m[5]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[4]); h3=_mm512_madd52hi_epu64(h3,q7,m[4]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[3]); h0=_mm512_madd52hi_epu64(h0,q8,m[3]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[2]); h1=_mm512_madd52hi_epu64(h1,q9,m[2]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[1]); h2=_mm512_madd52hi_epu64(h2,q10,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q11=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q11,m[0]); hi=_mm512_madd52hi_epu64(hi,q11,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 12
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[12]); h0=_mm512_madd52hi_epu64(h0,a[0],a[12]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[11]); h1=_mm512_madd52hi_epu64(h1,a[1],a[11]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[10]); h2=_mm512_madd52hi_epu64(h2,a[2],a[10]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[9]); h3=_mm512_madd52hi_epu64(h3,a[3],a[9]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[8]); h0=_mm512_madd52hi_epu64(h0,a[4],a[8]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[7]); h1=_mm512_madd52hi_epu64(h1,a[5],a[7]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[6],a[6]); h0=_mm512_madd52hi_epu64(h0,a[6],a[6]);
 l0=_mm512_madd52lo_epu64(l0,q0,m[12]); h0=_mm512_madd52hi_epu64(h0,q0,m[12]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[11]); h1=_mm512_madd52hi_epu64(h1,q1,m[11]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[10]); h2=_mm512_madd52hi_epu64(h2,q2,m[10]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[9]); h3=_mm512_madd52hi_epu64(h3,q3,m[9]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[8]); h0=_mm512_madd52hi_epu64(h0,q4,m[8]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[7]); h1=_mm512_madd52hi_epu64(h1,q5,m[7]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[6]); h2=_mm512_madd52hi_epu64(h2,q6,m[6]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[5]); h3=_mm512_madd52hi_epu64(h3,q7,m[5]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[4]); h0=_mm512_madd52hi_epu64(h0,q8,m[4]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[3]); h1=_mm512_madd52hi_epu64(h1,q9,m[3]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[2]); h2=_mm512_madd52hi_epu64(h2,q10,m[2]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[1]); h3=_mm512_madd52hi_epu64(h3,q11,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q12=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q12,m[0]); hi=_mm512_madd52hi_epu64(hi,q12,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 13
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[13]); h0=_mm512_madd52hi_epu64(h0,a[0],a[13]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[12]); h1=_mm512_madd52hi_epu64(h1,a[1],a[12]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[11]); h2=_mm512_madd52hi_epu64(h2,a[2],a[11]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[10]); h3=_mm512_madd52hi_epu64(h3,a[3],a[10]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[9]); h0=_mm512_madd52hi_epu64(h0,a[4],a[9]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[8]); h1=_mm512_madd52hi_epu64(h1,a[5],a[8]);
 l2=_mm512_madd52lo_epu64(l2,a[6],a[7]); h2=_mm512_madd52hi_epu64(h2,a[6],a[7]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q0,m[13]); h0=_mm512_madd52hi_epu64(h0,q0,m[13]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[12]); h1=_mm512_madd52hi_epu64(h1,q1,m[12]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[11]); h2=_mm512_madd52hi_epu64(h2,q2,m[11]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[10]); h3=_mm512_madd52hi_epu64(h3,q3,m[10]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[9]); h0=_mm512_madd52hi_epu64(h0,q4,m[9]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[8]); h1=_mm512_madd52hi_epu64(h1,q5,m[8]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[7]); h2=_mm512_madd52hi_epu64(h2,q6,m[7]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[6]); h3=_mm512_madd52hi_epu64(h3,q7,m[6]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[5]); h0=_mm512_madd52hi_epu64(h0,q8,m[5]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[4]); h1=_mm512_madd52hi_epu64(h1,q9,m[4]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[3]); h2=_mm512_madd52hi_epu64(h2,q10,m[3]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[2]); h3=_mm512_madd52hi_epu64(h3,q11,m[2]);
 l0=_mm512_madd52lo_epu64(l0,q12,m[1]); h0=_mm512_madd52hi_epu64(h0,q12,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q13=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q13,m[0]); hi=_mm512_madd52hi_epu64(hi,q13,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 14
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[14]); h0=_mm512_madd52hi_epu64(h0,a[0],a[14]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[13]); h1=_mm512_madd52hi_epu64(h1,a[1],a[13]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[12]); h2=_mm512_madd52hi_epu64(h2,a[2],a[12]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[11]); h3=_mm512_madd52hi_epu64(h3,a[3],a[11]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[10]); h0=_mm512_madd52hi_epu64(h0,a[4],a[10]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[9]); h1=_mm512_madd52hi_epu64(h1,a[5],a[9]);
 l2=_mm512_madd52lo_epu64(l2,a[6],a[8]); h2=_mm512_madd52hi_epu64(h2,a[6],a[8]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[7],a[7]); h0=_mm512_madd52hi_epu64(h0,a[7],a[7]);
 l0=_mm512_madd52lo_epu64(l0,q0,m[14]); h0=_mm512_madd52hi_epu64(h0,q0,m[14]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[13]); h1=_mm512_madd52hi_epu64(h1,q1,m[13]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[12]); h2=_mm512_madd52hi_epu64(h2,q2,m[12]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[11]); h3=_mm512_madd52hi_epu64(h3,q3,m[11]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[10]); h0=_mm512_madd52hi_epu64(h0,q4,m[10]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[9]); h1=_mm512_madd52hi_epu64(h1,q5,m[9]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[8]); h2=_mm512_madd52hi_epu64(h2,q6,m[8]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[7]); h3=_mm512_madd52hi_epu64(h3,q7,m[7]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[6]); h0=_mm512_madd52hi_epu64(h0,q8,m[6]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[5]); h1=_mm512_madd52hi_epu64(h1,q9,m[5]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[4]); h2=_mm512_madd52hi_epu64(h2,q10,m[4]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[3]); h3=_mm512_madd52hi_epu64(h3,q11,m[3]);
 l0=_mm512_madd52lo_epu64(l0,q12,m[2]); h0=_mm512_madd52hi_epu64(h0,q12,m[2]);
 l1=_mm512_madd52lo_epu64(l1,q13,m[1]); h1=_mm512_madd52hi_epu64(h1,q13,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q14=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q14,m[0]); hi=_mm512_madd52hi_epu64(hi,q14,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 15
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[15]); h0=_mm512_madd52hi_epu64(h0,a[0],a[15]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[14]); h1=_mm512_madd52hi_epu64(h1,a[1],a[14]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[13]); h2=_mm512_madd52hi_epu64(h2,a[2],a[13]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[12]); h3=_mm512_madd52hi_epu64(h3,a[3],a[12]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[11]); h0=_mm512_madd52hi_epu64(h0,a[4],a[11]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[10]); h1=_mm512_madd52hi_epu64(h1,a[5],a[10]);
 l2=_mm512_madd52lo_epu64(l2,a[6],a[9]); h2=_mm512_madd52hi_epu64(h2,a[6],a[9]);
 l3=_mm512_madd52lo_epu64(l3,a[7],a[8]); h3=_mm512_madd52hi_epu64(h3,a[7],a[8]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q0,m[15]); h0=_mm512_madd52hi_epu64(h0,q0,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[14]); h1=_mm512_madd52hi_epu64(h1,q1,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[13]); h2=_mm512_madd52hi_epu64(h2,q2,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[12]); h3=_mm512_madd52hi_epu64(h3,q3,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[11]); h0=_mm512_madd52hi_epu64(h0,q4,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[10]); h1=_mm512_madd52hi_epu64(h1,q5,m[10]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[9]); h2=_mm512_madd52hi_epu64(h2,q6,m[9]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[8]); h3=_mm512_madd52hi_epu64(h3,q7,m[8]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[7]); h0=_mm512_madd52hi_epu64(h0,q8,m[7]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[6]); h1=_mm512_madd52hi_epu64(h1,q9,m[6]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[5]); h2=_mm512_madd52hi_epu64(h2,q10,m[5]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[4]); h3=_mm512_madd52hi_epu64(h3,q11,m[4]);
 l0=_mm512_madd52lo_epu64(l0,q12,m[3]); h0=_mm512_madd52hi_epu64(h0,q12,m[3]);
 l1=_mm512_madd52lo_epu64(l1,q13,m[2]); h1=_mm512_madd52hi_epu64(h1,q13,m[2]);
 l2=_mm512_madd52lo_epu64(l2,q14,m[1]); h2=_mm512_madd52hi_epu64(h2,q14,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q15=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q15,m[0]); hi=_mm512_madd52hi_epu64(hi,q15,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 16
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[16]); h0=_mm512_madd52hi_epu64(h0,a[0],a[16]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[15]); h1=_mm512_madd52hi_epu64(h1,a[1],a[15]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[14]); h2=_mm512_madd52hi_epu64(h2,a[2],a[14]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[13]); h3=_mm512_madd52hi_epu64(h3,a[3],a[13]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[12]); h0=_mm512_madd52hi_epu64(h0,a[4],a[12]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[11]); h1=_mm512_madd52hi_epu64(h1,a[5],a[11]);
 l2=_mm512_madd52lo_epu64(l2,a[6],a[10]); h2=_mm512_madd52hi_epu64(h2,a[6],a[10]);
 l3=_mm512_madd52lo_epu64(l3,a[7],a[9]); h3=_mm512_madd52hi_epu64(h3,a[7],a[9]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[8],a[8]); h0=_mm512_madd52hi_epu64(h0,a[8],a[8]);
 l0=_mm512_madd52lo_epu64(l0,q0,m[16]); h0=_mm512_madd52hi_epu64(h0,q0,m[16]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[15]); h1=_mm512_madd52hi_epu64(h1,q1,m[15]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[14]); h2=_mm512_madd52hi_epu64(h2,q2,m[14]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[13]); h3=_mm512_madd52hi_epu64(h3,q3,m[13]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[12]); h0=_mm512_madd52hi_epu64(h0,q4,m[12]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[11]); h1=_mm512_madd52hi_epu64(h1,q5,m[11]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[10]); h2=_mm512_madd52hi_epu64(h2,q6,m[10]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[9]); h3=_mm512_madd52hi_epu64(h3,q7,m[9]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[8]); h0=_mm512_madd52hi_epu64(h0,q8,m[8]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[7]); h1=_mm512_madd52hi_epu64(h1,q9,m[7]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[6]); h2=_mm512_madd52hi_epu64(h2,q10,m[6]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[5]); h3=_mm512_madd52hi_epu64(h3,q11,m[5]);
 l0=_mm512_madd52lo_epu64(l0,q12,m[4]); h0=_mm512_madd52hi_epu64(h0,q12,m[4]);
 l1=_mm512_madd52lo_epu64(l1,q13,m[3]); h1=_mm512_madd52hi_epu64(h1,q13,m[3]);
 l2=_mm512_madd52lo_epu64(l2,q14,m[2]); h2=_mm512_madd52hi_epu64(h2,q14,m[2]);
 l3=_mm512_madd52lo_epu64(l3,q15,m[1]); h3=_mm512_madd52hi_epu64(h3,q15,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q16=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q16,m[0]); hi=_mm512_madd52hi_epu64(hi,q16,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 17
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[17]); h0=_mm512_madd52hi_epu64(h0,a[0],a[17]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[16]); h1=_mm512_madd52hi_epu64(h1,a[1],a[16]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[15]); h2=_mm512_madd52hi_epu64(h2,a[2],a[15]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[14]); h3=_mm512_madd52hi_epu64(h3,a[3],a[14]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[13]); h0=_mm512_madd52hi_epu64(h0,a[4],a[13]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[12]); h1=_mm512_madd52hi_epu64(h1,a[5],a[12]);
 l2=_mm512_madd52lo_epu64(l2,a[6],a[11]); h2=_mm512_madd52hi_epu64(h2,a[6],a[11]);
 l3=_mm512_madd52lo_epu64(l3,a[7],a[10]); h3=_mm512_madd52hi_epu64(h3,a[7],a[10]);
 l0=_mm512_madd52lo_epu64(l0,a[8],a[9]); h0=_mm512_madd52hi_epu64(h0,a[8],a[9]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q0,m[17]); h0=_mm512_madd52hi_epu64(h0,q0,m[17]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[16]); h1=_mm512_madd52hi_epu64(h1,q1,m[16]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[15]); h2=_mm512_madd52hi_epu64(h2,q2,m[15]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[14]); h3=_mm512_madd52hi_epu64(h3,q3,m[14]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[13]); h0=_mm512_madd52hi_epu64(h0,q4,m[13]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[12]); h1=_mm512_madd52hi_epu64(h1,q5,m[12]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[11]); h2=_mm512_madd52hi_epu64(h2,q6,m[11]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[10]); h3=_mm512_madd52hi_epu64(h3,q7,m[10]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[9]); h0=_mm512_madd52hi_epu64(h0,q8,m[9]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[8]); h1=_mm512_madd52hi_epu64(h1,q9,m[8]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[7]); h2=_mm512_madd52hi_epu64(h2,q10,m[7]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[6]); h3=_mm512_madd52hi_epu64(h3,q11,m[6]);
 l0=_mm512_madd52lo_epu64(l0,q12,m[5]); h0=_mm512_madd52hi_epu64(h0,q12,m[5]);
 l1=_mm512_madd52lo_epu64(l1,q13,m[4]); h1=_mm512_madd52hi_epu64(h1,q13,m[4]);
 l2=_mm512_madd52lo_epu64(l2,q14,m[3]); h2=_mm512_madd52hi_epu64(h2,q14,m[3]);
 l3=_mm512_madd52lo_epu64(l3,q15,m[2]); h3=_mm512_madd52hi_epu64(h3,q15,m[2]);
 l0=_mm512_madd52lo_epu64(l0,q16,m[1]); h0=_mm512_madd52hi_epu64(h0,q16,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q17=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q17,m[0]); hi=_mm512_madd52hi_epu64(hi,q17,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 18
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[18]); h0=_mm512_madd52hi_epu64(h0,a[0],a[18]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[17]); h1=_mm512_madd52hi_epu64(h1,a[1],a[17]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[16]); h2=_mm512_madd52hi_epu64(h2,a[2],a[16]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[15]); h3=_mm512_madd52hi_epu64(h3,a[3],a[15]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[14]); h0=_mm512_madd52hi_epu64(h0,a[4],a[14]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[13]); h1=_mm512_madd52hi_epu64(h1,a[5],a[13]);
 l2=_mm512_madd52lo_epu64(l2,a[6],a[12]); h2=_mm512_madd52hi_epu64(h2,a[6],a[12]);
 l3=_mm512_madd52lo_epu64(l3,a[7],a[11]); h3=_mm512_madd52hi_epu64(h3,a[7],a[11]);
 l0=_mm512_madd52lo_epu64(l0,a[8],a[10]); h0=_mm512_madd52hi_epu64(h0,a[8],a[10]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[9],a[9]); h0=_mm512_madd52hi_epu64(h0,a[9],a[9]);
 l0=_mm512_madd52lo_epu64(l0,q0,m[18]); h0=_mm512_madd52hi_epu64(h0,q0,m[18]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[17]); h1=_mm512_madd52hi_epu64(h1,q1,m[17]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[16]); h2=_mm512_madd52hi_epu64(h2,q2,m[16]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[15]); h3=_mm512_madd52hi_epu64(h3,q3,m[15]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[14]); h0=_mm512_madd52hi_epu64(h0,q4,m[14]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[13]); h1=_mm512_madd52hi_epu64(h1,q5,m[13]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[12]); h2=_mm512_madd52hi_epu64(h2,q6,m[12]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[11]); h3=_mm512_madd52hi_epu64(h3,q7,m[11]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[10]); h0=_mm512_madd52hi_epu64(h0,q8,m[10]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[9]); h1=_mm512_madd52hi_epu64(h1,q9,m[9]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[8]); h2=_mm512_madd52hi_epu64(h2,q10,m[8]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[7]); h3=_mm512_madd52hi_epu64(h3,q11,m[7]);
 l0=_mm512_madd52lo_epu64(l0,q12,m[6]); h0=_mm512_madd52hi_epu64(h0,q12,m[6]);
 l1=_mm512_madd52lo_epu64(l1,q13,m[5]); h1=_mm512_madd52hi_epu64(h1,q13,m[5]);
 l2=_mm512_madd52lo_epu64(l2,q14,m[4]); h2=_mm512_madd52hi_epu64(h2,q14,m[4]);
 l3=_mm512_madd52lo_epu64(l3,q15,m[3]); h3=_mm512_madd52hi_epu64(h3,q15,m[3]);
 l0=_mm512_madd52lo_epu64(l0,q16,m[2]); h0=_mm512_madd52hi_epu64(h0,q16,m[2]);
 l1=_mm512_madd52lo_epu64(l1,q17,m[1]); h1=_mm512_madd52hi_epu64(h1,q17,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q18=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q18,m[0]); hi=_mm512_madd52hi_epu64(hi,q18,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 19
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[19]); h0=_mm512_madd52hi_epu64(h0,a[0],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[18]); h1=_mm512_madd52hi_epu64(h1,a[1],a[18]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[17]); h2=_mm512_madd52hi_epu64(h2,a[2],a[17]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[16]); h3=_mm512_madd52hi_epu64(h3,a[3],a[16]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[15]); h0=_mm512_madd52hi_epu64(h0,a[4],a[15]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[14]); h1=_mm512_madd52hi_epu64(h1,a[5],a[14]);
 l2=_mm512_madd52lo_epu64(l2,a[6],a[13]); h2=_mm512_madd52hi_epu64(h2,a[6],a[13]);
 l3=_mm512_madd52lo_epu64(l3,a[7],a[12]); h3=_mm512_madd52hi_epu64(h3,a[7],a[12]);
 l0=_mm512_madd52lo_epu64(l0,a[8],a[11]); h0=_mm512_madd52hi_epu64(h0,a[8],a[11]);
 l1=_mm512_madd52lo_epu64(l1,a[9],a[10]); h1=_mm512_madd52hi_epu64(h1,a[9],a[10]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q0,m[19]); h0=_mm512_madd52hi_epu64(h0,q0,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[18]); h1=_mm512_madd52hi_epu64(h1,q1,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[17]); h2=_mm512_madd52hi_epu64(h2,q2,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[16]); h3=_mm512_madd52hi_epu64(h3,q3,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[15]); h0=_mm512_madd52hi_epu64(h0,q4,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[14]); h1=_mm512_madd52hi_epu64(h1,q5,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[13]); h2=_mm512_madd52hi_epu64(h2,q6,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[12]); h3=_mm512_madd52hi_epu64(h3,q7,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[11]); h0=_mm512_madd52hi_epu64(h0,q8,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[10]); h1=_mm512_madd52hi_epu64(h1,q9,m[10]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[9]); h2=_mm512_madd52hi_epu64(h2,q10,m[9]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[8]); h3=_mm512_madd52hi_epu64(h3,q11,m[8]);
 l0=_mm512_madd52lo_epu64(l0,q12,m[7]); h0=_mm512_madd52hi_epu64(h0,q12,m[7]);
 l1=_mm512_madd52lo_epu64(l1,q13,m[6]); h1=_mm512_madd52hi_epu64(h1,q13,m[6]);
 l2=_mm512_madd52lo_epu64(l2,q14,m[5]); h2=_mm512_madd52hi_epu64(h2,q14,m[5]);
 l3=_mm512_madd52lo_epu64(l3,q15,m[4]); h3=_mm512_madd52hi_epu64(h3,q15,m[4]);
 l0=_mm512_madd52lo_epu64(l0,q16,m[3]); h0=_mm512_madd52hi_epu64(h0,q16,m[3]);
 l1=_mm512_madd52lo_epu64(l1,q17,m[2]); h1=_mm512_madd52hi_epu64(h1,q17,m[2]);
 l2=_mm512_madd52lo_epu64(l2,q18,m[1]); h2=_mm512_madd52hi_epu64(h2,q18,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q19=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q19,m[0]); hi=_mm512_madd52hi_epu64(hi,q19,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 20
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[20]); h0=_mm512_madd52hi_epu64(h0,a[0],a[20]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[19]); h1=_mm512_madd52hi_epu64(h1,a[1],a[19]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[18]); h2=_mm512_madd52hi_epu64(h2,a[2],a[18]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[17]); h3=_mm512_madd52hi_epu64(h3,a[3],a[17]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[16]); h0=_mm512_madd52hi_epu64(h0,a[4],a[16]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[15]); h1=_mm512_madd52hi_epu64(h1,a[5],a[15]);
 l2=_mm512_madd52lo_epu64(l2,a[6],a[14]); h2=_mm512_madd52hi_epu64(h2,a[6],a[14]);
 l3=_mm512_madd52lo_epu64(l3,a[7],a[13]); h3=_mm512_madd52hi_epu64(h3,a[7],a[13]);
 l0=_mm512_madd52lo_epu64(l0,a[8],a[12]); h0=_mm512_madd52hi_epu64(h0,a[8],a[12]);
 l1=_mm512_madd52lo_epu64(l1,a[9],a[11]); h1=_mm512_madd52hi_epu64(h1,a[9],a[11]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[10],a[10]); h0=_mm512_madd52hi_epu64(h0,a[10],a[10]);
 l0=_mm512_madd52lo_epu64(l0,q0,m[20]); h0=_mm512_madd52hi_epu64(h0,q0,m[20]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[19]); h1=_mm512_madd52hi_epu64(h1,q1,m[19]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[18]); h2=_mm512_madd52hi_epu64(h2,q2,m[18]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[17]); h3=_mm512_madd52hi_epu64(h3,q3,m[17]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[16]); h0=_mm512_madd52hi_epu64(h0,q4,m[16]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[15]); h1=_mm512_madd52hi_epu64(h1,q5,m[15]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[14]); h2=_mm512_madd52hi_epu64(h2,q6,m[14]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[13]); h3=_mm512_madd52hi_epu64(h3,q7,m[13]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[12]); h0=_mm512_madd52hi_epu64(h0,q8,m[12]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[11]); h1=_mm512_madd52hi_epu64(h1,q9,m[11]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[10]); h2=_mm512_madd52hi_epu64(h2,q10,m[10]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[9]); h3=_mm512_madd52hi_epu64(h3,q11,m[9]);
 l0=_mm512_madd52lo_epu64(l0,q12,m[8]); h0=_mm512_madd52hi_epu64(h0,q12,m[8]);
 l1=_mm512_madd52lo_epu64(l1,q13,m[7]); h1=_mm512_madd52hi_epu64(h1,q13,m[7]);
 l2=_mm512_madd52lo_epu64(l2,q14,m[6]); h2=_mm512_madd52hi_epu64(h2,q14,m[6]);
 l3=_mm512_madd52lo_epu64(l3,q15,m[5]); h3=_mm512_madd52hi_epu64(h3,q15,m[5]);
 l0=_mm512_madd52lo_epu64(l0,q16,m[4]); h0=_mm512_madd52hi_epu64(h0,q16,m[4]);
 l1=_mm512_madd52lo_epu64(l1,q17,m[3]); h1=_mm512_madd52hi_epu64(h1,q17,m[3]);
 l2=_mm512_madd52lo_epu64(l2,q18,m[2]); h2=_mm512_madd52hi_epu64(h2,q18,m[2]);
 l3=_mm512_madd52lo_epu64(l3,q19,m[1]); h3=_mm512_madd52hi_epu64(h3,q19,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q20=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q20,m[0]); hi=_mm512_madd52hi_epu64(hi,q20,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 21
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[21]); h0=_mm512_madd52hi_epu64(h0,a[0],a[21]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[20]); h1=_mm512_madd52hi_epu64(h1,a[1],a[20]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[19]); h2=_mm512_madd52hi_epu64(h2,a[2],a[19]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[18]); h3=_mm512_madd52hi_epu64(h3,a[3],a[18]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[17]); h0=_mm512_madd52hi_epu64(h0,a[4],a[17]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[16]); h1=_mm512_madd52hi_epu64(h1,a[5],a[16]);
 l2=_mm512_madd52lo_epu64(l2,a[6],a[15]); h2=_mm512_madd52hi_epu64(h2,a[6],a[15]);
 l3=_mm512_madd52lo_epu64(l3,a[7],a[14]); h3=_mm512_madd52hi_epu64(h3,a[7],a[14]);
 l0=_mm512_madd52lo_epu64(l0,a[8],a[13]); h0=_mm512_madd52hi_epu64(h0,a[8],a[13]);
 l1=_mm512_madd52lo_epu64(l1,a[9],a[12]); h1=_mm512_madd52hi_epu64(h1,a[9],a[12]);
 l2=_mm512_madd52lo_epu64(l2,a[10],a[11]); h2=_mm512_madd52hi_epu64(h2,a[10],a[11]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q0,m[21]); h0=_mm512_madd52hi_epu64(h0,q0,m[21]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[20]); h1=_mm512_madd52hi_epu64(h1,q1,m[20]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[19]); h2=_mm512_madd52hi_epu64(h2,q2,m[19]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[18]); h3=_mm512_madd52hi_epu64(h3,q3,m[18]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[17]); h0=_mm512_madd52hi_epu64(h0,q4,m[17]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[16]); h1=_mm512_madd52hi_epu64(h1,q5,m[16]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[15]); h2=_mm512_madd52hi_epu64(h2,q6,m[15]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[14]); h3=_mm512_madd52hi_epu64(h3,q7,m[14]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[13]); h0=_mm512_madd52hi_epu64(h0,q8,m[13]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[12]); h1=_mm512_madd52hi_epu64(h1,q9,m[12]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[11]); h2=_mm512_madd52hi_epu64(h2,q10,m[11]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[10]); h3=_mm512_madd52hi_epu64(h3,q11,m[10]);
 l0=_mm512_madd52lo_epu64(l0,q12,m[9]); h0=_mm512_madd52hi_epu64(h0,q12,m[9]);
 l1=_mm512_madd52lo_epu64(l1,q13,m[8]); h1=_mm512_madd52hi_epu64(h1,q13,m[8]);
 l2=_mm512_madd52lo_epu64(l2,q14,m[7]); h2=_mm512_madd52hi_epu64(h2,q14,m[7]);
 l3=_mm512_madd52lo_epu64(l3,q15,m[6]); h3=_mm512_madd52hi_epu64(h3,q15,m[6]);
 l0=_mm512_madd52lo_epu64(l0,q16,m[5]); h0=_mm512_madd52hi_epu64(h0,q16,m[5]);
 l1=_mm512_madd52lo_epu64(l1,q17,m[4]); h1=_mm512_madd52hi_epu64(h1,q17,m[4]);
 l2=_mm512_madd52lo_epu64(l2,q18,m[3]); h2=_mm512_madd52hi_epu64(h2,q18,m[3]);
 l3=_mm512_madd52lo_epu64(l3,q19,m[2]); h3=_mm512_madd52hi_epu64(h3,q19,m[2]);
 l0=_mm512_madd52lo_epu64(l0,q20,m[1]); h0=_mm512_madd52hi_epu64(h0,q20,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q21=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q21,m[0]); hi=_mm512_madd52hi_epu64(hi,q21,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 22
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[22]); h0=_mm512_madd52hi_epu64(h0,a[0],a[22]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[21]); h1=_mm512_madd52hi_epu64(h1,a[1],a[21]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[20]); h2=_mm512_madd52hi_epu64(h2,a[2],a[20]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[19]); h3=_mm512_madd52hi_epu64(h3,a[3],a[19]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[18]); h0=_mm512_madd52hi_epu64(h0,a[4],a[18]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[17]); h1=_mm512_madd52hi_epu64(h1,a[5],a[17]);
 l2=_mm512_madd52lo_epu64(l2,a[6],a[16]); h2=_mm512_madd52hi_epu64(h2,a[6],a[16]);
 l3=_mm512_madd52lo_epu64(l3,a[7],a[15]); h3=_mm512_madd52hi_epu64(h3,a[7],a[15]);
 l0=_mm512_madd52lo_epu64(l0,a[8],a[14]); h0=_mm512_madd52hi_epu64(h0,a[8],a[14]);
 l1=_mm512_madd52lo_epu64(l1,a[9],a[13]); h1=_mm512_madd52hi_epu64(h1,a[9],a[13]);
 l2=_mm512_madd52lo_epu64(l2,a[10],a[12]); h2=_mm512_madd52hi_epu64(h2,a[10],a[12]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[11],a[11]); h0=_mm512_madd52hi_epu64(h0,a[11],a[11]);
 l0=_mm512_madd52lo_epu64(l0,q0,m[22]); h0=_mm512_madd52hi_epu64(h0,q0,m[22]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[21]); h1=_mm512_madd52hi_epu64(h1,q1,m[21]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[20]); h2=_mm512_madd52hi_epu64(h2,q2,m[20]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[19]); h3=_mm512_madd52hi_epu64(h3,q3,m[19]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[18]); h0=_mm512_madd52hi_epu64(h0,q4,m[18]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[17]); h1=_mm512_madd52hi_epu64(h1,q5,m[17]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[16]); h2=_mm512_madd52hi_epu64(h2,q6,m[16]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[15]); h3=_mm512_madd52hi_epu64(h3,q7,m[15]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[14]); h0=_mm512_madd52hi_epu64(h0,q8,m[14]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[13]); h1=_mm512_madd52hi_epu64(h1,q9,m[13]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[12]); h2=_mm512_madd52hi_epu64(h2,q10,m[12]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[11]); h3=_mm512_madd52hi_epu64(h3,q11,m[11]);
 l0=_mm512_madd52lo_epu64(l0,q12,m[10]); h0=_mm512_madd52hi_epu64(h0,q12,m[10]);
 l1=_mm512_madd52lo_epu64(l1,q13,m[9]); h1=_mm512_madd52hi_epu64(h1,q13,m[9]);
 l2=_mm512_madd52lo_epu64(l2,q14,m[8]); h2=_mm512_madd52hi_epu64(h2,q14,m[8]);
 l3=_mm512_madd52lo_epu64(l3,q15,m[7]); h3=_mm512_madd52hi_epu64(h3,q15,m[7]);
 l0=_mm512_madd52lo_epu64(l0,q16,m[6]); h0=_mm512_madd52hi_epu64(h0,q16,m[6]);
 l1=_mm512_madd52lo_epu64(l1,q17,m[5]); h1=_mm512_madd52hi_epu64(h1,q17,m[5]);
 l2=_mm512_madd52lo_epu64(l2,q18,m[4]); h2=_mm512_madd52hi_epu64(h2,q18,m[4]);
 l3=_mm512_madd52lo_epu64(l3,q19,m[3]); h3=_mm512_madd52hi_epu64(h3,q19,m[3]);
 l0=_mm512_madd52lo_epu64(l0,q20,m[2]); h0=_mm512_madd52hi_epu64(h0,q20,m[2]);
 l1=_mm512_madd52lo_epu64(l1,q21,m[1]); h1=_mm512_madd52hi_epu64(h1,q21,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q22=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q22,m[0]); hi=_mm512_madd52hi_epu64(hi,q22,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 23
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[0],a[23]); h0=_mm512_madd52hi_epu64(h0,a[0],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[1],a[22]); h1=_mm512_madd52hi_epu64(h1,a[1],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[2],a[21]); h2=_mm512_madd52hi_epu64(h2,a[2],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[3],a[20]); h3=_mm512_madd52hi_epu64(h3,a[3],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[4],a[19]); h0=_mm512_madd52hi_epu64(h0,a[4],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[18]); h1=_mm512_madd52hi_epu64(h1,a[5],a[18]);
 l2=_mm512_madd52lo_epu64(l2,a[6],a[17]); h2=_mm512_madd52hi_epu64(h2,a[6],a[17]);
 l3=_mm512_madd52lo_epu64(l3,a[7],a[16]); h3=_mm512_madd52hi_epu64(h3,a[7],a[16]);
 l0=_mm512_madd52lo_epu64(l0,a[8],a[15]); h0=_mm512_madd52hi_epu64(h0,a[8],a[15]);
 l1=_mm512_madd52lo_epu64(l1,a[9],a[14]); h1=_mm512_madd52hi_epu64(h1,a[9],a[14]);
 l2=_mm512_madd52lo_epu64(l2,a[10],a[13]); h2=_mm512_madd52hi_epu64(h2,a[10],a[13]);
 l3=_mm512_madd52lo_epu64(l3,a[11],a[12]); h3=_mm512_madd52hi_epu64(h3,a[11],a[12]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q0,m[23]); h0=_mm512_madd52hi_epu64(h0,q0,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q1,m[22]); h1=_mm512_madd52hi_epu64(h1,q1,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q2,m[21]); h2=_mm512_madd52hi_epu64(h2,q2,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q3,m[20]); h3=_mm512_madd52hi_epu64(h3,q3,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q4,m[19]); h0=_mm512_madd52hi_epu64(h0,q4,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[18]); h1=_mm512_madd52hi_epu64(h1,q5,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[17]); h2=_mm512_madd52hi_epu64(h2,q6,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[16]); h3=_mm512_madd52hi_epu64(h3,q7,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[15]); h0=_mm512_madd52hi_epu64(h0,q8,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[14]); h1=_mm512_madd52hi_epu64(h1,q9,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[13]); h2=_mm512_madd52hi_epu64(h2,q10,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[12]); h3=_mm512_madd52hi_epu64(h3,q11,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q12,m[11]); h0=_mm512_madd52hi_epu64(h0,q12,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q13,m[10]); h1=_mm512_madd52hi_epu64(h1,q13,m[10]);
 l2=_mm512_madd52lo_epu64(l2,q14,m[9]); h2=_mm512_madd52hi_epu64(h2,q14,m[9]);
 l3=_mm512_madd52lo_epu64(l3,q15,m[8]); h3=_mm512_madd52hi_epu64(h3,q15,m[8]);
 l0=_mm512_madd52lo_epu64(l0,q16,m[7]); h0=_mm512_madd52hi_epu64(h0,q16,m[7]);
 l1=_mm512_madd52lo_epu64(l1,q17,m[6]); h1=_mm512_madd52hi_epu64(h1,q17,m[6]);
 l2=_mm512_madd52lo_epu64(l2,q18,m[5]); h2=_mm512_madd52hi_epu64(h2,q18,m[5]);
 l3=_mm512_madd52lo_epu64(l3,q19,m[4]); h3=_mm512_madd52hi_epu64(h3,q19,m[4]);
 l0=_mm512_madd52lo_epu64(l0,q20,m[3]); h0=_mm512_madd52hi_epu64(h0,q20,m[3]);
 l1=_mm512_madd52lo_epu64(l1,q21,m[2]); h1=_mm512_madd52hi_epu64(h1,q21,m[2]);
 l2=_mm512_madd52lo_epu64(l2,q22,m[1]); h2=_mm512_madd52hi_epu64(h2,q22,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 q23=_mm512_and_si512(_mm512_madd52lo_epu64(z,lo,inverse),mask);
 lo=_mm512_madd52lo_epu64(lo,q23,m[0]); hi=_mm512_madd52hi_epu64(hi,q23,m[0]);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 24
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[1],a[23]); h0=_mm512_madd52hi_epu64(h0,a[1],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[2],a[22]); h1=_mm512_madd52hi_epu64(h1,a[2],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[3],a[21]); h2=_mm512_madd52hi_epu64(h2,a[3],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[4],a[20]); h3=_mm512_madd52hi_epu64(h3,a[4],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[5],a[19]); h0=_mm512_madd52hi_epu64(h0,a[5],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[6],a[18]); h1=_mm512_madd52hi_epu64(h1,a[6],a[18]);
 l2=_mm512_madd52lo_epu64(l2,a[7],a[17]); h2=_mm512_madd52hi_epu64(h2,a[7],a[17]);
 l3=_mm512_madd52lo_epu64(l3,a[8],a[16]); h3=_mm512_madd52hi_epu64(h3,a[8],a[16]);
 l0=_mm512_madd52lo_epu64(l0,a[9],a[15]); h0=_mm512_madd52hi_epu64(h0,a[9],a[15]);
 l1=_mm512_madd52lo_epu64(l1,a[10],a[14]); h1=_mm512_madd52hi_epu64(h1,a[10],a[14]);
 l2=_mm512_madd52lo_epu64(l2,a[11],a[13]); h2=_mm512_madd52hi_epu64(h2,a[11],a[13]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[12],a[12]); h0=_mm512_madd52hi_epu64(h0,a[12],a[12]);
 l0=_mm512_madd52lo_epu64(l0,q1,m[23]); h0=_mm512_madd52hi_epu64(h0,q1,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q2,m[22]); h1=_mm512_madd52hi_epu64(h1,q2,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q3,m[21]); h2=_mm512_madd52hi_epu64(h2,q3,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q4,m[20]); h3=_mm512_madd52hi_epu64(h3,q4,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q5,m[19]); h0=_mm512_madd52hi_epu64(h0,q5,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q6,m[18]); h1=_mm512_madd52hi_epu64(h1,q6,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q7,m[17]); h2=_mm512_madd52hi_epu64(h2,q7,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q8,m[16]); h3=_mm512_madd52hi_epu64(h3,q8,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q9,m[15]); h0=_mm512_madd52hi_epu64(h0,q9,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q10,m[14]); h1=_mm512_madd52hi_epu64(h1,q10,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q11,m[13]); h2=_mm512_madd52hi_epu64(h2,q11,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q12,m[12]); h3=_mm512_madd52hi_epu64(h3,q12,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q13,m[11]); h0=_mm512_madd52hi_epu64(h0,q13,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q14,m[10]); h1=_mm512_madd52hi_epu64(h1,q14,m[10]);
 l2=_mm512_madd52lo_epu64(l2,q15,m[9]); h2=_mm512_madd52hi_epu64(h2,q15,m[9]);
 l3=_mm512_madd52lo_epu64(l3,q16,m[8]); h3=_mm512_madd52hi_epu64(h3,q16,m[8]);
 l0=_mm512_madd52lo_epu64(l0,q17,m[7]); h0=_mm512_madd52hi_epu64(h0,q17,m[7]);
 l1=_mm512_madd52lo_epu64(l1,q18,m[6]); h1=_mm512_madd52hi_epu64(h1,q18,m[6]);
 l2=_mm512_madd52lo_epu64(l2,q19,m[5]); h2=_mm512_madd52hi_epu64(h2,q19,m[5]);
 l3=_mm512_madd52lo_epu64(l3,q20,m[4]); h3=_mm512_madd52hi_epu64(h3,q20,m[4]);
 l0=_mm512_madd52lo_epu64(l0,q21,m[3]); h0=_mm512_madd52hi_epu64(h0,q21,m[3]);
 l1=_mm512_madd52lo_epu64(l1,q22,m[2]); h1=_mm512_madd52hi_epu64(h1,q22,m[2]);
 l2=_mm512_madd52lo_epu64(l2,q23,m[1]); h2=_mm512_madd52hi_epu64(h2,q23,m[1]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[0]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 25
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[2],a[23]); h0=_mm512_madd52hi_epu64(h0,a[2],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[3],a[22]); h1=_mm512_madd52hi_epu64(h1,a[3],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[4],a[21]); h2=_mm512_madd52hi_epu64(h2,a[4],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[5],a[20]); h3=_mm512_madd52hi_epu64(h3,a[5],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[6],a[19]); h0=_mm512_madd52hi_epu64(h0,a[6],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[7],a[18]); h1=_mm512_madd52hi_epu64(h1,a[7],a[18]);
 l2=_mm512_madd52lo_epu64(l2,a[8],a[17]); h2=_mm512_madd52hi_epu64(h2,a[8],a[17]);
 l3=_mm512_madd52lo_epu64(l3,a[9],a[16]); h3=_mm512_madd52hi_epu64(h3,a[9],a[16]);
 l0=_mm512_madd52lo_epu64(l0,a[10],a[15]); h0=_mm512_madd52hi_epu64(h0,a[10],a[15]);
 l1=_mm512_madd52lo_epu64(l1,a[11],a[14]); h1=_mm512_madd52hi_epu64(h1,a[11],a[14]);
 l2=_mm512_madd52lo_epu64(l2,a[12],a[13]); h2=_mm512_madd52hi_epu64(h2,a[12],a[13]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q2,m[23]); h0=_mm512_madd52hi_epu64(h0,q2,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q3,m[22]); h1=_mm512_madd52hi_epu64(h1,q3,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q4,m[21]); h2=_mm512_madd52hi_epu64(h2,q4,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q5,m[20]); h3=_mm512_madd52hi_epu64(h3,q5,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q6,m[19]); h0=_mm512_madd52hi_epu64(h0,q6,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q7,m[18]); h1=_mm512_madd52hi_epu64(h1,q7,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q8,m[17]); h2=_mm512_madd52hi_epu64(h2,q8,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q9,m[16]); h3=_mm512_madd52hi_epu64(h3,q9,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q10,m[15]); h0=_mm512_madd52hi_epu64(h0,q10,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q11,m[14]); h1=_mm512_madd52hi_epu64(h1,q11,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q12,m[13]); h2=_mm512_madd52hi_epu64(h2,q12,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q13,m[12]); h3=_mm512_madd52hi_epu64(h3,q13,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q14,m[11]); h0=_mm512_madd52hi_epu64(h0,q14,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q15,m[10]); h1=_mm512_madd52hi_epu64(h1,q15,m[10]);
 l2=_mm512_madd52lo_epu64(l2,q16,m[9]); h2=_mm512_madd52hi_epu64(h2,q16,m[9]);
 l3=_mm512_madd52lo_epu64(l3,q17,m[8]); h3=_mm512_madd52hi_epu64(h3,q17,m[8]);
 l0=_mm512_madd52lo_epu64(l0,q18,m[7]); h0=_mm512_madd52hi_epu64(h0,q18,m[7]);
 l1=_mm512_madd52lo_epu64(l1,q19,m[6]); h1=_mm512_madd52hi_epu64(h1,q19,m[6]);
 l2=_mm512_madd52lo_epu64(l2,q20,m[5]); h2=_mm512_madd52hi_epu64(h2,q20,m[5]);
 l3=_mm512_madd52lo_epu64(l3,q21,m[4]); h3=_mm512_madd52hi_epu64(h3,q21,m[4]);
 l0=_mm512_madd52lo_epu64(l0,q22,m[3]); h0=_mm512_madd52hi_epu64(h0,q22,m[3]);
 l1=_mm512_madd52lo_epu64(l1,q23,m[2]); h1=_mm512_madd52hi_epu64(h1,q23,m[2]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[1]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 26
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[3],a[23]); h0=_mm512_madd52hi_epu64(h0,a[3],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[4],a[22]); h1=_mm512_madd52hi_epu64(h1,a[4],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[5],a[21]); h2=_mm512_madd52hi_epu64(h2,a[5],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[6],a[20]); h3=_mm512_madd52hi_epu64(h3,a[6],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[7],a[19]); h0=_mm512_madd52hi_epu64(h0,a[7],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[8],a[18]); h1=_mm512_madd52hi_epu64(h1,a[8],a[18]);
 l2=_mm512_madd52lo_epu64(l2,a[9],a[17]); h2=_mm512_madd52hi_epu64(h2,a[9],a[17]);
 l3=_mm512_madd52lo_epu64(l3,a[10],a[16]); h3=_mm512_madd52hi_epu64(h3,a[10],a[16]);
 l0=_mm512_madd52lo_epu64(l0,a[11],a[15]); h0=_mm512_madd52hi_epu64(h0,a[11],a[15]);
 l1=_mm512_madd52lo_epu64(l1,a[12],a[14]); h1=_mm512_madd52hi_epu64(h1,a[12],a[14]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[13],a[13]); h0=_mm512_madd52hi_epu64(h0,a[13],a[13]);
 l0=_mm512_madd52lo_epu64(l0,q3,m[23]); h0=_mm512_madd52hi_epu64(h0,q3,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q4,m[22]); h1=_mm512_madd52hi_epu64(h1,q4,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q5,m[21]); h2=_mm512_madd52hi_epu64(h2,q5,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q6,m[20]); h3=_mm512_madd52hi_epu64(h3,q6,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q7,m[19]); h0=_mm512_madd52hi_epu64(h0,q7,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q8,m[18]); h1=_mm512_madd52hi_epu64(h1,q8,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q9,m[17]); h2=_mm512_madd52hi_epu64(h2,q9,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q10,m[16]); h3=_mm512_madd52hi_epu64(h3,q10,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q11,m[15]); h0=_mm512_madd52hi_epu64(h0,q11,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q12,m[14]); h1=_mm512_madd52hi_epu64(h1,q12,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q13,m[13]); h2=_mm512_madd52hi_epu64(h2,q13,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q14,m[12]); h3=_mm512_madd52hi_epu64(h3,q14,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q15,m[11]); h0=_mm512_madd52hi_epu64(h0,q15,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q16,m[10]); h1=_mm512_madd52hi_epu64(h1,q16,m[10]);
 l2=_mm512_madd52lo_epu64(l2,q17,m[9]); h2=_mm512_madd52hi_epu64(h2,q17,m[9]);
 l3=_mm512_madd52lo_epu64(l3,q18,m[8]); h3=_mm512_madd52hi_epu64(h3,q18,m[8]);
 l0=_mm512_madd52lo_epu64(l0,q19,m[7]); h0=_mm512_madd52hi_epu64(h0,q19,m[7]);
 l1=_mm512_madd52lo_epu64(l1,q20,m[6]); h1=_mm512_madd52hi_epu64(h1,q20,m[6]);
 l2=_mm512_madd52lo_epu64(l2,q21,m[5]); h2=_mm512_madd52hi_epu64(h2,q21,m[5]);
 l3=_mm512_madd52lo_epu64(l3,q22,m[4]); h3=_mm512_madd52hi_epu64(h3,q22,m[4]);
 l0=_mm512_madd52lo_epu64(l0,q23,m[3]); h0=_mm512_madd52hi_epu64(h0,q23,m[3]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[2]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 27
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[4],a[23]); h0=_mm512_madd52hi_epu64(h0,a[4],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[5],a[22]); h1=_mm512_madd52hi_epu64(h1,a[5],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[6],a[21]); h2=_mm512_madd52hi_epu64(h2,a[6],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[7],a[20]); h3=_mm512_madd52hi_epu64(h3,a[7],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[8],a[19]); h0=_mm512_madd52hi_epu64(h0,a[8],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[9],a[18]); h1=_mm512_madd52hi_epu64(h1,a[9],a[18]);
 l2=_mm512_madd52lo_epu64(l2,a[10],a[17]); h2=_mm512_madd52hi_epu64(h2,a[10],a[17]);
 l3=_mm512_madd52lo_epu64(l3,a[11],a[16]); h3=_mm512_madd52hi_epu64(h3,a[11],a[16]);
 l0=_mm512_madd52lo_epu64(l0,a[12],a[15]); h0=_mm512_madd52hi_epu64(h0,a[12],a[15]);
 l1=_mm512_madd52lo_epu64(l1,a[13],a[14]); h1=_mm512_madd52hi_epu64(h1,a[13],a[14]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q4,m[23]); h0=_mm512_madd52hi_epu64(h0,q4,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q5,m[22]); h1=_mm512_madd52hi_epu64(h1,q5,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q6,m[21]); h2=_mm512_madd52hi_epu64(h2,q6,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q7,m[20]); h3=_mm512_madd52hi_epu64(h3,q7,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q8,m[19]); h0=_mm512_madd52hi_epu64(h0,q8,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[18]); h1=_mm512_madd52hi_epu64(h1,q9,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[17]); h2=_mm512_madd52hi_epu64(h2,q10,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[16]); h3=_mm512_madd52hi_epu64(h3,q11,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q12,m[15]); h0=_mm512_madd52hi_epu64(h0,q12,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q13,m[14]); h1=_mm512_madd52hi_epu64(h1,q13,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q14,m[13]); h2=_mm512_madd52hi_epu64(h2,q14,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q15,m[12]); h3=_mm512_madd52hi_epu64(h3,q15,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q16,m[11]); h0=_mm512_madd52hi_epu64(h0,q16,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q17,m[10]); h1=_mm512_madd52hi_epu64(h1,q17,m[10]);
 l2=_mm512_madd52lo_epu64(l2,q18,m[9]); h2=_mm512_madd52hi_epu64(h2,q18,m[9]);
 l3=_mm512_madd52lo_epu64(l3,q19,m[8]); h3=_mm512_madd52hi_epu64(h3,q19,m[8]);
 l0=_mm512_madd52lo_epu64(l0,q20,m[7]); h0=_mm512_madd52hi_epu64(h0,q20,m[7]);
 l1=_mm512_madd52lo_epu64(l1,q21,m[6]); h1=_mm512_madd52hi_epu64(h1,q21,m[6]);
 l2=_mm512_madd52lo_epu64(l2,q22,m[5]); h2=_mm512_madd52hi_epu64(h2,q22,m[5]);
 l3=_mm512_madd52lo_epu64(l3,q23,m[4]); h3=_mm512_madd52hi_epu64(h3,q23,m[4]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[3]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 28
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[5],a[23]); h0=_mm512_madd52hi_epu64(h0,a[5],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[6],a[22]); h1=_mm512_madd52hi_epu64(h1,a[6],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[7],a[21]); h2=_mm512_madd52hi_epu64(h2,a[7],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[8],a[20]); h3=_mm512_madd52hi_epu64(h3,a[8],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[9],a[19]); h0=_mm512_madd52hi_epu64(h0,a[9],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[10],a[18]); h1=_mm512_madd52hi_epu64(h1,a[10],a[18]);
 l2=_mm512_madd52lo_epu64(l2,a[11],a[17]); h2=_mm512_madd52hi_epu64(h2,a[11],a[17]);
 l3=_mm512_madd52lo_epu64(l3,a[12],a[16]); h3=_mm512_madd52hi_epu64(h3,a[12],a[16]);
 l0=_mm512_madd52lo_epu64(l0,a[13],a[15]); h0=_mm512_madd52hi_epu64(h0,a[13],a[15]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[14],a[14]); h0=_mm512_madd52hi_epu64(h0,a[14],a[14]);
 l0=_mm512_madd52lo_epu64(l0,q5,m[23]); h0=_mm512_madd52hi_epu64(h0,q5,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q6,m[22]); h1=_mm512_madd52hi_epu64(h1,q6,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q7,m[21]); h2=_mm512_madd52hi_epu64(h2,q7,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q8,m[20]); h3=_mm512_madd52hi_epu64(h3,q8,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q9,m[19]); h0=_mm512_madd52hi_epu64(h0,q9,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q10,m[18]); h1=_mm512_madd52hi_epu64(h1,q10,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q11,m[17]); h2=_mm512_madd52hi_epu64(h2,q11,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q12,m[16]); h3=_mm512_madd52hi_epu64(h3,q12,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q13,m[15]); h0=_mm512_madd52hi_epu64(h0,q13,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q14,m[14]); h1=_mm512_madd52hi_epu64(h1,q14,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q15,m[13]); h2=_mm512_madd52hi_epu64(h2,q15,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q16,m[12]); h3=_mm512_madd52hi_epu64(h3,q16,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q17,m[11]); h0=_mm512_madd52hi_epu64(h0,q17,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q18,m[10]); h1=_mm512_madd52hi_epu64(h1,q18,m[10]);
 l2=_mm512_madd52lo_epu64(l2,q19,m[9]); h2=_mm512_madd52hi_epu64(h2,q19,m[9]);
 l3=_mm512_madd52lo_epu64(l3,q20,m[8]); h3=_mm512_madd52hi_epu64(h3,q20,m[8]);
 l0=_mm512_madd52lo_epu64(l0,q21,m[7]); h0=_mm512_madd52hi_epu64(h0,q21,m[7]);
 l1=_mm512_madd52lo_epu64(l1,q22,m[6]); h1=_mm512_madd52hi_epu64(h1,q22,m[6]);
 l2=_mm512_madd52lo_epu64(l2,q23,m[5]); h2=_mm512_madd52hi_epu64(h2,q23,m[5]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[4]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 29
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[6],a[23]); h0=_mm512_madd52hi_epu64(h0,a[6],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[7],a[22]); h1=_mm512_madd52hi_epu64(h1,a[7],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[8],a[21]); h2=_mm512_madd52hi_epu64(h2,a[8],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[9],a[20]); h3=_mm512_madd52hi_epu64(h3,a[9],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[10],a[19]); h0=_mm512_madd52hi_epu64(h0,a[10],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[11],a[18]); h1=_mm512_madd52hi_epu64(h1,a[11],a[18]);
 l2=_mm512_madd52lo_epu64(l2,a[12],a[17]); h2=_mm512_madd52hi_epu64(h2,a[12],a[17]);
 l3=_mm512_madd52lo_epu64(l3,a[13],a[16]); h3=_mm512_madd52hi_epu64(h3,a[13],a[16]);
 l0=_mm512_madd52lo_epu64(l0,a[14],a[15]); h0=_mm512_madd52hi_epu64(h0,a[14],a[15]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q6,m[23]); h0=_mm512_madd52hi_epu64(h0,q6,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q7,m[22]); h1=_mm512_madd52hi_epu64(h1,q7,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q8,m[21]); h2=_mm512_madd52hi_epu64(h2,q8,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q9,m[20]); h3=_mm512_madd52hi_epu64(h3,q9,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q10,m[19]); h0=_mm512_madd52hi_epu64(h0,q10,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q11,m[18]); h1=_mm512_madd52hi_epu64(h1,q11,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q12,m[17]); h2=_mm512_madd52hi_epu64(h2,q12,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q13,m[16]); h3=_mm512_madd52hi_epu64(h3,q13,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q14,m[15]); h0=_mm512_madd52hi_epu64(h0,q14,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q15,m[14]); h1=_mm512_madd52hi_epu64(h1,q15,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q16,m[13]); h2=_mm512_madd52hi_epu64(h2,q16,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q17,m[12]); h3=_mm512_madd52hi_epu64(h3,q17,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q18,m[11]); h0=_mm512_madd52hi_epu64(h0,q18,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q19,m[10]); h1=_mm512_madd52hi_epu64(h1,q19,m[10]);
 l2=_mm512_madd52lo_epu64(l2,q20,m[9]); h2=_mm512_madd52hi_epu64(h2,q20,m[9]);
 l3=_mm512_madd52lo_epu64(l3,q21,m[8]); h3=_mm512_madd52hi_epu64(h3,q21,m[8]);
 l0=_mm512_madd52lo_epu64(l0,q22,m[7]); h0=_mm512_madd52hi_epu64(h0,q22,m[7]);
 l1=_mm512_madd52lo_epu64(l1,q23,m[6]); h1=_mm512_madd52hi_epu64(h1,q23,m[6]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[5]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 30
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[7],a[23]); h0=_mm512_madd52hi_epu64(h0,a[7],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[8],a[22]); h1=_mm512_madd52hi_epu64(h1,a[8],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[9],a[21]); h2=_mm512_madd52hi_epu64(h2,a[9],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[10],a[20]); h3=_mm512_madd52hi_epu64(h3,a[10],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[11],a[19]); h0=_mm512_madd52hi_epu64(h0,a[11],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[12],a[18]); h1=_mm512_madd52hi_epu64(h1,a[12],a[18]);
 l2=_mm512_madd52lo_epu64(l2,a[13],a[17]); h2=_mm512_madd52hi_epu64(h2,a[13],a[17]);
 l3=_mm512_madd52lo_epu64(l3,a[14],a[16]); h3=_mm512_madd52hi_epu64(h3,a[14],a[16]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[15],a[15]); h0=_mm512_madd52hi_epu64(h0,a[15],a[15]);
 l0=_mm512_madd52lo_epu64(l0,q7,m[23]); h0=_mm512_madd52hi_epu64(h0,q7,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q8,m[22]); h1=_mm512_madd52hi_epu64(h1,q8,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q9,m[21]); h2=_mm512_madd52hi_epu64(h2,q9,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q10,m[20]); h3=_mm512_madd52hi_epu64(h3,q10,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q11,m[19]); h0=_mm512_madd52hi_epu64(h0,q11,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q12,m[18]); h1=_mm512_madd52hi_epu64(h1,q12,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q13,m[17]); h2=_mm512_madd52hi_epu64(h2,q13,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q14,m[16]); h3=_mm512_madd52hi_epu64(h3,q14,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q15,m[15]); h0=_mm512_madd52hi_epu64(h0,q15,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q16,m[14]); h1=_mm512_madd52hi_epu64(h1,q16,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q17,m[13]); h2=_mm512_madd52hi_epu64(h2,q17,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q18,m[12]); h3=_mm512_madd52hi_epu64(h3,q18,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q19,m[11]); h0=_mm512_madd52hi_epu64(h0,q19,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q20,m[10]); h1=_mm512_madd52hi_epu64(h1,q20,m[10]);
 l2=_mm512_madd52lo_epu64(l2,q21,m[9]); h2=_mm512_madd52hi_epu64(h2,q21,m[9]);
 l3=_mm512_madd52lo_epu64(l3,q22,m[8]); h3=_mm512_madd52hi_epu64(h3,q22,m[8]);
 l0=_mm512_madd52lo_epu64(l0,q23,m[7]); h0=_mm512_madd52hi_epu64(h0,q23,m[7]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[6]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 31
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[8],a[23]); h0=_mm512_madd52hi_epu64(h0,a[8],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[9],a[22]); h1=_mm512_madd52hi_epu64(h1,a[9],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[10],a[21]); h2=_mm512_madd52hi_epu64(h2,a[10],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[11],a[20]); h3=_mm512_madd52hi_epu64(h3,a[11],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[12],a[19]); h0=_mm512_madd52hi_epu64(h0,a[12],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[13],a[18]); h1=_mm512_madd52hi_epu64(h1,a[13],a[18]);
 l2=_mm512_madd52lo_epu64(l2,a[14],a[17]); h2=_mm512_madd52hi_epu64(h2,a[14],a[17]);
 l3=_mm512_madd52lo_epu64(l3,a[15],a[16]); h3=_mm512_madd52hi_epu64(h3,a[15],a[16]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q8,m[23]); h0=_mm512_madd52hi_epu64(h0,q8,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q9,m[22]); h1=_mm512_madd52hi_epu64(h1,q9,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q10,m[21]); h2=_mm512_madd52hi_epu64(h2,q10,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q11,m[20]); h3=_mm512_madd52hi_epu64(h3,q11,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q12,m[19]); h0=_mm512_madd52hi_epu64(h0,q12,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q13,m[18]); h1=_mm512_madd52hi_epu64(h1,q13,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q14,m[17]); h2=_mm512_madd52hi_epu64(h2,q14,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q15,m[16]); h3=_mm512_madd52hi_epu64(h3,q15,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q16,m[15]); h0=_mm512_madd52hi_epu64(h0,q16,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q17,m[14]); h1=_mm512_madd52hi_epu64(h1,q17,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q18,m[13]); h2=_mm512_madd52hi_epu64(h2,q18,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q19,m[12]); h3=_mm512_madd52hi_epu64(h3,q19,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q20,m[11]); h0=_mm512_madd52hi_epu64(h0,q20,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q21,m[10]); h1=_mm512_madd52hi_epu64(h1,q21,m[10]);
 l2=_mm512_madd52lo_epu64(l2,q22,m[9]); h2=_mm512_madd52hi_epu64(h2,q22,m[9]);
 l3=_mm512_madd52lo_epu64(l3,q23,m[8]); h3=_mm512_madd52hi_epu64(h3,q23,m[8]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[7]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 32
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[9],a[23]); h0=_mm512_madd52hi_epu64(h0,a[9],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[10],a[22]); h1=_mm512_madd52hi_epu64(h1,a[10],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[11],a[21]); h2=_mm512_madd52hi_epu64(h2,a[11],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[12],a[20]); h3=_mm512_madd52hi_epu64(h3,a[12],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[13],a[19]); h0=_mm512_madd52hi_epu64(h0,a[13],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[14],a[18]); h1=_mm512_madd52hi_epu64(h1,a[14],a[18]);
 l2=_mm512_madd52lo_epu64(l2,a[15],a[17]); h2=_mm512_madd52hi_epu64(h2,a[15],a[17]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[16],a[16]); h0=_mm512_madd52hi_epu64(h0,a[16],a[16]);
 l0=_mm512_madd52lo_epu64(l0,q9,m[23]); h0=_mm512_madd52hi_epu64(h0,q9,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q10,m[22]); h1=_mm512_madd52hi_epu64(h1,q10,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q11,m[21]); h2=_mm512_madd52hi_epu64(h2,q11,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q12,m[20]); h3=_mm512_madd52hi_epu64(h3,q12,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q13,m[19]); h0=_mm512_madd52hi_epu64(h0,q13,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q14,m[18]); h1=_mm512_madd52hi_epu64(h1,q14,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q15,m[17]); h2=_mm512_madd52hi_epu64(h2,q15,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q16,m[16]); h3=_mm512_madd52hi_epu64(h3,q16,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q17,m[15]); h0=_mm512_madd52hi_epu64(h0,q17,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q18,m[14]); h1=_mm512_madd52hi_epu64(h1,q18,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q19,m[13]); h2=_mm512_madd52hi_epu64(h2,q19,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q20,m[12]); h3=_mm512_madd52hi_epu64(h3,q20,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q21,m[11]); h0=_mm512_madd52hi_epu64(h0,q21,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q22,m[10]); h1=_mm512_madd52hi_epu64(h1,q22,m[10]);
 l2=_mm512_madd52lo_epu64(l2,q23,m[9]); h2=_mm512_madd52hi_epu64(h2,q23,m[9]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[8]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 33
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[10],a[23]); h0=_mm512_madd52hi_epu64(h0,a[10],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[11],a[22]); h1=_mm512_madd52hi_epu64(h1,a[11],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[12],a[21]); h2=_mm512_madd52hi_epu64(h2,a[12],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[13],a[20]); h3=_mm512_madd52hi_epu64(h3,a[13],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[14],a[19]); h0=_mm512_madd52hi_epu64(h0,a[14],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[15],a[18]); h1=_mm512_madd52hi_epu64(h1,a[15],a[18]);
 l2=_mm512_madd52lo_epu64(l2,a[16],a[17]); h2=_mm512_madd52hi_epu64(h2,a[16],a[17]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q10,m[23]); h0=_mm512_madd52hi_epu64(h0,q10,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q11,m[22]); h1=_mm512_madd52hi_epu64(h1,q11,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q12,m[21]); h2=_mm512_madd52hi_epu64(h2,q12,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q13,m[20]); h3=_mm512_madd52hi_epu64(h3,q13,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q14,m[19]); h0=_mm512_madd52hi_epu64(h0,q14,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q15,m[18]); h1=_mm512_madd52hi_epu64(h1,q15,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q16,m[17]); h2=_mm512_madd52hi_epu64(h2,q16,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q17,m[16]); h3=_mm512_madd52hi_epu64(h3,q17,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q18,m[15]); h0=_mm512_madd52hi_epu64(h0,q18,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q19,m[14]); h1=_mm512_madd52hi_epu64(h1,q19,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q20,m[13]); h2=_mm512_madd52hi_epu64(h2,q20,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q21,m[12]); h3=_mm512_madd52hi_epu64(h3,q21,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q22,m[11]); h0=_mm512_madd52hi_epu64(h0,q22,m[11]);
 l1=_mm512_madd52lo_epu64(l1,q23,m[10]); h1=_mm512_madd52hi_epu64(h1,q23,m[10]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[9]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 34
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[11],a[23]); h0=_mm512_madd52hi_epu64(h0,a[11],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[12],a[22]); h1=_mm512_madd52hi_epu64(h1,a[12],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[13],a[21]); h2=_mm512_madd52hi_epu64(h2,a[13],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[14],a[20]); h3=_mm512_madd52hi_epu64(h3,a[14],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[15],a[19]); h0=_mm512_madd52hi_epu64(h0,a[15],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[16],a[18]); h1=_mm512_madd52hi_epu64(h1,a[16],a[18]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[17],a[17]); h0=_mm512_madd52hi_epu64(h0,a[17],a[17]);
 l0=_mm512_madd52lo_epu64(l0,q11,m[23]); h0=_mm512_madd52hi_epu64(h0,q11,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q12,m[22]); h1=_mm512_madd52hi_epu64(h1,q12,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q13,m[21]); h2=_mm512_madd52hi_epu64(h2,q13,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q14,m[20]); h3=_mm512_madd52hi_epu64(h3,q14,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q15,m[19]); h0=_mm512_madd52hi_epu64(h0,q15,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q16,m[18]); h1=_mm512_madd52hi_epu64(h1,q16,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q17,m[17]); h2=_mm512_madd52hi_epu64(h2,q17,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q18,m[16]); h3=_mm512_madd52hi_epu64(h3,q18,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q19,m[15]); h0=_mm512_madd52hi_epu64(h0,q19,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q20,m[14]); h1=_mm512_madd52hi_epu64(h1,q20,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q21,m[13]); h2=_mm512_madd52hi_epu64(h2,q21,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q22,m[12]); h3=_mm512_madd52hi_epu64(h3,q22,m[12]);
 l0=_mm512_madd52lo_epu64(l0,q23,m[11]); h0=_mm512_madd52hi_epu64(h0,q23,m[11]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[10]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 35
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[12],a[23]); h0=_mm512_madd52hi_epu64(h0,a[12],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[13],a[22]); h1=_mm512_madd52hi_epu64(h1,a[13],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[14],a[21]); h2=_mm512_madd52hi_epu64(h2,a[14],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[15],a[20]); h3=_mm512_madd52hi_epu64(h3,a[15],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[16],a[19]); h0=_mm512_madd52hi_epu64(h0,a[16],a[19]);
 l1=_mm512_madd52lo_epu64(l1,a[17],a[18]); h1=_mm512_madd52hi_epu64(h1,a[17],a[18]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q12,m[23]); h0=_mm512_madd52hi_epu64(h0,q12,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q13,m[22]); h1=_mm512_madd52hi_epu64(h1,q13,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q14,m[21]); h2=_mm512_madd52hi_epu64(h2,q14,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q15,m[20]); h3=_mm512_madd52hi_epu64(h3,q15,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q16,m[19]); h0=_mm512_madd52hi_epu64(h0,q16,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q17,m[18]); h1=_mm512_madd52hi_epu64(h1,q17,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q18,m[17]); h2=_mm512_madd52hi_epu64(h2,q18,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q19,m[16]); h3=_mm512_madd52hi_epu64(h3,q19,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q20,m[15]); h0=_mm512_madd52hi_epu64(h0,q20,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q21,m[14]); h1=_mm512_madd52hi_epu64(h1,q21,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q22,m[13]); h2=_mm512_madd52hi_epu64(h2,q22,m[13]);
 l3=_mm512_madd52lo_epu64(l3,q23,m[12]); h3=_mm512_madd52hi_epu64(h3,q23,m[12]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[11]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 36
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[13],a[23]); h0=_mm512_madd52hi_epu64(h0,a[13],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[14],a[22]); h1=_mm512_madd52hi_epu64(h1,a[14],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[15],a[21]); h2=_mm512_madd52hi_epu64(h2,a[15],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[16],a[20]); h3=_mm512_madd52hi_epu64(h3,a[16],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[17],a[19]); h0=_mm512_madd52hi_epu64(h0,a[17],a[19]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[18],a[18]); h0=_mm512_madd52hi_epu64(h0,a[18],a[18]);
 l0=_mm512_madd52lo_epu64(l0,q13,m[23]); h0=_mm512_madd52hi_epu64(h0,q13,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q14,m[22]); h1=_mm512_madd52hi_epu64(h1,q14,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q15,m[21]); h2=_mm512_madd52hi_epu64(h2,q15,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q16,m[20]); h3=_mm512_madd52hi_epu64(h3,q16,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q17,m[19]); h0=_mm512_madd52hi_epu64(h0,q17,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q18,m[18]); h1=_mm512_madd52hi_epu64(h1,q18,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q19,m[17]); h2=_mm512_madd52hi_epu64(h2,q19,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q20,m[16]); h3=_mm512_madd52hi_epu64(h3,q20,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q21,m[15]); h0=_mm512_madd52hi_epu64(h0,q21,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q22,m[14]); h1=_mm512_madd52hi_epu64(h1,q22,m[14]);
 l2=_mm512_madd52lo_epu64(l2,q23,m[13]); h2=_mm512_madd52hi_epu64(h2,q23,m[13]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[12]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 37
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[14],a[23]); h0=_mm512_madd52hi_epu64(h0,a[14],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[15],a[22]); h1=_mm512_madd52hi_epu64(h1,a[15],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[16],a[21]); h2=_mm512_madd52hi_epu64(h2,a[16],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[17],a[20]); h3=_mm512_madd52hi_epu64(h3,a[17],a[20]);
 l0=_mm512_madd52lo_epu64(l0,a[18],a[19]); h0=_mm512_madd52hi_epu64(h0,a[18],a[19]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q14,m[23]); h0=_mm512_madd52hi_epu64(h0,q14,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q15,m[22]); h1=_mm512_madd52hi_epu64(h1,q15,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q16,m[21]); h2=_mm512_madd52hi_epu64(h2,q16,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q17,m[20]); h3=_mm512_madd52hi_epu64(h3,q17,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q18,m[19]); h0=_mm512_madd52hi_epu64(h0,q18,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q19,m[18]); h1=_mm512_madd52hi_epu64(h1,q19,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q20,m[17]); h2=_mm512_madd52hi_epu64(h2,q20,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q21,m[16]); h3=_mm512_madd52hi_epu64(h3,q21,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q22,m[15]); h0=_mm512_madd52hi_epu64(h0,q22,m[15]);
 l1=_mm512_madd52lo_epu64(l1,q23,m[14]); h1=_mm512_madd52hi_epu64(h1,q23,m[14]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[13]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 38
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[15],a[23]); h0=_mm512_madd52hi_epu64(h0,a[15],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[16],a[22]); h1=_mm512_madd52hi_epu64(h1,a[16],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[17],a[21]); h2=_mm512_madd52hi_epu64(h2,a[17],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[18],a[20]); h3=_mm512_madd52hi_epu64(h3,a[18],a[20]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[19],a[19]); h0=_mm512_madd52hi_epu64(h0,a[19],a[19]);
 l0=_mm512_madd52lo_epu64(l0,q15,m[23]); h0=_mm512_madd52hi_epu64(h0,q15,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q16,m[22]); h1=_mm512_madd52hi_epu64(h1,q16,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q17,m[21]); h2=_mm512_madd52hi_epu64(h2,q17,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q18,m[20]); h3=_mm512_madd52hi_epu64(h3,q18,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q19,m[19]); h0=_mm512_madd52hi_epu64(h0,q19,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q20,m[18]); h1=_mm512_madd52hi_epu64(h1,q20,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q21,m[17]); h2=_mm512_madd52hi_epu64(h2,q21,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q22,m[16]); h3=_mm512_madd52hi_epu64(h3,q22,m[16]);
 l0=_mm512_madd52lo_epu64(l0,q23,m[15]); h0=_mm512_madd52hi_epu64(h0,q23,m[15]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[14]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 39
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[16],a[23]); h0=_mm512_madd52hi_epu64(h0,a[16],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[17],a[22]); h1=_mm512_madd52hi_epu64(h1,a[17],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[18],a[21]); h2=_mm512_madd52hi_epu64(h2,a[18],a[21]);
 l3=_mm512_madd52lo_epu64(l3,a[19],a[20]); h3=_mm512_madd52hi_epu64(h3,a[19],a[20]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q16,m[23]); h0=_mm512_madd52hi_epu64(h0,q16,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q17,m[22]); h1=_mm512_madd52hi_epu64(h1,q17,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q18,m[21]); h2=_mm512_madd52hi_epu64(h2,q18,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q19,m[20]); h3=_mm512_madd52hi_epu64(h3,q19,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q20,m[19]); h0=_mm512_madd52hi_epu64(h0,q20,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q21,m[18]); h1=_mm512_madd52hi_epu64(h1,q21,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q22,m[17]); h2=_mm512_madd52hi_epu64(h2,q22,m[17]);
 l3=_mm512_madd52lo_epu64(l3,q23,m[16]); h3=_mm512_madd52hi_epu64(h3,q23,m[16]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[15]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 40
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[17],a[23]); h0=_mm512_madd52hi_epu64(h0,a[17],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[18],a[22]); h1=_mm512_madd52hi_epu64(h1,a[18],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[19],a[21]); h2=_mm512_madd52hi_epu64(h2,a[19],a[21]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[20],a[20]); h0=_mm512_madd52hi_epu64(h0,a[20],a[20]);
 l0=_mm512_madd52lo_epu64(l0,q17,m[23]); h0=_mm512_madd52hi_epu64(h0,q17,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q18,m[22]); h1=_mm512_madd52hi_epu64(h1,q18,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q19,m[21]); h2=_mm512_madd52hi_epu64(h2,q19,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q20,m[20]); h3=_mm512_madd52hi_epu64(h3,q20,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q21,m[19]); h0=_mm512_madd52hi_epu64(h0,q21,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q22,m[18]); h1=_mm512_madd52hi_epu64(h1,q22,m[18]);
 l2=_mm512_madd52lo_epu64(l2,q23,m[17]); h2=_mm512_madd52hi_epu64(h2,q23,m[17]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[16]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 41
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[18],a[23]); h0=_mm512_madd52hi_epu64(h0,a[18],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[19],a[22]); h1=_mm512_madd52hi_epu64(h1,a[19],a[22]);
 l2=_mm512_madd52lo_epu64(l2,a[20],a[21]); h2=_mm512_madd52hi_epu64(h2,a[20],a[21]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q18,m[23]); h0=_mm512_madd52hi_epu64(h0,q18,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q19,m[22]); h1=_mm512_madd52hi_epu64(h1,q19,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q20,m[21]); h2=_mm512_madd52hi_epu64(h2,q20,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q21,m[20]); h3=_mm512_madd52hi_epu64(h3,q21,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q22,m[19]); h0=_mm512_madd52hi_epu64(h0,q22,m[19]);
 l1=_mm512_madd52lo_epu64(l1,q23,m[18]); h1=_mm512_madd52hi_epu64(h1,q23,m[18]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[17]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 42
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[19],a[23]); h0=_mm512_madd52hi_epu64(h0,a[19],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[20],a[22]); h1=_mm512_madd52hi_epu64(h1,a[20],a[22]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[21],a[21]); h0=_mm512_madd52hi_epu64(h0,a[21],a[21]);
 l0=_mm512_madd52lo_epu64(l0,q19,m[23]); h0=_mm512_madd52hi_epu64(h0,q19,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q20,m[22]); h1=_mm512_madd52hi_epu64(h1,q20,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q21,m[21]); h2=_mm512_madd52hi_epu64(h2,q21,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q22,m[20]); h3=_mm512_madd52hi_epu64(h3,q22,m[20]);
 l0=_mm512_madd52lo_epu64(l0,q23,m[19]); h0=_mm512_madd52hi_epu64(h0,q23,m[19]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[18]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 43
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[20],a[23]); h0=_mm512_madd52hi_epu64(h0,a[20],a[23]);
 l1=_mm512_madd52lo_epu64(l1,a[21],a[22]); h1=_mm512_madd52hi_epu64(h1,a[21],a[22]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q20,m[23]); h0=_mm512_madd52hi_epu64(h0,q20,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q21,m[22]); h1=_mm512_madd52hi_epu64(h1,q21,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q22,m[21]); h2=_mm512_madd52hi_epu64(h2,q22,m[21]);
 l3=_mm512_madd52lo_epu64(l3,q23,m[20]); h3=_mm512_madd52hi_epu64(h3,q23,m[20]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[19]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 44
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[21],a[23]); h0=_mm512_madd52hi_epu64(h0,a[21],a[23]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[22],a[22]); h0=_mm512_madd52hi_epu64(h0,a[22],a[22]);
 l0=_mm512_madd52lo_epu64(l0,q21,m[23]); h0=_mm512_madd52hi_epu64(h0,q21,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q22,m[22]); h1=_mm512_madd52hi_epu64(h1,q22,m[22]);
 l2=_mm512_madd52lo_epu64(l2,q23,m[21]); h2=_mm512_madd52hi_epu64(h2,q23,m[21]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[20]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 45
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_madd52lo_epu64(l0,a[22],a[23]); h0=_mm512_madd52hi_epu64(h0,a[22],a[23]);
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,q22,m[23]); h0=_mm512_madd52hi_epu64(h0,q22,m[23]);
 l1=_mm512_madd52lo_epu64(l1,q23,m[22]); h1=_mm512_madd52hi_epu64(h1,q23,m[22]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[21]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 46
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 l0=_mm512_madd52lo_epu64(l0,a[23],a[23]); h0=_mm512_madd52hi_epu64(h0,a[23],a[23]);
 l0=_mm512_madd52lo_epu64(l0,q23,m[23]); h0=_mm512_madd52hi_epu64(h0,q23,m[23]);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[22]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 // Radix coefficient 47
 {
 auto l0=z,l1=z,l2=z,l3=z,h0=z,h1=z,h2=z,h3=z;
 l0=_mm512_slli_epi64(l0,1); h0=_mm512_slli_epi64(h0,1);
 l1=_mm512_slli_epi64(l1,1); h1=_mm512_slli_epi64(h1,1);
 l2=_mm512_slli_epi64(l2,1); h2=_mm512_slli_epi64(h2,1);
 l3=_mm512_slli_epi64(l3,1); h3=_mm512_slli_epi64(h3,1);
 auto lo=_mm512_add_epi64(carry,_mm512_add_epi64(_mm512_add_epi64(l0,l1),_mm512_add_epi64(l2,l3)));
 auto hi=_mm512_add_epi64(_mm512_add_epi64(h0,h1),_mm512_add_epi64(h2,h3));
 a[23]=_mm512_and_si512(lo,mask);
 carry=_mm512_add_epi64(hi,_mm512_srli_epi64(lo,52));
 }
 if constexpr(!Lazy)reduce_once<24>(a,m,carry);
}
