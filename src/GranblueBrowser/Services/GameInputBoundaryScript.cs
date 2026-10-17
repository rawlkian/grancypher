namespace GranblueBrowser.Services;

internal static class GameInputBoundaryScript
{
    // util/touch compares clientX with (offset.left + width) * the container's
    // own zoom. Ancestor CSS zoom is missing. Scope the geometry correction to
    // that module's jQuery dependency; all other game/plugin code keeps jQuery.
    internal const string Source = """
        (() => {
          if (location.hostname !== 'game.granbluefantasy.jp' || window.__grancypherInputBoundary) return;
          window.__grancypherInputBoundary = true;
          const factories = new WeakMap();
          const jqueryDependencies = new WeakMap();
          const adaptJQuery = jquery => {
            if (typeof jquery !== 'function') return jquery;
            if (jqueryDependencies.has(jquery)) return jqueryDependencies.get(jquery);
            const adapted = new Proxy(jquery, {
              apply(target, receiver, args) {
                const collection = Reflect.apply(target, receiver, args);
                const element = collection?.[0];
                if (collection?.length !== 1 || !(element instanceof Element) ||
                    !element.matches('#mobage-game-container, #gree-game-container')) return collection;
                return new Proxy(collection, {
                  get(target, property, receiver) {
                    if (property !== 'width') return Reflect.get(target, property, receiver);
                    return function (...args) {
                      if (args.length) return Reflect.apply(target.width, target, args);
                      const zoom = parseFloat(target.css('zoom'));
                      const left = target.offset()?.left;
                      const bounds = element.getBoundingClientRect();
                      if (!(zoom > 0) || !Number.isFinite(left) || !(bounds.width > 0))
                        return Reflect.apply(target.width, target, args);
                      // Reconstruct width for util/touch's existing expression so
                      // its final bound is a viewport coordinate, just like clientX.
                      return bounds.right / zoom - left;
                    };
                  }
                });
              }
            });
            jqueryDependencies.set(jquery, adapted);
            return adapted;
          };
          const definitions = new WeakMap();
          const adaptDefine = define => {
            if (typeof define !== 'function') return define;
            if (definitions.has(define)) return definitions.get(define);
            const adapted = new Proxy(define, {
              apply(target, receiver, args) {
                if (args[0] === 'util/touch' && Array.isArray(args[1]) && typeof args[2] === 'function') {
                  const index = args[1].indexOf('jquery');
                  const factory = args[2];
                  if (index >= 0) {
                    if (!factories.has(factory)) factories.set(factory, new Proxy(factory, {
                      apply(target, receiver, dependencies) {
                        dependencies[index] = adaptJQuery(dependencies[index]);
                        return Reflect.apply(target, receiver, dependencies);
                      }
                    }));
                    args[2] = factories.get(factory);
                  }
                }
                return Reflect.apply(target, receiver, args);
              }
            });
            definitions.set(define, adapted);
            definitions.set(adapted, adapted);
            return adapted;
          };
          const descriptor = Object.getOwnPropertyDescriptor(window, 'define');
          if (descriptor && !descriptor.configurable) {
            if (descriptor.writable) window.define = adaptDefine(window.define);
            return;
          }
          let current = adaptDefine(window.define);
          Object.defineProperty(window, 'define', {
            configurable: true, enumerable: descriptor?.enumerable ?? true,
            get: () => current,
            set: value => { current = adaptDefine(value); }
          });
        })();
        """;
}
