using System.Runtime.CompilerServices;
using GranblueBrowser.Models;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace GranblueBrowser.Services;

public static class LocalizationService
{
    private static readonly ConditionalWeakTable<DependencyObject, Dictionary<string, string>> Originals = new();

    // Keys are the original Simplified Chinese UI strings. User content is not included here.
    private static readonly Dictionary<string, string[]> Strings = new(StringComparer.Ordinal)
    {
        ["设置"] = ["設定", "Settings", "設定"],
        ["Grancypher · 设置"] = ["Grancypher · 設定", "Grancypher · Settings", "Grancypher · 設定"],
        ["常规"] = ["一般", "General", "一般"],
        ["操作优化"] = ["操作最佳化", "Interaction", "操作の最適化"],
        ["启用网页右键菜单"] = ["啟用網頁右鍵選單", "Enable page context menus", "ページの右クリックメニューを有効化"],
        ["开启后可使用 WebView2 的默认右键菜单。"] = ["開啟後可使用 WebView2 的預設右鍵選單。", "Use the default WebView2 context menu when enabled.", "有効にすると WebView2 の標準右クリックメニューを使用できます。"],
        ["允许拖拽图片等网页元素"] = ["允許拖曳圖片等網頁元素", "Allow dragging page elements", "画像などのページ要素のドラッグを許可"],
        ["开启后可拖动网页中的图片、链接及其他支持拖拽的元素。"] = ["開啟後可拖曳網頁中的圖片、連結及其他支援拖曳的元素。", "Drag images, links, and other draggable page elements when enabled.", "有効にすると画像、リンクなどの対応するページ要素をドラッグできます。"],
        ["连接"] = ["連線", "Connection", "接続"],
        ["外观"] = ["外觀", "Appearance", "外観"],
        ["书签栏"] = ["書籤列", "Bookmark bar", "ブックマークバー"],
        ["太郎"] = ["太郎", "Tarou", "太郎"],
        ["用户脚本"] = ["使用者腳本", "User scripts", "ユーザースクリプト"],
        ["快捷键"] = ["快速鍵", "Shortcuts", "ショートカット"],
        ["速达键"] = ["速達鍵", "Quick access", "クイックアクセス"],
        ["速达网址已保存："] = ["速達網址已儲存：", "Quick access URL saved: ", "クイックアクセスURLを保存しました："],
        ["保存速达网址失败："] = ["儲存速達網址失敗：", "Could not save quick access URL: ", "クイックアクセスURLを保存できませんでした："],
        ["当前页面没有可保存的 HTTP 或 HTTPS 网址。"] = ["目前頁面沒有可儲存的 HTTP 或 HTTPS 網址。", "The current page has no HTTP or HTTPS URL to save.", "現在のページには保存できるHTTPまたはHTTPSのURLがありません。"],
        ["速达（左键打开，右键设为当前网址）"] = ["速達（左鍵開啟，右鍵設為目前網址）", "Quick access (left-click to open, right-click to save current URL)", "クイックアクセス（左クリックで開く、右クリックで現在のURLを保存）"],
        ["请先右键点击速达按钮，将当前网址设为速达网址。"] = ["請先右鍵點擊速達按鈕，將目前網址設為速達網址。", "Right-click Quick access to save the current URL first.", "クイックアクセスを右クリックして、現在のURLを保存してください。"],
        ["数据与缓存"] = ["資料與快取", "Data and cache", "データとキャッシュ"],
        ["偏好设置"] = ["偏好設定", "Preferences", "環境設定"],
        ["界面语言"] = ["介面語言", "Interface language", "表示言語"],
        ["主页地址"] = ["首頁網址", "Home page URL", "ホームページ URL"],
        ["代理模式"] = ["代理模式", "Proxy mode", "プロキシモード"],
        ["使用系统代理"] = ["使用系統代理", "Use system proxy", "システムプロキシを使用"],
        ["直连"] = ["直接連線", "Direct connection", "直接接続"],
        ["手动设置"] = ["手動設定", "Manual setup", "手動設定"],
        ["PAC 自动代理脚本"] = ["PAC 自動代理腳本", "PAC proxy script", "PAC プロキシスクリプト"],
        ["手动代理地址"] = ["手動代理位址", "Manual proxy address", "手動プロキシアドレス"],
        ["PAC 脚本地址"] = ["PAC 腳本位址", "PAC script URL", "PAC スクリプト URL"],
        ["代理更改将在重新启动程序后生效。"] = ["代理變更會在重新啟動程式後生效。", "Proxy changes take effect after restarting the app.", "プロキシの変更はアプリの再起動後に反映されます。"],
        ["窗口透明度"] = ["視窗透明度", "Window transparency", "ウィンドウの透明度"],
        ["高分辨率优化"] = ["高解析度最佳化", "High-DPI optimization", "高 DPI 最適化"],
        ["按系统缩放比例调整独立窗口尺寸；游戏画面缩放不受影响。"] = ["依系統縮放比例調整獨立視窗尺寸；不影響遊戲畫面縮放。", "Scale separate windows with system DPI; game zoom is unchanged.", "独立ウィンドウをシステムの拡大率に合わせます。ゲームのズームは変わりません。"],
        ["侧边菜单栏"] = ["側邊選單列", "Side toolbar", "サイドツールバー"],
        ["侧栏宽度"] = ["側欄寬度", "Sidebar width", "サイドバーの幅"],
        ["书签栏大小"] = ["書籤列大小", "Bookmark bar size", "ブックマークバーのサイズ"],
        ["范围 28–68 px，侧栏按钮和聚合书签按宽度等比例缩放。"] = ["範圍 28–68 px，側欄按鈕和整合書籤依寬度等比例縮放。", "28–68 px. Sidebar buttons and integrated bookmarks scale with the width.", "28–68 px。サイドバーのボタンと統合ブックマークは幅に合わせて拡大縮小します。"],
        ["范围 75%–200%，仅影响悬浮、顶部和底部书签栏；图标、文字、面板及间距一起缩放。"] = ["範圍 75%–200%，僅影響浮動、頂部和底部書籤列；圖示、文字、面板及間距一起縮放。", "75%–200%. Scales icons, text, panels and spacing in floating, top and bottom bookmark bars.", "75%–200%。フローティング・上部・下部のブックマークバーのアイコン、文字、パネル、間隔をまとめて拡大縮小します。"],
        ["右侧"] = ["右側", "Right", "右側"],
        ["左侧"] = ["左側", "Left", "左側"],
        ["颜色模式"] = ["色彩模式", "Color mode", "カラーモード"],
        ["亮色"] = ["淺色", "Light", "ライト"],
        ["暗色"] = ["深色", "Dark", "ダーク"],
        ["跟随系统"] = ["跟隨系統", "Follow system", "システムに合わせる"],
        ["强调色"] = ["強調色", "Accent color", "アクセントカラー"],
        ["亮色、暗色及跟随系统模式均使用此强调色。"] = ["亮色、暗色及跟隨系統模式均使用此強調色。", "This accent color applies to light, dark, and system themes.", "このアクセントカラーはライト、ダーク、システム設定の各テーマで使用されます。"],
        ["强调色请输入 #RRGGBB 格式。"] = ["強調色請輸入 #RRGGBB 格式。", "Enter an accent color in #RRGGBB format.", "アクセントカラーを #RRGGBB 形式で入力してください。"],
        ["珊瑚红"] = ["珊瑚紅", "Coral red", "コーラルレッド"],
        ["蜜桃橙"] = ["蜜桃橙", "Peach orange", "ピーチオレンジ"],
        ["柠檬黄"] = ["檸檬黃", "Lemon yellow", "レモンイエロー"],
        ["薄荷绿"] = ["薄荷綠", "Mint green", "ミントグリーン"],
        ["晴海青"] = ["晴海青", "Sea cyan", "シーシアン"],
        ["晴空蓝"] = ["晴空藍", "Sky blue", "スカイブルー"],
        ["薰衣草紫"] = ["薰衣草紫", "Lavender purple", "ラベンダーパープル"],
        ["自定义…"] = ["自訂…", "Custom…", "カスタム…"],
        ["窗口材质"] = ["視窗材質", "Window material", "ウィンドウ素材"],
        ["纯色"] = ["純色", "Solid", "単色"],
        ["亚克力"] = ["壓克力", "Acrylic", "アクリル"],
        ["材质效果强度与透明度"] = ["材質效果強度與透明度", "Material strength and transparency", "素材効果の強さと透明度"],
        ["显示方式"] = ["顯示方式", "Display mode", "表示方法"],
        ["聚合到侧边菜单"] = ["整合至側邊選單", "Integrated toolbar", "サイドバーに統合"],
        ["独立悬浮栏"] = ["獨立浮動列", "Floating bar", "フローティングバー"],
        ["置于游戏浏览器顶部"] = ["置於遊戲瀏覽器頂部", "Above the game browser", "ゲームブラウザーの上部"],
        ["置于游戏浏览器底部"] = ["置於遊戲瀏覽器底部", "Below the game browser", "ゲームブラウザーの下部"],
        ["最大显示行数"] = ["最大顯示行數", "Maximum visible rows", "最大表示行数"],
        ["1 行"] = ["1 行", "1 row", "1 行"],
        ["2 行"] = ["2 行", "2 rows", "2 行"],
        ["3 行"] = ["3 行", "3 rows", "3 行"],
        ["书签不足时按实际行数显示；单行使用滚轮左右滚动，多行使用滚轮上下滚动。"] = ["書籤不足時依實際行數顯示；單行使用滾輪左右捲動，多行使用滾輪上下捲動。", "The bar uses only the rows needed. The wheel scrolls horizontally in one-row mode and vertically in multi-row mode.", "必要な行数だけ表示します。1 行ではホイールで左右、複数行では上下にスクロールします。"],
        ["书签区与工具区顺序"] = ["書籤區與工具區順序", "Bookmark/tool order", "ブックマークとツールの順序"],
        ["书签在上"] = ["書籤在上", "Bookmarks above", "ブックマークを上に"],
        ["工具在上"] = ["工具在上", "Tools above", "ツールを上に"],
        ["悬浮栏位置"] = ["浮動列位置", "Floating bar position", "フローティングバーの位置"],
        ["菜单栏对侧（默认）"] = ["選單列對側（預設）", "Opposite toolbar (default)", "ツールバーの反対側（既定）"],
        ["显示内容"] = ["顯示內容", "Show", "表示内容"],
        ["仅图标"] = ["僅圖示", "Icons only", "アイコンのみ"],
        ["图标与名称"] = ["圖示與名稱", "Icons and names", "アイコンと名前"],
        ["全部显示（图标与名称）"] = ["全部顯示（圖示與名稱）", "Full display (icons and names)", "すべて表示（アイコンと名前）"],
        ["完整模式显示图标"] = ["完整模式顯示圖示", "Show icons in full mode", "全表示でアイコンを表示"],
        ["面板背景与边框透明度"] = ["面板背景與邊框透明度", "Panel and border transparency", "パネルと枠線の透明度"],
        ["磁吸主窗口边缘"] = ["吸附主視窗邊緣", "Dock to main window", "メインウィンドウに吸着"],
        ["显示拖拽条"] = ["顯示拖曳列", "Show drag handle", "ドラッグハンドルを表示"],
        ["拖拽条在底部"] = ["拖曳列在底部", "Handle at bottom", "ハンドルを下に"],
        ["拖拽条在顶部"] = ["拖曳列在頂部", "Handle at top", "ハンドルを上に"],
        ["开启"] = ["開啟", "On", "オン"],
        ["关闭"] = ["關閉", "Off", "オフ"],
        ["太郎 Tarou"] = ["太郎 Tarou", "Tarou", "太郎 Tarou"],
        ["启用太郎"] = ["啟用太郎", "Enable Tarou", "太郎を有効化"],
        ["插件文件夹"] = ["擴充功能資料夾", "Extension folder", "拡張機能フォルダー"],
        ["选择太郎文件夹…"] = ["選擇太郎資料夾…", "Choose Tarou folder…", "太郎フォルダーを選択…"],
        ["移除太郎"] = ["移除太郎", "Remove Tarou", "太郎を削除"],
        ["＋ 添加"] = ["＋ 新增", "＋ Add", "＋ 追加"],
        ["启用"] = ["啟用", "Enabled", "有効"],
        ["脚本名"] = ["腳本名稱", "Script name", "スクリプト名"],
        ["版本"] = ["版本", "Version", "バージョン"],
        ["脚本地址"] = ["腳本位址", "Script path", "スクリプトの場所"],
        ["操作"] = ["操作", "Actions", "操作"],
        ["＋ 新增"] = ["＋ 新增", "＋ New", "＋ 新規"],
        ["功能"] = ["功能", "Action", "機能"],
        ["未设置"] = ["未設定", "Not set", "未設定"],
        ["选择书签"] = ["選擇書籤", "Select bookmark", "ブックマークを選択"],
        ["后退"] = ["上一頁", "Back", "戻る"],
        ["前进"] = ["下一頁", "Forward", "進む"],
        ["刷新"] = ["重新整理", "Reload", "再読み込み"],
        ["主页"] = ["首頁", "Home", "ホーム"],
        ["增加透明度（10%）"] = ["增加透明度（10%）", "Increase transparency (10%)", "透明度を上げる（10%）"],
        ["降低透明度（10%）"] = ["降低透明度（10%）", "Decrease transparency (10%)", "透明度を下げる（10%）"],
        ["切换透明 / 不透明"] = ["切換透明／不透明", "Toggle transparency", "透明／不透明を切り替え"],
        ["老板键（全局）"] = ["老闆鍵（全域）", "Hide all windows (global)", "全ウィンドウを隠す（グローバル）"],
        ["点击快捷键格后按键或鼠标侧键；Esc 清空。"] = ["點選快速鍵欄後按鍵盤或滑鼠側鍵；Esc 清空。", "Select a shortcut, then press a key or mouse side button. Esc clears it.", "欄を選んでキーまたはマウスのサイドボタンを押します。Esc で消去。"],
        ["同一功能可以添加多条快捷键；老板键仅支持带修饰键的键盘组合。"] = ["同一功能可新增多組快速鍵；老闆鍵僅支援帶修飾鍵的鍵盤組合。", "You can assign multiple shortcuts to one action. The global hide shortcut requires a modified keyboard combination.", "同じ機能に複数のショートカットを割り当てられます。全ウィンドウ非表示は修飾キー付きのキーボード操作のみ対応します。"],
        ["程序数据与缓存"] = ["程式資料與快取", "App data and cache", "アプリデータとキャッシュ"],
        ["程序数据目录（设置、日志、Cookies、游戏资料和缓存）"] = ["程式資料目錄（設定、記錄、Cookie、遊戲資料與快取）", "App data folder (settings, logs, cookies, game data, cache)", "アプリデータフォルダー（設定、ログ、Cookie、ゲームデータ、キャッシュ）"],
        ["选择位置…"] = ["選擇位置…", "Choose location…", "場所を選択…"],
        ["恢复默认"] = ["恢復預設", "Restore default", "既定値に戻す"],
        ["本地网络缓存"] = ["本機網路快取", "Local network cache", "ローカルネットワークキャッシュ"],
        ["更新缓存 / 强制刷新"] = ["更新快取／強制重新整理", "Update cache / hard reload", "キャッシュ更新／強制再読み込み"],
        ["仅清除缓存"] = ["僅清除快取", "Clear cache only", "キャッシュのみ削除"],
        ["更改目录后，请关闭全部 Grancypher 窗口再启动；程序会复制现有资料，原目录保留作备份。"] = ["變更目錄後，請關閉所有 Grancypher 視窗並重新啟動；程式會複製現有資料，原目錄保留作為備份。", "After changing the folder, close all Grancypher windows and restart. Existing data is copied; the old folder remains as a backup.", "フォルダーを変更したら、すべての Grancypher ウィンドウを閉じて再起動してください。既存データはコピーされ、元のフォルダーはバックアップとして残ります。"],
        ["默认关闭；关闭时绕过 HTTP 缓存，同时保留 Cookies 和登录状态。切换后重启生效。"] = ["預設關閉；關閉時會略過 HTTP 快取，但保留 Cookie 與登入狀態。切換後重新啟動生效。", "Off by default. When off, HTTP cache is bypassed while cookies and sign-in state remain. Restart to apply.", "既定ではオフです。オフの場合、Cookie とログイン状態を保持して HTTP キャッシュを回避します。変更後は再起動してください。"],
        ["更新缓存会让当前游戏窗口绕过缓存重新加载一次；不会清除 Cookies。"] = ["更新快取會使目前遊戲視窗略過快取並重新載入一次；不會清除 Cookie。", "Updating cache reloads the active game window once without using cache. Cookies are kept.", "キャッシュ更新は現在のゲームウィンドウをキャッシュを使わずに一度再読み込みします。Cookie は削除されません。"],
        ["以下清除操作会影响全部游戏窗口；清除 Cookies 后可能需要重新登录。"] = ["下列清除操作會影響所有遊戲視窗；清除 Cookie 後可能需要重新登入。", "These actions affect all game windows. Clearing cookies may require signing in again.", "以下の削除操作はすべてのゲームウィンドウに影響します。Cookie を削除すると再ログインが必要な場合があります。"],
        ["清除全部浏览器数据"] = ["清除所有瀏覽器資料", "Clear all browser data", "ブラウザーデータをすべて削除"],
        ["仅清除 Cookies"] = ["僅清除 Cookie", "Clear cookies only", "Cookie のみ削除"],
        ["重新打开初次向导"] = ["重新開啟初始精靈", "Open first-run guide", "初回セットアップを開く"],
        ["移除插件？"] = ["移除擴充功能？", "Remove extension?", "拡張機能を削除しますか？"],
        ["移除"] = ["移除", "Remove", "削除"],
        ["清除全部浏览器数据？"] = ["清除所有瀏覽器資料？", "Clear all browser data?", "ブラウザーデータをすべて削除しますか？"],
        ["清除本地缓存？"] = ["清除本機快取？", "Clear local cache?", "ローカルキャッシュを削除しますか？"],
        ["清除 Cookies？"] = ["清除 Cookie？", "Clear cookies?", "Cookie を削除しますか？"],
        ["确认清除"] = ["確認清除", "Clear", "削除する"],
        ["将清除所有浏览记录、缓存、站点数据、Cookie 和保存的登录信息。此操作不可撤销。"] = ["將清除所有瀏覽記錄、快取、網站資料、Cookie 和儲存的登入資訊。此操作無法復原。", "This removes all browsing history, cache, site data, cookies, and saved sign-ins. It cannot be undone.", "履歴、キャッシュ、サイトデータ、Cookie、保存されたログイン情報をすべて削除します。元に戻せません。"],
        ["将清除全部站点的磁盘缓存与 CacheStorage，不删除 Cookies 和登录状态。下次加载可能需要重新下载资源。"] = ["將清除所有網站的磁碟快取與 CacheStorage，但保留 Cookie 和登入狀態。下次載入可能需重新下載資源。", "This clears disk cache and CacheStorage for all sites, but keeps cookies and sign-ins. Resources may need to download again.", "すべてのサイトのディスクキャッシュと CacheStorage を削除します。Cookie とログイン状態は保持されます。次回の読み込みで再ダウンロードが必要な場合があります。"],
        ["将清除全部站点的 Cookies，游戏账号可能需要重新登录。此操作不可撤销。"] = ["將清除所有網站的 Cookie，遊戲帳號可能需要重新登入。此操作無法復原。", "This clears cookies for all sites. You may need to sign in to the game again. It cannot be undone.", "すべてのサイトの Cookie を削除します。ゲームへの再ログインが必要になる場合があります。元に戻せません。"],
        ["删除用户脚本？"] = ["刪除使用者腳本？", "Delete user script?", "ユーザースクリプトを削除しますか？"],
        ["设置窗口中尚未保存的修改会丢失。要继续吗？"] = ["設定視窗中尚未儲存的變更會遺失。要繼續嗎？", "Unsaved changes in Settings will be lost. Continue?", "設定画面の未保存の変更は失われます。続行しますか？"],
        ["打开向导"] = ["開啟精靈", "Open guide", "セットアップを開く"],
        ["取消"] = ["取消", "Cancel", "キャンセル"],
        ["保存"] = ["儲存", "Save", "保存"],
        ["应用"] = ["套用", "Apply", "適用"],
        ["保存并关闭"] = ["儲存並關閉", "Save and close", "保存して閉じる"],
        ["设置已应用。"] = ["設定已套用。", "Settings applied.", "設定を適用しました。"],
        ["设置已应用；部分更改将在重启程序后生效。"] = ["設定已套用；部分變更將在重新啟動程式後生效。", "Settings applied; some changes take effect after restarting the app.", "設定を適用しました。一部の変更はアプリの再起動後に反映されます。"],
        ["欢迎登上格兰塞法"] = ["歡迎登上格蘭塞法", "Welcome aboard the Grancypher", "グランサイファーへようこそ"],
        ["先安放你的旅程资料，之后就可以直接启航。"] = ["先安放旅程資料，然後就能啟航。", "Set up your data before setting sail.", "旅のデータを準備して出航しましょう。"],
        ["开始之前"] = ["開始之前", "Before you begin", "はじめる前に"],
        ["准备好你的专属空间"] = ["準備你的專屬空間", "Prepare your space", "専用スペースを準備"],
        ["只需设置一次，之后也可以随时在设置中修改。"] = ["只需設定一次，之後可隨時修改。", "Set this up once; you can change it later in Settings.", "初回設定後も設定画面から変更できます。"],
        ["01  程序数据目录"] = ["01  程式資料目錄", "01  App data folder", "01  アプリデータフォルダー"],
        ["设置、登录资料、日志和网页缓存都会保存在这里。"] = ["設定、登入資料、記錄及網頁快取會儲存在這裡。", "Settings, sign-in data, logs, and cache are saved here.", "設定、ログイン情報、ログ、Web キャッシュをここに保存します。"],
        ["默认位置"] = ["預設位置", "Default location", "既定の場所"],
        ["02  本地网络缓存"] = ["02  本機網路快取", "02  Local network cache", "02  ローカルネットワークキャッシュ"],
        ["启用本地缓存"] = ["啟用本機快取", "Enable local cache", "ローカルキャッシュを有効化"],
        ["默认关闭。开启后可能加快重复加载；更新资源时可在设置中强制刷新。"] = ["預設關閉。開啟後可能加快重複載入；更新資源時可在設定中強制重新整理。", "Off by default. Enabling it may speed up repeat loads; use a hard reload in Settings to update resources.", "既定ではオフです。有効にすると再読み込みが速くなる場合があります。更新時は設定から強制再読み込みできます。"],
        ["检查程序资料的位置；更改将在重启 Grancypher 后生效。"] = ["檢查程式資料的位置；變更會在重新啟動 Grancypher 後生效。", "Check the app data location. Changes take effect after restarting Grancypher.", "アプリデータの保存先を確認します。変更は Grancypher の再起動後に反映されます。"],
        ["03  高分辨率优化"] = ["03  高解析度最佳化", "03  High-DPI optimization", "03  高 DPI 最適化"],
        ["优化高缩放比例下的窗口尺寸"] = ["最佳化高縮放比例下的視窗尺寸", "Optimize window size at high display scaling", "高い表示倍率でウィンドウサイズを最適化"],
        ["开始使用  →"] = ["開始使用  →", "Get started  →", "開始  →"],
        ["保存设置  →"] = ["儲存設定  →", "Save settings  →", "設定を保存  →"],
        ["关于 Grancypher"] = ["關於 Grancypher", "About Grancypher", "Grancypher について"],
        ["面向《碧蓝幻想》的轻量桌面浏览器"] = ["專為《碧藍幻想》打造的輕量桌面瀏覽器", "A lightweight desktop browser for Granblue Fantasy", "グランブルーファンタジー向けの軽量デスクトップブラウザー"],
        ["作者：空野汰輝"] = ["作者：空野汰輝", "Author: 空野汰輝", "作者：空野汰輝"],
        ["非官方应用。游戏相关名称及素材版权归各自权利人所有。"] = ["非官方應用程式。遊戲名稱及素材版權歸各權利人所有。", "Unofficial app. Game names and assets belong to their respective owners.", "非公式アプリです。ゲーム名や素材の権利は各権利者に帰属します。"],
        ["最小化窗口"] = ["最小化視窗", "Minimize window", "ウィンドウを最小化"],
        ["最大化或还原窗口"] = ["最大化或還原視窗", "Maximize or restore window", "最大化／元に戻す"],
        ["关闭窗口"] = ["關閉視窗", "Close window", "ウィンドウを閉じる"],
        ["打开书签"] = ["開啟書籤", "Open bookmarks", "ブックマークを開く"],
        ["收藏当前页面"] = ["收藏目前頁面", "Bookmark current page", "現在のページをブックマーク"],
        ["更多书签"] = ["更多書籤", "More bookmarks", "その他のブックマーク"],
        ["切换双窗口"] = ["切換雙視窗", "Toggle split view", "分割表示を切り替え"],
        ["重新适配游戏画面"] = ["重新適配遊戲畫面", "Fit game view", "ゲーム画面に合わせる"],
        ["窗口置顶"] = ["視窗置頂", "Always on top", "最前面に表示"],
        ["窗口置顶；右键设置太郎"] = ["視窗置頂；按右鍵設定太郎", "Keep window on top; right-click for Tarou options", "ウィンドウを最前面に表示。右クリックで太郎を設定"],
        ["取消窗口置顶；右键设置太郎"] = ["取消視窗置頂；按右鍵設定太郎", "Stop keeping window on top; right-click for Tarou options", "最前面表示を解除。右クリックで太郎を設定"],
        ["调整书签栏宽度"] = ["調整書籤列寬度", "Resize bookmark bar", "ブックマークバーの幅を変更"],
        ["关闭设置窗口"] = ["關閉設定視窗", "Close settings window", "設定ウィンドウを閉じる"],
        ["更多扩展"] = ["更多擴充功能", "More extensions", "その他の拡張機能"],
        ["打开设置"] = ["開啟設定", "Open settings", "設定を開く"],
        ["更多功能"] = ["更多功能", "More actions", "その他の操作"],
        ["返回上一页"] = ["返回上一頁", "Go back", "戻る"],
        ["刷新页面"] = ["重新整理頁面", "Reload page", "ページを再読み込み"],
        ["打开主页"] = ["開啟首頁", "Open home page", "ホームページを開く"],
        ["就绪"] = ["就緒", "Ready", "準備完了"],
        ["书签"] = ["書籤", "Bookmarks", "ブックマーク"],
        ["收藏"] = ["收藏", "Bookmark", "ブックマークに追加"],
        ["拖动书签栏"] = ["拖曳書籤列", "Move bookmark bar", "ブックマークバーを移動"],
        ["管理书签…"] = ["管理書籤…", "Manage bookmarks…", "ブックマークを管理…"],
        ["编辑书签"] = ["編輯書籤", "Edit bookmark", "ブックマークを編集"],
        ["从侧边栏隐藏"] = ["從側邊列隱藏", "Hide from sidebar", "サイドバーから非表示"],
        ["删除书签"] = ["刪除書籤", "Delete bookmark", "ブックマークを削除"],
        ["交换左右窗口"] = ["交換左右視窗", "Swap panes", "左右のウィンドウを入れ替え"],
        ["关闭左窗口"] = ["關閉左側視窗", "Close left pane", "左のウィンドウを閉じる"],
        ["关闭右窗口"] = ["關閉右側視窗", "Close right pane", "右のウィンドウを閉じる"],
        ["书签管理"] = ["書籤管理", "Bookmark manager", "ブックマーク管理"],
        ["新建书签"] = ["新增書籤", "New bookmark", "新しいブックマーク"],
        ["新建文件夹"] = ["新增資料夾", "New folder", "新しいフォルダー"],
        ["顶层"] = ["最上層", "Top level", "最上位"],
        ["名称"] = ["名稱", "Name", "名前"],
        ["网址"] = ["網址", "URL", "URL"],
        ["图标网址或本地路径"] = ["圖示網址或本機路徑", "Icon URL or local path", "アイコンの URL またはローカルパス"],
        ["所属文件夹"] = ["所屬資料夾", "Folder", "フォルダー"],
        ["显示在侧边栏"] = ["顯示於側邊列", "Show in sidebar", "サイドバーに表示"],
        ["保存修改"] = ["儲存變更", "Save changes", "変更を保存"],
        ["删除"] = ["刪除", "Delete", "削除"],
        ["选择本地图标文件…"] = ["選擇本機圖示檔案…", "Choose local icon…", "ローカルアイコンを選択…"],
        ["关闭书签管理器"] = ["關閉書籤管理器", "Close bookmark manager", "ブックマーク管理を閉じる"]
    };

