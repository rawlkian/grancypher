from PIL import Image
from pathlib import Path
import json,shutil
import argparse
parser=argparse.ArgumentParser();parser.add_argument('source',type=Path);parser.add_argument('--out',type=Path,default=Path(__file__).resolve().parents[1]);args=parser.parse_args()
root=args.out; (root/'assets').mkdir(parents=True,exist_ok=True); (root/'docs').mkdir(parents=True,exist_ok=True);im=Image.open(args.source).convert('RGBA')
if im.size!=(1448,1086): raise ValueError('Expected 1448x1086 reference')
if args.source.resolve()!=(root/'docs/reference.png').resolve(): shutil.copy(args.source,root/'docs/reference.png')
items={
 'titlebar':((741,142,1422,188),(24,12,24,12)),
 'bookmarkbar':((741,217,1422,263),(20,12,20,12)),
 'bookmarkbar_plain':((741,293,1422,338),(14,12,14,12)),
 'toolbar':((740,378,987,460),(20,20,20,20)),
 'popup':((1005,378,1218,460),(20,20,20,20)),
 'menu':((1238,378,1420,460),(20,20,20,20)),
 'window':((26,124,705,470),(22,40,22,22)),
 'address_normal':((31,554,391,595),(26,14,16,14)),
 'address_focus':((405,553,765,595),(26,14,16,14)),
 'address_hover':((31,623,391,663),(26,14,16,14)),
 'address_editing':((405,623,765,663),(26,14,16,14)),
 'button_normal':((44,735,101,790),(13,13,13,13)),
 'button_hover':((119,735,177,790),(13,13,13,13)),
 'button_pressed':((194,735,252,790),(13,13,13,13)),
 'button_checked':((270,735,328,790),(13,13,13,13)),
 'button_disabled':((344,735,402,790),(13,13,13,13)),
 'close_normal':((721,735,787,789),(14,13,14,13)),
 'close_hover':((822,735,889,789),(14,13,14,13)),
 'close_pressed':((923,735,992,789),(14,13,14,13)),
 'bookmark_normal':((813,569,986,620),(15,14,15,14)),
 'bookmark_hover':((1011,569,1200,620),(15,14,15,14)),
 'bookmark_checked':((1228,569,1417,620),(15,14,15,14)),
 'tab_normal':((742,882,925,922),(24,15,24,5)),
 'tab_checked':((920,882,1099,922),(24,15,24,5)),
 'tab_hover':((1093,882,1274,922),(24,15,24,5)),
 'tab_new':((1273,878,1378,923),(14,13,14,13)),
 'tooltip':((1318,1002,1423,1060),(23,15,23,20)),
 'badge':((1214,1008,1285,1047),(24,14,24,14)),
 'header':((0,0,1448,82),(0,0,0,0)),
 'window_button':((605,129,636,155),(6,6,6,6)),
}
manifest={}
for name,(box,margins) in items.items():
 a=im.crop(box)
 # Remove embedded sample glyph/text from stretchable surfaces using a clean
 # interior scanline: only central content is removed; borders remain intact.
 if name.startswith(('button_','close_','bookmark_')) and not name.startswith('bookmarkbar'):
  cleanx = 8 if name.startswith(('button_','close_')) else 9
  y0,y1=(13,a.height-14)
  for y in range(y0,y1):
   col=a.getpixel((cleanx,y))
   for x in range(14,a.width-14): a.putpixel((x,y),col)
 if name.startswith('address_'):
  # strip search glyph and editing caret; input text is rendered by QLineEdit
  for y in range(10,a.height-10):
   for x in range(12,65): a.putpixel((x,y),a.getpixel((80,y)))
 if name.startswith('tab_') and name!='tab_new':
  for y in range(10,29):
   for x in range(a.width-44,a.width-17): a.putpixel((x,y),a.getpixel((60,y)))
 if name=='tab_new':
  for y in range(12,32):
   for x in range(40,65): a.putpixel((x,y),a.getpixel((26,y)))
 if name=='badge':
  for y in range(11,26):
   for x in range(18,56): a.putpixel((x,y),a.getpixel((17,y)))
 if name=='window_button':
  for y in range(7,19):
   for x in range(8,24): a.putpixel((x,y),a.getpixel((6,y)))
 if name=='window':
  for y in range(5,31):
   for x in range(577,669): a.putpixel((x,y),a.getpixel((300,y)))
 a.save(root/'assets'/f'{name}.png')
 manifest[name]={'source_rect':box,'size':a.size,'caps':margins,'content_removed':name.startswith(('button_','close_','bookmark_','address_','tab_'))}
# Exact social silhouettes, retained as state-specific sprites.
for state,box in {'normal':(1080,748,1105,773),'hover':(1173,748,1198,773),'pressed':(1265,748,1290,773),'disabled':(1357,748,1382,773)}.items():
 im.crop(box).save(root/'assets'/f'social_{state}.png')
manifest['notes']='Native scale is one screenshot pixel per logical pixel; margins include baked screenshot background. Repeated center textures and reconstructed text are not pixel-identical.'
(root/'assets/manifest.json').write_text(json.dumps(manifest,indent=2,ensure_ascii=False))
files=sorted((root/'assets').glob('*.png'))
(root/'assets/resources.qrc').write_text('<RCC><qresource prefix="/grancypher">'+''.join(f'<file>{p.name}</file>' for p in files)+'<file>theme.qss</file></qresource></RCC>')

# Convert the intermediate screenshot crops into layered transparent skins.
import subprocess,sys
subprocess.run([sys.executable,str(Path(__file__).with_name("process_transparency.py")),"--root",str(root)],check=True)
