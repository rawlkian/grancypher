"""First-run cancellation/resume/completion and settings reopen, all isolated."""
import json, os, subprocess, sys, tempfile, time
from pathlib import Path
from probe_profiles_ui import DRIVER
from probe_popup_window import wait_for, top_level_windows, post_close
from probe_sidebar_bookmarks import capture_composed

binary=Path(sys.argv[1]).resolve()
run=Path(tempfile.mkdtemp(prefix='grancypher_welcome_'))
profile=run/'Grancypher/Profiles/Welcome';profile.mkdir(parents=True)
marker=profile/'welcome-pending.Welcome.flag'
settings=profile/'settings.json'
driver=run/'ui.ps1';driver.write_text(DRIVER,encoding='utf-8-sig')
env={k:v for k,v in os.environ.items() if not k.startswith(('GRANCYPHER_','QT_'))}
env['LOCALAPPDATA']=str(run)
def launch(extra=None):
 current=dict(env);current.update(extra or {})
 return subprocess.Popen([str(binary),'--profile','Welcome'],cwd=run,env=current,
  stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,creationflags=subprocess.CREATE_NO_WINDOW)
def ui(p,mode,name=''):
 r=subprocess.run(['powershell','-NoProfile','-ExecutionPolicy','Bypass','-File',str(driver),
  '-AppPid',str(p.pid),'-Mode',mode,'-Name',name],capture_output=True,encoding='utf-8',errors='replace',timeout=20)
 assert r.returncode==0,r.stdout+r.stderr
 return r.stdout
def welcome(p):
 assert p.poll() is None,p.returncode
 return next((w for w in top_level_windows(p.pid) if '欢迎' in w['title']),None)
def terminate(p):
 if p.poll() is None:subprocess.run(['taskkill','/PID',str(p.pid),'/T','/F'],capture_output=True)

p=launch()
try:
 w=wait_for(lambda:welcome(p))
 time.sleep(1.5);capture_composed(w['hwnd']).save(run/'welcome-intro.png')
 assert marker.exists() and not settings.exists()
 post_close(w['hwnd']);assert p.wait(timeout=15)==0
 assert marker.exists() and not settings.exists()
 print('PASS: true first launch precedes browser creation; cancelling retains pending setup',flush=True)
finally:terminate(p)
settings.write_text(json.dumps({'HomeUrl':'data:text/html,<title>welcome-ready</title>ready',
 'CheckForUpdatesOnStartup':False,'RuntimeLogEnabled':True,'LocalCacheEnabled':False}),encoding='utf-8')
p=launch()
try:
 wait_for(lambda:welcome(p))
 for index in range(3):
  ui(p,'invoke','下一步')
  time.sleep(.25)
  capture_composed(welcome(p)['hwnd']).save(run/f'welcome-step-{index+2}.png')
 ui(p,'invoke','开始使用')
 log=run/'grancypher_host.log'
 wait_for(lambda:'主框架加载完成' in log.read_text(encoding='utf-8',errors='replace'))
 saved=json.loads(settings.read_text(encoding='utf-8-sig'))
 assert not marker.exists() and saved['LocalCacheEnabled'] is False
 assert saved['HighDpiOptimizationEnabled'] is True
 for w in top_level_windows(p.pid):post_close(w['hwnd'])
 assert p.wait(timeout=25)==0
 print('PASS: pending setup resumes; four steps save choices and launch browser',flush=True)
finally:terminate(p)
p=launch({'GRANCYPHER_SETTINGS_PAGE':'常规'})
try:
 wait_for(lambda:any(w['title']=='设置' for w in top_level_windows(p.pid)))
 assert not welcome(p)
 ui(p,'invoke','重新打开欢迎引导');w=wait_for(lambda:welcome(p))
 post_close(w['hwnd']);time.sleep(.3)
 assert p.poll() is None and not marker.exists()
 for w in top_level_windows(p.pid):post_close(w['hwnd'])
 assert p.wait(timeout=25)==0
 print('PASS: completed profiles skip setup; settings reopen and cancellation preserve profile',flush=True)
finally:terminate(p)
print('Artifacts:',run)
