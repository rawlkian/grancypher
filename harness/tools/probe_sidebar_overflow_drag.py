"""Exercise repeated shrinking below tool content height and expanding back."""
import json, os, subprocess, sys, tempfile
from pathlib import Path
from probe_extension_window_model import wait_for, close_window
binary=Path(sys.argv[1]).resolve()
for order in (['Tools','Bookmarks','Navigation'],['Navigation','Bookmarks','Tools']):
 run=Path(tempfile.mkdtemp(prefix='grancypher_overflow_drag_'))
 profile=run/'Grancypher/Profiles/Overflow';profile.mkdir(parents=True)
 (profile/'settings.json').write_text(json.dumps({'HomeUrl':'about:blank',
  'CheckForUpdatesOnStartup':False,'RuntimeLogEnabled':True,'WindowHeight':950,
  'SidebarSectionOrder':order,'SidebarSectionWeights':{'Tools':0.7,'Bookmarks':0.15,'Navigation':0.15}}),encoding='utf-8')
 env={k:v for k,v in os.environ.items() if not k.startswith('GRANCYPHER_')}
 env.update(LOCALAPPDATA=str(run),GRANCYPHER_SIDEBAR_SELFTEST='overflow')
 p=subprocess.Popen([str(binary),'--profile','Overflow'],cwd=run,env=env,
  stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,creationflags=subprocess.CREATE_NO_WINDOW)
 try:
  log=run/'grancypher_host.log'
  def text():return log.read_text(encoding='utf-8',errors='replace') if log.exists() else ''
  wait_for(lambda:'侧栏收纳拖动自检 ' in text())
  assert '侧栏收纳拖动自检 PASS' in text(),text()[-6000:]
  wait_for(lambda:'主框架加载完成' in text())
  close_window(p.pid);assert p.wait(timeout=25)==0
  print('PASS: repeated collapse/expand with tools at',order.index('Tools'))
 finally:
  if p.poll() is None:subprocess.run(['taskkill','/PID',str(p.pid),'/T','/F'],capture_output=True)
  print('Artifacts:',run)
