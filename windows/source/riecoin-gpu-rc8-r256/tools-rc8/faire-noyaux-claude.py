# Fabrique les noyaux de test "largeur exacte" de Claude pour N mots de 32 bits, a partir du noyau 36 mots
# (claude36/claude36-kernel.cu) et du generateur d'arithmetique gen-sos.py.
# Le noyau N mots accepte les nombres de 32N-4 bits au plus (regle de marge de Codex : fenetre de 3 bits jusqu'a
# 32N-16, 2 bits jusqu'a 32N-8, 1 bit jusqu'a 32N-4) : 38 mots -> 1212 bits, 40 mots -> 1276 bits.
# Usage : python faire-noyaux-claude.py <dossier r256-occ> 38 40
import os, subprocess, sys

d = sys.argv[1]
ici = os.path.dirname(os.path.abspath(__file__))
modele = open(os.path.join(d, 'claude36', 'claude36-kernel.cu'), encoding='utf-8', newline='').read()
controle = ('  if (candidates[instance]._limbs[36] != 0u || candidates[instance]._limbs[37] != 0u ||\n'
            '      candidates[instance]._limbs[38] != 0u || candidates[instance]._limbs[39] != 0u)\n'
            '    asm volatile("trap;");\n')
assert modele.count(controle) == 1 and modele.count('kWords = 36u') == 1 and modele.count('kMaximumInputBits = 1148u') == 1
entete_fin = modele.index('#include "claude36-general.cuh"')
for N in map(int, sys.argv[2:]):
    assert N % 2 == 0 and 36 < N <= 40
    sortie = os.path.join(d, 'claude%d' % N)
    os.makedirs(sortie, exist_ok=True)
    subprocess.check_call([sys.executable, os.path.join(ici, 'gen-sos.py'), 'ecrire', str(N), d, sortie])
    maxi = 32 * N - 4
    t = modele[entete_fin:]
    t = t.replace(controle,
                  '  for (std::uint32_t word = kWords; word < 40u; ++word)\n'
                  '    if (candidates[instance]._limbs[word] != 0u) asm volatile("trap;");\n')
    t = t.replace('kWords = 36u', 'kWords = %du' % N).replace('kMaximumInputBits = 1148u', 'kMaximumInputBits = %du' % maxi)
    t = t.replace('claude36', 'claude%d' % N).replace('Claude36', 'Claude%d' % N).replace('36 mots', '%d mots' % N)
    assert '36' not in t.replace('0x36', ''), [l for l in t.split('\n') if '36' in l][:3]
    entete = ('// Claude, 10 decembre 2026 : test de primalite sur %d mots (base 2^%d), derive du noyau 36 mots par\n'
              '// outils/faire-noyaux-claude.py. Ne pas modifier a la main.\n'
              '// Meme algorithme que r294-sos.cu de Codex : Fermat base 2 par fenetres decalees, Montgomery SoS, verdict Euler-Jacobi.\n'
              '// Valable pour des modules de %d bits au plus : fenetre de 3 bits jusqu\'a %d, 2 bits jusqu\'a %d, 1 bit jusqu\'a %d ;\n'
              '// au-dela le noyau s\'arrete (trap), il ne rend jamais un verdict invente.\n'
              '// Arithmetique : claude%d-*.cuh, generes par outils/gen-sos.py.\n') % (N, 32 * N, maxi, 32 * N - 16, 32 * N - 8, maxi, N)
    p = os.path.join(sortie, 'claude%d-kernel.cu' % N)
    open(p, 'w', encoding='utf-8', newline='').write(entete + t)
    print('ecrit', p, len(t.split('\n')), 'lignes ; plafond', maxi, 'bits')
