# Verification de logique (pas de vitesse) : les frappes rangees par la passe "longues bandes" (claude_deep_epoch.cuh)
# sont exactement celles que r212::strike de Codex produit front par front, pour les memes (premier, inverse, racine).
# Usage : python verifier-longues-bandes.py [nombre de premiers tires au hasard]
import random, sys
SPAN = 1 << 28
K = 8
def nxt(root, iv, p, m):
    step = (iv + iv) % p
    if m in (2, 4): step = (step + step) % p
    elif m == 5: step = (step + (step + step) % p) % p
    return root - step if root >= step else root + p - step
def strike_codex(root0, iv, p, fronts):
    # phases[i] relatif a l'origine du front ; a chaque front : frappes root<span, puis phase = subtract(root, span, p)
    out = []
    phase = root0
    for f in range(fronts):
        root = phase
        phase = phase - SPAN if phase >= SPAN else phase + p - SPAN
        for m in range(7):
            if m: root = nxt(root, iv, p, m)
            if root < SPAN: out.append((f, root))
    return sorted(out)
def epoque_claude(root0, iv, p, fronts, origine_epoque_rel):
    # rel = racine relative au debut de l'epoque ; toutes les frappes hit<span total, rangees par front
    out = []
    rel = (root0 - origine_epoque_rel) % p
    total = fronts * SPAN
    root = rel
    for m in range(7):
        if m: root = nxt(root, iv, p, m)
        h = root
        while h < total:
            out.append((h >> 28, h & (SPAN - 1)))
            h += p
    return sorted(out)
random.seed(1)
n = int(sys.argv[1]) if len(sys.argv) > 1 else 20000
bad = 0; hits = 0
for _ in range(n):
    p = random.randrange(1000000001, 8000000000) | 1
    iv = random.randrange(1, p); root0 = random.randrange(p)
    a = strike_codex(root0, iv, p, 2 * K)
    b = epoque_claude(root0, iv, p, K, 0)
    c = [(f + K, x) for f, x in epoque_claude(root0, iv, p, K, K * SPAN)]
    hits += len(a)
    if a != sorted(b + c): bad += 1
print('premiers tires : %d ; frappes comparees : %d ; premiers en desaccord : %d' % (n, hits, bad))
