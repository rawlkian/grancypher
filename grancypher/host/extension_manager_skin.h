// Copyright 2026 Grancypher. All rights reserved.
#ifndef GRANCYPHER_HOST_EXTENSION_MANAGER_SKIN_H_
#define GRANCYPHER_HOST_EXTENSION_MANAGER_SKIN_H_
namespace grancypher {
inline constexpr char kExtensionManagerSkin[] = R"js(
(() => {
  const theme = __GRANCYPHER_THEME__;
  const STYLE_ID = 'grancypher-ext-manager-style';
  const ROOT_ID = 'grancypher-ext-manager';

  const SVG_NS = 'http://www.w3.org/2000/svg';
  const svgNode = (tag, attrs) => {
    const node = document.createElementNS(SVG_NS, tag);
    for (const [key, value] of Object.entries(attrs || {})) node.setAttribute(key, value);
    return node;
  };
  const icon = (shapes, options = {}) => {
    const svg = svgNode('svg', {
      viewBox: '0 0 24 24', fill: 'none', stroke: 'currentColor',
      'stroke-width': options.strokeWidth || '1.8',
      'stroke-linecap': options.linecap || 'round',
      'stroke-linejoin': options.linejoin || 'round',
      'aria-hidden': 'true'
    });
    for (const [tag, attrs] of shapes) svg.appendChild(svgNode(tag, attrs));
    return svg;
  };
  const ICONS = {
    search: () => icon([
      ['circle', { cx: '11', cy: '11', r: '6.5' }],
      ['path', { d: 'M20 20l-4.2-4.2' }]
    ], { strokeWidth: '1.8' }),
    plus: () => icon([['path', { d: 'M12 5v14M5 12h14' }]], { strokeWidth: '1.8' }),
    store: () => icon([
      ['path', { d: 'M4 9.5h16l-1.2 9.2a2 2 0 0 1-2 1.8H7.2a2 2 0 0 1-2-1.8L4 9.5Z' }],
      ['path', { d: 'M8.5 9.5V7a3.5 3.5 0 0 1 7 0v2.5' }]
    ], { strokeWidth: '1.7' }),
    reload: () => icon([
      ['path', { d: 'M20 11a8 8 0 1 0-2.2 6.3' }],
      ['path', { d: 'M20 5v6h-6' }]
    ], { strokeWidth: '1.8' }),
    trash: () => icon([
      ['path', { d: 'M4 7h16' }],
      ['path', { d: 'M9 7V5.5A1.5 1.5 0 0 1 10.5 4h3A1.5 1.5 0 0 1 15 5.5V7' }],
      ['path', { d: 'M6.5 7l.8 11a2 2 0 0 0 2 1.8h5.4a2 2 0 0 0 2-1.8l.8-11' }],
      ['path', { d: 'M10 11v5M14 11v5' }]
    ], { strokeWidth: '1.7' }),
    copy: () => icon([
      ['rect', { x: '8', y: '8', width: '11', height: '11', rx: '2' }],
      ['path', { d: 'M16 8V6a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v8a2 2 0 0 0 2 2h2' }]
    ], { strokeWidth: '1.7' }),
    alert: () => icon([
      ['path', { d: 'M12 4l9 15H3L12 4Z' }],
      ['path', { d: 'M12 10v4M12 17h.01' }]
    ], { strokeWidth: '1.8' }),
    check: () => icon([['path', { d: 'M6 12.5l4 4 8-9' }]], { strokeWidth: '2.4' }),
    puzzle: () => icon([
      ['path', { d: 'M10 4a2 2 0 1 1 4 0v1h3a1 1 0 0 1 1 1v3h1a2 2 0 1 1 0 4h-1v3a1 1 0 0 1-1 1h-3v1a2 2 0 1 1-4 0v-1H7a1 1 0 0 1-1-1v-3H5a2 2 0 1 1 0-4h1V6a1 1 0 0 1 1-1h3V4Z' }]
    ], { strokeWidth: '1.5', linecap: 'round', linejoin: 'round' })
  };

  const el = (tag, props, ...children) => {
    const node = document.createElement(tag);
    if (props) {
      for (const [key, value] of Object.entries(props)) {
        if (value === null || value === undefined) continue;
        if (key === 'class') node.className = value;
        else if (key === 'text') node.textContent = value;
        else if (key === 'checked' || key === 'disabled' || key === 'hidden') node[key] = !!value;
        else if (key === 'value') node.value = value;
        else if (value === false) continue;
        else node.setAttribute(key, value === true ? '' : String(value));
      }
    }
    const append = child => {
      if (child === null || child === undefined || child === false) return;
      if (Array.isArray(child)) {
        for (const item of child) append(item);
        return;
      }
      node.appendChild(child instanceof Node ? child : document.createTextNode(String(child)));
    };
    for (const child of children) append(child);
    return node;
  };
  const setChildren = (node, children) => {
    if (!node) return;
    node.replaceChildren(...children.filter(child => child !== null && child !== undefined && child !== false));
  };

  const parseHex = value => {
    const match = /^#?([0-9a-f]{6})$/i.exec(String(value || '').trim());
    if (!match) return null;
    const n = parseInt(match[1], 16);
    return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
  };
  const linear = value => {
    const v = value / 255;
    return v <= 0.03928 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4);
  };
  const luminance = rgb => 0.2126 * linear(rgb[0]) + 0.7152 * linear(rgb[1]) + 0.0722 * linear(rgb[2]);
  const contrast = (a, b) => {
    const x = luminance(a);
    const y = luminance(b);
    return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05);
  };
  const inkFor = color => {
    const rgb = parseHex(color);
    if (!rgb) return '#ffffff';
    return contrast(rgb, [17, 24, 39]) >= contrast(rgb, [255, 255, 255]) ? '#111827' : '#ffffff';
  };

  let G = window.__grancypherExtMgr;
  const first = !G || !G.root || !G.root.isConnected || !document.getElementById(ROOT_ID);
  const prevThemeDev = G && G.theme ? G.theme.developer_mode : undefined;
  if (!G) {
    G = window.__grancypherExtMgr = {
      root: null, el: {}, items: [], loaded: false, selectedId: '', search: '',
      devMode: true, theme: null, profile: null, pendingFocus: null,
      seenFocusSeq: 0, lastItemsJson: '', refreshTimer: 0, toastTimer: 0,
      modal: null, timer: 0, scheduleRefresh: () => {},
      readyNotified: false
    };
  }
  if (first) G.readyNotified = false;
  G.theme = theme;
  if (first || prevThemeDev === undefined) {
    G.devMode = theme.developer_mode !== false;
  } else if (prevThemeDev !== theme.developer_mode) {
    G.devMode = theme.developer_mode !== false;
  }
  const incomingSeq = Number(theme.focus_seq) || 0;
  if (incomingSeq && incomingSeq !== G.seenFocusSeq) {
    G.seenFocusSeq = incomingSeq;
    G.pendingFocus = {
      seq: incomingSeq,
      id: String(theme.focus_id || ''),
      folder: String(theme.focus_folder || '')
    };
  }

