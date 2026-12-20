# Refait une archive Linux de Horizon (Ubuntu ou Debian) en RC8 a partir de celle de la RC7, sans rien retirer :
#   - moteur GPU Riecoin remplace par le moteur RC8 compile pour Linux (cli/riecoin-gpu/bin/riecoin-r346),
#   - son empreinte mise a jour partout ou l'ancienne etait ecrite (package.json, CONTENTS...),
#   - lanceur riecoin_cli.py : memes reglages moteur que le lanceur Windows de la RC8,
#   - build-gpu.sh : compile la source RC8 (ajoutee sous source/riecoin-gpu-rc8-r256, avec primesieve 12.16),
#   - libelles RC7 -> RC8 dans les fichiers texte hors source/ et licenses/, dossier racine renomme,
#   - RC8-CONTENTS.json et RC8-INTEGRITY.json regeneres (et INTEGRITY.json s'il existait), puis archive reverifiee.
# Usage : python faire-linux-rc8.py <ancienne.tar.gz> <nouvelle.tar.gz> <moteur linux> <source RC8> <source primesieve> <note.md>
import sys, tarfile, hashlib, io, json, os, re, time

ancien, nouveau, moteur, src_rc8, src_ps, note = sys.argv[1:7]
LEVIERS = ("ASTRA_A93_AUDIT='0',ASTRA_A94_DIAGNOSTIC='0',"
  "ASTRA_CLAUDE_DEEP_OCCUPANCY='1',ASTRA_CLAUDE_MIDDLE_OCCUPANCY='1',ASTRA_CLAUDE_ROOT_PLANE_THREADS='1024',"
  "ASTRA_CLAUDE_DENSE_MIN_BITS='1024',ASTRA_CLAUDE_WIDE_LOW_PRIMORIAL='1',ASTRA_R105_OWNED_BANK='1',ASTRA_R101_EAGER_Q0='1',"
  "ASTRA_R103_SEPARATE_OBSERVERS='1',ASTRA_CLAUDE_BANK_DENSE='1',ASTRA_R100_BANK_DEPENDENCIES='1',ASTRA_R60_PACKET_SLOTS='8',"
  "ASTRA_CLAUDE_TAIL_THRESHOLD='4096',ASTRA_CLAUDE_TAIL_WAIT_MS='1000',ASTRA_CLAUDE_Q1_WAIT_MS='1000',"
  "ASTRA_M183_FUSED_PACK_TERMINAL_COUNT='1',ASTRA_CLAUDE_TEST_WORDS='auto',ASTRA_CLAUDE_TEST_MEMBERS='36'")
GPU_BUILD_OLD = 'cmake -S "$root/source/riecoin-silver-r346" -B "$root/build/gpu"'
GPU_BUILD_NEW = '''# RC8: the GPU engine is built from source/riecoin-gpu-rc8-r256 (the RC7 engine source stays in source/riecoin-silver-r346).
ps="$root/source/third_party/primesieve-src-v12.16"
cmake -S "$ps" -B "$root/build/primesieve" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_PRIMESIEVE=OFF -DBUILD_TESTS=OFF
cmake --build "$root/build/primesieve" --parallel "$jobs"
cmake -S "$root/source/riecoin-gpu-rc8-r256" -B "$root/build/gpu" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CUDA_COMPILER="$nvcc" -DCMAKE_CUDA_ARCHITECTURES="${CUDA_ARCHITECTURES:-86-real;86-virtual}" -DR322_BUILD_CUDA=ON -DR60_CONTINUOUS_LAB=ON -DR100_BANK_DEPENDENCIES_LAB=ON -DR101_PACKET_Q0_LAB=ON -DR103_OBSERVER_BOUNDARY_LAB=ON -DR61_NATIVE_ALL7_BASE=ON -DR62_ALL7_DEEP_LAB=ON -DR64_CYCLIC_ORDERED_LAB=OFF -DR104_PREFIX_CARRIER_LAB=OFF -DR347_WIDTH_LAB=ON -DM157_NATIVE_TRACE_CAPABLE=OFF -DM188_OPTIONAL_DEPTH1B_LAB=OFF -DR168_PRIMESIEVE_INCLUDE="$ps/include" -DR168_PRIMESIEVE_LIBRARY="$root/build/primesieve/libprimesieve.a"
cmake --build "$root/build/gpu" --target riecoin-r346 --parallel "$jobs"
'''

