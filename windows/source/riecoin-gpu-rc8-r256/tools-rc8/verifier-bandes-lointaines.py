# Verification de logique (pas de vitesse) de claude_deep_far.cuh : l'arithmetique de preparation (Montgomery 64 bits),
# rejouee ici operation par operation avec des entiers tronques a 64 bits, donne bien
#   inverse = P^-1 mod p   et   racine = -(A + O x inverse) mod p,   avec B = A x P + O,
# et la racine verifie B + racine x P = 0 (mod p), ce que controle le noyau de verification.
# Usage : python verifier-bandes-lointaines.py [nombre de tirages]
import random, sys
M = (1 << 64) - 1
OFFSET = 114023297140211
def neginv(p):
    x = p
    for _ in range(5): x = (x * ((2 - p * x) & M)) & M
    return (-x) & M
def mul(a, b, p, ninv):
    t = a * b; lo = t & M; hi = t >> 64
    m = (lo * ninv) & M
    r = hi + ((m * p) >> 64) + (1 if lo else 0)
    assert r <= M
    return r - p if r >= p else r
def words(w, p, ninv, c96):
    r = 0
    for x in reversed(w):
        r = mul(r, c96, p, ninv) + x
        if r >= p: r -= p
    return r
def split32(n):
    out = []
    while n: out.append(n & 0xFFFFFFFF); n >>= 32
    return out or [0]
def est_premier(n):
    if n % 2 == 0: return False
    d = n - 1; s = 0
    while d % 2 == 0: d //= 2; s += 1
    for a in (2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37):
        x = pow(a, d, n)
        if x in (1, n - 1): continue
        for _ in range(s - 1):
            x = x * x % n
            if x == n - 1: break
        else: return False
    return True
random.seed(7)
n = int(sys.argv[1]) if len(sys.argv) > 1 else 3000
P = 1
q = 2; k = 0
while k < 110:
    if all(q % d for d in range(2, int(q ** 0.5) + 1)): P *= q; k += 1
    q += 1
bad = 0; fait = 0
while fait < n:
    p = random.randrange(8000000001, 1 << 40) | 1
    if not est_premier(p): continue
    fait += 1
    A = random.getrandbits(310); B = A * P + OFFSET
    ninv = neginv(p)
    assert (p * ninv) & M == M
    c96 = (M % p + 1) % p
    for _ in range(32):
        c96 += c96
        if c96 >= p: c96 -= p
    r2 = mul(c96, c96, p, ninv)
    pm = words(split32(P), p, ninv, c96)
    iv = pow(pm, -1, p)
    am = words(split32(A), p, ninv, c96)
    om = OFFSET % p
    x = mul(mul(om, iv, p, ninv), r2, p, ninv) + am
    if x >= p: x -= p
    root = p - x if x else 0
    ok = pm == P % p and am == A % p and c96 == pow(2, 96, p) and r2 == pow(2, 128, p) and (B + root * P) % p == 0
    step = lambda m: (2 if m in (1, 3, 6) else 4 if m in (2, 4) else 6) * iv % p
    r = root
    for m, o in enumerate((0, 2, 6, 8, 12, 18, 20)):
        if m: r = (r - step(m)) % p
        ok = ok and (B + o + r * P) % p == 0
    if not ok: bad += 1
print('premiers tires : %d (de 8 milliards a 2^40) ; en desaccord : %d' % (fait, bad))
