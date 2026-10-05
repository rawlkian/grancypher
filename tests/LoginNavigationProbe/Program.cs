using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

internal static class Program
{
    [STAThread]
    private static int Main()
    {
        ApplicationConfiguration.Initialize();
        var exitCode = 1;
        using var form = new Form { Text = "Grancypher login resize probe", Width = 480, Height = 360 };
        using var view = new WebView2 { Dock = DockStyle.Fill };
        form.Controls.Add(view);
        form.Shown += async (_, _) =>
        {
            try
            {
                var profile = Path.Combine(Path.GetTempPath(), "Grancypher-LoginProbe-" + Guid.NewGuid().ToString("N"));
                var environment = await CoreWebView2Environment.CreateAsync(userDataFolder: profile);
                await view.EnsureCoreWebView2Async(environment);
                var core = view.CoreWebView2;
                core.SetVirtualHostNameToFolderMapping("login-probe.test", Path.Combine(AppContext.BaseDirectory, "fixtures"),
                    CoreWebView2HostResourceAccessKind.DenyCors);
                await PageCustomizationService.RegisterAsync(core);
                await NavigateAsync(core, () => core.Navigate("https://login-probe.test/login.html"));
                await Task.Delay(200);

                var before = await ResizeCountAsync(core);
                await PageCustomizationService.ProtectIdentityDialogResizeAsync(core, true);
                form.Width = 1000;
                await Task.Delay(250);
                Check(await ResizeCountAsync(core) == before, "Expanding the native window does not invoke page resize handlers during login");

                await PageCustomizationService.ProtectIdentityDialogResizeAsync(core, false);
                form.Width = 480;
                await Task.Delay(250);
                Check(await ResizeCountAsync(core) == before, "Restoring the native window remains protected after dialog close");

                await Task.Delay(1300);
                form.Width = 520;
                await Task.Delay(250);
                Check(await ResizeCountAsync(core) > before, "Ordinary resize handling resumes after login protection expires");

                await PageCustomizationService.ProtectIdentityDialogResizeAsync(core, true);
                form.Width = 1000;
                // A same-address reload is a valid part of login. It must not be canceled
                // merely because native bounds changed in the preceding two seconds.
                await NavigateAsync(core, () => _ = core.ExecuteScriptAsync("location.reload()"));
                Check(await core.ExecuteScriptAsync("document.title") == "\"Local login fixture\"", "Scripted same-address reload succeeds immediately after resizing");

                await PageCustomizationService.ProtectIdentityDialogResizeAsync(core, true);
                await NavigateAsync(core, () => _ = core.ExecuteScriptAsync("location.href = 'complete.html'"));
                Check(core.Source.EndsWith("/complete.html"), "Login completion navigation is allowed while resize protection is active");
                core.SetVirtualHostNameToFolderMapping("game.granbluefantasy.jp", Path.Combine(AppContext.BaseDirectory, "fixtures"),
                    CoreWebView2HostResourceAccessKind.DenyCors);
                var sizeChanges = 0;
                var forcedSizeChanges = 0;
                var widthReports = new List<string>();
                core.WebMessageReceived += (_, message) =>
                {
                    var text = message.TryGetWebMessageAsString();
                    if (text is "grancypher:game-size-changed" or "grancypher:game-layout-changed") sizeChanges++;
                    if (text == "grancypher:game-size-changed") forcedSizeChanges++;
                    if (text.StartsWith("grancypher:game-width:")) widthReports.Add(text);
                };
                await NavigateAsync(core, () => core.Navigate("https://game.granbluefantasy.jp/game-size.html"));
                await Task.Delay(600);
                foreach (var zoom in new[] { "0.5", "1", "1.5" })
                {
                    await NavigateAsync(core, () => core.Navigate("https://game.granbluefantasy.jp/game-size.html"));
                    await Task.Delay(650);
                    var forcedBefore = forcedSizeChanges;
                    await core.ExecuteScriptAsync($"document.getElementById('mobage-game-container').style.zoom = '{zoom}'");
                    await Task.Delay(650);
                    Check(forcedSizeChanges == forcedBefore,
                        $"Restoring saved Size '{zoom}' after page navigation never forces cropping");
                    await core.ExecuteScriptAsync("location.hash = 'next-page'; document.getElementById('mobage-game-container').style.zoom = '1'");
                    await Task.Delay(650);
                    await core.ExecuteScriptAsync($"document.getElementById('mobage-game-container').style.zoom = '{zoom}'");
                    await Task.Delay(650);
                    Check(forcedSizeChanges == forcedBefore,
                        $"Restoring saved Size '{zoom}' after hash navigation never forces cropping");
                }
                foreach (var (zoom, width) in new[] { ("", 481d), ("0.5", 241d), ("", 481d), ("1.5", 721d), ("", 481d) })
                {
                    var changesBefore = sizeChanges;
                    await core.ExecuteScriptAsync($"document.getElementById('mobage-game-container').style.zoom = '{zoom}'");
                    await Task.Delay(600);
                    Check(sizeChanges > changesBefore, "Every Size transition triggers host fitting, including removing inline zoom for the middle preset");
                    var size = await PageCustomizationService.ReapplyAsync(core);
                    Check(size is not null && Math.Abs(size.Value.ContentWidth - width) <= 1,
                        $"Content width measured correctly at Size zoom '{zoom}'");
                }
                var beforeContentResize = sizeChanges;
                await core.ExecuteScriptAsync("document.getElementById('wrapper').style.width = '320px'");
                await Task.Delay(750);
                Check(sizeChanges > beforeContentResize, "Changing content width triggers fitting even when host computed zoom is unchanged");
                foreach (var (zoom, width) in new[] { ("0.5", 161d), ("", 321d), ("1.5", 481d), ("0.5", 161d), ("", 321d) })
                {
                    var changesBefore = sizeChanges;
                    await core.ExecuteScriptAsync($"document.getElementById('wrapper').style.zoom = '{zoom}'");
                    await Task.Delay(750);
                    var size = await PageCustomizationService.ReapplyAsync(core);
                    Check(sizeChanges > changesBefore && size is not null && Math.Abs(size.Value.ContentWidth - width) <= 1,
                        $"Nested game zoom '{zoom}' fits correctly, including the smallest preset below the old 300px cutoff");
                }
                var priorWidthReports = widthReports.Count;
                await NavigateAsync(core, () => core.Navigate("https://game.granbluefantasy.jp/game-size-with-menu.html"));
                await Task.Delay(750);
                var initialMenuSize = await PageCustomizationService.ReapplyAsync(core);
                Check(initialMenuSize is not null && initialMenuSize.Value.ContentWidth == 481 && widthReports.Count > priorWidthReports,
                    "Initial layout reports only game width even with a visible right menu and unrelated preceding element");
                priorWidthReports = widthReports.Count;
                var changesBeforeRebuild = sizeChanges;
                // A Size change may rebuild the container and reset observer state.
                await core.ExecuteScriptAsync("""
                    document.getElementById('mobage-game-container').outerHTML =
                        '<div id="mobage-game-container" class="slide-menu" style="zoom:1"><div id="wrapper">Small game</div><nav class="game-menu">Menu</nav></div>';
                    """);
                await Task.Delay(750);
                var rebuiltMenuSize = await PageCustomizationService.ReapplyAsync(core);
                Check(rebuiltMenuSize is not null && rebuiltMenuSize.Value.ContentWidth == 321 &&
                    widthReports.Skip(priorWidthReports).Any(text => text.StartsWith("grancypher:game-width:321.00:")),
                    "Rebuilding the first-preset container still reports its new width for native automatic fitting");
                Check(sizeChanges > changesBeforeRebuild,
                    "Rebuilding the container emits a layout event subject to page-load cropping");
                var beforeDetachedRebuild = sizeChanges;
                await core.ExecuteScriptAsync("document.getElementById('mobage-game-container').remove()");
                await Task.Delay(1100); // More than two observer polling intervals with no game nodes.
                await core.ExecuteScriptAsync("""
                    document.querySelector('main').innerHTML =
                        '<div id="mobage-game-container" class="slide-menu" style="zoom:1.5"><div id="wrapper">Rebuilt game</div></div>';
                    """);
                await Task.Delay(750);
                Check(sizeChanges > beforeDetachedRebuild,
                    "Asynchronous container removal/recreation preserves the layout baseline");
                var beforeSameSizeClick = forcedSizeChanges;
                await core.ExecuteScriptAsync("""
                    document.body.insertAdjacentHTML('beforeend', '<div id="treasure-footer"><button class="btn-treasure-footer-setting size1 on"><span>1</span></button><button class="btn-treasure-footer-setting size2">2</button><button class="btn-treasure-footer-setting size3">3</button></div>');
                    document.querySelector('#treasure-footer .size1 span').click();
                    """);
                await Task.Delay(200);
                Check(forcedSizeChanges > beforeSameSizeClick,
                    "Explicit first Size selection forces fitting even without a zoom/width change");
                foreach (var preset in new[] { "size2", "size3" })
                {
                    var previous = forcedSizeChanges;
                    await core.ExecuteScriptAsync($"document.querySelector('#treasure-footer .{preset}').click()");
                    await Task.Delay(200);
                    Check(forcedSizeChanges > previous, $"Explicit {preset} selection always forces fitting");
                }
                var beforeDelayedSize = forcedSizeChanges;
                await core.ExecuteScriptAsync("document.getElementById('wrapper').style.zoom = '0.5'");
                await Task.Delay(650);
                Check(forcedSizeChanges > beforeDelayedSize,
                    "Delayed layout changes after an explicit Size click still force fitting");
                var beforeRouteChange = forcedSizeChanges;
                await core.ExecuteScriptAsync("location.hash = 'after-size'; document.getElementById('wrapper').style.zoom = '1.5'");
                await Task.Delay(650);
                Check(forcedSizeChanges == beforeRouteChange,
                    "Navigation immediately after a Size click cancels its forced-fit intent");
                core.Settings.UserAgent = "Mozilla/5.0 (Linux; Android 14) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/154.0.0.0 Mobile Safari/537.36";
                foreach (var fixture in new[] { "game-mobile-direct.html", "game-mobile-gree.html", "game-mobile-mobage.html" })
                {
                    var reportsBefore = widthReports.Count;
                    await NavigateAsync(core, () => core.Navigate("https://game.granbluefantasy.jp/" + fixture));
                    await Task.Delay(650);
                    var size = await PageCustomizationService.ReapplyAsync(core);
                    Check(size is not null && Math.Abs(size.Value.ContentWidth - 481) <= 1 && widthReports.Count > reportsBefore,
                        $"Mobile UA {fixture}: initial report and explicit measurement work at 150% zoom");
                    var beforeRepair = forcedSizeChanges;
                    await PageCustomizationService.ReapplyAsync(core);
                    await PageCustomizationService.ReapplyAsync(core);
                    Check(forcedSizeChanges == beforeRepair, "Repeated explicit measurements do not create a forced Size event");
                    await core.ExecuteScriptAsync("document.getElementById('wrapper').style.zoom = '0.5'; document.getElementById('gree-game-container')?.style.setProperty('zoom','1')");
                    await Task.Delay(650);
                    var small = await PageCustomizationService.ReapplyAsync(core);
                    Check(small is not null && Math.Abs(small.Value.ContentWidth - 161) <= 1,
                        $"Mobile UA {fixture}: current nested zoom is measured instead of a fixed game width");
                }
                foreach (var scale in new[] { 1d, 1.5, 2d })
                {
                    var fit = SplitViewSizing.Measure((int)Math.Round(530 * scale), 480, 481, 480, scale, 8);
                    Check(fit is { } value && value.WindowWidth == (int)Math.Round(1020 * scale) &&
                        Math.Abs(value.PaneTotalDip - 962) < 1,
                        $"Single-to-split sizing retains sidebar/chrome and fits two game panes at DPI {scale}");
                }
                var mobileFit = SplitViewSizing.Measure(370, 320, 481, 640, 1, 8);
                Check(mobileFit is { } mobile && mobile.WindowWidth == 539 && Math.Abs(mobile.PaneTotalDip - 481) < 1,
                    "Mobile CSS viewport is converted to actual host width before expanding split view");
                var limit = SplitViewSizing.Measure(1200, 1000, 1200, 400, 2, 8);
                Check(limit is { } capped && capped.WindowWidth == 4096,
                    "Split expansion respects the existing maximum window width");
                Check(SplitViewSizing.Measure(530, 480, 481, 0, 1, 8) is null &&
                    SplitViewSizing.Measure(530, 480, double.NaN, 480, 1, 8) is null,
                    "Missing or invalid live viewport does not produce a guessed resize");
                Console.WriteLine("PASS: Login resize/navigation integration; isolated profile: " + profile);
                exitCode = 0;
            }
            catch (Exception ex) { Console.Error.WriteLine(ex); }
            finally { form.Close(); }
        };
        Application.Run(form);
        return exitCode;
    }

    static void Check(bool passed, string description)
    {
        if (!passed) throw new InvalidOperationException(description);
        Console.WriteLine("PASS: " + description);
    }

    static async Task<int> ResizeCountAsync(CoreWebView2 core) =>
        int.Parse(await core.ExecuteScriptAsync("window.resizeCalls"));

    static async Task NavigateAsync(CoreWebView2 core, Action start)
    {
        var completion = new TaskCompletionSource<CoreWebView2NavigationCompletedEventArgs>();
        void OnCompleted(object? sender, CoreWebView2NavigationCompletedEventArgs args) => completion.TrySetResult(args);
        core.NavigationCompleted += OnCompleted;
        try
        {
            start();
            var result = await completion.Task.WaitAsync(TimeSpan.FromSeconds(15));
            if (!result.IsSuccess) throw new InvalidOperationException("Navigation failed: " + result.WebErrorStatus);
        }
        finally { core.NavigationCompleted -= OnCompleted; }
    }
}
