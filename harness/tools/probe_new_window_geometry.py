"""Opening another shell must preserve a resized game's viewport and footer."""
import argparse
import ctypes
from ctypes import wintypes as wt
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time

from cdp import CDP, _http_get
import probe_dual_pane_fit as fixture

STATE = """(()=>{const rect=e=>{const r=e.getBoundingClientRect();return [r.x,r.y,r.width,r.height]};return {
 viewport:[innerWidth,innerHeight],dpr:devicePixelRatio,origin:performance.timeOrigin,
 game:rect(document.getElementById('mobage-game-container')),
 footer:rect(document.getElementById('game-footer')),
 styles:[...document.querySelectorAll('[style]')].map(e=>[e.id,e.getAttribute('style')]),
 mode:document.documentElement.dataset.grancypherPopupWidth,
 scroll:[scrollX,scrollY],settingWrites:window.settingWrites||0}})()"""


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary',type=Path)
    parser.add_argument('--scale',default='1')
    args=parser.parse_args()
    fixture.enable_dpi_awareness()
    run=Path(tempfile.mkdtemp(prefix='grancypher_new_window_geometry_'))
    fixture.GAME_PAGE='''<!doctype html><title>new-window-geometry</title>
<style>html,body{margin:0}#mobage-game-container{width:320px;zoom:1.5}
#wrapper{width:320px;height:350px;background:#28536b}
#game-footer{height:40px;width:320px;background:#e79c33}
#prt-submenu-contents{position:absolute;left:320px;top:0;width:384px;height:400px}
</style><div id="mobage-game-container" style="zoom:1.5"><div id="wrapper">Game</div>
<div id="game-footer">Back / Home</div></div><div id="prt-submenu-contents">Game menu</div>
<script>const e=window.innerWidth;window.onresize=function(){window.document.webkitIsFullScreen||e===window.innerWidth||window.location.reload()};</script>'''
    server,port=fixture.start_server(run)
    profile=run/'Grancypher/Profiles/Geometry'
    profile.mkdir(parents=True)
    (profile/'settings.json').write_text(json.dumps({
        'HomeUrl':f'https://game.granbluefantasy.jp:{port}/#mypage',
        'CheckForUpdatesOnStartup':False,'RuntimeLogEnabled':True,
        'WindowWidth':850,'WindowHeight':760,'WindowX':100,'WindowY':60,
        'ToolOrder':['new-window','fit'],
        'AutoCropGameContentOnPageLoad':True,'HidePageScrollbars':True}),encoding='utf8')
    env={k:v for k,v in os.environ.items() if not k.startswith('GRANCYPHER_')}
    env.update(LOCALAPPDATA=str(run),QT_SCALE_FACTOR=args.scale)
    command=[str(args.binary.resolve()),'--profile','Geometry',
             f'--host-resolver-rules=MAP game.granbluefantasy.jp 127.0.0.1:{port}',
             '--ignore-certificate-errors','--no-proxy-server']
    process=subprocess.Popen(command,cwd=run,env=env,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    user=ctypes.WinDLL('user32')
    user.SendMessageW.argtypes=[wt.HWND,wt.UINT,wt.WPARAM,wt.LPARAM]
    user.GetWindowRect.argtypes=[wt.HWND,ctypes.POINTER(wt.RECT)]
    user.SetWindowPos.argtypes=[wt.HWND,wt.HWND,ctypes.c_int,ctypes.c_int,ctypes.c_int,ctypes.c_int,wt.UINT]
    def bounds(hwnd):
        r=wt.RECT();user.GetWindowRect(hwnd,ctypes.byref(r))
        return [r.left,r.top,r.right-r.left,r.bottom-r.top]
    try:
        log=run/'grancypher_host.log'
        fixture.wait_for(lambda:log.exists() and '主窗格主框架加载完成' in log.read_text(encoding='utf8',errors='replace'))
        debug=int(re.search(r'调试端口: (\d+)',log.read_text(encoding='utf8'))[1])
        targets=lambda:[p for p in _http_get('/json/list',debug) if p.get('title')=='new-window-geometry']
        target=fixture.wait_for(lambda:targets() and targets()[0])
        window=fixture.main_window(process.pid)
        with CDP(target['webSocketDebuggerUrl']) as page:
            def ev(expression):
                r=page.send('Runtime.evaluate',{'expression':expression,'returnByValue':True})
                assert 'exceptionDetails' not in r,r
                return r['result'].get('value')
            time.sleep(3)
            origin=ev('performance.timeOrigin')
            for width,height in [(540,640),(470,640)]:
                scale=fixture.window_scale(window)
                user.SendMessageW(window,0x231,0,0)
                user.SetWindowPos(window,None,0,0,round(width*scale),round(height*scale),0x16)
                user.SendMessageW(window,0x232,0,0)
                time.sleep(1)
                ev("(()=>{window.settingWrites=0; for (const key of ['__grancypherScrollbarsHidden','__grancypherElementDraggingEnabled','__grancypherContextMenusDisabled']) { let value=window[key]; Object.defineProperty(window,key,{configurable:true,get(){return value},set(next){++window.settingWrites;value=next}}); }})()")
                before={'bounds':bounds(window),'page':ev(STATE)}
                assert before['page']['origin']==origin,'Resizing reloaded the game'
                footer=before['page']['footer']
                assert footer[1]+footer[3] <= before['page']['viewport'][1],before
                previous_ids={t['id'] for t in targets()}
                expected=len(targets())+1
                driver=run/'open.ps1'
                driver.write_text(r"""param([long]$WindowHandle)
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
$root=[System.Windows.Automation.AutomationElement]::FromHandle([IntPtr]$WindowHandle)
$condition=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty,([string][char]0xf4bf))
$button=$root.FindFirst([System.Windows.Automation.TreeScope]::Descendants,$condition)
if(-not $button){throw 'New window button not found'}
$button.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
""",encoding='utf-8-sig')
                subprocess.run(['powershell','-NoProfile','-File',str(driver),'-WindowHandle',str(window)],check=True,timeout=20)
                fixture.wait_for(lambda:len(targets())>=expected)
                time.sleep(4)
                after={'bounds':bounds(window),'page':ev(STATE)}
                (run/f'{width}.json').write_text(json.dumps({'before':before,'after':after},indent=2),encoding='utf8')
                print(json.dumps({'width':width,'before':before,'after':after}),flush=True)
                assert before==after,'Opening a new window changed the original viewport or game layout'
                new_target=next(t for t in targets() if t['id'] not in previous_ids)
                with CDP(new_target['webSocketDebuggerUrl']) as new_page:
                    new_page.send('Page.reload')
                time.sleep(2)
                assert {'bounds':bounds(window),'page':ev(STATE)}==before, 'Reloading another window changed the original game'
                print('PASS: new window creation and reload leave the original settings and visible footer untouched',flush=True)
                ev('window.__grancypherRefit(true)')
                time.sleep(1)
            print('PASS: opening windows preserves original geometry, page, footer and layout after resizing/refitting')
    finally:
        server.shutdown()
        if process.poll() is None:
            subprocess.run(['taskkill','/PID',str(process.pid),'/T','/F'],capture_output=True)
        print('Artifacts:',run,flush=True)

if __name__=='__main__':main()
