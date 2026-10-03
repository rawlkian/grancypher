namespace GranblueBrowser.Services;

internal static class ExtensionCursorCompatibilityScript
{
    public const string Source = """
        (()=>{
          if(globalThis.__grancypherCursorCompatibility)return;
          globalThis.__grancypherCursorCompatibility=true;
          let body,style;
          const apply=()=>{
            const cursor=document.body?.style.cursor||'';
            // CrxMouse writes to body; game controls declare their own cursors.
            // Activate only for the user's selected custom image and remove the
            // override as soon as the extension clears that selection.
            if(!cursor.startsWith('url(')){style?.remove();style=null;return;}
            if(!style){style=document.createElement('style');(document.head||document.documentElement).append(style);}
            style.textContent='html body,html body *{cursor:'+cursor+' !important}';
          };
          const observer=new MutationObserver(apply);
          const attach=()=>{
            if(body===document.body)return;
            observer.disconnect();body=document.body;
            if(body)observer.observe(body,{attributes:true,attributeFilter:['style']});
            apply();
          };
          attach();document.addEventListener('DOMContentLoaded',attach,{once:true});
          new MutationObserver(attach).observe(document.documentElement,{childList:true});
        })();
        """;
}
