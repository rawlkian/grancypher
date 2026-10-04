// ==UserScript==
// @name         GBF Auto Mute
// @namespace    https://game.granbluefantasy.jp/
// @version      1.1
// @description  静音动态媒体元素，并把 Web Audio 输出接入零增益节点
// @match        https://game.granbluefantasy.jp/*
// @run-at       document-start
// @grant        none
// ==/UserScript==

(() => {
  'use strict';
  const muteMedia = () => document.querySelectorAll('audio,video').forEach(element => {
    element.muted = true;
    element.volume = 0;
  });
  if (window.AudioNode && window.AudioDestinationNode) {
    const connect = AudioNode.prototype.connect;
    const disconnect = AudioNode.prototype.disconnect;
    const outputs = new WeakMap();
    const routes = new WeakMap();
    AudioNode.prototype.connect = function (destination, ...ports) {
      if (!(destination instanceof AudioDestinationNode))
        return Reflect.apply(connect, this, [destination, ...ports]);
      let gain = outputs.get(destination);
      if (!gain) {
        gain = destination.context.createGain();
        gain.gain.value = 0;
        Reflect.apply(connect, gain, [destination]);
        outputs.set(destination, gain);
      }
      Reflect.apply(connect, this, [gain, ...ports]);
      let connected = routes.get(this);
      if (!connected) routes.set(this, connected = new Set());
      connected.add(destination);
      return destination;
    };
    AudioNode.prototype.disconnect = function (...arguments_) {
      const destination = arguments_[0];
      const connected = routes.get(this);
      if (destination instanceof AudioDestinationNode && connected?.has(destination)) {
        arguments_[0] = outputs.get(destination);
        const result = Reflect.apply(disconnect, this, arguments_);
        connected.delete(destination);
        return result;
      }
      const result = Reflect.apply(disconnect, this, arguments_);
      if (!arguments_.length) routes.delete(this);
      return result;
    };
  }
  const play = HTMLMediaElement.prototype.play;
  HTMLMediaElement.prototype.play = function (...arguments_) {
    this.muted = true;
    this.volume = 0;
    return Reflect.apply(play, this, arguments_);
  };
  new MutationObserver(muteMedia).observe(document, { childList: true, subtree: true });
  muteMedia();
  window.addEventListener('load', muteMedia);
  setInterval(muteMedia, 1000);
})();
