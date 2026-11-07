"""Verify homepage presets through the actual settings UI and save path."""
import json, os, subprocess, sys, tempfile, time
from pathlib import Path
from probe_profiles_ui import DRIVER
from probe_popup_window import wait_for, top_level_windows, post_close
from probe_sidebar_bookmarks import capture_composed
binary=Path(sys.argv[1]).resolve()
for theme in ('Light','Dark'):
 run=Path(tempfile.mkdtemp(prefix='grancypher_home_presets_'))
 profile=run/'Grancypher/Profiles/Home';profile.mkdir(parents=True)
 settings=profile/'settings.json'
 settings.write_text(json.dumps({'HomeUrl':'about:blank','CheckForUpdatesOnStartup':False,
  'RuntimeLogEnabled':True,'ColorMode':theme}),encoding='utf-8')
 driver=run/'ui.ps1';driver.write_text(DRIVER,encoding='utf-8-sig')
 env={k:v for k,v in os.environ.items() if not k.startswith('GRANCYPHER_')}
 env.update(LOCALAPPDATA=str(run),GRANCYPHER_SETTINGS_PAGE='常规')
 p=subprocess.Popen([str(binary),'--profile','Home'],cwd=run,env=env,
  stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,creationflags=subprocess.CREATE_NO_WINDOW)
 def ui(mode,name=''):
  r=subprocess.run(['powershell','-NoProfile','-ExecutionPolicy','Bypass','-File',str(driver),
   '-AppPid',str(p.pid),'-Mode',mode,'-Name',name],capture_output=True,encoding='utf-8',errors='replace',timeout=20)
  assert r.returncode==0,r.stdout+r.stderr
  return r.stdout
 try:
  wait_for(lambda:any(w['title']=='设置' for w in top_level_windows(p.pid)))
  wait_for(lambda:'Steam服' in ui('list'))
  for name,url in [('Steam服','https://steam.granbluefantasy.com/#mypage'),
                   ('官服','https://game.granbluefantasy.jp/#mypage')]:
   ui('invoke',name);ui('invoke','应用')
   wait_for(lambda:json.loads(settings.read_text(encoding='utf-8-sig'))['HomeUrl']==url)
  window=next(w['hwnd'] for w in top_level_windows(p.pid) if w['title']=='设置')
  capture_composed(window).save(run/'settings.png')
  ui('invoke','确定')
  for w in top_level_windows(p.pid):post_close(w['hwnd'])
  assert p.wait(timeout=25)==0
  print('PASS:',theme,'official/Steam preset and Apply persistence; screenshot:',run/'settings.png',flush=True)
 finally:
  if p.poll() is None:subprocess.run(['taskkill','/PID',str(p.pid),'/T','/F'],capture_output=True)
