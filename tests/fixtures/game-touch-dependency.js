// Minimal DOM-backed dependency harness for running the supplied, unmodified
// util/touch factory offline. It is not a replacement jQuery implementation.
window.Game = { gameContainer: { selector: '#mobage-game-container' }, ua: {
    isJssdkSideMenu: () => true, isPcPlatform: () => true, isAndApp: () => false,
    isIOS: () => false, isIPad: () => false, versionCompare: () => 1
} };
window.jQuery ||= function (value) {
    const element = typeof value === 'string' ? document.querySelector(value) : value;
    return {
        0: element, length: element ? 1 : 0,
        width(value) {
            if (arguments.length) { element.style.width = value + 'px'; return this; }
            return parseFloat(getComputedStyle(element).width);
        },
        offset: () => ({ left: element.getBoundingClientRect().left + scrollX }),
        css: name => getComputedStyle(element).getPropertyValue(name),
        on(type, handler) { element.addEventListener(type, handler); return this; },
        off(type, handler) { element.removeEventListener(type, handler); return this; }
    };
};
jQuery.event ||= { special: {} };
jQuery.flexslider ||= function () {};
jQuery.flexslider.defaults ||= {};
window.touchDependencies = {
    jquery: jQuery,
    underscore: { each(values, callback) {
        if (Array.isArray(values)) values.forEach(callback);
        else Object.entries(values).forEach(([key, value]) => callback(value, key));
    } },
    'util/function': { returnFalse: () => false }, flexslider: {}
};
if (typeof window.requirejs === 'function') {
    for (const name of ['underscore', 'util/function', 'flexslider'])
        define(name, [], () => touchDependencies[name]);
} else {
    window.define = function (name, dependencies, factory) {
        if (name === 'util/touch') return factory(...dependencies.map(name => touchDependencies[name]));
        if (name === 'boundary-probe') window.otherDependency = factory(jQuery);
    };
    define.amd = { fixture: true };
}
