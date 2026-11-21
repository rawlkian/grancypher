"""Real keyboard/mouse shortcut routing with hover differing from page focus."""
import ctypes as c
from ctypes import wintypes as w
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
import json,os,re,subprocess,sys,tempfile,threading,time
from pathlib import Path
from cdp import CDP,_http_get
from probe_dual_pane_fit import enable_dpi_awareness,_descendants,main_window,wait_for

u=c.WinDLL('user32');u.GetWindowRect.argtypes=[w.HWND,c.POINTER(w.RECT)];u.GetParent.argtypes=[w.HWND];u.GetParent.restype=w.HWND
u.GetClassNameW.argtypes=[w.HWND,w.LPWSTR,c.c_int];u.SetForegroundWindow.argtypes=[w.HWND]
u.mouse_event.argtypes=[w.DWORD,w.DWORD,w.DWORD,w.DWORD,c.c_size_t]
def cls(h):
 b=c.create_unicode_buffer(128);u.GetClassNameW(h,b,128);return b.value
def centers(top):
 result=[]
 for h in _descendants(top):
  if cls(h).startswith('Chrome_WidgetWin') and cls(u.GetParent(h)).startswith('Qt'):
   r=w.RECT();u.GetWindowRect(h,c.byref(r))
   if r.right-r.left>100:result.append(((r.left+r.right)//2,(r.top+r.bottom)//2))
 return sorted(set(result))
def move(p):u.SetCursorPos(*p);time.sleep(.15)
def click(p):
 move(p);u.mouse_event(2,0,0,0,0);u.mouse_event(4,0,0,0,0);time.sleep(.25)
def key():
 pid=w.DWORD();u.GetWindowThreadProcessId(u.GetForegroundWindow(),c.byref(pid));assert pid.value==TEST_PID,'Foreground changed; refusing to inject input'
 u.keybd_event(0x12,0,0,0);u.keybd_event(0x4a,0,0,0);u.keybd_event(0x4a,0,2,0);u.keybd_event(0x12,0,2,0)
def f5():
 pid=w.DWORD();u.GetWindowThreadProcessId(u.GetForegroundWindow(),c.byref(pid));assert pid.value==TEST_PID
 u.keybd_event(0x74,0,0,0);u.keybd_event(0x74,0,2,0)
def mouse(down=True):u.mouse_event(0x80 if down else 0x100,0,0,1,0)
def ev(page,s):return page.send('Runtime.evaluate',{'expression':s,'returnByValue':True})['result'].get('value')
class Handler(BaseHTTPRequestHandler):
 def do_GET(self):
  b=b'<title>hover-shortcut-fixture</title><input id="edit"><p>Shortcut target</p>';self.send_response(200);self.send_header('Content-Length',str(len(b)));self.end_headers();self.wfile.write(b)
 def log_message(self,*args):pass

def main():
 enable_dpi_awareness();run=Path(tempfile.mkdtemp(prefix='grancypher_hover_shortcuts_'))
 server=ThreadingHTTPServer(('127.0.0.1',0),Handler);threading.Thread(target=server.serve_forever,daemon=True).start()
 profile=run/'Grancypher/Profiles/Hover';profile.mkdir(parents=True)
 (profile/'settings.json').write_text(json.dumps({'HomeUrl':f'http://127.0.0.1:{server.server_port}/','StartInSplitView':True,'WindowWidth':1000,'WindowHeight':700,'WindowX':10,'WindowY':10,'AutoFitGame':False,'CheckForUpdatesOnStartup':False,'RuntimeLogEnabled':True,'ShortcutBindings':[{'Gesture':'Alt+J','Action':'Reload'},{'Gesture':'F5','Action':'Reload'},{'Gesture':'Mouse4','Action':'Reload'}]}),encoding='utf8')
 env={k:v for k,v in os.environ.items() if not k.startswith('GRANCYPHER_')};env['LOCALAPPDATA']=str(run);env['GRANCYPHER_LOG_KEYS']='1';env['GRANCYPHER_LOG_FOCUS']='1'
 command=[str(Path(sys.argv[1]).resolve()),'--profile','Hover']
 global TEST_PID
 process=subprocess.Popen(command,cwd=run,env=env,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
 TEST_PID=process.pid
 clients=[]
 try:
  log=run/'grancypher_host.log';wait_for(lambda:log.exists() and '副窗格主框架加载完成' in log.read_text(encoding='utf8',errors='replace'))
  port=int(re.search(r'调试端口: (\d+)',log.read_text(encoding='utf8'))[1]);targets=[t for t in _http_get('/json/list',port) if t.get('title')=='hover-shortcut-fixture'];assert len(targets)==2,targets
  clients=[CDP(t['webSocketDebuggerUrl']) for t in targets];top=main_window(process.pid);points=centers(top);assert len(points)==2,points
  message=w.MSG();u.PeekMessageW(c.byref(message),None,0,0,0)
  u.SwitchToThisWindow.argtypes=[w.HWND,w.BOOL];u.SwitchToThisWindow(top,True)
  thread=u.GetWindowThreadProcessId(u.GetForegroundWindow(),None)
  own=c.WinDLL('kernel32').GetCurrentThreadId()
  target_thread=u.GetWindowThreadProcessId(top,None)
  u.AttachThreadInput(own,thread,True);u.AttachThreadInput(own,target_thread,True)
  try:
   u.ShowWindow(w.HWND(top),9);u.BringWindowToTop(w.HWND(top));u.SetForegroundWindow(top)
  finally:
   u.AttachThreadInput(own,target_thread,False);u.AttachThreadInput(own,thread,False)
  assert u.GetForegroundWindow()==top,'Test window could not take foreground; no input injected'
  for p in clients:ev(p,"window.testClicks=0;addEventListener('mousedown',()=>window.testClicks++)")
  click(points[0]);left=next(p for p in clients if ev(p,'window.testClicks')>0);right=next(p for p in clients if p is not left)
  def origins():return [ev(p,'performance.timeOrigin') for p in (left,right)]
  for target in (1,0,1,1):
   click(points[1-target]);before=origins();move(points[target]);key()
   print('keyboard',target,'points',points,'foreground',u.GetForegroundWindow(),'top',top,flush=True)
   wait_for(lambda:origins()[target]!=before[target]);assert origins()[1-target]==before[1-target]
  click(points[0]);before=origins();r=w.RECT();u.GetWindowRect(top,c.byref(r));move((r.left+8,r.top+8));f5();time.sleep(.5);assert origins()==before
  print('PASS: repeated keyboard shortcuts follow hover; F5 outside the page has no focused-page fallback',flush=True)
  for target in (0,1,0,1):
   click(points[1-target]);before=origins();move(points[target]);mouse();move(points[1-target]);mouse(False)
   wait_for(lambda:origins()[target]!=before[target]);assert origins()[1-target]==before[1-target]
  print('PASS: mouse shortcuts cover both panes; release over another pane does not stick',flush=True)
  click(points[0]);ev(left,"document.getElementById('edit').focus()");time.sleep(1.1);before=origins();move(points[1]);key();time.sleep(.5);assert origins()==before
  ev(left,"document.getElementById('edit').blur()");time.sleep(1.1);key();wait_for(lambda:origins()[1]!=before[1])
  print('PASS: input protection releases after blur; shortcuts resume',flush=True)
  old_ids={t['id'] for t in targets}
  subprocess.run(command+['--new-window'],cwd=run,env=env,check=True,timeout=20)
  def new_targets():return [t for t in _http_get('/json/list',port) if t.get('title')=='hover-shortcut-fixture' and t['id'] not in old_ids]
  wait_for(lambda:len(new_targets())==2)
  from probe_popup_window import top_level_windows
  other=next(x['hwnd'] for x in top_level_windows(process.pid) if x['hwnd']!=top and centers(x['hwnd']))
  u.SetWindowPos.argtypes=[w.HWND,w.HWND,c.c_int,c.c_int,c.c_int,c.c_int,w.UINT]
  u.SetWindowPos(top,None,20,30,900,950,0x14);u.SetWindowPos(other,None,940,30,900,950,0x14);time.sleep(.6)
  old_point=centers(top)[0];new_point=centers(other)[0]
  added=[CDP(t['webSocketDebuggerUrl']) for t in new_targets()];clients.extend(added)
  for p in added:ev(p,"window.testClicks=0;addEventListener('mousedown',()=>window.testClicks++)")
  click(new_point);new_left=next(p for p in added if ev(p,'window.testClicks')>0)
  for trigger in (key, lambda:(mouse(),move(old_point),mouse(False)), key):
   click(old_point);before={id(p):ev(p,'performance.timeOrigin') for p in clients};move(new_point);trigger()
   wait_for(lambda:ev(new_left,'performance.timeOrigin')!=before[id(new_left)])
   assert all(ev(p,'performance.timeOrigin')==before[id(p)] for p in clients if p is not new_left)
  print('PASS: keyboard and mouse shortcuts reach newly opened windows while the original retains focus',flush=True)

 finally:
  for p in clients:p.close()
  subprocess.run(['taskkill','/PID',str(process.pid),'/T','/F'],capture_output=True);server.shutdown();print('Artifacts:',run,flush=True)
if __name__=='__main__':main()
