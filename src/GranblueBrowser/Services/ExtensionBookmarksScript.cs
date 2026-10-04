using System.Text.Json;

namespace GranblueBrowser.Services;

internal static class ExtensionBookmarksScript
{
    internal static string Build(string token) => "(()=>{const token=" + JsonSerializer.Serialize(token) + ";\n" + """
        const channel='grancypher:bookmarks';
        const controller=typeof location!=='undefined' && location.pathname==='/grancypher-compat/controller.html' && !!chrome.webview;
        const pending=new Map();
        const forward=message=>new Promise((resolve,reject)=>{
          const requestId=crypto.randomUUID();
          const timer=setTimeout(()=>{pending.delete(requestId);reject(new Error('Bookmark host did not respond.'));},10000);
          pending.set(requestId,value=>{clearTimeout(timer);resolve(value);});
          chrome.webview.postMessage({...message,requestId});
        });
        if(controller){
          chrome.webview.addEventListener('message',event=>{
            const message=event.data;
            if(message?.type!==channel)return;
            const resolve=pending.get(message.requestId);
            if(resolve){pending.delete(message.requestId);resolve(message);}
          });
          chrome.runtime.onMessage.addListener((message,sender,reply)=>{
            if(sender.id!==chrome.runtime.id||message?.type!==channel||message.token!==token)return;
            forward(message).then(reply,error=>reply({error:error.message}));
            return true;
          });
        }
        if(!chrome.bookmarks)return;
        const request=async(method,args)=>{
          const message={type:channel,token,method,args};
          let response;
          for(let attempt=0;attempt<25;attempt++){
            try{response=controller?await forward(message):await chrome.runtime.sendMessage(message);}catch{}
            if(response?.value||response?.error)break;
            await new Promise(resolve=>setTimeout(resolve,200));
          }
          if(!response)throw new Error('Bookmark host is unavailable.');
          if(response.error)throw new Error(response.error);
          return response.value;
        };
        for(const method of ['getTree','getSubTree','getChildren','get','search','getRecent','create','update','move','remove','removeTree']){
          chrome.bookmarks[method]=(...args)=>{
            const callback=typeof args.at(-1)==='function'?args.pop():null;
            const counts={getTree:0,getSubTree:1,getChildren:1,get:1,search:1,getRecent:1,create:1,update:2,move:2,remove:1,removeTree:1};
            if(args.length!==counts[method])throw new TypeError('Invalid arguments to bookmarks.'+method);
            if(['getSubTree','getChildren','remove','removeTree','move','update'].includes(method)&&typeof args[0]!=='string')throw new TypeError('Bookmark id must be a string.');
            if(method==='get'&&typeof args[0]!=='string'&&(!Array.isArray(args[0])||args[0].some(id=>typeof id!=='string')))throw new TypeError('Bookmark ids must be strings.');
            const task=request(method,args);
            if(!callback)return task;
            task.then(value=>callback(value),error=>{
              const descriptor=Object.getOwnPropertyDescriptor(chrome.runtime,'lastError');
              try{Object.defineProperty(chrome.runtime,'lastError',{configurable:true,value:{message:error.message}});callback();}
              finally{if(descriptor)Object.defineProperty(chrome.runtime,'lastError',descriptor);else delete chrome.runtime.lastError;}
            });
          };
        }
        })();
        """;
}
