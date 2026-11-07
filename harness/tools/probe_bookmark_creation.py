"""Bookmark creation cancellation, validation, persistence and shell confirmation."""
import json, os, subprocess, sys, tempfile, time
from pathlib import Path
from probe_profiles_ui import DRIVER
from probe_popup_window import top_level_windows, post_close
from probe_dual_pane_fit import wait_for, enable_dpi_awareness
from probe_sidebar_bookmarks import capture_composed

def main():
    enable_dpi_awareness()
    binary=Path(sys.argv[1]).resolve()
    run=Path(tempfile.mkdtemp(prefix='grancypher_bookmark_creation_'))
    profile=run/'Grancypher/Profiles/Creation';profile.mkdir(parents=True)
    (profile/'settings.json').write_text(json.dumps({'HomeUrl':'about:blank','CheckForUpdatesOnStartup':False,'RuntimeLogEnabled':True}),encoding='utf8')
    data=profile/'bookmarks.json';data.write_text('[]',encoding='utf8')
    driver=DRIVER.replace('[string]$Value)', '[string]$Value,[string]$Scope)')
    driver=driver.replace("if($Mode -eq 'list') {", '''
if($Scope) {
 $container=$all | Where-Object {$_.Current.Name -eq $Scope -and ($_.Current.ControlType -eq [System.Windows.Automation.ControlType]::Window -or $_.Current.ControlType -eq [System.Windows.Automation.ControlType]::Pane)} | Select-Object -First 1
 if(-not $container) {throw ('Missing window: '+$Scope)}
 $all=@($container)
 foreach($element in $container.FindAll([System.Windows.Automation.TreeScope]::Descendants,[System.Windows.Automation.Condition]::TrueCondition)) {$all+=,$element}
}
if($Mode -eq 'set') {
 $edit=$all | Where-Object {$_.Current.Name -eq $Name -and $_.Current.ControlType -eq [System.Windows.Automation.ControlType]::Edit} | Select-Object -First 1
 if(-not $edit) {throw ('Missing edit: '+$Name)}
 $edit.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern).SetValue($Value)
 exit
}
if($Mode -eq 'list') {''')
    path=run/'driver.ps1';path.write_text(driver,encoding='utf-8-sig')
    env={k:v for k,v in os.environ.items() if not k.startswith(('GRANCYPHER_','QT_'))}
    env.update(LOCALAPPDATA=str(run),GRANCYPHER_OPEN_BOOKMARK_MANAGER='1')
    p=subprocess.Popen([str(binary),'--profile','Creation'],cwd=run,env=env,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,creationflags=subprocess.CREATE_NO_WINDOW)
    def ui(mode,name='',value='',scope=''):
        result=subprocess.run(['powershell','-NoProfile','-File',str(path),'-AppPid',str(p.pid),'-Mode',mode,'-Name',name,'-Value',value,'-Scope',scope],capture_output=True,encoding='utf8',errors='replace',timeout=20)
        assert result.returncode==0,result.stdout+result.stderr
        time.sleep(.15)
        return result.stdout
    def window(name):return next((w for w in top_level_windows(p.pid) if w['title']==name),None)
    def saved():return json.loads(data.read_text(encoding='utf-8-sig'))
    manager='Grancypher · 书签管理器'
    try:
        wait_for(lambda:window(manager))
        ui('invoke','新建书签',scope=manager);wait_for(lambda:window('新建书签'))
        ui('invoke','取消',scope='新建书签');assert saved()==[]
        ui('invoke','新建文件夹',scope=manager);wait_for(lambda:window('新建文件夹'))
        assert 'ControlType.Edit|网址' not in ui('list',scope='新建文件夹')
        ui('set','名称','测试文件夹','新建文件夹')
        capture_composed(window('新建文件夹')['hwnd']).save(run/'folder.png')
        ui('invoke','新建',scope='新建文件夹');wait_for(lambda:len(saved())==1)
        folder=saved()[0];assert folder['IsFolder']
        ui('invoke','新建书签',scope=manager);wait_for(lambda:window('新建书签'))
        ui('set','名称','测试书签','新建书签')
        ui('set','网址','invalid','新建书签');ui('invoke','新建',scope='新建书签')
        assert window('新建书签') and len(saved())==1
        ui('set','网址','https://example.com/new','新建书签')
        capture_composed(window('新建书签')['hwnd']).save(run/'bookmark.png')
        ui('invoke','新建',scope='新建书签');wait_for(lambda:len(saved())==2)
        bookmark=next(x for x in saved() if not x['IsFolder']);assert bookmark['ParentId']==folder['Id']
        ui('invoke','文字图标…',scope=manager);wait_for(lambda:window('自定义文字图标'))
        capture_composed(window('自定义文字图标')['hwnd']).save(run/'icon.png')
        ui('invoke','自选颜色',scope='自定义文字图标');wait_for(lambda:window('自定义强调色'))
        capture_composed(window('自定义强调色')['hwnd']).save(run/'icon-color.png')
        ui('invoke','取消',scope='自定义强调色')
        ui('invoke','取消',scope='自定义文字图标')
        ui('invoke','删除',scope=manager);wait_for(lambda:window('删除书签'))
        capture_composed(window('删除书签')['hwnd']).save(run/'delete.png')
        ui('invoke','取消',scope='删除书签');assert len(saved())==2
        ui('invoke','删除',scope=manager);wait_for(lambda:window('删除书签'))
        ui('invoke','删除',scope='删除书签');wait_for(lambda:len(saved())==1)
        print('PASS: creation cancel, folder fields, URL validation, parent selection, persisted creation, delete cancel/confirm')
        for w in top_level_windows(p.pid):post_close(w['hwnd'])
        assert p.wait(timeout=25)==0
    finally:
        if p.poll() is None:subprocess.run(['taskkill','/PID',str(p.pid),'/T','/F'],capture_output=True)
        print('Artifacts:',run)
if __name__=='__main__':main()