  const isEnabled = item => item.state ? item.state === 'ENABLED' : true;
  const normalizePath = value => String(value || '').replace(/\\/g, '/').replace(/\/+$/, '').toLowerCase();
  const pinOf = item => {
    const pins = G.theme && G.theme.pins;
    if (pins && Object.prototype.hasOwnProperty.call(pins, item.id)) return !!pins[item.id];
    return item.pinnedToToolbar !== false;
  };
  const locationLabel = location => {
    const labels = {
      UNPACKED: '已解压', FROM_STORE: 'Chrome 应用商店', STORE: 'Chrome 应用商店',
      LOAD: '本地加载', EXTERNAL_PREF: '外部安装', EXTERNAL_REGISTRY: '外部安装',
      EXTERNAL_POLICY_DOWNLOAD: '策略安装'
    };
    return labels[location] || '已安装';
  };
  const subtitle = item => {
    const parts = [];
    if (item.version) parts.push('v' + item.version);
    parts.push(isEnabled(item) ? '已启用' : '已停用');
    return parts.join(' · ');
  };
  const visibleItems = () => {
    const input = G.el.search;
    const query = String(input ? input.value : (G.search || '')).trim().toLowerCase();
    if (!query) return G.items;
    return G.items.filter(item => [item.name, item.id, item.description, item.path,
      item.prettifiedPath].some(value => String(value || '').toLowerCase().includes(query)));
  };
  const errorsOf = item => {
    const result = [];
    const seen = new Set();
    const push = value => {
      if (!value) return;
      let text = '';
      if (typeof value === 'string') text = value;
      else if (typeof value === 'object') text = value.message || value.messageId || value.type || '';
      if (!text) return;
      text = String(text);
      if (!seen.has(text)) { seen.add(text); result.push(text); }
    };
    for (const error of item.manifestErrors || []) push(error);
    for (const error of item.runtimeErrors || []) push(error);
    for (const warning of item.installWarnings || []) push(warning);
    return result;
  };
  const hostAccessText = hostPermissions => {
    if (!hostPermissions) return { label: '', hint: '' };
    const p = hostPermissions;
    const hosts = Array.isArray(p.hosts)
      ? p.hosts.map(host => typeof host === 'string' ? host : (host && (host.host || host.pattern)) || '')
          .filter(Boolean)
      : [];
    if (p.hasAllHosts || p.hostAccess === 'ON_ALL_SITES' || p.hostAccess === 'ON_ALL_SITES_WITH_USER_SCRIPT') {
      return { label: '在所有网站上读取和更改数据', hint: '' };
    }
    if (p.hostAccess === 'ON_CLICK') {
      return { label: '点击扩展程序图标时读取当前网站的数据', hint: '' };
    }
    if (hosts.length) {
      const shown = hosts.slice(0, 8).join('、');
      return {
        label: '在特定网站上读取和更改数据',
        hint: shown + (hosts.length > 8 ? ' 等 ' + hosts.length + ' 个网站' : '')
      };
    }
    if (p.hostAccess === 'ON_SPECIFIC_SITES') {
      return { label: '在特定网站上读取和更改数据', hint: '' };
    }
    return { label: '', hint: '' };
  };
  const iconNode = (item, cls) => {
    const name = String(item.name || '').trim();
    const letter = (name ? Array.from(name)[0] : '?').toUpperCase();
    const children = [el('span', { class: 'gcm-icon-fallback', text: letter })];
    const url = String(item.iconUrl || '');
    if (url.startsWith('data:image/') || url.startsWith('chrome-extension://')) {
      children.push(el('img', { src: url, alt: '' }));
    }
    return el('span', { class: cls }, children);
  };
  const switchNode = (inputId, action, id, checked, label) => el('label', { class: 'gcm-switch' },
    el('input', {
      type: 'checkbox', id: inputId || null, 'data-action': action || null,
      'data-id': id || null, checked: !!checked, 'aria-label': label
    }),
    el('span', { class: 'gcm-track' }, el('span', { class: 'gcm-knob' }))
  );
  const rowNode = options => {
    const hasControl = !Object.prototype.hasOwnProperty.call(options, 'control') || options.control !== null;
    const control = options.control || (hasControl
      ? switchNode(options.inputId || '', options.action || '', options.id || '', !!options.checked, options.title)
      : null);
    return el('div', { class: 'gcm-row' },
      el('div', { class: 'gcm-row-text' },
        options.title ? el('div', { class: 'gcm-row-title', text: options.title }) : null,
        options.hint ? el('div', { class: 'gcm-row-hint', text: options.hint }) : null
      ),
      hasControl ? el('div', { class: 'gcm-row-control' }, control) : null
    );
  };

  const toast = message => {
    const node = G.el.toast;
    if (!node) return;
    node.textContent = message;
    node.classList.add('show');
    clearTimeout(G.toastTimer);
    G.toastTimer = setTimeout(() => node.classList.remove('show'), 2200);
  };

  const applyThemeVars = () => {
    const vars = {
      '--gcm-bg': theme.background,
      '--gcm-card': theme.card,
      '--gcm-text': theme.text,
      '--gcm-muted': theme.secondary,
      '--gcm-details': theme.details || theme.secondary,
      '--gcm-border': theme.border,
      '--gcm-line': theme.line || theme.border,
      '--gcm-hover': theme.hover || theme.card,
      '--gcm-deep': theme.deep || theme.card,
      '--gcm-accent': theme.accent,
      '--gcm-danger': theme.danger || '#c94a4a',
      '--gcm-on-accent': inkFor(theme.accent)
    };
    for (const target of [document.documentElement, G.root]) {
      if (!target) continue;
      for (const [key, value] of Object.entries(vars)) {
        if (value) target.style.setProperty(key, value);
      }
    }
    document.documentElement.style.colorScheme = theme.dark ? 'dark' : 'light';
    if (G.root) G.root.classList.toggle('gcm-dark', !!theme.dark);
    const logo = G.root && G.root.querySelector('[data-grancypher-logo]');
    if (logo && theme.logo) logo.src = theme.logo;
  };

