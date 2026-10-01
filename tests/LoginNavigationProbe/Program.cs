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
