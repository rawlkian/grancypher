"""V3: continuous vector contours, clean gradient fills and antialiased RGBA.
No pixel-threshold border extraction. SVG sources and 1x/2x/3x PNGs are exported.
"""
from pathlib import Path
import argparse
import json
import io
import numpy as np
from PIL import Image, ImageFilter
from scipy.ndimage import gaussian_filter1d
import cairosvg


def geometry(name,w,h):
    if name=='window': return (2.5,2.5,w-2.5,h-4.5),8
    if name=='window_button': return (1.5,1.5,w-1.5,h-2.5),4
    if name in ('titlebar','bookmarkbar','bookmarkbar_plain'):return (1.5,2.5,w-2.5,h-5.5),8
    if name in ('toolbar','popup','menu'):return (2.5,2.5,w-3.5,h-5.5),9
    if name.startswith('address_'):
        top=4.5 if name=='address_focus' else 3.5 if name=='address_normal' else 2.5
        return (3.5,top,w-4.5,h-5.5),11
    if name.startswith('button_'):return (4.5 if name=='button_hover' else 3.5,3.5,w-4.5,h-6.5),7.5
    if name.startswith('close_'): return (3.5,3.5,w-5.5,h-6.5),7
    if name.startswith('bookmark_'):return (4.5,2.5,w-5.5,h-6.5),7.5
    if name=='tab_new':return (4.5,3.5,w-6.5,h-6.5),7
    if name=='badge':return (5.5,4.5,w-5.5,h-6.5),14
    if name=='tooltip':return (4.5,3.5,w-5.5,h-13.5),5
    if name.startswith('tab_'):return (2.5,4.5,w-4.5,h-4.5),5
    raise ValueError(name)


def contour(name,w,h,inset=0):
    (x,y,r,b),radius=geometry(name,w,h)
    x+=inset;y+=inset;r-=inset;b-=inset;radius=max(.5,radius-inset)
    if name.startswith('tab_') and name!='tab_new':
        # Cubic transitions join the top edge and slanted sides tangentially.
        return f'M {2.5+inset} {h-4.5-inset} C {7+inset} {h-4.5-inset} {8+inset} {4.5+inset} {18+inset} {4.5+inset} H {w-25-inset} C {w-15-inset} {4.5+inset} {w-14-inset} {h-4.5-inset} {w-8-inset} {h-4.5-inset} Z'
    if name=='tooltip':
        tip=h-5.5-inset;tailx=23
        return f'M {x+radius} {y} H {r-radius} Q {r} {y} {r} {y+radius} V {b-radius} Q {r} {b} {r-radius} {b} H 30 Q 29 {b} 28 {b+1} L 24 {tip-1} Q 23 {tip} 22 {tip-1} L 17 {b+1} Q 16 {b} 15 {b} H {x+radius} Q {x} {b} {x} {b-radius} V {y+radius} Q {x} {y} {x+radius} {y} Z'
    return f'M {x+radius} {y} H {r-radius} A {radius} {radius} 0 0 1 {r} {y+radius} V {b-radius} A {radius} {radius} 0 0 1 {r-radius} {b} H {x+radius} A {radius} {radius} 0 0 1 {x} {b-radius} V {y+radius} A {radius} {radius} 0 0 1 {x+radius} {y} Z'


def svg(w,h,body):
    return f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}">{body}</svg>'


def render(source,w,h,density):
    # Area integration in premultiplied color avoids Lanczos ringing and dark fringes.
    raw=cairosvg.svg2png(bytestring=source.encode(),output_width=w*density*2,output_height=h*density*2)
    im=Image.open(io.BytesIO(raw)).convert('RGBA').convert('RGBa').resize((w*density,h*density),Image.Resampling.BOX).convert('RGBA')
    a=np.array(im);a[a[:,:,3]==0,:3]=0
    return Image.fromarray(a)