  const CSS = `
    html, body {
      margin: 0 !important;
      padding: 0 !important;
      width: 100% !important;
      height: 100% !important;
      overflow: hidden !important;
      background: var(--gcm-bg, #eef3f8) !important;
    }
    body > *:not(#grancypher-ext-manager) {
      display: none !important;
    }
    #grancypher-ext-manager {
      position: fixed;
      inset: 0;
      z-index: 2147483646;
      color: var(--gcm-text);
      font-family: "Microsoft YaHei UI", "Segoe UI", sans-serif;
      font-size: 13px;
      line-height: 1.4;
      -webkit-font-smoothing: antialiased;
      user-select: none;
    }
    #grancypher-ext-manager *, #grancypher-ext-manager *::before, #grancypher-ext-manager *::after {
      box-sizing: border-box;
    }
    #grancypher-ext-manager [hidden] {
      display: none !important;
    }
    .gcm-shell {
      display: flex;
      width: 100%;
      height: 100%;
      min-height: 0;
      background:
        radial-gradient(120% 80% at 76% -10%, color-mix(in srgb, var(--gcm-accent) 8%, transparent), transparent 60%),
        linear-gradient(180deg, color-mix(in srgb, var(--gcm-bg) 97%, #fff 3%), var(--gcm-bg));
    }
    #grancypher-ext-manager.gcm-dark .gcm-shell {
      background:
        radial-gradient(120% 80% at 76% -10%, color-mix(in srgb, var(--gcm-accent) 10%, transparent), transparent 60%),
        linear-gradient(180deg, color-mix(in srgb, var(--gcm-bg) 96%, #fff 4%), var(--gcm-bg));
    }
    .gcm-side {
      width: 252px;
      flex: 0 0 252px;
      display: flex;
      flex-direction: column;
      min-height: 0;
      padding: 16px 10px 12px;
      border-right: 1px solid color-mix(in srgb, var(--gcm-border) 45%, transparent);
    }
    .gcm-brand {
      display: flex;
      align-items: center;
      gap: 10px;
      padding: 2px 8px 14px;
    }
    .gcm-logo {
      width: 34px;
      height: 34px;
      flex: 0 0 34px;
      border-radius: 9px;
      display: flex;
      align-items: center;
      justify-content: center;
      background: color-mix(in srgb, var(--gcm-accent) 13%, transparent);
      border: 1px solid color-mix(in srgb, var(--gcm-accent) 22%, transparent);
    }
    .gcm-logo img {
      width: 25px;
      height: 25px;
      object-fit: contain;
      display: block;
    }
    .gcm-brand-title {
      font-size: 17px;
      font-weight: 600;
      letter-spacing: 0.2px;
    }
    .gcm-brand-sub {
      margin-top: 1px;
      font-size: 11px;
      color: var(--gcm-details);
      letter-spacing: 0.3px;
    }
    .gcm-search {
      position: relative;
      margin: 0 2px 12px;
      flex: 0 0 auto;
    }
    .gcm-search svg {
      position: absolute;
      left: 10px;
      top: 50%;
      width: 15px;
      height: 15px;
      transform: translateY(-50%);
      color: var(--gcm-details);
      pointer-events: none;
    }
    .gcm-search input {
      width: 100%;
      height: 34px;
      padding: 0 10px 0 32px;
      border-radius: 8px;
      border: 1px solid color-mix(in srgb, var(--gcm-border) 65%, transparent);
      background: color-mix(in srgb, var(--gcm-card) 88%, transparent);
      color: var(--gcm-text);
      font: inherit;
      outline: none;
      user-select: text;
    }
    .gcm-search input:focus {
      border-color: color-mix(in srgb, var(--gcm-accent) 70%, var(--gcm-border));
      box-shadow: 0 0 0 2px color-mix(in srgb, var(--gcm-accent) 16%, transparent);
    }
    .gcm-search input::placeholder {
      color: var(--gcm-details);
    }
    .gcm-list-head {
      display: flex;
      justify-content: space-between;
      align-items: center;
      padding: 0 10px 6px;
      font-size: 12px;
      font-weight: 600;
      color: var(--gcm-details);
      letter-spacing: 0.2px;
      flex: 0 0 auto;
    }
    .gcm-count {
      font-weight: 400;
    }
    .gcm-list {
      flex: 1 1 auto;
      min-height: 0;
      overflow-y: auto;
      padding: 2px 0 6px;
      scrollbar-width: thin;
    }
    .gcm-list::-webkit-scrollbar, .gcm-scroll::-webkit-scrollbar {
      width: 8px;
    }
    .gcm-list::-webkit-scrollbar-thumb, .gcm-scroll::-webkit-scrollbar-thumb {
      background: color-mix(in srgb, var(--gcm-border) 65%, transparent);
      border-radius: 4px;
      border: 2px solid transparent;
      background-clip: padding-box;
    }
    .gcm-list-empty {
      padding: 18px 10px;
      text-align: center;
      color: var(--gcm-details);
      font-size: 12px;
    }
    .gcm-item {
      position: relative;
      width: 100%;
      display: flex;
      align-items: center;
      gap: 10px;
      margin: 1px 0;
      padding: 8px 10px;
      border: 1px solid transparent;
      border-radius: 9px;
      background: transparent;
      color: var(--gcm-text);
      font: inherit;
      text-align: left;
      cursor: pointer;
      transition: background 0.14s ease, border-color 0.14s ease;
    }
    .gcm-item:hover {
      background: color-mix(in srgb, var(--gcm-accent) 9%, transparent);
    }
    .gcm-item.selected {
      background: color-mix(in srgb, var(--gcm-accent) 16%, transparent);
      border-color: color-mix(in srgb, var(--gcm-accent) 32%, transparent);
    }
    .gcm-item.selected::before {
      content: "";
      position: absolute;
      left: 2px;
      top: 50%;
      width: 3px;
      height: 18px;
      margin-top: -9px;
      border-radius: 2px;
      background: var(--gcm-accent);
    }
    .gcm-item:focus-visible {
      outline: 2px solid color-mix(in srgb, var(--gcm-accent) 55%, transparent);
      outline-offset: 1px;
    }
    .gcm-item.disabled .gcm-icon {
      filter: grayscale(0.75);
      opacity: 0.62;
    }
    .gcm-item.disabled .gcm-item-name {
      color: var(--gcm-details);
    }
    .gcm-item-text {
      flex: 1;
      min-width: 0;
      display: flex;
      flex-direction: column;
    }
    .gcm-item-name {
      font-size: 13px;
      font-weight: 500;
      white-space: nowrap;
      overflow: hidden;
      text-overflow: ellipsis;
    }
    .gcm-item.selected .gcm-item-name {
      font-weight: 600;
    }
    .gcm-item-sub {
      margin-top: 2px;
      font-size: 11px;
      color: var(--gcm-details);
      white-space: nowrap;
      overflow: hidden;
      text-overflow: ellipsis;
    }
    .gcm-status-dot {
      width: 7px;
      height: 7px;
      flex: 0 0 7px;
      border-radius: 50%;
      background: var(--gcm-accent);
      box-shadow: 0 0 0 3px color-mix(in srgb, var(--gcm-accent) 14%, transparent);
    }
    .gcm-item.disabled .gcm-status-dot {
      background: var(--gcm-details);
      opacity: 0.45;
      box-shadow: none;
    }
    .gcm-icon {
      position: relative;
      width: 32px;
      height: 32px;
      flex: 0 0 32px;
      border-radius: 8px;
      overflow: hidden;
      display: flex;
      align-items: center;
      justify-content: center;
      border: 1px solid color-mix(in srgb, var(--gcm-border) 28%, transparent);
      background: color-mix(in srgb, var(--gcm-card) 75%, transparent);
    }
    .gcm-hero-icon {
      position: relative;
      width: 58px;
      height: 58px;
      flex: 0 0 58px;
      border-radius: 13px;
      overflow: hidden;
      display: flex;
      align-items: center;
      justify-content: center;
      border: 1px solid color-mix(in srgb, var(--gcm-border) 32%, transparent);
      background: color-mix(in srgb, var(--gcm-card) 75%, transparent);
    }
    .gcm-icon img, .gcm-hero-icon img {
      position: relative;
      z-index: 1;
      width: 100%;
      height: 100%;
      object-fit: contain;
      display: block;
    }
    .gcm-icon-fallback {
      position: absolute;
      inset: 0;
      display: flex;
      align-items: center;
      justify-content: center;
      font-weight: 600;
      color: var(--gcm-accent);
      background: color-mix(in srgb, var(--gcm-accent) 12%, transparent);
    }
    .gcm-icon .gcm-icon-fallback {
      font-size: 14px;
    }
    .gcm-hero-icon .gcm-icon-fallback {
      font-size: 24px;
    }
    .gcm-side-footer {
      flex: 0 0 auto;
      display: flex;
      flex-direction: column;
      gap: 8px;
      margin-top: 6px;
      padding: 11px 2px 0;
      border-top: 1px solid color-mix(in srgb, var(--gcm-line) 55%, transparent);
    }
    .gcm-dev-row {
      display: flex;
      align-items: center;
      justify-content: space-between;
      gap: 8px;
      padding: 0 6px 3px;
    }
    .gcm-dev-title {
      font-size: 12px;
      font-weight: 500;
    }
    .gcm-dev-sub {
      margin-top: 1px;
      font-size: 11px;
      color: var(--gcm-details);
    }
    .gcm-switch {
      position: relative;
      display: inline-flex;
      align-items: center;
      flex: 0 0 auto;
      cursor: pointer;
    }
    .gcm-switch input {
      position: absolute;
      inset: 0;
      width: 100%;
      height: 100%;
      margin: 0;
      opacity: 0;
      cursor: pointer;
      z-index: 1;
    }
    .gcm-track {
      position: relative;
      display: block;
      width: 40px;
      height: 22px;
      border-radius: 11px;
      background: color-mix(in srgb, var(--gcm-details) 26%, transparent);
      border: 1px solid color-mix(in srgb, var(--gcm-border) 60%, transparent);
      transition: background 0.16s ease, border-color 0.16s ease;
    }
    .gcm-knob {
      position: absolute;
      left: 2px;
      top: 2px;
      width: 16px;
      height: 16px;
      border-radius: 50%;
      background: #fff;
      box-shadow: 0 1px 3px rgba(0, 0, 0, 0.25);
      transition: transform 0.16s ease;
    }
    .gcm-switch input:checked + .gcm-track {
      background: var(--gcm-accent);
      border-color: var(--gcm-accent);
    }
    .gcm-switch input:checked + .gcm-track .gcm-knob {
      transform: translateX(18px);
    }
    .gcm-switch input:focus-visible + .gcm-track {
      box-shadow: 0 0 0 2px color-mix(in srgb, var(--gcm-accent) 30%, transparent);
    }
    .gcm-btn {
      height: 34px;
      padding: 0 12px;
      display: inline-flex;
      align-items: center;
      justify-content: center;
      gap: 7px;
      border-radius: 8px;
      border: 1px solid color-mix(in srgb, var(--gcm-border) 75%, transparent);
      background: color-mix(in srgb, var(--gcm-card) 82%, transparent);
      color: var(--gcm-text);
      font: inherit;
      font-size: 13px;
      cursor: pointer;
      white-space: nowrap;
      transition: background 0.14s ease, border-color 0.14s ease, transform 0.05s ease;
    }
    .gcm-btn svg {
      width: 15px;
      height: 15px;
      flex: 0 0 15px;
    }
    .gcm-btn:hover {
      background: var(--gcm-hover);
      border-color: color-mix(in srgb, var(--gcm-border) 100%, transparent);
    }
    .gcm-btn:active {
      background: var(--gcm-deep);
      transform: translateY(0.5px);
    }
    .gcm-btn:focus-visible {
      outline: 2px solid color-mix(in srgb, var(--gcm-accent) 60%, transparent);
      outline-offset: 1px;
    }
    .gcm-btn[disabled] {
      opacity: 0.45;
      pointer-events: none;
    }
    .gcm-btn-primary {
      background: var(--gcm-accent);
      border-color: var(--gcm-accent);
      color: var(--gcm-on-accent);
      font-weight: 500;
    }
    .gcm-btn-primary:hover {
      background: color-mix(in srgb, var(--gcm-accent) 88%, var(--gcm-on-accent));
      border-color: color-mix(in srgb, var(--gcm-accent) 88%, var(--gcm-on-accent));
    }
    .gcm-btn-ghost {
      height: 28px;
      padding: 0 8px;
      border-color: transparent;
      background: transparent;
      color: var(--gcm-muted);
    }
    .gcm-btn-ghost:hover {
      background: var(--gcm-hover);
      color: var(--gcm-text);
    }
    .gcm-btn-danger {
      color: var(--gcm-danger);
      border-color: color-mix(in srgb, var(--gcm-danger) 38%, var(--gcm-border));
      background: transparent;
    }
    .gcm-btn-danger:hover {
      background: color-mix(in srgb, var(--gcm-danger) 10%, transparent);
      border-color: color-mix(in srgb, var(--gcm-danger) 55%, var(--gcm-border));
    }
    .gcm-btn-danger-solid {
      background: var(--gcm-danger);
      border-color: var(--gcm-danger);
      color: #ffffff;
      font-weight: 500;
    }
    .gcm-btn-danger-solid:hover {
      background: color-mix(in srgb, var(--gcm-danger) 88%, #000);
      border-color: color-mix(in srgb, var(--gcm-danger) 88%, #000);
    }
    .gcm-main {
      flex: 1 1 auto;
      min-width: 0;
      min-height: 0;
      display: flex;
      flex-direction: column;
    }
    .gcm-detail {
      display: flex;
      flex-direction: column;
      height: 100%;
      min-height: 0;
    }
    .gcm-detail-head {
      flex: 0 0 auto;
      display: flex;
      align-items: flex-start;
      gap: 16px;
      padding: 22px 26px 16px;
    }
    .gcm-hero-text {
      flex: 1;
      min-width: 0;
      padding-top: 1px;
    }
    .gcm-hero-title-row {
      display: flex;
      align-items: center;
      flex-wrap: wrap;
      gap: 8px;
    }
    .gcm-hero-title {
      margin: 0;
      font-size: 20px;
      font-weight: 600;
      letter-spacing: 0.2px;
      overflow-wrap: anywhere;
    }
    .gcm-pill {
      display: inline-flex;
      align-items: center;
      gap: 5px;
      height: 22px;
      padding: 0 8px;
      border-radius: 11px;
      font-size: 11px;
      font-weight: 500;
      background: color-mix(in srgb, var(--gcm-accent) 13%, transparent);
      border: 1px solid color-mix(in srgb, var(--gcm-accent) 24%, transparent);
      color: var(--gcm-accent);
    }
    .gcm-pill .dot {
      width: 6px;
      height: 6px;
      border-radius: 50%;
      background: currentColor;
    }
    .gcm-pill.disabled {
      background: color-mix(in srgb, var(--gcm-details) 12%, transparent);
      border-color: color-mix(in srgb, var(--gcm-details) 22%, transparent);
      color: var(--gcm-details);
    }
    .gcm-pill.neutral {
      background: color-mix(in srgb, var(--gcm-line) 16%, transparent);
      border-color: color-mix(in srgb, var(--gcm-line) 32%, transparent);
      color: var(--gcm-muted);
    }
    .gcm-hero-meta {
      display: flex;
      flex-wrap: wrap;
      align-items: center;
      gap: 6px;
      margin-top: 6px;
      color: var(--gcm-details);
      font-size: 12px;
    }
    .gcm-hero-meta .sep {
      opacity: 0.5;
    }
    .gcm-hero-desc {
      margin-top: 8px;
      max-width: 620px;
      color: var(--gcm-muted);
      font-size: 13px;
      line-height: 1.55;
      overflow-wrap: anywhere;
    }
    .gcm-scroll {
      flex: 1 1 auto;
      min-height: 0;
      overflow-y: auto;
      padding: 0 26px 26px;
      scrollbar-width: thin;
    }
    .gcm-section-title {
      display: flex;
      align-items: center;
      gap: 8px;
      margin: 14px 0 8px;
      font-size: 15px;
      font-weight: 600;
      letter-spacing: 0.1px;
    }
    .gcm-section-title::before {
      content: "";
      width: 3px;
      height: 14px;
      flex: 0 0 3px;
      border-radius: 2px;
      background: color-mix(in srgb, var(--gcm-accent) 88%, transparent);
    }
    .gcm-card {
      border-radius: 10px;
      border: 1px solid color-mix(in srgb, var(--gcm-border) 58%, transparent);
      background: linear-gradient(180deg,
        color-mix(in srgb, var(--gcm-card) 97%, #ffffff 3%),
        color-mix(in srgb, var(--gcm-card) 97%, #000000 3%));
      box-shadow: inset 0 1px 0 color-mix(in srgb, #ffffff 55%, transparent),
        0 3px 18px color-mix(in srgb, #1e2f3a 8%, transparent);
      overflow: hidden;
    }
    #grancypher-ext-manager.gcm-dark .gcm-card {
      background: linear-gradient(180deg,
        color-mix(in srgb, var(--gcm-card) 94%, #ffffff 6%),
        color-mix(in srgb, var(--gcm-card) 94%, #000000 6%));
      box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.06),
        0 3px 18px rgba(0, 0, 0, 0.22);
    }
    .gcm-card > * + * {
      border-top: 1px solid color-mix(in srgb, var(--gcm-line) 32%, transparent);
    }
    .gcm-row {
      display: flex;
      align-items: center;
      gap: 14px;
      min-height: 52px;
      padding: 10px 14px;
    }
    .gcm-row-text {
      flex: 1;
      min-width: 0;
    }
    .gcm-row-title {
      font-size: 13px;
    }
    .gcm-row-hint {
      margin-top: 2px;
      font-size: 12px;
      line-height: 1.45;
      color: var(--gcm-details);
      overflow-wrap: anywhere;
    }
    .gcm-row-control {
      flex: 0 0 auto;
      display: flex;
      align-items: center;
      gap: 8px;
    }
    .gcm-actions {
      display: flex;
      align-items: center;
      flex-wrap: wrap;
      gap: 8px;
      padding: 12px 14px;
    }
    .gcm-actions .gcm-spacer {
      flex: 1;
    }
    .gcm-perm {
      display: flex;
      align-items: flex-start;
      gap: 10px;
      padding: 10px 14px;
    }
    .gcm-perm-icon {
      width: 18px;
      height: 18px;
      flex: 0 0 18px;
      margin-top: 1px;
      border-radius: 50%;
      display: flex;
      align-items: center;
      justify-content: center;
      background: color-mix(in srgb, var(--gcm-accent) 14%, transparent);
      color: var(--gcm-accent);
    }
    .gcm-perm-icon svg {
      width: 11px;
      height: 11px;
    }
    .gcm-perm-text {
      flex: 1;
      min-width: 0;
      font-size: 13px;
      line-height: 1.5;
      overflow-wrap: anywhere;
    }
    .gcm-perm-sub {
      margin-top: 2px;
      font-size: 12px;
      color: var(--gcm-details);
    }
    .gcm-code {
      display: inline-block;
      padding: 1px 6px;
      border-radius: 5px;
      background: color-mix(in srgb, var(--gcm-line) 17%, transparent);
      font-family: Consolas, "Cascadia Mono", monospace;
      font-size: 12px;
      user-select: text;
      overflow-wrap: anywhere;
    }
    .gcm-path {
      user-select: text;
    }
    .gcm-error-card {
      border-color: color-mix(in srgb, var(--gcm-danger) 40%, var(--gcm-border));
    }
    .gcm-error-row {
      display: flex;
      align-items: flex-start;
      gap: 10px;
      padding: 10px 14px;
      color: var(--gcm-danger);
    }
    .gcm-error-row svg {
      width: 16px;
      height: 16px;
      flex: 0 0 16px;
      margin-top: 2px;
    }
    .gcm-error-text {
      flex: 1;
      min-width: 0;
      font-size: 13px;
      line-height: 1.5;
      white-space: pre-wrap;
      overflow-wrap: anywhere;
    }
    .gcm-empty {
      flex: 1;
      display: flex;
      flex-direction: column;
      align-items: center;
      justify-content: center;
      gap: 10px;
      padding: 36px;
      text-align: center;
    }
    .gcm-empty-icon {
      width: 66px;
      height: 66px;
      border-radius: 19px;
      display: flex;
      align-items: center;
      justify-content: center;
      color: var(--gcm-accent);
      background: color-mix(in srgb, var(--gcm-accent) 11%, transparent);
      border: 1px solid color-mix(in srgb, var(--gcm-accent) 18%, transparent);
    }
    .gcm-empty-icon svg {
      width: 31px;
      height: 31px;
    }
    .gcm-empty-title {
      font-size: 17px;
      font-weight: 600;
    }
    .gcm-empty-sub {
      max-width: 340px;
      font-size: 13px;
      line-height: 1.55;
      color: var(--gcm-details);
    }
    .gcm-empty-actions {
      display: flex;
      flex-wrap: wrap;
      justify-content: center;
      gap: 10px;
      margin-top: 8px;
    }
    .gcm-toast {
      position: absolute;
      left: 50%;
      bottom: 22px;
      z-index: 30;
      max-width: 440px;
      padding: 8px 14px;
      border-radius: 8px;
      background: color-mix(in srgb, var(--gcm-text) 88%, var(--gcm-bg));
      color: var(--gcm-bg);
      font-size: 12px;
      box-shadow: 0 8px 24px rgba(0, 0, 0, 0.22);
      opacity: 0;
      pointer-events: none;
      transform: translate(-50%, 8px);
      transition: opacity 0.18s ease, transform 0.18s ease;
    }
    .gcm-toast.show {
      opacity: 1;
      transform: translate(-50%, 0);
    }
    .gcm-modal-backdrop {
      position: fixed;
      inset: 0;
      z-index: 40;
      display: flex;
      align-items: center;
      justify-content: center;
      padding: 24px;
      background: rgba(12, 18, 26, 0.34);
    }
    .gcm-modal {
      width: 380px;
      max-width: 100%;
      padding: 20px;
      border-radius: 12px;
      border: 1px solid var(--gcm-border);
      background: var(--gcm-card);
      color: var(--gcm-text);
      box-shadow: 0 18px 54px rgba(0, 0, 0, 0.3);
    }
    .gcm-modal-title {
      font-size: 16px;
      font-weight: 600;
    }
    .gcm-modal-text {
      margin-top: 8px;
      font-size: 13px;
      line-height: 1.6;
      color: var(--gcm-muted);
      overflow-wrap: anywhere;
    }
    .gcm-modal-actions {
      display: flex;
      justify-content: flex-end;
      gap: 8px;
      margin-top: 18px;
    }
  `;

