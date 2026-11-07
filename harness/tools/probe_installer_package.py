"""Install to a temporary directory without touching existing uninstall registration."""
import hashlib, json, os, subprocess, sys, tempfile, winreg
from pathlib import Path
from probe_popup_window import wait_for, top_level_windows, post_close
installer=Path(sys.argv[1]).resolve()
source=Path(sys.argv[2]).resolve()
run=Path(tempfile.mkdtemp(prefix='grancypher_installer_'))
target=run/'Installed'
key=r'Software\Microsoft\Windows\CurrentVersion\Uninstall\{E51AA2B3-2075-4AD1-BD9B-18E8EE8CA33C}_is1'
def registration():
 try:
  with winreg.OpenKey(winreg.HKEY_CURRENT_USER,key) as handle:
   return [winreg.EnumValue(handle,i) for i in range(winreg.QueryInfoKey(handle)[1])]
 except FileNotFoundError:return None
before=registration()
subprocess.run([str(installer),'/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART',
 '/NOCLOSEAPPLICATIONS','/NOICONS','/SP-','/SMOKETEST=1',f'/DIR={target}',
 f'/LOG={run / "install.log"}'],check=True,timeout=180)
assert registration()==before,'Existing uninstall registration was modified'
assert not (target/'portable.flag').exists()
assert (target/'unins000.exe').exists()
assert hashlib.file_digest((target/'Grancypher.exe').open('rb'),'sha256').digest()==hashlib.file_digest(source.open('rb'),'sha256').digest()
local=run/'AppData';profile=local/'Grancypher/Profiles/InstallerSmoke';profile.mkdir(parents=True)
(profile/'settings.json').write_text(json.dumps({'HomeUrl':'data:text/html,<title>installer-smoke</title>OK',
 'CheckForUpdatesOnStartup':False,'RuntimeLogEnabled':True}),encoding='utf-8')
env={k:v for k,v in os.environ.items() if not k.startswith(('GRANCYPHER_','QT_'))}
env['LOCALAPPDATA']=str(local)
system=env.get('SystemRoot',env.get('SYSTEMROOT'))
env['PATH']=str(Path(system)/'System32')+os.pathsep+system
p=subprocess.Popen([str(target/'Grancypher.exe'),'--profile','InstallerSmoke'],cwd=run,env=env,
 stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,creationflags=subprocess.CREATE_NO_WINDOW)
try:
 log=run/'grancypher_host.log'
 def loaded():
  assert p.poll() is None, p.returncode
  return log.exists() and '主框架加载完成' in log.read_text(encoding='utf-8',errors='replace')
 wait_for(loaded)
 assert not (target/'Data').exists(),'Installer entered portable mode'
 for window in top_level_windows(p.pid):post_close(window['hwnd'])
 assert p.wait(timeout=25)==0
 print('PASS: installer extraction, latest executable, installed data mode, clean startup/exit; existing registration untouched')
finally:
 if p.poll() is None:subprocess.run(['taskkill','/PID',str(p.pid),'/T','/F'],capture_output=True)
 print('Artifacts:',run)
