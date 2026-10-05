using System.Text.Json;

namespace GranblueBrowser.Services;

internal static class ExtensionWindowsScript
{
    internal static string Build(string token) => "(()=>{const token=" + JsonSerializer.Serialize(token) + ";\n" + """
        const api=chrome.windows;if(!api)return;
        const channel='grancypher:windows',controller=typeof location!=='undefined'&&location.pathname==='/grancypher-compat/controller.html'&&!!chrome.webview;
        const nativeCurrent=api.getCurrent.bind(api),pending=new Map(),listeners=new Map();
        globalThis.__grancypherGetWindowTab=chrome.tabs.get.bind(chrome.tabs);
        const dispatch=(name,value)=>{for(const listener of listeners.get(name)||[])try{listener(value);}catch(e){console.error(e);}};
        const forward=message=>new Promise((resolve,reject)=>{
          const requestId=crypto.randomUUID(),timer=setTimeout(()=>{pending.delete(requestId);reject(Error('Window host did not respond.'));},15000);
          pending.set(requestId,response=>{clearTimeout(timer);resolve(response);});chrome.webview.postMessage({...message,requestId});
        });
        if(controller){
          chrome.webview.addEventListener('message',event=>{const message=event.data;if(message?.type!==channel||message.token!==token)return;
            if(message.event){dispatch(message.event,message.value);chrome.runtime.sendMessage(message).catch(()=>{});return;}
            const resolve=pending.get(message.requestId);if(resolve){pending.delete(message.requestId);resolve(message);}
          });
        }
        chrome.runtime.onMessage.addListener((message,sender,reply)=>{
          if(sender.id!==chrome.runtime.id||message?.type!==channel||message.token!==token)return;
          if(message.event){dispatch(message.event,message.value);return;}
          if(controller){forward(message).then(reply,error=>reply({error:error.message}));return true;}
        });
        const request=async(method,args)=>{
          let currentWindowId;try{currentWindowId=(await nativeCurrent()).id;}catch{}
          const message={type:channel,token,method,args,currentWindowId,background:typeof document==='undefined'};
          const response=controller?await forward(message):await chrome.runtime.sendMessage(message);
          if(!response)throw Error('Window host is unavailable.');if(response.error)throw Error(response.error);return method==='remove'?undefined:response.value;
        };
        for(const name of ['onCreated','onRemoved','onBoundsChanged','onFocusChanged']){
          const set=new Set();listeners.set(name,set);api[name]={addListener:fn=>set.add(fn),removeListener:fn=>set.delete(fn),hasListener:fn=>set.has(fn),hasListeners:()=>set.size>0};
        }
        for(const method of ['create','get','getCurrent','getLastFocused','getAll','update','remove'])api[method]=(...args)=>{
          const callback=typeof args.at(-1)==='function'?args.pop():null,task=request(method,args);
          if(!callback)return task;
          task.then(value=>callback(value),error=>{const descriptor=Object.getOwnPropertyDescriptor(chrome.runtime,'lastError');
            try{Object.defineProperty(chrome.runtime,'lastError',{configurable:true,value:{message:error.message}});callback();}
            finally{if(descriptor)Object.defineProperty(chrome.runtime,'lastError',descriptor);else delete chrome.runtime.lastError;}
          });
        };
        })();
        """;
}