  const renderChrome = () => {
    if (!G.root) return;
    const devInput = G.root.querySelector('#grancypherDevMode');
    if (devInput) devInput.checked = G.devMode;
    const loadBtn = G.root.querySelector('#grancypherLoadUnpacked');
    if (loadBtn) {
      loadBtn.hidden = !G.devMode;
      const blocked = G.profile && G.profile.canLoadUnpacked === false;
      loadBtn.disabled = blocked;
      loadBtn.title = blocked ? '当前策略不允许加载已解压的扩展程序' : '';
    }
  };

  const renderModal = () => {
    const host = G.el.modalHost;
    if (!host) return;
    if (!G.modal) {
      setChildren(host, []);
      return;
    }
    if (G.modal.type === 'uninstall') {
      setChildren(host, [
        el('div', { class: 'gcm-modal-backdrop' },
          el('div', { class: 'gcm-modal', role: 'dialog', 'aria-modal': 'true', 'aria-label': '移除扩展程序' },
            el('div', { class: 'gcm-modal-title', text: '移除扩展程序' }),
            el('div', {
              class: 'gcm-modal-text',
              text: '确定要移除「' + G.modal.name + '」吗？扩展的数据也会一并删除，此操作无法撤销。'
            }),
            el('div', { class: 'gcm-modal-actions' },
              el('button', { type: 'button', class: 'gcm-btn', 'data-action': 'close-modal', text: '取消' }),
              el('button', { type: 'button', class: 'gcm-btn gcm-btn-danger-solid', 'data-action': 'confirm-uninstall', text: '移除' })
            )
          )
        )
      ]);
    }
  };

