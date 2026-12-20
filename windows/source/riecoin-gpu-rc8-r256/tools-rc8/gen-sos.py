# Regenere l'assembleur SoS Montgomery de Codex (r289-square-sos.cuh, r289-general-sos.cuh) pour N mots de 32 bits.
# Preuve du generateur : pour N=38 la sortie doit etre identique, ligne a ligne, au corps asm des fichiers d'origine.
# Usage :
#   python gen-sos.py verifier <dossier r256-occ>        compare N=38 aux deux fichiers d'origine
#   python gen-sos.py ecrire <N> <fichier.cuh>           ecrit les deux noyaux pour N mots (N pair)
import sys

def L(s):
    return '"' + s + '\\n\\t"'

def champ(position, N):
    bit = 2 * (position - N)
    return bit // 32, bit % 32

def reduction(N, o):
    # o : liste de lignes ; operandes : n = %3N.., np0 = %4N
    n0 = 3 * N; np = 4 * N
    for r in range(N):
        pair = (r % 2 == 0)
        cur = ('E%d' % r) if pair else ('O%d' % (r - 1))
        o.append(L('mul.lo.u32 M, %s, %%%d; add.cc.u32 C, C, 0xffffffff;' % (cur, np)))
        # mots impairs de n, retenue d'entree = C
        for j in range(1, N, 2):
            p = r + j
            if pair:
                lo, hi = 'O%d' % (p - 1), 'O%d' % p
            else:
                lo, hi = 'E%d' % p, 'E%d' % (p + 1)
            o.append(L('madc.lo.cc.u32 %s, %%%d, M, %s; madc.hi.cc.u32 %s, %%%d, M, %s;' % (lo, n0 + j, lo, hi, n0 + j, hi)))
        if pair:
            t = 'O%d' % (r + N); pos = r + N + 2
        else:
            t = 'E%d' % (r + N + 1); pos = r + N + 2
        h, s = champ(pos, N)
        o.append(L('addc.cc.u32 %s, %s, 0; addc.u32 C, 0, 0; shl.b32 C, C, %d; add.u32 H%d, H%d, C;' % (t, t, s, h, h)))
        # mots pairs de n, chaine neuve
        premier = True
        for j in range(0, N, 2):
            p = r + j
            if pair:
                lo, hi = 'E%d' % p, 'E%d' % (p + 1)
            else:
                lo, hi = 'O%d' % (p - 1), 'O%d' % p
            op = 'mad.lo.cc.u32' if premier else 'madc.lo.cc.u32'
            premier = False
            o.append(L('%s %s, %%%d, M, %s; madc.hi.cc.u32 %s, %%%d, M, %s;' % (op, lo, n0 + j, lo, hi, n0 + j, hi)))
        if pair:
            t = 'E%d' % (r + N); pos = r + N + 1
            suiv, haut = 'O%d' % r, 'E%d' % (r + 1)
        else:
            t = 'O%d' % (r + N - 1); pos = r + N + 1
            suiv, haut = 'E%d' % (r + 1), 'O%d' % r
        h, s = champ(pos, N)
        o.append(L('addc.cc.u32 %s, %s, 0; addc.u32 C, 0, 0; shl.b32 C, C, %d; add.u32 H%d, H%d, C; add.cc.u32 %s, %s, %s; addc.u32 C, 0, 0;'
                   % (t, t, s, h, h, suiv, suiv, haut)))

