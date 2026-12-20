import hashlib,json,pathlib
root=pathlib.Path(__file__).resolve().parents[1]
for engine,stage in [('gpu','riecoin-r346')]:
    folder=root/'cli'/('riecoin-'+engine)
    names=['riecoin-network-backend',stage]+(['data-generator'] if engine=='gpu' else [])
    hashes={'bin/'+name:hashlib.file_digest((folder/'bin'/name).open('rb'),'sha256').hexdigest().upper() for name in names}
    value=dict(schema='horizon-riecoin-cli-package-v1',engine=engine,release='RC7',platforms={'linux-x64':dict(backend='bin/riecoin-network-backend',stage='bin/'+stage,sha256=hashes)})
    (folder/'package.json').write_text(json.dumps(value,indent=2)+'\n')
folder=root/'app/native-cpu'
executable=folder/'horizon-riecoin-cpu'
cpu=dict(schema='horizon-native-cpu-package-v1',release='RC7',
         implementation='Horizon native CPU, rieMiner 2507-derived with Horizon extensions',
         executable=executable.name,sha256=hashlib.sha256(executable.read_bytes()).hexdigest())
(folder/'package.json').write_text(json.dumps(cpu,indent=2)+'\n')
(root/'cli/riecoin-cpu/package.json').write_text(json.dumps(cpu,indent=2)+'\n')