  const renderList = () => {
    const list = G.el.list;
    if (!list) return;
    if (G.el.count) G.el.count.textContent = String(G.items.length);
    if (!G.items.length) {
      setChildren(list, [el('div', { class: 'gcm-list-empty', text: '暂无扩展程序' })]);
      return;
    }
    const shown = visibleItems();
    if (!shown.length) {
      setChildren(list, [el('div', { class: 'gcm-list-empty', text: '没有匹配的扩展程序' })]);
      return;
    }
    setChildren(list, shown.map(item => {
      const enabled = isEnabled(item);
      return el('button', {
        type: 'button',
        class: 'gcm-item' + (item.id === G.selectedId ? ' selected' : '') + (enabled ? '' : ' disabled'),
        'data-action': 'select', 'data-id': item.id
      },
        iconNode(item, 'gcm-icon'),
        el('span', { class: 'gcm-item-text' },
          el('span', { class: 'gcm-item-name', text: item.name || '未命名扩展' }),
          el('span', { class: 'gcm-item-sub', text: subtitle(item) })
        ),
        el('span', { class: 'gcm-status-dot', 'aria-hidden': 'true' })
      );
    }));
  };

  const emptyView = () => el('div', { class: 'gcm-detail' },
    el('div', { class: 'gcm-empty' },
      el('div', { class: 'gcm-empty-icon' }, ICONS.puzzle()),
      el('div', { class: 'gcm-empty-title', text: '还没有安装扩展程序' }),
      el('div', { class: 'gcm-empty-sub', text: '从 Chrome 应用商店安装扩展程序，或开启开发者模式后加载已解压的扩展程序。' }),
      el('div', { class: 'gcm-empty-actions' },
        el('button', { type: 'button', class: 'gcm-btn gcm-btn-primary', 'data-action': 'open-store' },
          ICONS.store(), '打开 Chrome 应用商店'),
        G.devMode ? el('button', { type: 'button', class: 'gcm-btn', 'data-action': 'load-unpacked' },
          ICONS.plus(), '加载已解压的扩展程序') : null
      )
    )
  );

