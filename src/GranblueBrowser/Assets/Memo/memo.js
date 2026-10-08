'use strict';
const $=id=>document.getElementById(id), editor=$('editor'), title=$('title');
let notes=[], selected=null, archived=false, revision=0, savedRevision=0, renderTimer, saveTimer, waiting=false;
const send=(action,extra={})=>window.chrome?.webview?.postMessage({action,...extra});
const snapshot=()=>({id:selected?.Id,title:title.value,content:editor.value,revision,dirty:revision!==savedRevision});
function editable(){return selected&&!selected.IsLocked&&!selected.IsArchived&&!waiting;}
function controls(){
  $('new').disabled=$('import').disabled=waiting;
  editor.disabled=title.disabled=!editable();
  document.querySelectorAll('[data-format],#heading').forEach(b=>b.disabled=!editable());
  ['save','export','archive','lock','delete'].forEach(id=>$(id).disabled=!selected||waiting);
  $('save').disabled=!editable();$('archive').textContent=selected?.IsArchived?'恢复笔记':'存档';
  $('lock').textContent=selected?.IsLocked?'解锁':'锁定';
  $('note-flags').textContent=[selected?.IsArchived?'已存档':'',selected?.IsLocked?'已锁定':''].filter(Boolean).join(' · ');
}
function renderList(){
  const query=$('search').value.toLocaleLowerCase(), visible=notes.filter(n=>n.IsArchived===archived&&(!query||(n.Title+'\n'+n.Content).toLocaleLowerCase().includes(query)));
  $('count').textContent=notes.filter(n=>!n.IsArchived).length;$('notes').replaceChildren();
  $('active-tab').classList.toggle('selected',!archived);$('archive-tab').classList.toggle('selected',archived);
  for(const note of visible){
    const b=document.createElement('button');b.className='note-card'+(note.Id===selected?.Id?' selected':'');b.setAttribute('role','listitem');
    const h=document.createElement('strong');h.textContent=(note.IsLocked?'▣ ':'')+note.Title;
    const p=document.createElement('p');p.textContent=note.Content.replace(/[#*>`|_[\]~-]/g,'').trim().slice(0,140)||'空白笔记';
    const small=document.createElement('small');small.textContent=new Date(note.UpdatedAt).toLocaleString(undefined,{month:'short',day:'numeric',hour:'2-digit',minute:'2-digit'});
    b.append(h,p,small);b.onclick=()=>{if(waiting||note.Id===selected?.Id)return;flush();waiting=true;controls();send('select',{id:note.Id});};$('notes').append(b);
  }
  if(!visible.length){const p=document.createElement('p');p.className='empty tiny';p.textContent=query?'无搜索结果':archived?'暂无存档':'暂无笔记';$('notes').append(p);}
}
function stats(){ $('word-count').textContent=[...new Intl.Segmenter(undefined,{granularity:'grapheme'}).segment(editor.value)].length+' 字'; }
function changed(){
  if(!editable())return;revision++;$('status').textContent='尚未保存';stats();
  clearTimeout(renderTimer);renderTimer=setTimeout(()=>send('render',snapshot()),80);
  clearTimeout(saveTimer);saveTimer=setTimeout(flush,650);
}
function flush(){clearTimeout(saveTimer);if(editable()&&revision!==savedRevision){$('status').textContent='正在保存…';send('save',snapshot());}}
function insert(before,after='',fallback='文字'){
  if(!editable())return;
  const start=editor.selectionStart,end=editor.selectionEnd,text=editor.value.slice(start,end)||fallback;
  editor.setRangeText(before+text+after,start,end,'select');editor.focus();changed();
}
function lines(prefix){
  if(!editable())return;
  const start=editor.value.lastIndexOf('\n',editor.selectionStart-1)+1;
  const end=editor.value.indexOf('\n',editor.selectionEnd);const stop=end<0?editor.value.length:end;
  const replacement=editor.value.slice(start,stop).split('\n').map((line,i)=>prefix.replace('{n}',i+1)+line).join('\n');
  editor.setRangeText(replacement,start,stop,'select');editor.focus();changed();
}
const formats={bold:()=>insert('**','**'),italic:()=>insert('*','*'),strike:()=>insert('~~','~~'),quote:()=>lines('> '),list:()=>lines('- '),ordered:()=>lines('{n}. '),task:()=>lines('- [ ] '),code:()=>insert('\n```text\n','\n```\n','在这里输入代码'),link:()=>insert('[','](https://example.com)','链接文字'),image:()=>insert('![','](https://example.com/image.png)','图片说明'),rule:()=>insert('\n\n---\n\n','',''),table:()=>insert('\n| 列一 | 列二 |\n| --- | --- |\n| 内容 | 内容 |\n','','')};
document.querySelectorAll('[data-format]').forEach(b=>b.onclick=()=>formats[b.dataset.format]());
$('heading').onchange=()=>{
  if(!editable())return;
  const level=$('heading').value;if(level==='')return;
  const start=editor.value.lastIndexOf('\n',editor.selectionStart-1)+1;
  const end=editor.value.indexOf('\n',start);const stop=end<0?editor.value.length:end;
  const content=editor.value.slice(start,stop).replace(/^#{1,6}\s+/,'')||'标题';
  editor.setRangeText((level==='0'?'':'#'.repeat(Number(level))+' ')+content,start,stop,'select');editor.focus();changed();$('heading').value='';
};
document.querySelectorAll('[data-view]').forEach(b=>b.onclick=()=>{document.querySelector('.compose').dataset.view=b.dataset.view;document.querySelectorAll('button[data-view]').forEach(x=>x.classList.toggle('selected',x===b));});
editor.oninput=title.oninput=changed;
editor.onkeydown=e=>{
  if(e.ctrlKey&&(e.key.toLowerCase()==='b'||e.key.toLowerCase()==='i')){e.preventDefault();formats[e.key.toLowerCase()==='b'?'bold':'italic']();}
  if(e.key==='Tab'&&editable()){e.preventDefault();editor.setRangeText('    ',editor.selectionStart,editor.selectionEnd,'end');changed();}
};
document.addEventListener('keydown',e=>{
  if((e.ctrlKey||e.metaKey)&&e.key.toLowerCase()==='s'){e.preventDefault();flush();}
  if((e.ctrlKey||e.metaKey)&&e.shiftKey&&e.key.toLowerCase()==='m'){e.preventDefault();setMinimal(!document.body.classList.contains('minimal'));}
  if(e.key==='Escape'&&document.body.classList.contains('minimal')&&!$('delete-confirm').open){e.preventDefault();setMinimal(false);}
});
function setMinimal(enabled,notify=true){document.body.classList.toggle('minimal',enabled);$('minimal').setAttribute('aria-pressed',String(enabled));if(notify)send('minimal',{enabled});}
$('minimal').onclick=()=>setMinimal(true);
$('new').onclick=()=>{if(waiting)return;flush();waiting=true;controls();send('new');};
$('import').onclick=()=>{flush();send('import');};
$('save').onclick=()=>{clearTimeout(saveTimer);if(editable()){send('save',snapshot());$('status').textContent='正在保存…';}};
for(const action of ['export','archive','lock'])$(action).onclick=()=>{if(!selected||waiting)return;flush();if(action!=='export'){waiting=true;controls();}send(action,{id:selected.Id});};
$('delete').onclick=()=>{if(selected)$('delete-confirm').showModal();};
$('cancel-delete').onclick=()=>$('delete-confirm').close();
$('confirm-delete').onclick=()=>{clearTimeout(saveTimer);$('delete-confirm').close();if(selected){waiting=true;controls();send('delete',{id:selected.Id});}};
$('search').oninput=renderList;
$('active-tab').onclick=()=>{archived=false;renderList();};$('archive-tab').onclick=()=>{archived=true;renderList();};
$('toggle-list').onclick=()=>{const visible=document.querySelector('.workspace').classList.contains('list-hidden');setList(visible);send('list',{visible});};
function setList(visible){document.querySelector('.workspace').classList.toggle('list-hidden',!visible);$('toggle-list').setAttribute('aria-pressed',String(visible));}
$('preview').addEventListener('click',e=>{const a=e.target.closest('a');if(a){e.preventDefault();send('openLink',{url:a.href});}});
window.memo={snapshot,prepareFlush(){clearTimeout(saveTimer);clearTimeout(renderTimer);},receive(message){
  if(message.type==='config'){document.documentElement.dataset.mdColorScheme=message.dark?'slate':'default';setList(message.listVisible);setMinimal(message.minimal,false);return;}
  if(message.type==='render'){if(message.id===selected?.Id&&message.revision===revision)$('preview').innerHTML=message.html;return;}
  if(message.type==='error'){waiting=false;controls();$('status').textContent='操作失败：'+message.message;return;}
  if(message.type==='saved'){if(message.id===selected?.Id){savedRevision=Math.max(savedRevision,message.revision);$('status').textContent=revision===savedRevision?'已保存':'尚未保存';$('state').textContent='更新于 '+new Date().toLocaleTimeString();}notes=message.notes;renderList();return;}
  if(message.type==='state'){
    notes=message.notes;selected=notes.find(n=>n.Id===message.id)||null;waiting=false;
    clearTimeout(saveTimer);clearTimeout(renderTimer);revision=savedRevision=0;
    title.value=selected?.Title||'';editor.value=selected?.Content||'';
    $('preview').innerHTML=message.html||'<div class="empty">暂无笔记</div>';
    $('state').textContent=selected?'更新于 '+new Date(selected.UpdatedAt).toLocaleString():'暂无笔记';
    $('status').textContent='已保存';if(selected)archived=selected.IsArchived;controls();stats();renderList();
  }
}};
window.chrome?.webview?.addEventListener('message',e=>window.memo.receive(e.data));
controls();send('ready');
