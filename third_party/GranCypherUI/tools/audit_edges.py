"""Test continuous, hole-free fill coverage at each exported PNG density."""
from pathlib import Path
from PIL import Image
import numpy as np
from scipy.ndimage import label
import json
root=Path(__file__).resolve().parents[1];report=[]
for path in sorted((root/'assets/layers').glob('*_fill*.png')):
    im=np.array(Image.open(path));a=im[:,:,3];failures=[]
    components=label(a>0)[1]
    if components!=1:failures.append(f'{components} disconnected fill components')
    for y,row in enumerate(a):
        xs=np.flatnonzero(row)
        if len(xs)==0:continue
        first,last=xs[0],xs[-1]
        if np.any(row[first:last+1]==0):failures.append(f'row {y}: interior hole')
        # All exported silhouettes are convex per scanline (including tab/tail).
        peak=int(np.argmax(row))
        if np.any(np.diff(row[first:peak+1].astype(int))<0):failures.append(f'row {y}: left alpha reversal')
        if np.any(np.diff(row[peak:last+1].astype(int))>0):failures.append(f'row {y}: right alpha reversal')
    if np.any(im[im[:,:,3]==0,:3]!=0):failures.append('RGB matte in fully transparent pixels')
    report.append({'file':path.relative_to(root).as_posix(),'pass':not failures,'issues':failures[:12]})
assert len(report)==87,len(report)
(root/'docs/edge-audit.json').write_text(json.dumps(report,ensure_ascii=False,indent=2))
failed=[r for r in report if not r['pass']]
print(f'{len(report)} fill masks checked: continuous coverage, no alpha islands/holes, monotone edge coverage.')
if failed:
 print(json.dumps(failed,ensure_ascii=False));raise SystemExit(1)
print('PASS')
