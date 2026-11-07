import json,os,subprocess,tempfile,time,sys
from pathlib import Path
sys.path.insert(0,str(Path('harness/tools').resolve()))
from probe_profiles_ui import DRIVER
from probe_popup_window import top_level_windows,post_close,wait_for
root=Path(tempfile.mkdtemp(prefix='grancypher_welcome_languages_'));driver=root/'ui.ps1';driver.write_text(DRIVER,'utf-8-sig')
exe=Path('harness/out/grancypher_qt.exe').resolve()
catalog={}
for file in Path('grancypher/core').glob('localization*.inc'):
 for line in file.read_text('utf8').splitlines():
  if line.startswith('{"'):
   v=json.loads('['+line.rstrip(',')[1:-1]+']');catalog[v[0]]=v
for idx,lang in enumerate(('SimplifiedChinese','TraditionalChinese','English','Japanese')):
 profile=root/f'Grancypher/Profiles/{lang}';profile.mkdir(parents=True)
 (profile/'settings.json').write_text(json.dumps({'Language':lang,'CheckForUpdatesOnStartup':False}),'utf8')
 env={k:v for k,v in os.environ.items() if not k.startswith(('GRANCYPHER_','QT_'))};env.update(LOCALAPPDATA=str(root),GRANCYPHER_SHOW_WELCOME='1')
 p=subprocess.Popen([str(exe),'--profile',lang],cwd=root,env=env,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,creationflags=subprocess.CREATE_NO_WINDOW)
 try:
  wait_for(lambda:top_level_windows(p.pid));time.sleep(.3)
  for step in range(4):
   r=subprocess.run(['powershell','-NoProfile','-File',str(driver),'-AppPid',str(p.pid),'-Mode','list'],capture_output=True,encoding='utf8',errors='replace',timeout=20)
   assert r.returncode==0,r.stderr
   if lang=='English':
    bad=[x for x in r.stdout.splitlines() if any('\u4e00'<=c<='\u9fff' for c in x) and not any(a in x for a in ('简体中文','繁體中文','日本語'))]
    assert not bad,(step,bad)
   (root/f'{lang}-{step}.txt').write_text(r.stdout,'utf8')
   if step<3:
    caption=catalog['下一步'][idx]
    rr=subprocess.run(['powershell','-NoProfile','-File',str(driver),'-AppPid',str(p.pid),'-Mode','invoke','-Name',caption],capture_output=True,encoding='utf8',errors='replace',timeout=20)
    assert rr.returncode==0,rr.stdout+rr.stderr
    time.sleep(.2)
  for w in top_level_windows(p.pid):post_close(w['hwnd'])
  assert p.wait(timeout=15)==0
  print('PASS',lang,'welcome: 4 pages',flush=True)
 finally:
  if p.poll() is None:subprocess.run(['taskkill','/PID',str(p.pid),'/T','/F'],capture_output=True)
print('Artifacts:',root)
