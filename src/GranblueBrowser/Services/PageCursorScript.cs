namespace GranblueBrowser.Services;

internal static class PageCursorScript
{
    public const string Source = """
        (()=>{
          if(globalThis.__grancypherPageCursor)return;
          globalThis.__grancypherPageCursor=true;
          let target,identity='',revision=0,queued=false,active=window===top;
          const send=(image='',x=0,y=0)=>chrome.webview.postMessage('grancypher:page-cursor:'+JSON.stringify({image,x,y}));
          const read=async()=>{
            queued=false;
            if(!active)return;
            const element=target?.isConnected?target:document.body;
            if(!element)return;
            const cursor=getComputedStyle(element).cursor;
            if(cursor===identity)return;
            identity=cursor;const current=++revision;
            const matches=[...cursor.matchAll(/url\(\s*(?:"([^"]*)"|'([^']*)'|([^)]*?))\s*\)\s*(?:([-+]?\d*\.?\d+)\s+([-+]?\d*\.?\d+))?/g)];
            if(!matches.length){send();return;}
            for(const match of matches){try{
              const url=match[1]||match[2]||match[3];
              let image=url;
              if(!url.startsWith('data:image/')){
                const response=await fetch(url);
                if(!response.ok)throw new Error('Cursor unavailable');
                const blob=await response.blob();
                if(blob.size>196608)throw new Error('Cursor too large');
                image=await new Promise((resolve,reject)=>{const reader=new FileReader();reader.onload=()=>resolve(reader.result);reader.onerror=reject;reader.readAsDataURL(blob);});
              }
              const decoded=new Image();decoded.src=image;await decoded.decode();
              // Match Chromium's maximum dimensions for CSS cursor images.
              if(!decoded.naturalWidth||!decoded.naturalHeight||decoded.naturalWidth>128||decoded.naturalHeight>128)continue;
              if(!image.startsWith('data:image/')||image.startsWith('data:image/svg+xml')){
                const canvas=document.createElement('canvas');canvas.width=decoded.naturalWidth;canvas.height=decoded.naturalHeight;
                canvas.getContext('2d').drawImage(decoded,0,0);image=canvas.toDataURL('image/png');
              }
              if(current===revision)send(image,Math.round(Number(match[4]||0)),Math.round(Number(match[5]||0)));
              return;
            }catch{}}
            if(current===revision){identity='';send();}
          };
          const queue=()=>{if(!queued){queued=true;requestAnimationFrame(read);}};
          const move=event=>{
            const next=event.composedPath()[0]||event.target;
            if(!active||target!==next)identity='';
            target=next;active=target?.tagName!=='IFRAME';queue();
          };
          document.addEventListener('pointerover',move,true);
          document.addEventListener('pointermove',move,true);
          document.addEventListener('pointerout',event=>{if(!event.relatedTarget){active=false;revision++;identity='';}},true);
          document.addEventListener('DOMContentLoaded',queue,{once:true});
          // Also follow enable/disable, stylesheet changes and animated cursors at rest.
          setInterval(queue,150);
          queue();
        })();
        """;
}
