// Run in DevTools Console: getEventListeners and copy are DevTools helpers.
// Reads input-handler source only; does not call handlers or alter the page.
(() => {
    if (typeof getEventListeners !== 'function' || typeof copy !== 'function')
        throw new Error('请在开发者工具 Console 中运行。');
    const canvas = document.querySelector('canvas.prt-quest-canvas');
    if (!canvas) throw new Error('未找到任务地图，请返回地图页面。');
    const nodes = [];
    for (let node = canvas; node; node = node.parentNode) nodes.push(node);
    nodes.push(window);
    const relevant = type => /^(mouse|pointer|touch|click)/.test(type);
    const source = listener => {
        const handler = typeof listener === 'function' ? listener : listener?.handleEvent;
        return typeof handler === 'function' ? Function.prototype.toString.call(handler).slice(0, 16000) : null;
    };
    const result = nodes.map(node => {
        const native = Object.entries(getEventListeners(node)).filter(([type]) => relevant(type))
            .flatMap(([type, entries]) => entries.map(entry => ({ type,
                capture: entry.useCapture, source: source(entry.listener) })));
        const jquery = typeof window.jQuery?._data === 'function' ? window.jQuery._data(node, 'events') : null;
        const delegated = Object.entries(jquery || {}).filter(([type]) => relevant(type))
            .flatMap(([type, entries]) => entries.map(entry => ({ type,
                originalType: entry.origType, selector: entry.selector || null, source: source(entry.handler) })));
        return { node: node === window ? 'window' : node.nodeName,
            id: node.id || null, className: node instanceof Element ? node.getAttribute('class') : null,
            native, delegated };
    }).filter(entry => entry.native.length || entry.delegated.length);
    copy(JSON.stringify(result, null, 2));
    return '鼠标处理函数已复制，请直接粘贴到聊天中。无需再点击地图。';
})();
