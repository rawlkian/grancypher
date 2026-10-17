// Paste into the game page Console. Wraps existing engine entry points without
// changing their arguments/results. stop() restores them; reload also removes it.
(() => {
    window.__grancypherStageInspection?.stop();
    const prototype = window.createjs?.Stage?.prototype;
    if (!prototype) throw new Error('未找到 createjs.Stage，请确认控制台选中了游戏页面。');
    const samples = [];
    const hooks = [];
    const record = (stage, method, args, phase) => {
        try {
            const canvas = stage.canvas;
            if (!(canvas instanceof HTMLCanvasElement) || !canvas.matches('.prt-quest-canvas')) return;
            const event = method === 'handleEvent' ? args[0] : args[1];
            if (method === 'handleEvent' && !/^(pointerdown|pointerup|mousedown|mouseup|touchstart|touchend)$/.test(event?.type)) return;
            const bounds = canvas.getBoundingClientRect();
            const point = event?.changedTouches?.[0] || event;
            const pageX = method === '_handlePointerDown' ? args[2] : point?.pageX;
            const pageY = method === '_handlePointerDown' ? args[3] : point?.pageY;
            samples.push({
                method, phase, time: performance.now(), event: event?.type || null,
                zoom: getComputedStyle(document.documentElement).zoom,
                viewport: { width: innerWidth, height: innerHeight, dpr: devicePixelRatio },
                rect: bounds.toJSON(), bitmapWidth: canvas.width, bitmapHeight: canvas.height,
                input: { pageX, pageY, clientX: point?.clientX, clientY: point?.clientY },
                expected: {
                    x: bounds.width && Number.isFinite(pageX) ? (pageX - scrollX - bounds.left) * canvas.width / bounds.width : null,
                    y: bounds.height && Number.isFinite(pageY) ? (pageY - scrollY - bounds.top) * canvas.height / bounds.height : null
                },
                engine: { x: stage.mouseX, y: stage.mouseY, inBounds: stage.mouseInBounds }
            });
            if (samples.length > 80) samples.shift();
        } catch { /* Diagnostics must not interrupt engine input. */ }
    };
    for (const method of ['_handlePointerDown', '_handlePointerUp', 'handleEvent']) {
        const original = prototype[method];
        if (typeof original !== 'function') continue;
        const wrapper = function (...args) {
            record(this, method, args, 'before');
            try { return Reflect.apply(original, this, args); }
            finally { record(this, method, args, 'after'); }
        };
        const descriptor = Object.getOwnPropertyDescriptor(prototype, method);
        prototype[method] = wrapper;
        hooks.push({ method, original, wrapper, descriptor });
    }
    window.__grancypherStageInspection = {
        samples,
        export: () => JSON.stringify({ hooks: hooks.map(hook => hook.method), samples }, null, 2),
        stop: () => {
            for (const hook of hooks) {
                if (prototype[hook.method] !== hook.wrapper) continue;
                if (hook.descriptor) Object.defineProperty(prototype, hook.method, hook.descriptor);
                else delete prototype[hook.method];
            }
        }
    };
    return '地图引擎记录已开启，请点击一次第89章，然后导出记录。';
})();
