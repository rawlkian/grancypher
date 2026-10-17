// Paste into the affected game page's developer console. Only layout and input
// geometry are collected: no account information, cookies or game requests.
// Run once at fitted width, click the affected area, widen the window and click
// again. Inspect window.__grancypherInputInspection; call .stop() to remove hooks.
(() => {
    window.__grancypherInputInspection?.stop();
    const samples = [];
    const kinds = ['pointerdown', 'pointerup', 'pointercancel', 'mousedown', 'mouseup', 'click', 'resize'];
    const rect = element => element.getBoundingClientRect().toJSON();
    const describe = element => {
        const style = getComputedStyle(element);
        return {
            tag: element.tagName, id: element.id, className: element.getAttribute('class'), rect: rect(element),
            zoom: style.zoom, transform: style.transform, pointerEvents: style.pointerEvents,
            overflowX: style.overflowX, width: style.width,
            clientWidth: element.clientWidth, scrollWidth: element.scrollWidth,
            clientHeight: element.clientHeight, scrollHeight: element.scrollHeight,
            ...(element instanceof HTMLCanvasElement ? { bitmapWidth: element.width, bitmapHeight: element.height } : {})
        };
    };
    const capture = event => {
        const sample = {
            event: event.type, time: performance.now(),
            label: window.__grancypherInputInspection?.label || '',
            target: event.target instanceof Element ? describe(event.target) : null,
            path: event.composedPath?.().filter(node => node instanceof Element).slice(0, 8).map(describe) || [],
            viewport: { width: innerWidth, height: innerHeight, dpr: devicePixelRatio, scrollX, scrollY },
            visualViewport: visualViewport ? { width: visualViewport.width, scale: visualViewport.scale, offsetLeft: visualViewport.offsetLeft } : null,
            pointer: 'clientX' in event ? { clientX: event.clientX, clientY: event.clientY, pageX: event.pageX, pageY: event.pageY } : null,
            elements: [...document.querySelectorAll('html, body, #mobage-game-container, #gree-game-container, #wrapper, #wrapper canvas')].map(describe),
            hitStack: 'clientX' in event ? document.elementsFromPoint(event.clientX, event.clientY).slice(0, 8).map(describe) : [],
            canvasCoordinates: 'clientX' in event ? [...document.querySelectorAll('canvas')].map(canvas => {
                const bounds = canvas.getBoundingClientRect();
                return { id: canvas.id, rect: bounds.toJSON(),
                    bitmapWidth: canvas.width, bitmapHeight: canvas.height,
                    x: bounds.width ? (event.clientX - bounds.left) * canvas.width / bounds.width : null,
                    y: bounds.height ? (event.clientY - bounds.top) * canvas.height / bounds.height : null,
                    inside: event.clientX >= bounds.left && event.clientX < bounds.right &&
                        event.clientY >= bounds.top && event.clientY < bounds.bottom };
            }) : []
        };
        samples.push(sample);
        if (samples.length > 120) samples.shift();
        console.log('Game input inspection', sample);
    };
    for (const kind of kinds) window.addEventListener(kind, capture, true);
    window.__grancypherInputInspection = {
        samples,
        label: '130%',
        snapshot: () => capture({ type: 'snapshot' }),
        export: () => JSON.stringify(samples, null, 2),
        stop: () => {
            for (const kind of kinds) window.removeEventListener(kind, capture, true);
        }
    };
    capture({ type: 'snapshot' });
})();