  const permissionsCardNodes = item => {
    const rows = [];
    const simple = item.permissions && item.permissions.simplePermissions || [];
    for (const permission of simple) {
      if (!permission) continue;
      const message = permission.message || permission.messageId || '';
      if (!message) continue;
      const subs = Array.isArray(permission.submessages) ? permission.submessages : [];
      const subNodes = [];
      for (const sub of subs) {
        const text = typeof sub === 'string' ? sub : (sub && (sub.message || sub.messageId)) || '';
        if (text) subNodes.push(el('div', { class: 'gcm-perm-sub', text }));
      }
      rows.push(el('div', { class: 'gcm-perm' },
        el('span', { class: 'gcm-perm-icon' }, ICONS.check()),
        el('div', { class: 'gcm-perm-text' },
          el('div', { text: message }),
          subNodes
        )
      ));
    }
    const host = hostAccessText(item.permissions && item.permissions.runtimeHostPermissions);
    if (host.label) {
      rows.push(el('div', { class: 'gcm-perm' },
        el('span', { class: 'gcm-perm-icon' }, ICONS.check()),
        el('div', { class: 'gcm-perm-text' },
          el('div', { text: host.label }),
          host.hint ? el('div', { class: 'gcm-perm-sub', text: host.hint }) : null
        )
      ));
    }
    const userScripts = item.userScriptsAccess;
    if (userScripts && userScripts.isEnabled) {
      rows.push(rowNode({
        inputId: 'grancypherAllowUserScripts', action: 'user-scripts', id: item.id,
        checked: !!userScripts.isActive, title: '允许用户脚本',
        hint: '允许扩展程序使用 chrome.userScripts 注入和管理用户脚本。'
      }));
    }
    const fileAccess = item.fileAccess;
    if (fileAccess && fileAccess.isEnabled) {
      rows.push(rowNode({
        inputId: 'grancypherAllowFileUrls', action: 'file-access', id: item.id,
        checked: !!fileAccess.isActive, title: '允许访问文件网址',
        hint: '允许扩展程序读取和更改本地文件。'
      }));
    }
    if (!rows.length) {
      rows.push(el('div', { class: 'gcm-row' },
        el('div', { class: 'gcm-row-text' },
          el('div', { class: 'gcm-row-hint', text: '此扩展程序未声明额外权限。' })
        )
      ));
    }
    return [
      el('div', { class: 'gcm-section-title', text: '权限' }),
      el('div', { class: 'gcm-card' }, rows)
    ];
  };

  const renderDetail = (options = {}) => {
    const main = G.el.main;
    if (!main) return;
    if (!G.loaded) {
      setChildren(main, [
        el('div', { class: 'gcm-detail' },
          el('div', { class: 'gcm-empty' },
            el('div', { class: 'gcm-empty-title', text: '正在读取扩展程序…' })
          )
        )
      ]);
      return;
    }
    const oldScroll = options.resetScroll ? 0 : (main.querySelector('.gcm-scroll')?.scrollTop || 0);
    const item = G.items.find(entry => entry.id === G.selectedId);
    if (!item) {
      setChildren(main, [emptyView()]);
      return;
    }
    const enabled = isEnabled(item);
    const pinned = pinOf(item);
    const errors = errorsOf(item);
    const errorNodes = [];
    if (errors.length) {
      errorNodes.push(el('div', { class: 'gcm-section-title', text: '问题' }));
      errorNodes.push(el('div', { class: 'gcm-card gcm-error-card' },
        errors.map(message => el('div', { class: 'gcm-error-row' },
          ICONS.alert(),
          el('div', { class: 'gcm-error-text', text: message })
        ))
      ));
    }
    const settingsRows = [
      rowNode({
        inputId: 'grancypherEnable', action: 'enable', id: item.id, checked: enabled,
        title: '启用扩展程序', hint: '停用后扩展程序立即停止运行，也不会出现在侧栏中。'
      }),
      rowNode({
        inputId: 'grancypherPin', action: 'pin', id: item.id, checked: pinned,
        title: '固定到侧栏', hint: '固定后可以直接从侧栏打开扩展程序弹窗。'
      })
    ];
    const actions = [];
    if (G.devMode && item.location === 'UNPACKED') {
      actions.push(el('button', {
        type: 'button', class: 'gcm-btn', id: 'grancypherReload',
        'data-action': 'reload', 'data-id': item.id
      }, ICONS.reload(), '重新加载'));
    }
    actions.push(el('div', { class: 'gcm-spacer' }));
    actions.push(el('button', {
      type: 'button', class: 'gcm-btn gcm-btn-danger', id: 'grancypherUninstall',
      'data-action': 'uninstall', 'data-id': item.id
    }, ICONS.trash(), '移除扩展程序'));
    settingsRows.push(el('div', { class: 'gcm-actions' }, actions));

    const devNodes = [];
    if (G.devMode) {
      const devRows = [
        el('div', { class: 'gcm-row' },
          el('div', { class: 'gcm-row-text' },
            el('div', { class: 'gcm-row-title', text: '扩展程序 ID' }),
            el('div', { class: 'gcm-row-hint' }, el('span', { class: 'gcm-code', text: item.id }))
          ),
          el('div', { class: 'gcm-row-control' },
            el('button', {
              type: 'button', class: 'gcm-btn gcm-btn-ghost',
              'data-action': 'copy-id', 'data-id': item.id
            }, ICONS.copy(), '复制')
          )
        )
      ];
      const sourcePath = item.path || item.prettifiedPath || '';
      if (item.location === 'UNPACKED' && sourcePath) {
        devRows.push(el('div', { class: 'gcm-row' },
          el('div', { class: 'gcm-row-text' },
            el('div', { class: 'gcm-row-title', text: '来源目录' }),
            el('div', { class: 'gcm-row-hint gcm-path', text: sourcePath })
          )
        ));
      }
      devRows.push(rowNode({ title: '安装位置', hint: locationLabel(item.location), control: null }));
      devNodes.push(el('div', { class: 'gcm-section-title', text: '开发者' }));
      devNodes.push(el('div', { class: 'gcm-card' }, devRows));
    }

    const header = el('div', { class: 'gcm-detail-head' },
      iconNode(item, 'gcm-hero-icon'),
      el('div', { class: 'gcm-hero-text' },
        el('div', { class: 'gcm-hero-title-row' },
          el('h1', { class: 'gcm-hero-title', text: item.name || '未命名扩展' }),
          el('span', { class: 'gcm-pill' + (enabled ? '' : ' disabled') },
            el('span', { class: 'dot' }),
            enabled ? '已启用' : '已停用'
          )
        ),
        el('div', { class: 'gcm-hero-meta' },
          el('span', { text: '版本 ' + (item.version || '—') }),
          item.location !== 'UNPACKED' ? [
            el('span', { class: 'sep', text: '•' }),
            el('span', { text: locationLabel(item.location) })
          ] : null,
          item.userMayModify === false ? [
            el('span', { class: 'sep', text: '•' }),
            el('span', { text: '不可修改' })
          ] : null
        ),
        item.description ? el('div', { class: 'gcm-hero-desc', text: item.description }) : null
      )
    );
    const scroll = el('div', { class: 'gcm-scroll' },
      errorNodes,
      el('div', { class: 'gcm-section-title', text: '设置' }),
      el('div', { class: 'gcm-card' }, settingsRows),
      permissionsCardNodes(item),
      devNodes
    );
    setChildren(main, [el('div', { class: 'gcm-detail' }, header, scroll)]);
    scroll.scrollTop = oldScroll;
  };

  const syncPins = () => {
    if (!chrome.developerPrivate || !chrome.developerPrivate.getExtensionsInfo) return;
    const pins = (G.theme && G.theme.pins) || {};
    chrome.developerPrivate.getExtensionsInfo({}, items => {
      void chrome.runtime.lastError;
      if (!Array.isArray(items)) return;
      for (const item of items) {
        if (!item || !item.id) continue;
        if (!Object.prototype.hasOwnProperty.call(pins, item.id)) continue;
        const pinned = !!pins[item.id];
        if (item.pinnedToToolbar !== pinned) {
          chrome.developerPrivate.updateExtensionConfiguration({
            extensionId: item.id, pinnedToToolbar: pinned
          }, () => { void chrome.runtime.lastError; });
        }
      }
    });
  };

  const syncProfileDevMode = () => {
    const api = chrome.developerPrivate;
    if (!api || !api.getProfileConfiguration || !api.updateProfileConfiguration) return;
    try {
      api.getProfileConfiguration(config => {
        void chrome.runtime.lastError;
        if (!config) return;
        G.profile = config;
        if (config.inDeveloperMode !== G.devMode) {
          api.updateProfileConfiguration({ inDeveloperMode: G.devMode }, () => {
            void chrome.runtime.lastError;
          });
        }
        renderChrome();
      });
    } catch (error) {}
  };