    public static string Translate(string source, AppLanguage language)
    {
        if (language == AppLanguage.SimplifiedChinese ||
            !Strings.TryGetValue(source, out var translated)) return source;
        var index = (int)language - 1;
        return index >= 0 && index < translated.Length ? translated[index] : source;
    }

    public static void Apply(FrameworkElement root, AppLanguage language)
    {
        if (root is null) return;
        ApplyElement(root, language, new HashSet<DependencyObject>(ReferenceEqualityComparer.Instance));
    }

    private static void ApplyElement(DependencyObject element, AppLanguage language,
        HashSet<DependencyObject> visited)
    {
        if (!visited.Add(element)) return;
        switch (element)
        {
            case TextBlock text when !Equals(text.Tag, "user-content"):
                text.Text = Value(element, "Text", text.Text, language);
                break;
            case TextBox box:
                if (box.Header is string header) box.Header = Value(element, "Header", header, language);
                box.PlaceholderText = Value(element, "Placeholder", box.PlaceholderText, language);
                break;
            case ToggleSwitch toggle:
                if (toggle.Header is string toggleHeader)
                    toggle.Header = Value(element, "Header", toggleHeader, language);
                if (toggle.OnContent is string on)
                    toggle.OnContent = Value(element, "On", on, language);
                if (toggle.OffContent is string off)
                    toggle.OffContent = Value(element, "Off", off, language);
                break;
            case ComboBox selector:
                if (selector.Header is string selectorHeader)
                    selector.Header = Value(element, "Header", selectorHeader, language);
                selector.PlaceholderText = Value(element, "Placeholder", selector.PlaceholderText, language);
                break;
            case ContentControl control when control.Content is string content &&
                                             (control is not ComboBoxItem item || item.Tag is not string):
                control.Content = Value(element, "Content", content, language);
                break;
        }
        if (element is FrameworkElement framework &&
            ToolTipService.GetToolTip(framework) is string tip)
            ToolTipService.SetToolTip(framework, Value(element, "Tooltip", tip, language));
        if (element is ComboBox combo)
            foreach (var item in combo.Items.OfType<DependencyObject>())
                ApplyElement(item, language, visited);
        if (element is Panel panel)
            foreach (var child in panel.Children)
                ApplyElement(child, language, visited);
        if (element is Border border && border.Child is DependencyObject borderChild)
            ApplyElement(borderChild, language, visited);
        if (element is ScrollViewer scroll && scroll.Content is DependencyObject scrollContent)
            ApplyElement(scrollContent, language, visited);
        if (element is ContentControl host && host.Content is DependencyObject hostedContent)
            ApplyElement(hostedContent, language, visited);
    }

    private static string Value(DependencyObject element, string property, string current, AppLanguage language)
    {
        var originals = Originals.GetOrCreateValue(element);
        if (!originals.TryGetValue(property, out var source) ||
            current != source && current != Translate(source, AppLanguage.TraditionalChinese) &&
            current != Translate(source, AppLanguage.English) &&
            current != Translate(source, AppLanguage.Japanese))
            originals[property] = source = current;
        return Translate(source, language);
    }
}