def final(N, o):
    n0 = 3 * N
    o.append(L('mov.b32 V0, E%d; add.cc.u32 C, C, 0xffffffff;' % N))
    for k in range(1, N):
        o.append(L('addc.cc.u32 V%d, E%d, O%d;' % (k, N + k, N + k - 1)))
    o.append(L('addc.u32 E%d, E%d, 0;' % (2 * N, 2 * N)))
    for i in range(N + 1):
        bit = 2 * i
        if i == 0:
            o.append(L('bfe.u32 C, H%d, %d, 2; add.cc.u32 V0, V0, C;' % (bit // 32, bit % 32)))
        elif i < N:
            o.append(L('bfe.u32 C, H%d, %d, 2; addc.cc.u32 V%d, V%d, C;' % (bit // 32, bit % 32, i, i)))
        else:
            o.append(L('bfe.u32 C, H%d, %d, 2; addc.u32 E%d, E%d, C;' % (bit // 32, bit % 32, 2 * N, 2 * N)))
    for k in range(N):
        op = 'sub.cc.u32' if k == 0 else 'subc.cc.u32'
        o.append(L('%s E%d, V%d, %%%d;' % (op, N + k, k, n0 + k)))
    o.append(L('subc.u32 E%d, E%d, 0; setp.eq.u32 T, E%d, 0;' % (2 * N, 2 * N, 2 * N)))
    for k in range(N):
        o.append(L('selp.b32 %%%d, E%d, V%d, T;' % (k, N + k, k)))
    o.append(L('}'))
    o.append(': ' + ','.join('"=r"(out[%d])' % k for k in range(N)))
    o.append(': ' + ','.join(['"r"(a[%d])' % k for k in range(N)] + ['"r"(b[%d])' % k for k in range(N)]
                             + ['"r"(n[%d])' % k for k in range(N)]) + ', "r"(np0));')

def entete(N, o):
    nh = (2 * (N + 2) + 31) // 32
    o.append(L('{ .reg .b32 E<%d>, O<%d>, V<%d>, C, M; .reg .pred T; .reg .b32 H<%d>; ' % (2 * N + 1, 2 * N, N, nh)
               + ' '.join('mov.b32 H%d, 0;' % i for i in range(nh))))
    for k in range(2 * N + 1):
        o.append(L('mov.b32 E%d, 0;' % k))
    for k in range(2 * N):
        o.append(L('mov.b32 O%d, 0;' % k))
    o.append(L('mov.b32 C, 0;'))

def carre(N):
    o = []
    entete(N, o)
    a0 = N
    for i in range(N - 1):
        for parite in (0, 1):   # 0 : i+j pair -> E ; 1 : i+j impair -> O
            js = [j for j in range(i + 1, N) if (i + j) % 2 == parite]
            if not js:
                continue
            premier = True
            for j in js:
                p = i + j
                if parite == 0:
                    lo, hi = 'E%d' % p, 'E%d' % (p + 1)
                else:
                    lo, hi = 'O%d' % (p - 1), 'O%d' % p
                op = 'mad.lo.cc.u32' if premier else 'madc.lo.cc.u32'
                premier = False
                o.append(L('%s %s, %%%d, %%%d, %s; madc.hi.cc.u32 %s, %%%d, %%%d, %s;' % (op, lo, a0 + i, a0 + j, lo, hi, a0 + i, a0 + j, hi)))
            p = i + js[-1]
            t = ('E%d' % (p + 2)) if parite == 0 else ('O%d' % (p + 1))
            o.append(L('addc.u32 %s, %s, 0;' % (t, t)))
    o.append(L('add.cc.u32 E0, E0, E0;'))
    for k in range(1, 2 * N + 1):
        o.append(L('addc.cc.u32 E%d, E%d, E%d;' % (k, k, k)))
    o.append(L('add.cc.u32 O0, O0, O0;'))
    for k in range(1, 2 * N):
        o.append(L('addc.cc.u32 O%d, O%d, O%d;' % (k, k, k)))
    for i in range(N):
        op = 'mad.lo.cc.u32' if i == 0 else 'madc.lo.cc.u32'
        o.append(L('%s E%d, %%%d, %%%d, E%d; madc.hi.cc.u32 E%d, %%%d, %%%d, E%d;' % (op, 2 * i, a0 + i, a0 + i, 2 * i, 2 * i + 1, a0 + i, a0 + i, 2 * i + 1)))
    o.append(L('addc.u32 E%d, E%d, 0;' % (2 * N, 2 * N)))
    reduction(N, o)
    final(N, o)
    return o

def general(N):
    o = []
    nh = (2 * (N + 2) + 31) // 32
    o.append(L('{ .reg .b32 E<%d>, O<%d>, V<%d>, C, M; .reg .pred T; .reg .b32 H<%d>; ' % (2 * N + 1, 2 * N, N, nh)
               + ' '.join('mov.b32 H%d, 0;' % i for i in range(nh))))
    for k in range(N, 2 * N + 1):
        o.append(L('mov.b32 E%d, 0;' % k))
    for k in range(N, 2 * N):
        o.append(L('mov.b32 O%d, 0;' % k))
    o.append(L('mov.b32 C, 0;'))
    a0 = N; b0 = 2 * N
    for j in range(1, N, 2):
        o.append(L('mul.lo.u32 O%d, %%%d, %%%d; mul.hi.u32 O%d, %%%d, %%%d;' % (j - 1, a0 + j, b0, j, a0 + j, b0)))
    for j in range(0, N, 2):
        o.append(L('mul.lo.u32 E%d, %%%d, %%%d; mul.hi.u32 E%d, %%%d, %%%d;' % (j, a0 + j, b0, j + 1, a0 + j, b0)))
    for i in range(1, N):
        for depart in (1, 0):
            premier = True
            for j in range(depart, N, 2):
                p = i + j
                if p % 2 == 0:
                    lo, hi = 'E%d' % p, 'E%d' % (p + 1)
                else:
                    lo, hi = 'O%d' % (p - 1), 'O%d' % p
                op = 'mad.lo.cc.u32' if premier else 'madc.lo.cc.u32'
                premier = False
                o.append(L('%s %s, %%%d, %%%d, %s; madc.hi.cc.u32 %s, %%%d, %%%d, %s;' % (op, lo, a0 + j, b0 + i, lo, hi, a0 + j, b0 + i, hi)))
            t = ('E%d' % (p + 2)) if p % 2 == 0 else ('O%d' % (p + 1))
            o.append(L('addc.u32 %s, 0, 0;' % t))
    reduction(N, o)
    final(N, o)
    return o

def corps_origine(chemin):
    lignes = open(chemin, encoding='utf-8', errors='replace').read().split('\n')
    d = next(i for i, l in enumerate(lignes) if l.startswith('"{ .reg'))
    f = next(i for i, l in enumerate(lignes) if l.startswith(': "r"(a[0])'))
    return lignes[d:f + 1]

def comparer(nom, genere, origine):
    n = min(len(genere), len(origine))
    ecarts = [i for i in range(n) if genere[i] != origine[i]]
    print('%s : genere %d lignes, origine %d lignes, lignes differentes %d' % (nom, len(genere), len(origine), len(ecarts)))
    for i in ecarts[:6]:
        print('  ligne %d du corps' % (i + 1)); print('    genere  : ' + genere[i][:170]); print('    origine : ' + origine[i][:170])
    return not ecarts and len(genere) == len(origine)

if __name__ == '__main__':
    if sys.argv[1] == 'verifier':
        d = sys.argv[2]
        ok = comparer('carre', carre(38), corps_origine(d + '/r289-square-sos.cuh'))
        ok2 = comparer('general', general(38), corps_origine(d + '/r289-general-sos.cuh'))
        print('IDENTIQUE' if (ok and ok2) else 'DIFFERENT')
    elif sys.argv[1] == 'ecrire':
        # python gen-sos.py ecrire <N> <dossier r256-occ> <dossier de sortie>
        N = int(sys.argv[2]); d = sys.argv[3]; sortie = sys.argv[4]
        if N % 2 or N < 4:
            raise SystemExit('N doit etre pair')
        origine = open(d + '/r289-square-sos.cuh', encoding='utf-8', errors='replace').read().split('\n')
        a = next(i for i, l in enumerate(origine) if l.startswith('/*'))
        b = next(i for i, l in enumerate(origine) if l.startswith('*/'))
        licence = origine[a:b + 1]
        for nom, corps, espace in (('square', carre(N), 'claude%d_square' % N), ('general', general(N), 'claude%d_general' % N)):
            t = ['// Genere par outils/gen-sos.py (Claude) : meme ordonnancement SoS que r289-%s-sos.cuh de Codex, pour %d mots de 32 bits.' % (nom, N),
                 '// Preuve du generateur : pour N=38 il redonne le fichier de Codex a l identique. Ne pas modifier a la main.',
                 '#pragma once'] + licence + [
                 '#include <cstdint>',
                 'namespace %s {' % espace,
                 'struct Sos {',
                 '__device__ __forceinline__ static void multiply(uint32_t*out,const uint32_t*a,const uint32_t*b,const uint32_t*n,uint32_t np0) {',
                 '#if defined(__CUDA_ARCH__)',
                 'asm volatile('] + corps + ['#endif', '}', '};', '}', '']
            chemin = '%s/claude%d-%s.cuh' % (sortie, N, nom)
            open(chemin, 'w', encoding='utf-8', newline='\n').write('\n'.join(t))
            print('ecrit', chemin, len(t), 'lignes')
