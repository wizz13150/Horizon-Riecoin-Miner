"""Record the exact binaries produced by this local source build."""
import hashlib, json, pathlib
root = pathlib.Path(__file__).resolve().parents[1] / 'cli/riecoin-gpu'
names = ['riecoin-network-backend', 'riecoin-r346', 'data-generator']
hashes = {'bin/'+name: hashlib.file_digest((root/'bin'/name).open('rb'), 'sha256').hexdigest().upper() for name in names}
manifest = dict(schema='horizon-riecoin-cli-package-v1', engine='gpu', release='RC8-candidate', platforms={'linux-x64':dict(backend='bin/riecoin-network-backend', stage='bin/riecoin-r346', sha256=hashes)})
(root/'package.json').write_text(json.dumps(manifest, indent=2)+'\n', encoding='utf-8')
print('Local build manifest written; this does not claim live-mining qualification.')