  const refresh = force => {
    const api = chrome.developerPrivate;
    if (!api || !api.getExtensionsInfo) return;
    api.getExtensionsInfo({}, items => {
      void chrome.runtime.lastError;
      if (!Array.isArray(items)) return;
      // The native list can enumerate extensions in a different order after a
      // status change. Keep the visible list independent of that order.
      G.items = items.filter(item => item && item.id &&
        !['COMPONENT', 'EXTERNAL_COMPONENT', 'INTERNAL'].includes(item.location))
        .sort((left, right) => (left.name || '').localeCompare(right.name || '') ||
          left.id.localeCompare(right.id));
      G.loaded = true;
      if (G.pendingFocus) {
        const pending = G.pendingFocus;
        let target = null;
        if (pending.id) target = G.items.find(item => item.id === pending.id) || null;
        if (!target && pending.folder) {
          const wanted = normalizePath(pending.folder);
          target = G.items.find(item => normalizePath(item.path) === wanted ||
            normalizePath(item.prettifiedPath) === wanted) || null;
        }
        if (target) {
          G.selectedId = target.id;
          G.pendingFocus = null;
        } else if (!pending.id && !pending.folder) {
          G.pendingFocus = null;
        }
      }
      if (!G.items.some(item => item.id === G.selectedId)) {
        G.selectedId = G.items.length ? G.items[0].id : '';
      }
      const serialized = JSON.stringify(G.items);
      if (!force && serialized === G.lastItemsJson) return;
      G.lastItemsJson = serialized;
      renderList();
      renderDetail();
      if (!G.readyNotified) {
        G.readyNotified = true;
        console.info('__grancypher_ext_ready__');
      }
    });
  };

