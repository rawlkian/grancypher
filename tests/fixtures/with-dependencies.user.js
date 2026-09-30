// ==UserScript==
// @name         Grancypher Dependency Test
// @version      2.0
// @match        https://example.com/*
// @run-at       document-start
// @require      ./dependency.js#sha256=e23a83838596985a12b2919d00537bd31edddf182c4fcdfb75c97e2b4589d7d0
// @resource     greeting ./greeting.txt#sha256=96575f292cb2255129182bb45fd3b69cd2495376fe15615ba59a3ffb66c992c5
// @grant        GM_getResourceText
// @grant        GM_getResourceURL
// ==/UserScript==

globalThis.grancypherDependencyResult = grancypherDependencyMarker + GM_getResourceText('greeting').trim();
globalThis.grancypherResourceUrl = GM_getResourceURL('greeting');
