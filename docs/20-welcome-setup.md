# Welcome setup

The rewrite now implements the legacy WelcomeWindow's first-run workflow:
language, profile folder, adoption of valid existing settings, move/new choices
when reopening into an empty folder, independent shared cache storage, static
resource caching, high-DPI popup sizing and reopening from Settings / General.
Existing-profile adoption previews and locks imported choices without saving
over the selected profile. Folder checks test actual writability and reject
equal/nested profile and cache paths, including canonicalized aliases.

An absent settings file or `welcome-pending.<identity>.flag` shows setup before
CEF/game creation. Closing setup leaves it pending; completion saves choices
and removes the marker. Existing completed profiles do not see setup again.
Relocation uses ProfileManager's existing validation and lease-aware migration,
then relaunches after the old process exits. Failed saves roll back the pending
location. Fresh configurations retain only onboarding preferences, without
carrying bookmarks, unknown settings or browser data.

The four steps separate introduction, storage, preferences and final review.
The default window is 920 by 640 logical pixels, capped to the working area.
The title bar reserves its own space. A 13 px body font, 22 px heading, rounded
storage/preference cards, 32 px secondary actions and 40 px footer actions keep
the four steps consistent. Below 800 px width or 560 px height the illustration is hidden and
the content remains scrollable; portrait width follows the asset aspect ratio.
The sidebar uses `grancypher/host/assets/welcome_sidebar.png`, generated with
the built-in imagegen tool from the existing Grancypher icon. Slow image drift pauses on hide/deactivation; page changes use a 180 ms fade.
Low-usage mode suppresses motion automatically. The guide has no separate
animation option or saved animation preference. Left-side branding uses the
same serif family stack as the title bar, with just the welcome label, app name
and progress nodes over the illustration.

## Artwork generation

Mode: built-in imagegen, style-reference generation (not CLI).
Reference: `grancypher/host/assets/grancypher_icon.png`.
Output: `grancypher/host/assets/welcome_sidebar.png`.

Final prompt:

> Use case: stylized-concept. Asset type: production illustration for the LEFT sidebar of the Grancypher desktop welcome wizard, a tall portrait image about 1:2.4 aspect ratio (ideally 1024 x 2048 or taller). The attached image is a STYLE AND BRAND REFERENCE, not an edit target: expand its exact visual language into a beautiful full-bleed rectangular scene. Match its clean layered vector-like fantasy illustration, cool sky blues, ivory and pale gold celestial accents, dark navy silhouette of a graceful multi-sailed fantasy airship, soft sculpted white/light-blue clouds, delicate orbital arcs and four-point stars. Include the recognizable elegant ivory-gold curved celestial G/crescent motif from the reference as the central framing element, with an airship sailing across its lower portion. Build depth with small distant floating islands in the lower sky. Preserve reference's restrained flat illustration finish with subtle gradients, crisp elegant contours, no 3D realism. Composition for a narrow sidebar: main celestial motif and airship in the upper/middle 65%, all crucial elements safe in the middle 80% width; airship fully visible, not cut off. Uppermost 10% calm sky for small UI branding; bottom 25% becomes calm deeper blue with restrained clouds for readable white interface title and progress dots, but DO NOT render any text or UI yourself. Sophisticated, airy, quietly magical, welcoming, polished app artwork. No rounded-square icon boundary, no frame, no mockup, no interface controls, no watermark, no captions, no extra characters. A full-bleed tall background illustration, ready to use as the welcome sidebar.

Installer and portable packaging remain paused at the user's request. The asset
is staged by build_qt.sh and included by the packaging script for a future run.

Validation: 261 core tests passed, including fresh-profile preference migration.
The isolated UI probe covers first-run cancellation, resuming all four steps,
completion into the browser and reopening/cancelling from Settings. Homepage
preset persistence was verified in light and dark themes.

Text buttons now include the custom painter padding in both size hints, so
settings presets and the reopen-guide button retain their full labels. Hover
feedback keeps its original center fill, feathers only the edges, and animates
sidebar tools, selection changes, sidebar bookmarks and text-button feedback.
The address Go button retains its solid accent-colored circular background.
Animations stop before their owner and private paint state are destroyed.

Settings windows use their normal logical-pixel size regardless of the popup
DPI preference. Homepage URLs fill the card width and start at the left edge;
server presets sit beside the heading. Shortcut rows put the action, key and
delete action on one line, with bookmark targets on a conditional second line.
The layout was verified at a narrower 720 logical-pixel width, with both DPI
preference values, plus add/remove/apply and homepage preset persistence.