  const fallbackCopy = (text, done) => {
    const area = document.createElement('textarea');
    area.value = text;
    area.style.cssText = 'position:fixed;left:-9999px;top:0;opacity:0';
    G.root.appendChild(area);
    area.focus();
    area.select();
    let ok = false;
    try { ok = document.execCommand('copy'); } catch (error) {}
    area.remove();
    if (ok) done();
    else toast('复制失败，请手动选择扩展程序 ID');
  };
  const copyId = id => {
    const done = () => toast('已复制扩展程序 ID');
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(id).then(done).catch(() => fallbackCopy(id, done));
    } else {
      fallbackCopy(id, done);
    }
  };

  const setDevMode = want => {
    G.devMode = !!want;
    G.theme.developer_mode = G.devMode;
    renderChrome();
    renderDetail();
    console.info('__grancypher_dev_mode__' + (G.devMode ? '1' : '0'));
    const api = chrome.developerPrivate;
    if (api && api.updateProfileConfiguration) {
      try {
        api.updateProfileConfiguration({ inDeveloperMode: G.devMode }, () => {
          const error = chrome.runtime.lastError;
          if (error) toast('切换开发者模式失败：' + error.message);
        });
      } catch (error) {
        toast('切换开发者模式失败');
      }
    }
  };

  const handleToggle = (input, action) => {
    if (action === 'dev-mode') {
      setDevMode(input.checked);
      return;
    }
    const id = input.dataset.id || G.selectedId;
    const item = G.items.find(entry => entry.id === id);
    if (!item) return;
    const want = !!input.checked;
    if (action === 'enable') {
      const previous = isEnabled(item);
      item.state = want ? 'ENABLED' : 'DISABLED';
      renderList();
      renderDetail();
      if (!chrome.management || !chrome.management.setEnabled) {
        toast('当前内核不支持运行时启停扩展程序');
        item.state = previous ? 'ENABLED' : 'DISABLED';
        renderList();
        renderDetail();
        return;
      }
      try {
        chrome.management.setEnabled(id, want, () => {
          const error = chrome.runtime.lastError;
          if (error) {
            toast('操作失败：' + error.message);
            item.state = previous ? 'ENABLED' : 'DISABLED';
            renderList();
            renderDetail();
          } else {
            G.scheduleRefresh();
          }
        });
      } catch (error) {
        toast('操作失败：' + (error && error.message || error));
      }
      return;
    }
    if (action === 'pin') {
      const previous = pinOf(item);
      if (!G.theme.pins) G.theme.pins = {};
      G.theme.pins[id] = want;
      item.pinnedToToolbar = want;
      renderList();
      renderDetail();
      console.info('__grancypher_pin__' + JSON.stringify({ id, pinned: want }));
      const api = chrome.developerPrivate;
      if (!api || !api.updateExtensionConfiguration) return;
      try {
        api.updateExtensionConfiguration({ extensionId: id, pinnedToToolbar: want }, () => {
          const error = chrome.runtime.lastError;
          if (error) {
            toast('固定失败：' + error.message);
            G.theme.pins[id] = previous;
            item.pinnedToToolbar = previous;
            renderList();
            renderDetail();
          }
        });
      } catch (error) {
        toast('固定失败：' + (error && error.message || error));
      }
      return;
    }
    if (action === 'user-scripts' || action === 'file-access') {
      const key = action === 'user-scripts' ? 'userScriptsAccess' : 'fileAccess';
      const field = action === 'user-scripts' ? 'userScriptsAccess' : 'fileAccess';
      if (!item[key]) item[key] = { isActive: false, isEnabled: true };
      item[key].isActive = want;
      renderDetail();
      const api = chrome.developerPrivate;
      if (!api || !api.updateExtensionConfiguration) {
        item[key].isActive = !want;
        renderDetail();
        toast('当前内核不支持修改此权限');
        return;
      }
      try {
        api.updateExtensionConfiguration({ extensionId: id, [field]: want }, () => {
          const error = chrome.runtime.lastError;
          if (error) {
            item[key].isActive = !want;
            toast('操作失败：' + error.message);
            renderDetail();
          }
          G.scheduleRefresh();
        });
      } catch (error) {
        item[key].isActive = !want;
        renderDetail();
        toast('操作失败：' + (error && error.message || error));
      }
    }
  };

  const closeModal = () => {
    G.modal = null;
    renderModal();
  };
  const openUninstallDialog = item => {
    G.modal = { type: 'uninstall', id: item.id, name: item.name || '此扩展程序' };
    renderModal();
  };
  const confirmUninstall = () => {
    const modal = G.modal;
    if (!modal) return;
    closeModal();
    const id = modal.id;
    const done = error => {
      if (error) {
        toast('移除失败：' + error);
        return;
      }
      toast('已移除扩展程序');
      if (G.selectedId === id) G.selectedId = '';
      refresh(true);
      setTimeout(() => refresh(true), 800);
    };
    if (chrome.management && chrome.management.uninstall) {
      try {
        chrome.management.uninstall(id, { showConfirmDialog: false }, () => {
          const error = chrome.runtime.lastError;
          done(error ? error.message : '');
        });
      } catch (error) {
        done(error && error.message || String(error));
      }
    } else if (chrome.developerPrivate && chrome.developerPrivate.removeMultipleExtensions) {
      try {
        chrome.developerPrivate.removeMultipleExtensions([id], () => {
          const error = chrome.runtime.lastError;
          done(error ? error.message : '');
        });
      } catch (error) {
        done(error && error.message || String(error));
      }
    } else {
      done('当前内核不支持移除扩展程序');
    }
  };

  const loadUnpacked = () => {
    if (!G.devMode) setDevMode(true);
    const api = chrome.developerPrivate;
    if (!api || !api.loadUnpacked) {
      toast('当前内核不支持加载扩展程序');
      return;
    }
    try {
      api.loadUnpacked({ failQuietly: true, populateError: true }, extensionId => {
        const error = chrome.runtime.lastError;
        if (error) {
          toast('加载失败：' + error.message);
          return;
        }
        if (extensionId) {
          G.selectedId = extensionId;
          toast('已加载扩展程序');
        }
        refresh(true);
        setTimeout(() => refresh(true), 800);
      });
    } catch (error) {
      toast('加载失败：' + (error && error.message || error));
    }
  };

  const reloadItem = item => {
    if (!item) return;
    if (item.location === 'UNPACKED') {
      toast('正在重新加载扩展程序…');
      console.info('__grancypher_reload__' + item.id);
      setTimeout(() => refresh(true), 900);
      return;
    }
    const api = chrome.developerPrivate;
    if (!api || !api.reload) {
      toast('当前内核不支持重新加载扩展程序');
      return;
    }
    try {
      const maybe = api.reload(item.id, { failQuietly: false, populateError: true }, () => {
        const error = chrome.runtime.lastError;
        if (error) toast('重新加载失败：' + error.message);
        G.scheduleRefresh();
      });
      if (maybe && typeof maybe.catch === 'function') {
        maybe.catch(error => toast('重新加载失败：' + (error && error.message || error)));
      }
    } catch (error) {
      toast('重新加载失败：' + (error && error.message || error));
    }
  };

  const handleClick = event => {
    if (event.target && event.target.classList &&
        event.target.classList.contains('gcm-modal-backdrop')) {
      closeModal();
      return;
    }
    const trigger = event.target && event.target.closest ? event.target.closest('[data-action]') : null;
    if (!trigger || !G.root.contains(trigger)) return;
    const action = trigger.dataset.action;
    if (['enable', 'pin', 'user-scripts', 'file-access', 'dev-mode'].includes(action)) return;
    const id = trigger.dataset.id || G.selectedId;
    const item = G.items.find(entry => entry.id === id);
    switch (action) {
      case 'select':
        if (!id) return;
        G.selectedId = id;
        renderList();
        renderDetail({ resetScroll: true });
        break;
      case 'open-store':
        window.open('https://chromewebstore.google.com/', '_blank');
        break;
      case 'load-unpacked':
        loadUnpacked();
        break;
      case 'reload':
        if (item) reloadItem(item);
        break;
      case 'uninstall':
        if (item) openUninstallDialog(item);
        break;
      case 'copy-id':
        if (id) copyId(id);
        break;
      case 'close-modal':
        closeModal();
        break;
      case 'confirm-uninstall':
        confirmUninstall();
        break;
    }
  };

  const handleChange = event => {
    const input = event.target && event.target.closest ? event.target.closest('input[data-action]') : null;
    if (!input || !G.root.contains(input)) return;
    handleToggle(input, input.dataset.action);
  };

  const handleInput = event => {
    if (!event.target || event.target.id !== 'gcm-search') return;
    G.search = event.target.value || '';
    const shown = visibleItems();
    if (shown.length && !shown.some(item => item.id === G.selectedId)) {
      G.selectedId = shown[0].id;
      renderDetail({ resetScroll: true });
    }
    renderList();
  };

  const handleKeyDown = event => {
    if (event.key === 'Escape') {
      event.preventDefault();
      if (event.repeat) return;
      if (G.modal) closeModal();
      else console.log('__grancypher_ext_dismiss__');
      return;
    }
    if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === 'f') {
      event.preventDefault();
      if (G.el.search) {
        G.el.search.focus();
        G.el.search.select();
      }
    }
  };

  let style = document.getElementById(STYLE_ID);
  if (!style) {
    style = document.createElement('style');
    style.id = STYLE_ID;
    (document.head || document.documentElement).appendChild(style);
  }
  style.textContent = CSS;

  if (first) {
    const root = el('div', { id: ROOT_ID },
      el('div', { class: 'gcm-shell' },
        el('aside', { class: 'gcm-side' },
          el('div', { class: 'gcm-brand' },
            el('span', { class: 'gcm-logo' }, el('img', { 'data-grancypher-logo': true, alt: 'Grancypher' })),
            el('div', { class: 'gcm-brand-text' },
              el('div', { class: 'gcm-brand-title', text: '扩展管理' }),
              el('div', { class: 'gcm-brand-sub', text: 'Grancypher' })
            )
          ),
          el('div', { class: 'gcm-search' },
            ICONS.search(),
            el('input', {
              id: 'gcm-search', type: 'search', placeholder: '搜索扩展程序',
              autocomplete: 'off', spellcheck: 'false'
            })
          ),
          el('div', { class: 'gcm-list-head' },
            el('span', { text: '已安装扩展' }),
            el('span', { class: 'gcm-count', id: 'gcm-count', text: '0' })
          ),
          el('div', { class: 'gcm-list', id: 'gcm-list' }),
          el('div', { class: 'gcm-side-footer' },
            el('div', { class: 'gcm-dev-row' },
              el('div', { class: 'gcm-dev-text' },
                el('div', { class: 'gcm-dev-title', text: '开发者模式' }),
                el('div', { class: 'gcm-dev-sub', text: '显示加载未打包与调试选项' })
              ),
              el('label', { class: 'gcm-switch', title: '开发者模式' },
                el('input', {
                  type: 'checkbox', id: 'grancypherDevMode',
                  'data-action': 'dev-mode', 'aria-label': '开发者模式'
                }),
                el('span', { class: 'gcm-track' }, el('span', { class: 'gcm-knob' }))
              )
            ),
            el('button', {
              type: 'button', class: 'gcm-btn gcm-btn-primary',
              id: 'grancypherLoadUnpacked', 'data-action': 'load-unpacked'
            }, ICONS.plus(), '加载已解压的扩展程序'),
            el('button', {
              type: 'button', class: 'gcm-btn',
              id: 'grancypherChromeStore', 'data-action': 'open-store'
            }, ICONS.store(), '打开 Chrome 应用商店')
          )
        ),
        el('main', { class: 'gcm-main', id: 'gcm-main' }),
        el('div', {
          class: 'gcm-toast', id: 'gcm-toast',
          role: 'status', 'aria-live': 'polite'
        }),
        el('div', { id: 'gcm-modal-host' })
      )
    );
    (document.body || document.documentElement).appendChild(root);
    G.root = root;
    G.el = {
      search: root.querySelector('#gcm-search'),
      list: root.querySelector('#gcm-list'),
      count: root.querySelector('#gcm-count'),
      main: root.querySelector('#gcm-main'),
      toast: root.querySelector('#gcm-toast'),
      modalHost: root.querySelector('#gcm-modal-host')
    };
    root.addEventListener('click', handleClick);
    root.addEventListener('change', handleChange);
    root.addEventListener('input', handleInput);
    root.addEventListener('error', event => {
      const target = event.target;
      if (target && target.tagName === 'IMG' && target.closest('.gcm-icon, .gcm-hero-icon')) {
        target.style.display = 'none';
      }
    }, true);
    G.lastItemsJson = '';
  }

  G.scheduleRefresh = () => {
    clearTimeout(G.refreshTimer);
    G.refreshTimer = setTimeout(() => refresh(true), 120);
  };

  applyThemeVars();
  if (first || G.el.search) {
    if (G.el.search && !first) G.el.search.value = G.search || '';
  }
  renderChrome();
  if (first) {
    G.el.count.textContent = '0';
    renderDetail();
  }

  if (!window.__grancypherExtMgrHooks) {
    window.__grancypherExtMgrHooks = true;
    document.addEventListener('keydown', handleKeyDown);
    const kick = () => {
      const state = window.__grancypherExtMgr;
      if (state && state.scheduleRefresh) state.scheduleRefresh();
    };
    try {
      const api = chrome.developerPrivate;
      if (api && api.onItemStateChanged) api.onItemStateChanged.addListener(kick);
      if (api && api.onProfileStateChanged) api.onProfileStateChanged.addListener(kick);
      const management = chrome.management;
      if (management) {
        if (management.onEnabled) management.onEnabled.addListener(kick);
        if (management.onDisabled) management.onDisabled.addListener(kick);
        if (management.onInstalled) management.onInstalled.addListener(kick);
        if (management.onUninstalled) management.onUninstalled.addListener(kick);
      }
    } catch (error) {}
  }

  clearInterval(G.timer);
  G.timer = setInterval(() => {
    if (!document.hidden) refresh(false);
  }, 1200);
  window.addEventListener('pagehide', () => clearInterval(G.timer), { once: true });

  syncPins();
  syncProfileDevMode();
  refresh(first);
  if (!first) {
    if (G.el.search) G.el.search.value = G.search || '';
    renderChrome();
    if (G.loaded) {
      renderList();
      renderDetail();
    }
  }
})()
)js";
}
#endif
