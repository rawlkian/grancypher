import json,os,subprocess,tempfile,time,sys
from pathlib import Path
sys.path.insert(0,str(Path('harness/tools').resolve()))
from probe_profiles_ui import DRIVER
from probe_popup_window import top_level_windows,post_close,wait_for
from probe_sidebar_bookmarks import capture_composed
root=Path(tempfile.mkdtemp(prefix='grancypher_i18n_surfaces_'))
driver=root/'ui.ps1';driver.write_text(DRIVER,'utf-8-sig')
exe=Path('harness/out/grancypher_qt.exe').resolve()
flags=['GRANCYPHER_ABOUT','GRANCYPHER_OPEN_BOOKMARK_MANAGER','GRANCYPHER_OPEN_ICON_MANAGER','GRANCYPHER_OPEN_EXTENSION_MANAGER','GRANCYPHER_OPEN_ACCOUNTS_MENU','GRANCYPHER_OPEN_ADD_BOOKMARK']
for lang in ('SimplifiedChinese','TraditionalChinese','English','Japanese'):
 profile=root/f'Grancypher/Profiles/{lang}';profile.mkdir(parents=True)
 (profile/'settings.json').write_text(json.dumps({'HomeUrl':'data:text/html,<title>ready</title>ready','Language':lang,'CheckForUpdatesOnStartup':False,'LocalCacheEnabled':False}),'utf8')
 for flag in flags:
  env={k:v for k,v in os.environ.items() if not k.startswith(('GRANCYPHER_','QT_'))};env.update(LOCALAPPDATA=str(root));env[flag]='1'
  p=subprocess.Popen([str(exe),'--profile',lang],cwd=root,env=env,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,creationflags=subprocess.CREATE_NO_WINDOW)
  try:
   wait_for(lambda:len(top_level_windows(p.pid))>=2)
   time.sleep(.6)
   r=subprocess.run(['powershell','-NoProfile','-File',str(driver),'-AppPid',str(p.pid),'-Mode','list'],capture_output=True,encoding='utf8',errors='replace',timeout=30)
   assert r.returncode==0,r.stderr
   if flag=='GRANCYPHER_OPEN_ACCOUNTS_MENU':
    import re
    catalog={}
    for file in Path('grancypher/core').glob('localization*.inc'):
     for line in file.read_text('utf8').splitlines():
      if line.startswith('{"'):
       fields=json.loads('['+line.rstrip(',')[1:-1]+']');catalog[fields[0]]=fields
    caption=catalog['用户配置管理…'][{'SimplifiedChinese':0,'TraditionalChinese':1,'English':2,'Japanese':3}[lang]]
    rr=subprocess.run(['powershell','-NoProfile','-File',str(driver),'-AppPid',str(p.pid),'-Mode','invoke','-Name',caption],capture_output=True,encoding='utf8',errors='replace',timeout=30)
    assert rr.returncode==0,rr.stdout+rr.stderr
    time.sleep(.6)
    r=subprocess.run(['powershell','-NoProfile','-File',str(driver),'-AppPid',str(p.pid),'-Mode','list'],capture_output=True,encoding='utf8',errors='replace',timeout=30)
   (root/f'{lang}-{flag}.txt').write_text(r.stdout,'utf8')
   if lang=='English':
    han=[line for line in r.stdout.splitlines() if any('\u4e00'<=c<='\u9fff' for c in line)]
    # The author's proper name is intentionally preserved.
    bad=[line for line in han if not any(x in line for x in ('空野汰輝','空野汰辉'))]
    assert not bad,(flag,bad)
   windows=top_level_windows(p.pid)
   # Managers are separate windows; close them before the host.
   for w in windows:
    if 'Grancypher' not in w['title'] or len(windows)>1:
     post_close(w['hwnd'])
     time.sleep(.3)
     if p.poll() is not None:break
   if p.poll() is None:
    for w in top_level_windows(p.pid):post_close(w['hwnd'])
   assert p.wait(timeout=25)==0
   print('PASS',lang,flag,flush=True)
  finally:
   if p.poll() is None:subprocess.run(['taskkill','/PID',str(p.pid),'/T','/F'],capture_output=True)
print('Artifacts:',root)