def sha(b): return hashlib.sha256(b).hexdigest()
t = tarfile.open(ancien)
membres = t.getmembers()
top_old = membres[0].name.split('/')[0]
top_new = top_old.replace('RC7', 'RC8')
assert top_new != top_old
bin_new = open(moteur, 'rb').read()
rel_bin = 'cli/riecoin-gpu/bin/riecoin-r346'
bin_old = t.extractfile(top_old + '/' + rel_bin).read()
h_old, h_new = sha(bin_old), sha(bin_new)
TEXTE = ('.py', '.sh', '.md', '.txt', '.json', '.ps1')
fichiers = {}   # chemin relatif -> (TarInfo, contenu ou None pour un lien)
ordre = []
faits = {'empreinte': 0, 'leviers': 0, 'build': 0, 'libelles': 0}
upper = None
for m in membres:
    rel = m.name[len(top_old) + 1:] if m.name != top_old else ''
    if rel in ('RC7-CONTENTS.json', 'RC7-INTEGRITY.json', 'INTEGRITY.json'):
        d = t.extractfile(m).read().decode('utf-8-sig')
        if rel == 'RC7-CONTENTS.json': contents_old = d; info_contents = m
        else:
            info_integrity = m; integrity_old = json.loads(d)
            if rel == 'INTEGRITY.json': avait_integrity_nu = True
        continue
    rel2 = rel.replace('RC7', 'RC8') if not rel.startswith(('source/', 'licenses/')) else rel
    data = None
    if m.isfile():
        data = t.extractfile(m).read()
        if rel == rel_bin:
            data = bin_new
        elif not rel.startswith(('source/', 'licenses/')) and (rel.endswith(TEXTE) or m.size < 4096) and b'\0' not in data[:4096]:
            s = data.decode('utf-8', 'surrogateescape')
            n = s.count(h_old) + s.count(h_old.upper())
            if n:
                s = s.replace(h_old.upper(), h_new.upper()).replace(h_old, h_new); faits['empreinte'] += n
            if rel == 'cli/riecoin-gpu/riecoin_cli.py':
                a = "ASTRA_R178_PHASES='1')"
                assert s.count(a) == 1
                s = s.replace(a, "ASTRA_R178_PHASES='1',\n               # RC8 (2026-12-10): same engine switches as the Windows launcher; see docs/CHANGELOG-RC8.md.\n               " + LEVIERS + ")"); faits['leviers'] += 1
            if rel == 'build-gpu.sh':
                lignes = s.split('\n'); sortie = []; i = 0
                while i < len(lignes):
                    if lignes[i].startswith(GPU_BUILD_OLD):
                        assert lignes[i + 1].startswith('cmake --build "$root/build/gpu"') and lignes[i + 2].startswith('ctest --test-dir "$root/build/gpu"')
                        sortie.extend(GPU_BUILD_NEW.rstrip('\n').split('\n')); i += 3; faits['build'] += 1
                    else:
                        sortie.append(lignes[i]); i += 1
                s = '\n'.join(sortie)
            k = s.count('RC7')
            if k: s = s.replace('RC7', 'RC8'); faits['libelles'] += k
            if rel == 'QUALIFICATION.json':
                q = json.loads(s)
                q['rc8_riecoin_gpu_linux'] = open(note, encoding='utf-8').read().strip().split('\n\n')[0].replace('\n', ' ')
                s = json.dumps(q, indent=2, ensure_ascii=False) + '\n'
            data = s.encode('utf-8', 'surrogateescape')
    fichiers[rel2] = (m, data); ordre.append(rel2)
assert faits['leviers'] == 1 and faits['build'] == 1 and faits['empreinte'] >= 1, faits