def ornament(x,y,flipx=1,flipy=1,star=False):
    # Hand-authored continuous Bezier flourishes; no screenshot noise survives here.
    paths='<path d="M 1 13 C 1 5 4 2 12 2 M 2 3 C 3 5 7 5 10 3 M 3 2 C 6 2 8 1 10 0 M 2 10 C 4 7 4 4 2 3" fill="none" stroke="#b5a17e" stroke-width=".85" stroke-linecap="round" stroke-linejoin="round"/>'
    paths+='<path d="M 2 11 C 2 6 5 3 10 3" fill="none" stroke="#e6dac2" stroke-width=".65" stroke-linecap="round"/>'
    if star:
        paths+='<path d="M 6 1 L 7.4 4.6 L 11 6 L 7.4 7.4 L 6 11 L 4.6 7.4 L 1 6 L 4.6 4.6 Z" fill="#d7e9f2" stroke="#5c8aab" stroke-width=".75" stroke-linejoin="round"/>'
    return f'<g transform="translate({x} {y}) scale({flipx} {flipy})">{paths}</g>'


def decorations(name,w,h):
    if name in ('toolbar','popup','menu','window'):
        top=35 if name=='window' else 7
        out=ornament(8,top,star=name!='window')+ornament(w-9,top,-1,1)
        out+=ornament(8,h-11,1,-1)+ornament(w-9,h-11,-1,-1)
        if name=='window':out+=ornament(14,9,star=True)
        return out
    if name in ('titlebar','bookmarkbar'):
        out=ornament(8,8,star=name=='titlebar')+ornament(w-9,8,-1,1)
        out+=ornament(8,h-12,1,-1)+ornament(w-9,h-12,-1,-1)
        if name=='bookmarkbar':out+=f'<path d="M {w*.728:.3f} 10 V {h-12}" stroke="#b9d1e2" stroke-width=".65"/>'
        return out
    return ''


def border_color(name):
    if name.startswith('close_') and ('hover' in name or 'pressed' in name):return '#e66872'
    if 'disabled' in name:return '#b8c9d7'
    if 'hover' in name or 'checked' in name or name=='address_focus':return '#39a5f2'
    return '#86abc7'


