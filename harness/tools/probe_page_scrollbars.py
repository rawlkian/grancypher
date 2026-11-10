"""Native Fluent overlay, live hide/apply/cancel/navigation regression."""
import argparse
import ctypes as c
from ctypes import wintypes as w
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import threading
import time
from PIL import Image
from cdp import CDP, _http_get
from probe_dual_pane_fit import find_top_windows, close_window, main_window, _descendants, enable_dpi_awareness

ROOT=Path(__file__).resolve().parents[2]
HTML=b"""<!doctype html><meta charset='utf-8'><title>overlay-scrollbar-fixture</title>
<style>html,body{margin:0;background:rgb(23,57,74)}body{width:2400px;height:4000px}
#nested{position:absolute;left:40px;top:80px;width:180px;height:160px;overflow:auto;border:0;background:#345}
#nested div{width:900px;height:1400px}</style><div id='nested'><div></div></div>"""

def wait_for(fn,seconds=35):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        value=fn()
        if value:return value
        time.sleep(.1)
    raise TimeoutError('scrollbar probe timed out')

def main():
    parser=argparse.ArgumentParser();parser.add_argument('--binary',type=Path,default=ROOT/'harness/out/grancypher_qt.exe')
    args=parser.parse_args();enable_dpi_awareness();run=Path(tempfile.mkdtemp(prefix='grancypher_scrollbars_'));profile=run/'Grancypher/Profiles/Scrollbars'
    profile.mkdir(parents=True)
    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            self.send_response(200);self.send_header('Content-Type','text/html');self.send_header('Content-Length',str(len(HTML)));self.end_headers();self.wfile.write(HTML)
        def log_message(self,*_):pass
    server=ThreadingHTTPServer(('127.0.0.1',0),Handler);threading.Thread(target=server.serve_forever,daemon=True).start()
    url=f'http://127.0.0.1:{server.server_port}/'
    (profile/'settings.json').write_text(json.dumps({'HomeUrl':url,'CheckForUpdatesOnStartup':False,
        'AutoCropGameContentOnPageLoad':False,'HidePageScrollbars':False,'RuntimeLogEnabled':True}),encoding='utf-8')
    env=dict(os.environ,LOCALAPPDATA=str(run),GRANCYPHER_SETTINGS_PAGE='外观')
    env.pop('GRANCYPHER_BACKDROP_PROBE',None);env.pop('CEF_CRASH_REPORTER_SERVER_URL',None)
    u=c.WinDLL('user32');u.GetWindowTextW.argtypes=[w.HWND,w.LPWSTR,c.c_int];u.IsWindowVisible.argtypes=[w.HWND]
    with (run/'stderr.log').open('w') as output:
        process=subprocess.Popen([str(args.binary.resolve()),'--profile','Scrollbars'],cwd=run,env=env,
            stdout=output,stderr=output,creationflags=subprocess.CREATE_NO_WINDOW)
        def log():
            assert process.poll() is None, f'Host exited {process.returncode}'
            path=run/'grancypher_host.log';return path.read_text(encoding='utf-8',errors='replace') if path.exists() else ''
        try:
            port=int(wait_for(lambda:re.search(r'调试端口: (\d+)',log())).group(1))
            target=wait_for(lambda:next((t for t in _http_get('/json/list',port) if t['type']=='page'),None))
            def dialog():
                for h in find_top_windows(process.pid):
                    text=c.create_unicode_buffer(256);u.GetWindowTextW(h,text,256)
                    if text.value=='设置' and u.IsWindowVisible(h):return h
            hwnd=wait_for(dialog)
            def action(name):
                result=subprocess.run(['powershell.exe','-NoProfile','-ExecutionPolicy','Bypass','-File',str(ROOT/'harness/tools/probe_scrollbar_setting.ps1'),
                    '-SettingsHwnd',str(hwnd),'-AppPid',str(process.pid),'-Action',name],capture_output=True,timeout=20)
                assert result.returncode==0,result.stdout.decode(errors='replace')+result.stderr.decode(errors='replace')
                time.sleep(.35)
            with CDP(target['webSocketDebuggerUrl']) as channel:
                def value(expression):return channel.send('Runtime.evaluate',{'expression':expression,'returnByValue':True})['result'].get('value')
                wait_for(lambda:value('document.readyState')=='complete')
                layout=value('({root:innerWidth-document.documentElement.clientWidth,nested:document.querySelector("#nested").offsetWidth-document.querySelector("#nested").clientWidth,custom:!!document.getElementById("grancypher-page-scrollbars")})')
                assert layout=={'root':0,'nested':0,'custom':False},layout
                def screenshot(name):
                    # Outside the nested pane (x=40..220,y=80..240), so the
                    # wheel tests document scrolling rather than nested scrolling.
                    # Capture the actual composed window, without changing any
                    # renderer preferences via a second DevTools screenshot session.
                    from windows_capture import WindowsCapture
                    top=main_window(process.pid);ready=threading.Event();frames=[]
                    capture=WindowsCapture(window_hwnd=top,cursor_capture=False,draw_border=False,secondary_window=False)
                    @capture.event
                    def on_frame_arrived(frame,control):
                        frames[:]=[frame.frame_buffer.copy()];ready.set()
                    @capture.event
                    def on_closed():ready.set()
                    control=capture.start_free_threaded()
                    try:
                        assert ready.wait(10) and frames,'No composed window frame'
                        channel.send('Input.dispatchMouseEvent',{'type':'mouseWheel','x':300,'y':300,'deltaX':0,'deltaY':260})
                        time.sleep(.2)
                        full=Image.fromarray(frames[-1][:,:,[2,1,0,3]])
                    finally:control.stop()
                    u.GetWindowRect.argtypes=[w.HWND,c.POINTER(w.RECT)]
                    u.GetClassNameW.argtypes=[w.HWND,w.LPWSTR,c.c_int]
                    outer=w.RECT();u.GetWindowRect(top,c.byref(outer))
                    panes=[]
                    for child in _descendants(top):
                        cls=c.create_unicode_buffer(256);u.GetClassNameW(child,cls,256)
                        if cls.value.startswith('Chrome_WidgetWin'):
                            r=w.RECT();u.GetWindowRect(child,c.byref(r))
                            if r.right-r.left>100 and r.bottom-r.top>100:panes.append(r)
                    r=max(panes,key=lambda r:(r.right-r.left)*(r.bottom-r.top))
                    image=full.crop((r.left-outer.left,r.top-outer.top,r.right-outer.left,r.bottom-outer.top)).convert('RGB')
                    image.save(run/(name+'.png'))
                    # Only the thumb should change right-edge pixels; no track background.
                    rows=sum(any(max(abs(v-b) for v,b in zip(image.getpixel((x,y)),(23,57,74)))>18
                        for x in range(image.width-10,image.width)) for y in range(20,image.height-20))
                    return {'rows':rows,'height':image.height,'scroll':value('scrollY')}
                visible=screenshot('visible')
                assert 8<visible['rows']<visible['height']*.65,visible
                action('toggle');wait_for(lambda:'已隐藏页面滚动条' in log())
                hidden=screenshot('hidden-immediate')
                assert hidden['rows']==0 and hidden['scroll']>visible['scroll'],hidden
                assert value('getComputedStyle(document.querySelector("#nested")).scrollbarWidth')=='none'
                assert value('innerWidth-document.documentElement.clientWidth')==0
                action('toggle');shown=screenshot('shown-immediate');assert shown['rows']>8,shown
                action('toggle');action('apply')
                assert json.loads((profile/'settings.json').read_text(encoding='utf-8'))['HidePageScrollbars'] is True
                action('toggle');assert screenshot('unsaved-visible')['rows']>8
                action('cancel');assert screenshot('cancel-restored-hidden')['rows']==0
                channel.send('Page.navigate',{'url':url+'next'})
                wait_for(lambda:value('location.pathname')=='/next' and value('document.readyState')=='complete')
                assert screenshot('navigation-hidden')['rows']==0
                result={'layout':layout,'visible':visible,'hidden':hidden,'immediate':True,'apply_persisted':True,'cancel_restored':True,'navigation_hidden':True}
            close_window(process.pid);assert process.wait(timeout=25)==0
            # Reload the saved profile in a fresh process: creation-time renderer
            # configuration must hide bars before later load callbacks as well.
            (run/'grancypher_host.log').unlink()
            env.pop('GRANCYPHER_SETTINGS_PAGE',None)
            process=subprocess.Popen([str(args.binary.resolve()),'--profile','Scrollbars'],cwd=run,env=env,
                stdout=output,stderr=output,creationflags=subprocess.CREATE_NO_WINDOW)
            port=int(wait_for(lambda:re.search(r'调试端口: (\d+)',log())).group(1))
            target=wait_for(lambda:next((t for t in _http_get('/json/list',port) if t['type']=='page'),None))
            with CDP(target['webSocketDebuggerUrl']) as channel:
                wait_for(lambda:value('document.readyState')=='complete')
                startup=screenshot('restart-hidden')
                assert startup['rows']==0 and startup['scroll']>0,startup
                result['restart_hidden']=True
            close_window(process.pid);assert process.wait(timeout=25)==0
            (run/'result.json').write_text(json.dumps(result,indent=2),encoding='utf-8');print(json.dumps(result,indent=2));print('Artifacts:',run)
        finally:
            server.shutdown()
            if process.poll() is None:
                close_window(process.pid)
                try:process.wait(timeout=15)
                except subprocess.TimeoutExpired:
                    close_window(process.pid);process.wait(timeout=15)
            print('Log:',run/'grancypher_host.log')

if __name__=='__main__':main()
