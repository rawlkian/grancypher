// Reduced reproduction of the live util/touch module. The optional external
// module supplied to the probes runs the real game factory instead of this model.
define('util/touch', ['jquery'], function ($) {
    const screen = $(window);
    screen.on('mousedown', event => {
        const container = $(Game.gameContainer.selector);
        const right = (container.offset().left + container.width()) * container.css('zoom');
        if (event.clientX < 0 || event.clientX > right) return;
        const touch = new Event('touchstart', { bubbles: true, cancelable: true });
        touch.changedTouches = touch.touches = [{ pageX: event.pageX, pageY: event.pageY, identifier: 0 }];
        event.target.dispatchEvent(touch);
        const up = release => {
            screen.off('mouseup', up);
            const end = new Event('touchend', { bubbles: true, cancelable: true });
            end.changedTouches = [{ pageX: release.pageX, pageY: release.pageY, identifier: 0 }];
            event.target.dispatchEvent(end);
        };
        screen.on('mouseup', up);
    });
});
