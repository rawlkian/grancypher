// Copyright 2026 Grancypher. All rights reserved.
#ifndef GRANCYPHER_HOST_EXTENSION_MANAGER_SKIN_H_
#define GRANCYPHER_HOST_EXTENSION_MANAGER_SKIN_H_
namespace grancypher {
inline constexpr char kExtensionManagerSkin[] = R"js(
(() => {
 const theme = __GRANCYPHER_THEME__;
 let pinsSynchronized = false;
 window.__grancypherPinChanged = (id, pinned) => {
  theme.pins[id] = pinned;
  console.info('__grancypher_pin__' + JSON.stringify({id,pinned}));
 };
 const synchronizePins = () => {
  if(pinsSynchronized || !chrome.developerPrivate?.getExtensionsInfo) return;
  pinsSynchronized = true;
  chrome.developerPrivate.getExtensionsInfo({}, items => {
   for(const item of items) {
    if(Object.hasOwn(theme.pins,item.id) && item.pinnedToToolbar !== theme.pins[item.id])
     chrome.developerPrivate.updateExtensionConfiguration({extensionId:item.id,pinnedToToolbar:theme.pins[item.id]},()=>{void chrome.runtime.lastError;});
   }
  });
 };
 clearInterval(window.__grancypherSkinTimer);
 window.__grancypherSkinObserver?.disconnect();
 const variables = {
  '--cr-primary-text-color':theme.text, '--cr-secondary-text-color':theme.secondary,
  '--cr-card-background-color':theme.card, '--cr-card-border-radius':'8px',
  '--cr-separator-color':theme.border, '--cr-toolbar-background-color':theme.background,
  '--cr-dialog-background-color':theme.card, '--cr-drawer-background-color':theme.background,
  '--cr-menu-background-color':theme.card, '--cr-input-background-color':theme.card,
  '--cr-link-color':theme.accent, '--cr-focus-outline-color':theme.accent,
  '--cr-checked-color':theme.accent, '--cr-button-text-color':theme.accent,
  '--cr-button-border-color':theme.border, '--cr-fallback-color-primary':theme.accent,
  '--cr-fallback-color-on-surface':theme.text, '--cr-fallback-color-surface':theme.background,
  '--cr-fallback-color-surface1':theme.card, '--cr-fallback-color-outline':theme.border,
  '--google-blue-600':theme.accent, '--google-blue-300':theme.accent,
  '--cr-toolbar-height':'54px'
 };
 for (const [key,value] of Object.entries(variables)) document.documentElement.style.setProperty(key,value);
 document.documentElement.style.colorScheme = theme.dark ? 'dark' : 'light';
 document.body.style.background = theme.background;
 document.body.style.color = theme.text;
 document.body.style.fontFamily = '"Microsoft YaHei UI", "Segoe UI", sans-serif';
 const common = `
 :host {font-family:"Microsoft YaHei UI","Segoe UI",sans-serif!important;color:var(--cr-primary-text-color)!important}
 cr-button {border-radius:6px!important;min-height:30px}
 cr-dialog {--cr-dialog-border-radius:8px}
 cr-toolbar {background:var(--cr-toolbar-background-color)!important}
 extensions-item {border:1px solid var(--cr-separator-color);border-radius:8px!important;box-shadow:0 2px 6px #0000000a!important}
 #devDrawer{display:block!important;visibility:visible!important;height:auto!important;overflow:visible!important;background:var(--cr-toolbar-background-color)!important}
 #buttonStrip{position:relative!important;top:0!important;display:flex;align-items:center;flex-wrap:wrap;gap:8px;width:auto;margin:0;padding:10px 24px}
 #buttonStrip cr-button{margin:0}
 #moreExtensions{display:none!important}
 extensions-toggle-row#allow-incognito{display:none!important}
 .cr-nav-menu-item{border-radius:6px!important}
 .cr-nav-menu-item:focus{outline:none!important;box-shadow:none!important}
 .cr-nav-menu-item:focus-visible{outline:none!important;box-shadow:inset 0 0 0 1px var(--cr-link-color)!important}
 h1{font-size:20px!important;font-weight:600!important}
 `;
 const visit = root => {
  if (!root.querySelector('style[data-grancypher-skin]')) {
   const style = document.createElement('style'); style.dataset.grancypherSkin='';style.textContent=common;root.append(style);
  }
  for (const node of root.querySelectorAll('*')) if(node.shadowRoot) visit(node.shadowRoot);
 };
 const apply = () => {
  visit(document.head);
  const manager = document.querySelector('extensions-manager');
  if(!manager?.shadowRoot) return;
  if (!manager.__grancypherReloadListener) {
   manager.__grancypherReloadListener = true;
   manager.addEventListener('click', event => {
    const path = event.composedPath();
    const view = path.find(node => node.localName === 'extensions-item' ||
                                  node.localName === 'extensions-detail-view');
    const item = view?.data;
    if (!item?.id || item.location !== 'UNPACKED' ||
        !path.some(node => node.id === 'dev-reload-button' || node.id === 'reload-button')) return;
    event.preventDefault();
    event.stopImmediatePropagation();
    console.info('__grancypher_reload__' + item.id);
   }, true);
  }
  visit(manager.shadowRoot);
  synchronizePins();
  const detail = manager.shadowRoot.querySelector('extensions-detail-view');
  if(detail?.shadowRoot && !detail.shadowRoot.__grancypherPinListener) {
   detail.shadowRoot.__grancypherPinListener = true;
   detail.shadowRoot.addEventListener('change', event => {
    const row = event.composedPath().find(node => node.id === 'pin-to-toolbar');
    if(row && detail.data?.id) window.__grancypherPinChanged(detail.data.id, Boolean(row.checked));
   }, true);
  }
  const toolbar = manager.shadowRoot.querySelector('extensions-toolbar')?.shadowRoot;
  const strip = toolbar?.querySelector('#buttonStrip');
  if(strip && !strip.querySelector('#grancypherChromeStore')) {
   const button=document.createElement('cr-button');button.id='grancypherChromeStore';button.textContent='打开 Chrome 应用商店';
   button.addEventListener('click',()=>window.open('https://chromewebstore.google.com/','_blank'));strip.append(button);
  }
  const chromeToolbar=toolbar?.querySelector('cr-toolbar');
  if(chromeToolbar && !chromeToolbar.querySelector('[data-grancypher-logo]')) {
   const logo=document.createElement('img');logo.dataset.grancypherLogo='';logo.slot='product-logo';
   logo.src=theme.logo;logo.alt='Grancypher';logo.style.cssText='width:24px;height:24px;object-fit:contain;margin-inline-end:16px';
   chromeToolbar.append(logo);
  }
  const sidebar=manager.shadowRoot.querySelector('extensions-sidebar')?.shadowRoot;
  const promo=sidebar?.querySelector('#moreExtensions');
  if(promo?.previousElementSibling?.classList.contains('separator')) promo.previousElementSibling.style.display='none';
 };
 apply();window.__grancypherSkinTimer=setInterval(apply,500);
 const managerRoot = document.querySelector('extensions-manager')?.shadowRoot;
 if(managerRoot) {
  window.__grancypherSkinObserver = new MutationObserver(apply);
  window.__grancypherSkinObserver.observe(managerRoot,{childList:true,subtree:true});
 }
 window.addEventListener('pagehide',()=>clearInterval(window.__grancypherSkinTimer),{once:true});
})()
)js";
}
#endif
