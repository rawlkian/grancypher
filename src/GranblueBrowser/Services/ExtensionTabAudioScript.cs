using System.Text.Json;

namespace GranblueBrowser.Services;

internal static class ExtensionTabAudioScript
{
    internal static string Build(string token) => "(()=>{const token=" + JsonSerializer.Serialize(token) + ";\n" + """
        const channel='grancypher:tab-audio';
        const captureListeners=new Set();
        const captureEvent=info=>{for(const listener of captureListeners)try{listener(info);}catch(error){console.error(error);}};
        chrome.runtime.onMessage.addListener((message,sender)=>{if(sender.id===chrome.runtime.id&&message?.type===channel&&message.token===token&&message.captureInfo)captureEvent(message.captureInfo);});
        const controller=typeof location!=='undefined'&&location.pathname==='/grancypher-compat/controller.html'&&!!chrome.webview;
        const pending=new Map();
        const forward=message=>new Promise((resolve,reject)=>{
          const requestId=crypto.randomUUID(),timer=setTimeout(()=>{pending.delete(requestId);reject(new Error('Audio host did not respond.'));},15000);
          pending.set(requestId,response=>{clearTimeout(timer);resolve(response);});chrome.webview.postMessage({...message,requestId});
        });
        if(controller){
          chrome.webview.addEventListener('message',event=>{const message=event.data;if(message?.type!==channel)return;if(message.captureInfo){captureEvent(message.captureInfo);chrome.runtime.sendMessage(message).catch(()=>{});return;}const resolve=pending.get(message.requestId);if(resolve){pending.delete(message.requestId);resolve(message);}});
          chrome.runtime.onMessage.addListener((message,sender,reply)=>{if(sender.id!==chrome.runtime.id||message?.type!==channel||message.token!==token||message.captureInfo)return;forward(message).then(reply,error=>reply({error:error.message}));return true;});
        }
        const request=async(method,details={})=>{
          const message={type:channel,token,method,...details};let response;
          for(let attempt=0;attempt<25;attempt++){try{response=controller?await forward(message):await chrome.runtime.sendMessage(message);}catch{}if(response&&('value'in response||response.error))break;await new Promise(resolve=>setTimeout(resolve,200));}
          if(!response)throw new Error('Audio host is unavailable.');if(response.error)throw new Error(response.error);return response.value;
        };
        const result=(task,callback)=>{if(typeof callback!=='function')return task;task.then(value=>callback(value),error=>{
          const descriptor=Object.getOwnPropertyDescriptor(chrome.runtime,'lastError');try{Object.defineProperty(chrome.runtime,'lastError',{configurable:true,value:{message:error.message}});callback();}
          finally{if(descriptor)Object.defineProperty(chrome.runtime,'lastError',descriptor);else delete chrome.runtime.lastError;}
        });};
        const native=(method,args)=>new Promise((resolve,reject)=>method(...args,value=>{const error=chrome.runtime.lastError;error?reject(new Error(error.message)):resolve(value);}));
        if(chrome.tabs){
          const get=chrome.tabs.get.bind(chrome.tabs),query=chrome.tabs.query.bind(chrome.tabs),update=chrome.tabs.update.bind(chrome.tabs);
          const merge=async tabs=>{const states=await request('states',{tabIds:tabs.map(t=>t.id)});return tabs.map(tab=>({...tab,...states?.[tab.id]}));};
          chrome.tabs.get=(id,callback)=>result(native(get,[id]).then(async tab=>(await merge([tab]))[0]),callback);
          chrome.tabs.query=(info,callback)=>result(native(query,[info]).then(merge),callback);
          chrome.tabs.update=(...args)=>{
            const callback=typeof args.at(-1)==='function'?args.pop():null;
            const details=typeof args[0]==='number'||args[0]===undefined?args[1]:args[0];
            return result(native(update,args).then(async tab=>{if(typeof details?.muted==='boolean')await request('setMute',{tabId:tab.id,isMuted:details.muted});return (await merge([tab]))[0];}),callback);
          };
        }
        const connections=new Set();
        const iceReady=pc=>pc.iceGatheringState==='complete'?Promise.resolve():new Promise(resolve=>{const done=()=>{if(pc.iceGatheringState==='complete'){pc.removeEventListener('icegatheringstatechange',done);resolve();}};pc.addEventListener('icegatheringstatechange',done);setTimeout(resolve,2000);});
        const consume=async(streamId,video)=>{
          const pc=new RTCPeerConnection({iceServers:[]});connections.add(pc);
          let stream=new MediaStream(),trackReady,playout,readyTimer;
          const ready=new Promise((resolve,reject)=>{trackReady=()=>{clearTimeout(readyTimer);resolve();};readyTimer=setTimeout(()=>reject(new Error('Captured audio did not arrive.')),10000);});
          ready.catch(()=>{});
          const stop=()=>{if(!connections.delete(pc))return;clearTimeout(readyTimer);playout?.pause();if(playout)playout.srcObject=null;pc.close();request('stop',{streamId}).catch(()=>{});};
          pc.addEventListener('connectionstatechange',()=>{if(['failed','closed'].includes(pc.connectionState))stop();});
          pc.addEventListener('track',event=>{const track=event.track;if(event.streams[0])stream=event.streams[0];else stream.addTrack(track);const nativeStop=track.stop.bind(track);track.stop=()=>{nativeStop();stop();};track.addEventListener('ended',stop);trackReady();});
          try{const offer=await request('offer',{streamId,video});await pc.setRemoteDescription(offer);await pc.setLocalDescription(await pc.createAnswer());await iceReady(pc);await request('answer',{streamId,answer:pc.localDescription.toJSON()});await ready;
            // Start Chromium's remote WebRTC playout without duplicating the
            // extension's own Web Audio output. A live track alone is insufficient.
            playout=new Audio();playout.volume=0;playout.srcObject=stream;await playout.play();return stream;}
          catch(error){stop();throw error;}
        };
        if(chrome.tabCapture){
          chrome.tabCapture.getCapturedTabs=callback=>result(request('capturedTabs'),callback);
          chrome.tabCapture.onStatusChanged={addListener:listener=>captureListeners.add(listener),removeListener:listener=>captureListeners.delete(listener),hasListener:listener=>captureListeners.has(listener),hasListeners:()=>captureListeners.size>0};
          chrome.tabCapture.getMediaStreamId=(options,callback)=>{if(typeof options==='function'){callback=options;options={};}options=options||{};
            const task=(async()=>{const tabId=options.targetTabId??(await chrome.tabs.query({active:true,currentWindow:true}))[0]?.id;return request('reserve',{tabId,consumerTabId:options.consumerTabId??null});})();return result(task,callback);
          };
          chrome.tabCapture.capture=(options,callback)=>result((async()=>{if(!options?.audio||options.video)throw new Error('This bridge currently supports audio-only tab capture.');if(options.audioConstraints)throw new Error('Additional audio capture constraints are not supported.');const id=await chrome.tabCapture.getMediaStreamId({});return consume(id,false);})(),callback);
        }
        if(navigator.mediaDevices?.getUserMedia){
          const getUserMedia=navigator.mediaDevices.getUserMedia.bind(navigator.mediaDevices);
          navigator.mediaDevices.getUserMedia=constraints=>{
            const mandatory=constraints?.audio?.mandatory;
            return mandatory?.chromeMediaSource==='tab'&&mandatory.chromeMediaSourceId?.startsWith('grancypher-tab-capture:')?consume(mandatory.chromeMediaSourceId,constraints.video??false):getUserMedia(constraints);
          };
        }
        })();
        """;
}
