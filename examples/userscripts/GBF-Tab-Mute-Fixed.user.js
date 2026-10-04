// ==UserScript==
// @name         GBF Tab Mute
// @namespace    https://game.granbluefantasy.jp/
// @version      1.1
// @description  使用标准 GM.audio 接口静音当前标签页
// @match        https://game.granbluefantasy.jp/*
// @run-at       document-start
// @grant        GM.audio
// ==/UserScript==

(async () => {
  try {
    await GM.audio.setMute({ isMuted: true });
    console.log('[GBF] Tab muted');
  } catch (error) {
    console.error('[GBF] Tab mute failed:', error);
  }
})();
