"""Regression: an open extension side panel transitions to windows.create."""
import json, os, re, subprocess, sys, tempfile, time
from pathlib import Path
from cdp import CDP, _http_get
from probe_extension_window_model import wait_for, close_window

binary=Path(sys.argv[1]).resolve()
run=Path(tempfile.mkdtemp(prefix='grancypher_panel_window_'))
ext=run/'Extension'; (ext/'src/views/popup').mkdir(parents=True)
(ext/'src/views/sidePanel').mkdir(parents=True)
(ext/'manifest.json').write_text(json.dumps({'manifest_version':3,'name':'Tarou',
 'version':'1.0','permissions':['sidePanel','contextMenus'],
 'side_panel':{'default_path':'src/views/sidePanel/main.html'}}),encoding='utf-8')
(ext/'src/views/sidePanel/main.html').write_text('<title>Embedded Panel</title>panel',encoding='utf-8')
(ext/'src/views/popup/main.html').write_text('<title>Window Panel</title>window',encoding='utf-8')
profile=run/'Grancypher/Profiles/PanelWindow'; profile.mkdir(parents=True)
(profile/'settings.json').write_text(json.dumps({'HomeUrl':'about:blank',
 'CheckForUpdatesOnStartup':False,'RuntimeLogEnabled':True,'ExtensionFolders':[str(ext)]}),encoding='utf-8')
env={k:v for k,v in os.environ.items() if not k.startswith('GRANCYPHER_')}
env.update(LOCALAPPDATA=str(run),GRANCYPHER_TOGGLE_SIDE_PANEL='1')
process=subprocess.Popen([str(binary),'--profile','PanelWindow'],cwd=run,env=env,
 stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,creationflags=subprocess.CREATE_NO_WINDOW)
try:
 log=run/'grancypher_host.log'
 def text():
  if process.poll() is not None: raise AssertionError(f'Host crashed: {process.returncode:#x}; {run}')
  return log.read_text(encoding='utf-8',errors='replace') if log.exists() else ''
 port=int(wait_for(lambda:(re.findall(r'调试端口: (\d+)',text()) or [''])[-1]))
 wait_for(lambda:'辅助浏览器已创建' in text())
 target=wait_for(lambda:next((t for t in _http_get('/json/list',port) if t.get('url','').endswith('/src/views/sidePanel/main.html')),None))
 if '--closed-owner' in sys.argv:
  from probe_popup_window import top_level_windows, post_close
  original={w['hwnd'] for w in top_level_windows(process.pid)}
  subprocess.run([str(binary),'--profile','PanelWindow','--new-window'],cwd=run,env=env,timeout=15,check=True)
  extra=wait_for(lambda:next((w for w in top_level_windows(process.pid) if w['hwnd'] not in original and w['title']=='Grancypher'),None))
  post_close(extra['hwnd'])
  wait_for(lambda:'剩余窗口 1' in text())
 with CDP(target['webSocketDebuggerUrl']) as page:
  page.send('Runtime.evaluate',{'expression':"chrome.windows.create({url:chrome.runtime.getURL('src/views/popup/main.html?WindowPanel'),type:'popup',width:360,height:800})"})
 wait_for(lambda:'已挂到宿主窗口' in text())
 time.sleep(2)
 targets=_http_get('/json/list',port)
 assert any('WindowPanel' in t.get('url','') for t in targets),targets
 assert not any(t.get('url','').endswith('/src/views/sidePanel/main.html') for t in targets),targets
 close_window(process.pid)
 assert process.wait(timeout=25)==0
 print('PASS: open side panel -> window; embedded document closes; host survives and shuts down')
finally:
 if process.poll() is None: subprocess.run(['taskkill','/PID',str(process.pid),'/T','/F'],capture_output=True)
 print('Artifacts:',run)
