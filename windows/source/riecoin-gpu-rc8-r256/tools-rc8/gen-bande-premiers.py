# Fabrique une bande de nombres premiers pour la passe profonde : tous les premiers p avec bas < p <= haut,
# ecrits comme p - bas en entiers 32 bits (meme format que les fichiers delta4b-band-*.u32 de Codex).
# Crible segmente sur les impairs, avec numpy. Verification integree : le nombre de premiers est affiche
# (a comparer a la valeur connue de pi(haut) - pi(bas)).
# Usage : python -I gen-bande-premiers.py <bas> <haut> <fichier.u32>        (haut - bas <= 4 294 967 295)
import sys, math, time
import numpy as np

bas = int(sys.argv[1]); haut = int(sys.argv[2]); sortie = sys.argv[3]
if haut - bas > 0xFFFFFFFF or bas < 3 or haut <= bas:
    raise SystemExit('bornes invalides')
t0 = time.time()
racine = math.isqrt(haut) + 1
petit = np.ones(racine + 1, dtype=np.bool_); petit[:2] = False
for i in range(2, math.isqrt(racine) + 1):
    if petit[i]:
        petit[i * i::i] = False
base = np.nonzero(petit)[0][1:].astype(np.int64)      # premiers impairs jusqu'a racine(haut)
SEG = 1 << 24                                          # impairs par segment
debut = bas + 1 if bas % 2 == 0 else bas + 2           # premier impair > bas
total = 0
with open(sortie, 'wb') as f:
    n = debut
    while n <= haut:
        fin = min(n + 2 * SEG - 2, haut if haut % 2 else haut - 1)   # dernier impair du segment
        taille = (fin - n) // 2 + 1
        crible = np.ones(taille, dtype=np.bool_)
        for p in base:
            p = int(p)
            if p * p > fin:
                break
            premier = max(p * p, ((n + p - 1) // p) * p)
            if premier % 2 == 0:
                premier += p
            if premier > fin:
                continue
            crible[(premier - n) // 2::p] = False
        idx = np.nonzero(crible)[0].astype(np.int64)
        valeurs = (n - bas) + 2 * idx
        valeurs.astype('<u4').tofile(f)
        total += idx.size
        n = fin + 2
print('bande ]%d, %d] : %d premiers, %.1f s, fichier %s' % (bas, haut, total, time.time() - t0, sortie))
if len(sys.argv) > 4:
    # Controle : le fichier produit doit etre le debut exact d'une bande de reference (meme bas), par exemple une bande de Codex.
    a = np.fromfile(sortie, dtype='<u4')
    b = np.fromfile(sys.argv[4], dtype='<u4', count=a.size)
    print('controle contre %s : %d valeurs comparees, identiques = %s' % (sys.argv[4], a.size, bool(a.size == b.size and np.array_equal(a, b))))