def gradient_fill(raw,name,w,h):
    arr=np.array(raw.convert('RGB')).astype(float);(x0,y0,x1,y1),_=geometry(name,w,h)
    left=min(w//2,max(12,int(x0)+15));right=max(left+1,w-left)
    profile=np.median(arr[:,left:right],axis=1)
    top=min(h-1,int(y0)+5);bottom=max(top,min(h-1,int(y1)-5))
    profile[:top]=profile[top];profile[bottom:]=profile[bottom]
    profile=gaussian_filter1d(profile,.8,axis=0)
    stops=[]
    for t in [0,.16,.33,.5,.66,.83,1]:
        yi=int(np.clip(y0+t*(y1-y0),0,h-1));c=np.clip(np.rint(profile[yi]),0,255).astype(int)
        # Window's blank content should not repeat the old source titlebar as a gradient.
        if name=='window':c=np.array([251,253,254])
        stops.append(f'<stop offset="{t}" stop-color="rgb({c[0]},{c[1]},{c[2]})"/>')
    defs=f'<defs><linearGradient id="fill" x1="0" y1="{y0}" x2="0" y2="{y1}" gradientUnits="userSpaceOnUse">'+''.join(stops)+'</linearGradient></defs>'
    body=defs+f'<path d="{contour(name,w,h)}" fill="url(#fill)"/>'
    if name=='window':
        body+=f'<defs><linearGradient id="title" x1="0" y1="0" x2="0" y2="1"><stop stop-color="#f5fcff"/><stop offset=".55" stop-color="#dceef7"/><stop offset="1" stop-color="#fbfdff"/></linearGradient><clipPath id="clip"><path d="{contour(name,w,h)}"/></clipPath></defs><rect x="3" y="3" width="{w-6}" height="30" fill="url(#title)" clip-path="url(#clip)"/>'
    return body


def shadow_image(mask,density,hover):
    w,h=mask.size;shift=Image.new('L',(w,h));shift.paste(mask,(0,round(1.5*density)))
    a=np.array(shift.filter(ImageFilter.GaussianBlur(1.7*density)),dtype=float)/255*.23
    if hover:a=np.maximum(a,np.array(mask.filter(ImageFilter.GaussianBlur(1.2*density)),dtype=float)/255*.13)
    # Smoothly taper within the finite canvas instead of hard-cutting rows or alpha.
    yy,xx=np.mgrid[:h,:w];dist=np.minimum.reduce([xx+.5,w-xx-.5,yy+.5,h-yy-.5])/density
    f=np.clip(dist/2,0,1);a*=f*f*(3-2*f)
    rgb=np.zeros((h,w,4),dtype=np.uint8);rgb[:,:,:3]=[24,132,213] if hover else [48,96,128]
    rgb[:,:,3]=np.rint(a*255).astype(np.uint8);rgb[rgb[:,:,3]==0,:3]=0
    return Image.fromarray(rgb)


def write_variants(root,name,parts,w,h):
    assets=root/'assets';layers=assets/'layers';vectors=assets/'svg'
    for suffix,source in parts.items():(vectors/(name+'_'+suffix+'.svg')).write_text(source)
    # Standard SVG shadow filter remains editable in vector applications.
    shadowbody=f'<defs><filter id="s" x="-30%" y="-50%" width="160%" height="200%"><feGaussianBlur stdDeviation="1.7"/></filter></defs><path d="{contour(name,w,h)}" transform="translate(0 1.5)" fill="#306080" opacity=".23" filter="url(#s)"/>'
    (vectors/(name+'_shadow.svg')).write_text(svg(w,h,shadowbody))
    content=lambda source:source[source.index('>')+1:source.rfind('</svg>')]
    (vectors/(name+'.svg')).write_text(svg(w,h,shadowbody+content(parts['fill'])+content(parts['border'])))
    for density in (1,2,3):
        tag='' if density==1 else f'@{density}x'
        fill=render(parts['fill'],w,h,density);border=render(parts['border'],w,h,density)
        mask=render(svg(w,h,f'<path d="{contour(name,w,h)}" fill="white"/>'),w,h,density).getchannel('A')
        shadow=shadow_image(mask,density,('hover' in name or 'checked' in name or name=='address_focus'))
        merged=Image.new('RGBA',fill.size)
        for suffix,im in [('shadow',shadow),('fill',fill),('border',border)]:
            im.save(layers/(name+'_'+suffix+tag+'.png'));merged=Image.alpha_composite(merged,im)
        merged.save(assets/(name+tag+'.png'))


def icons(root):
    assets=root/'assets';vectors=assets/'svg'
    bird='M22 5.92a8.38 8.38 0 0 1-2.36.65 4.13 4.13 0 0 0 1.81-2.27 8.22 8.22 0 0 1-2.61 1 4.1 4.1 0 0 0-7 3.74 11.64 11.64 0 0 1-8.45-4.29 4.1 4.1 0 0 0 1.27 5.47 4.07 4.07 0 0 1-1.86-.51v.05a4.1 4.1 0 0 0 3.29 4 4.1 4.1 0 0 1-1.85.07 4.11 4.11 0 0 0 3.83 2.85 8.23 8.23 0 0 1-5.09 1.75A8.36 8.36 0 0 1 2 17.95a11.62 11.62 0 0 0 6.29 1.84c7.55 0 11.68-6.25 11.68-11.68v-.53A8.34 8.34 0 0 0 22 5.92Z'
    definitions={}
    for state,color in [('normal','#267fba'),('hover','#009dff'),('pressed','#247bb5'),('disabled','#b9cad8')]:definitions['social_'+state]=(25,25,f'<path d="{bird}" transform="translate(.5 .5)" fill="{color}"/>')
    for name,color in [('tab_close','#35699d'),('tab_close_hover','#008af5')]:definitions[name]=(14,14,f'<path d="M 4 4 L 10 10 M 10 4 L 4 10" fill="none" stroke="{color}" stroke-width="1.3" stroke-linecap="round"/>')
    definitions['check']=(14,14,'<path d="M 2.5 7 L 5.5 10 L 11.5 3.5" fill="none" stroke="#008af5" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/>')
    definitions['chevron']=(12,12,'<path d="M 3 4.5 L 6 7.5 L 9 4.5" fill="none" stroke="#3874a8" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"/>')
    for name,(w,h,body) in definitions.items():
        source=svg(w,h,body);(vectors/(name+'.svg')).write_text(source)
        for density in (1,2,3):render(source,w,h,density).save(assets/(name+('' if density==1 else f'@{density}x')+'.png'))


def process(root):
    assets=root/'assets';(assets/'layers').mkdir(exist_ok=True);(assets/'svg').mkdir(exist_ok=True)
    meta=json.loads((assets/'manifest.json').read_text());stats={}
    for name,item in list(meta.items()):
        if not isinstance(item,dict) or name=='header':continue
        raw=Image.open(assets/(name+'.png'));w,h=raw.size
        fill=gradient_fill(raw,name,w,h);d=contour(name,w,h)
        border=f'<path d="{d}" fill="none" stroke="{border_color(name)}" stroke-width="1.1" stroke-linejoin="round" stroke-linecap="round"/>'
        # Inset highlights are continuous paths, never threshold-selected pixels.
        if not name.startswith('tab_') and name!='tooltip':
            border+=f'<path d="{contour(name,w,h,1.35)}" fill="none" stroke="#ffffff" stroke-opacity=".8" stroke-width=".65"/>'
        if name in ('window','toolbar','popup','menu','titlebar','bookmarkbar','bookmarkbar_plain'):
            border+=f'<path d="{contour(name,w,h,2.65)}" fill="none" stroke="#98b8cc" stroke-opacity=".7" stroke-width=".6"/>'
        if name=='window':
            border+=f'<path d="M 7 32 H {w-7}" fill="none" stroke="#78a3c0" stroke-width=".9"/>'
            border+=f'<rect x="7" y="34" width="{w-14}" height="{h-43}" rx="10" fill="none" stroke="#9ab6c9" stroke-width=".7"/>'
        border+=decorations(name,w,h)
        write_variants(root,name,{'fill':svg(w,h,fill),'border':svg(w,h,border)},w,h)
        alpha=np.array(Image.open(assets/(name+'.png')))[:,:,3]
        stats[name]={'transparent_pixels':int((alpha==0).sum()),'partial_pixels':int(((alpha>0)&(alpha<255)).sum()),'opaque_pixels':int((alpha==255).sum()),'layers':['shadow','fill','border'],'rendering':'continuous SVG paths; premultiplied area downsampling; no threshold matte','densities':[1,2,3]}
        item.update({'alpha':'RGBA; continuous vector coverage; no threshold edge extraction','layers':['shadow','fill','border'],'densities':[1,2,3],'contour_bounds':list(geometry(name,w,h)[0])})
    icons(root)
    if (assets/'header.png').exists():(assets/'header.png').replace(root/'docs/atlas_header.png')
    meta.pop('header',None);meta['notes']='V3: smooth SVG reconstruction; gradient colors sampled from reference, ornaments redrawn as Bezier paths. 1x/2x/3x PNGs. This is not a pixel-identical extraction of the original screenshot.'
    (assets/'manifest.json').write_text(json.dumps(meta,ensure_ascii=False,indent=2));(root/'docs/alpha-audit.json').write_text(json.dumps(stats,ensure_ascii=False,indent=2))
    resources='<RCC><qresource prefix="/grancypher">'+''.join(f'<file>{p.relative_to(assets).as_posix()}</file>' for p in sorted(assets.rglob('*.png')))+'<file>theme.qss</file><file alias="atlas_header.png">../docs/atlas_header.png</file></qresource></RCC>'
    (assets/'resources.qrc').write_text(resources)
    print(f'Rebuilt {len(stats)} smooth skins at 1x/2x/3x; editable SVGs and vector icons exported.')

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--root',type=Path,default=Path(__file__).resolve().parents[1]);process(parser.parse_args().root)
