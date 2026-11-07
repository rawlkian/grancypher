// 探针：两个层次
//   1. 表面层 —— chrome.* 命名空间是否存在（typeof）
//   2. 功能层 —— 关键 API 真的调用一次，看返回还是报错
//
// 功能层才是回答「扩展能不能真跑起来」的关键：命名空间存在但一调就报错，
// 对扩展来说和不存在没区别。

const CANDIDATES = [
  'runtime', 'storage', 'tabs', 'scripting', 'tabCapture', 'sidePanel',
  'debugger', 'bookmarks', 'action', 'windows', 'webRequest',
  'declarativeNetRequest', 'userScripts', 'i18n', 'extension', 'permissions',
  'alarms', 'cookies', 'downloads', 'notifications', 'contextMenus',
  'offscreen', 'identity', 'management', 'proxy', 'history', 'sessions',
  'webNavigation', 'commands', 'idle', 'power', 'privacy',
];

const state = { actionClicks: 0 };
chrome.action.onClicked.addListener(() => { state.actionClicks += 1; });

async function tryCall(fn) {
  try {
    const value = await fn();
    let summary;
    if (Array.isArray(value)) summary = 'array(' + value.length + ')';
    else if (value === undefined) summary = 'undefined';
    else if (value === null) summary = 'null';
    else if (typeof value === 'object') summary = 'object:' + Object.keys(value).slice(0, 4).join(',');
    else summary = String(value).slice(0, 40);
    return { ok: true, value: summary };
  } catch (error) {
    return { ok: false, error: String((error && error.message) || error).slice(0, 90) };
  }
}

const GAME_URL = 'https://game.granbluefantasy.jp/';

const FUNCTIONAL = {
  'tabs.query({})':        () => chrome.tabs.query({}),
  'tabs.query(active)':    () => chrome.tabs.query({ active: true }),
  'tabs.get(1)':           () => chrome.tabs.get(1),
  'windows.getAll({})':    () => chrome.windows.getAll({}),
  'windows.getCurrent()':  () => chrome.windows.getCurrent(),
  'action.setBadgeText':   () => chrome.action.setBadgeText({ text: '1' }),
  'action.getBadgeText':   () => chrome.action.getBadgeText({}),
  'bookmarks.search':      () => chrome.bookmarks.search({ query: 'a' }),
  'bookmarks.getTree':     () => chrome.bookmarks.getTree(),
  'debugger.getTargets':   () => chrome.debugger.getTargets(),
  'tabCapture.getCapturedTabs': () => chrome.tabCapture.getCapturedTabs(),
  'scripting.executeScript': () => chrome.scripting.executeScript({
    target: { tabId: 1 }, func: () => document.title,
  }),
  'userScripts.getScripts': () => chrome.userScripts.getScripts(),
  'sidePanel.getOptions':  () => chrome.sidePanel.getOptions({}),
  'storage.local roundtrip': async () => {
    await chrome.storage.local.set({ probeRoundtrip: 42 });
    const got = await chrome.storage.local.get('probeRoundtrip');
    return got.probeRoundtrip;
  },
  'storage.session roundtrip': async () => {
    await chrome.storage.session.set({ probeSession: 7 });
    const got = await chrome.storage.session.get('probeSession');
    return got.probeSession;
  },
  'cookies.getAll':        () => chrome.cookies.getAll({ url: GAME_URL }),
  'runtime.getPlatformInfo': () => chrome.runtime.getPlatformInfo(),
  'declarativeNetRequest.getDynamicRules': () => chrome.declarativeNetRequest.getDynamicRules(),
  'management.getAll':     () => chrome.management.getAll(),
  'alarms.getAll':         () => chrome.alarms.getAll(),
  'downloads.search({})':  () => chrome.downloads.search({}),
  'history.search':        () => chrome.history.search({ text: '', maxResults: 5 }),
  'permissions.getAll':    () => chrome.permissions.getAll(),
  'i18n.getUILanguage':    () => chrome.i18n.getUILanguage(),
  'sessions.getRecentlyClosed': () => chrome.sessions.getRecentlyClosed(),
  'idle.queryState':       () => chrome.idle.queryState(15),
  'webNavigation.getAllFrames': () => chrome.webNavigation.getAllFrames({ tabId: 1 }),
};

self.__probe = async () => {
  const present = {};
  for (const name of CANDIDATES) present[name] = typeof chrome[name] !== 'undefined';

  const functional = {};
  for (const [label, fn] of Object.entries(FUNCTIONAL)) {
    functional[label] = await tryCall(fn);
  }

  return JSON.stringify({
    keys: Object.keys(chrome).sort(),
    present,
    functional,
    mv: chrome.runtime.getManifest().manifest_version,
    actionClicks: state.actionClicks,
  });
};
