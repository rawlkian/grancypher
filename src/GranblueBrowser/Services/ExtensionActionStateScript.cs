using System.Text.Json;

namespace GranblueBrowser.Services;

internal static class ExtensionActionStateScript
{
    public static string Build(string source, string token, int? tabId = null) => $$$"""
        globalThis.__grancypherActionSource={{{JsonSerializer.Serialize(source)}}};
        (async()=>{
          if(globalThis.__grancypherActionReading)return;
          globalThis.__grancypherActionReading=true;
          const source=globalThis.__grancypherActionSource;
          try{
            const action=chrome.action||chrome.browserAction||chrome.pageAction;
            if(!action)return;
            const nativeId={{{JsonSerializer.Serialize(tabId)}}};
            const tab=(await chrome.tabs.query({})).find(t=>nativeId===null?t.url===source:t.id===nativeId);
            const scope=tab?{tabId:tab.id}:{};
            if(tab){globalThis.__grancypherSetActionTarget?.(tab);await chrome.runtime.sendMessage({type:'grancypher:extension-action',token:{{{JsonSerializer.Serialize(token)}}},command:'target',tab}).catch(()=>{});}
            const storage=chrome.storage?.session||chrome.storage?.local;
            const keys=['__grancypherActionIcon:global','__grancypherActionIcon:'+tab?.id];
            for(const method of ['setBadgeText','setBadgeBackgroundColor','setBadgeTextColor','setTitle'])
              keys.push('__grancypherAction:'+method+':global','__grancypherAction:'+method+':'+tab?.id);
            const saved=storage?await storage.get(keys):{};
            const icon=saved[keys[1]]||saved[keys[0]];
            const select=value=>{
              if(typeof value==='string'||value?.data)return value;
              const keys=Object.keys(value).sort((a,b)=>Math.abs(Number(a)-32)-Math.abs(Number(b)-32));
              return value[keys[0]];
            };
            let iconUrl='';
            if(icon){try{
              const identity=JSON.stringify(icon);
              if(globalThis.__grancypherIconIdentity===identity)iconUrl=globalThis.__grancypherIconUrl;
              else{
                if(icon.path){
                  const path=select(icon.path);
                  const root=new URL(chrome.runtime.getURL('/'));
                  const url=new URL(path,root);
                  if(url.protocol!==root.protocol||url.host!==root.host)throw new Error('Action icon outside extension');
                  const response=await fetch(url.href);
                  if(!response.ok)throw new Error('Action icon unavailable');
                  const blob=await response.blob();
                  iconUrl=await new Promise((resolve,reject)=>{const reader=new FileReader();reader.onload=()=>resolve(reader.result);reader.onerror=reject;reader.readAsDataURL(blob);});
                }else{
                  const image=select(icon.imageData),canvas=document.createElement('canvas');
                  canvas.width=image.width;canvas.height=image.height;
                  canvas.getContext('2d').putImageData(new ImageData(new Uint8ClampedArray(image.data),image.width,image.height),0,0);
                  iconUrl=canvas.toDataURL();
                }
                globalThis.__grancypherIconIdentity=identity;globalThis.__grancypherIconUrl=iconUrl;
              }
            }catch(error){
              // An unavailable icon must not discard the badge, title or cursor state.
              console.debug('Action icon:',error);
            }}
            const read=async(name,fallback)=>{
              const setter='set'+name.slice(3),globalKey='__grancypherAction:'+setter+':global',tabKey='__grancypherAction:'+setter+':'+tab?.id;
              if(Object.hasOwn(saved,tabKey))return saved[tabKey];
              if(Object.hasOwn(saved,globalKey))return saved[globalKey];
              const value=action[name]?await action[name](scope).catch(()=>fallback):fallback;
              // WebView2 can return a fully transparent default badge color.
              return name.includes('Color')&&Array.isArray(value)&&value[3]===0?fallback:value;
            };
            const [text,background,foreground,title]=await Promise.all([
              read('getBadgeText',''),read('getBadgeBackgroundColor',[216,0,50,255]),
              read('getBadgeTextColor',[255,255,255,255]),read('getTitle','')]);
            const color=value=>{
              if(Array.isArray(value))return value;
              const canvas=document.createElement('canvas');canvas.width=canvas.height=1;
              const context=canvas.getContext('2d');context.fillStyle=value;context.fillRect(0,0,1,1);
              return Array.from(context.getImageData(0,0,1,1).data);
            };
            if(source===globalThis.__grancypherActionSource)chrome.webview.postMessage({
              type:'grancypher:extension-action',token:{{{JsonSerializer.Serialize(token)}}},command:'state',
              state:{iconUrl,text,background:color(background),foreground:color(foreground),title}});
          }catch(error){console.debug('Action state:',error);}
          finally{globalThis.__grancypherActionReading=false;}
        })();
        """;
}