def ajouter(rel, data, mode=0o644):
    ti = tarfile.TarInfo(); ti.mode = mode; ti.mtime = int(time.time()); ti.uid = ti.gid = 0; ti.type = tarfile.REGTYPE
    if rel not in fichiers: ordre.append(rel)
    fichiers[rel] = (ti, data)

for racine, dest in ((src_rc8, 'source/riecoin-gpu-rc8-r256'), (src_ps, 'source/third_party/primesieve-src-v12.16')):
    for d, _, fs in sorted(os.walk(racine)):
        for f in sorted(fs):
            p = os.path.join(d, f)
            ajouter(dest + '/' + os.path.relpath(p, racine).replace('\\', '/'), open(p, 'rb').read(), 0o755 if f.endswith('.sh') else 0o644)
ajouter('docs/CHANGELOG-RC8.md', open(note, 'rb').read().replace(b'\r\n', b'\n'))
c = contents_old.replace(h_old.upper(), h_new.upper()).replace(h_old, h_new).replace('RC7', 'RC8')
ajouter('RC8-CONTENTS.json', c.encode('utf-8'))
maj = integrity_old['entries'][0]['sha256'].isupper()
def empreinte(b): return sha(b).upper() if maj else sha(b)
exclus = {'RC8-INTEGRITY.json', 'INTEGRITY.json'}
entrees = [dict(path=r, bytes=len(fichiers[r][1]), sha256=empreinte(fichiers[r][1])) for r in sorted(fichiers) if fichiers[r][1] is not None and r not in exclus and r != '']
integ = {k: v for k, v in integrity_old.items() if k != 'entries'}
integ['schema'] = 'horizon-rc8-integrity-v1'
if 'release' in integ: integ['release'] = 'RC8'
if 'excludes' in integ: integ['excludes'] = sorted(exclus)
if 'files' in integ: integ['files'] = len(entrees)
if 'bytes' in integ: integ['bytes'] = sum(e['bytes'] for e in entrees)
integ['entries'] = entrees
ib = (json.dumps(integ, indent=2) + '\n').encode('utf-8')
ajouter('RC8-INTEGRITY.json', ib)
if 'avait_integrity_nu' in globals(): ajouter('INTEGRITY.json', ib)

with tarfile.open(nouveau, 'w:gz', format=t.format, compresslevel=9) as o:
    for rel in ordre:
        m, data = fichiers[rel]
        ti = tarfile.TarInfo(top_new + ('/' + rel if rel else ''))
        ti.mode, ti.mtime, ti.uid, ti.gid, ti.uname, ti.gname, ti.type, ti.linkname = m.mode, m.mtime, m.uid, m.gid, m.uname, m.gname, m.type, m.linkname
        if data is None: o.addfile(ti)
        else: ti.size = len(data); o.addfile(ti, io.BytesIO(data))

# Reverification complete de l'archive ecrite.
v = tarfile.open(nouveau); noms = {m.name: m for m in v.getmembers()}
iv = json.loads(v.extractfile(top_new + '/RC8-INTEGRITY.json').read())
fautes = 0
for e in iv['entries']:
    b = v.extractfile(top_new + '/' + e['path']).read()
    if len(b) != e['bytes'] or sha(b) != e['sha256'].lower(): fautes += 1
reste = sum(1 for m in v.getmembers() if 'RC7' in m.name and '/source/' not in m.name)
print('archive', os.path.basename(nouveau), ':', len(noms), 'membres (ancienne :', len(membres), ') ;', os.path.getsize(nouveau), 'octets')
print('  moteur', h_old[:12], '->', h_new[:12], '; empreinte remplacee', faits['empreinte'], 'fois ; libelles RC7->RC8 :', faits['libelles'], '; lanceur :', faits['leviers'], '; build-gpu.sh :', faits['build'])
print('  controle : entrees', len(iv['entries']), '; fautes', fautes, '; noms contenant encore RC7 hors source :', reste)
print('  sha256 archive', hashlib.sha256(open(nouveau, 'rb').read()).hexdigest())
