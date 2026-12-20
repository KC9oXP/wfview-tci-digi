# Builds resources/gridstate.txt: for each 4-character Maidenhead grid, the US state, Canadian
# province or Australian state covering most of it (Natural Earth 1:50m admin-1, public domain).
import json, sys, collections
import numpy as np
from matplotlib.path import Path
src, out = sys.argv[1], sys.argv[2]
d = json.load(open(src))
want = {'US', 'CA', 'AU'}
N = 20  # samples per grid side
polys = []
for f in d['features']:
    p = f['properties']
    if p['iso_a2'] not in want:
        continue
    code = p['iso_3166_2'].split('-')[-1] or p['postal']
    g = f['geometry']
    rings = g['coordinates'] if g['type'] == 'Polygon' else [r for poly in g['coordinates'] for r in poly]
    # outer rings and holes: treat holes approximately (few at this scale)
    for r in (rings if g['type'] == 'Polygon' else [poly[0] for poly in g['coordinates']]):
        a = np.array(r if g['type'] == 'MultiPolygon' else r)
        if a.ndim == 2 and len(a) > 2:
            polys.append((p['iso_a2'], code, Path(a[:, :2]), a[:, 0].min(), a[:, 0].max(), a[:, 1].min(), a[:, 1].max()))
counts = collections.defaultdict(collections.Counter)
for cc, code, path, x0, x1, y0, y1 in polys:
    # grid squares overlapping the polygon's box
    for lon in range(int(np.floor((x0 + 180) / 2)), int(np.floor((x1 + 180) / 2)) + 1):
        for lat in range(int(np.floor(y0 + 90)), int(np.floor(y1 + 90)) + 1):
            lo = lon * 2 - 180
            la = lat - 90
            xs = lo + (np.arange(N) + 0.5) * 2.0 / N
            ys = la + (np.arange(N) + 0.5) * 1.0 / N
            X, Y = np.meshgrid(xs, ys)
            pts = np.column_stack([X.ravel(), Y.ravel()])
            n = int(path.contains_points(pts).sum())
            if n:
                g = chr(65 + lon // 10) + chr(65 + lat // 10) + str(lon % 10) + str(lat % 10)
                counts[g][cc + '-' + code] += n
with open(out, 'w', newline='\n') as f:
    f.write('# Grid square -> US state / Canadian province / Australian state covering most of it.\n')
    f.write('# Made from Natural Earth 1:50m admin-1 boundaries (public domain) by tools/make-gridstate.py.\n')
    for g in sorted(counts):
        f.write(g + ' ' + ' '.join(k for k, _ in counts[g].most_common()) + '\n')
print(len(counts), 'grids')
