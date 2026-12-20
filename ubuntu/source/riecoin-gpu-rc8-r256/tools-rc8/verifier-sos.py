# Verification d'exactitude (pas de vitesse) : interprete l'assembleur SoS genere par gen-sos.py et compare
# a*b*R^-1 mod n au calcul exact, sur des entrees aleatoires, y compris les entrees "paresseuses" (a,b < n*2^7).
# Usage : python verifier-sos.py <N> <bits du module> <nombre d'essais> [decalage maximal, 7 par defaut]
import sys, random, re
sys.path.insert(0, '.')
gen = __import__('gen-sos')
M32 = 0xffffffff

def executer(corps, N, a, b, n, np0):
    reg = {}
    ent = {}
    for k in range(N):
        ent[N + k] = a[k]; ent[2 * N + k] = b[k]; ent[3 * N + k] = n[k]
    ent[4 * N] = np0
    out = [None] * N
    cf = 0
    def val(x):
        x = x.strip()
        if x.startswith('%'):
            return ent[int(x[1:])]
        if x.startswith('0x'):
            return int(x, 16)
        if x.isdigit():
            return int(x)
        return reg[x]
    def ecr(d, v):
        d = d.strip()
        if d.startswith('%'):
            out[int(d[1:])] = v & M32
        else:
            reg[d] = v & M32
    for ligne in corps:
        if not ligne.startswith('"'):
            continue
        texte = ligne[1:ligne.rindex(chr(92) + 'n' + chr(92) + 't"')]
        if texte.startswith('{'):
            texte = texte.split(';', 3)[3]   # apres les trois declarations .reg
        if texte.strip() == '}':
            continue
        for ins in texte.split(';'):
            ins = ins.strip()
            if not ins:
                continue
            op, reste = ins.split(' ', 1)
            x = [t.strip() for t in reste.split(',')]
            if op == 'mov.b32':
                ecr(x[0], val(x[1]))
            elif op in ('mad.lo.cc.u32', 'madc.lo.cc.u32', 'madc.hi.cc.u32'):
                p = val(x[1]) * val(x[2])
                part = (p >> 32) if '.hi.' in op else (p & M32)
                s = part + val(x[3]) + (cf if op.startswith('madc') else 0)
                cf = s >> 32; ecr(x[0], s)
            elif op == 'mul.lo.u32':
                ecr(x[0], val(x[1]) * val(x[2]))
            elif op == 'mul.hi.u32':
                ecr(x[0], (val(x[1]) * val(x[2])) >> 32)
            elif op == 'add.cc.u32':
                s = val(x[1]) + val(x[2]); cf = s >> 32; ecr(x[0], s)
            elif op == 'addc.cc.u32':
                s = val(x[1]) + val(x[2]) + cf; cf = s >> 32; ecr(x[0], s)
            elif op == 'addc.u32':
                ecr(x[0], val(x[1]) + val(x[2]) + cf)
            elif op == 'add.u32':
                ecr(x[0], val(x[1]) + val(x[2]))
            elif op == 'shl.b32':
                ecr(x[0], val(x[1]) << val(x[2]))
            elif op == 'bfe.u32':
                ecr(x[0], (val(x[1]) >> val(x[2])) & ((1 << val(x[3])) - 1))
            elif op == 'sub.cc.u32':
                s = val(x[1]) - val(x[2]); cf = 1 if s < 0 else 0; ecr(x[0], s)
            elif op == 'subc.cc.u32':
                s = val(x[1]) - val(x[2]) - cf; cf = 1 if s < 0 else 0; ecr(x[0], s)
            elif op == 'subc.u32':
                ecr(x[0], val(x[1]) - val(x[2]) - cf)
            elif op == 'setp.eq.u32':
                reg[x[0]] = 1 if val(x[1]) == val(x[2]) else 0
            elif op == 'selp.b32':
                ecr(x[0], val(x[1]) if reg[x[3]] else val(x[2]))
            else:
                raise SystemExit('instruction inconnue : ' + ins)
    return out

def mots(v, N):
    return [(v >> (32 * k)) & M32 for k in range(N)]

N = int(sys.argv[1]); bits = int(sys.argv[2]); essais = int(sys.argv[3])
decalage = int(sys.argv[4]) if len(sys.argv) > 4 else 7   # entrees paresseuses < n*2^decalage (fenetre w : decalage = 2^w - 1)
R = 1 << (32 * N)
random.seed(20261210)
ok = [0, 0]; total = 0
corps = (gen.general(N), gen.carre(N))
for e in range(essais):
    n = random.getrandbits(bits) | (1 << (bits - 1)) | 1
    np0 = (-pow(n, -1, 1 << 32)) & M32
    Rinv = pow(R, -1, n)
    borne = min(n << decalage, R)
    for cas in range(3):
        if cas == 0:
            a = random.randrange(n); b = random.randrange(n)
        elif cas == 1:
            a = random.randrange(borne); b = random.randrange(borne)
        else:
            a = borne - 1 - random.randrange(4); b = borne - 1 - random.randrange(4)
        total += 1
        r = executer(corps[0], N, mots(a, N), mots(b, N), mots(n, N), np0)
        if sum(w << (32 * k) for k, w in enumerate(r)) == (a * b * Rinv) % n:
            ok[0] += 1
        r = executer(corps[1], N, mots(a, N), mots(a, N), mots(n, N), np0)
        if sum(w << (32 * k) for k, w in enumerate(r)) == (a * a * Rinv) % n:
            ok[1] += 1
print('N=%d mots, module de %d bits : multiplication generale %d/%d exactes, carre %d/%d exacts' % (N, bits, ok[0], total, ok[1], total))
