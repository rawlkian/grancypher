using System.Runtime.CompilerServices;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

public sealed class BrowserAudioService
{
    private readonly ConditionalWeakTable<CoreWebView2, State> _states = new();
    private readonly List<WeakReference<CoreWebView2>> _views = [];
    private bool _muted;

    public void Register(CoreWebView2 view)
    {
        if (_states.TryGetValue(view, out _)) return;
        _states.Add(view, new State());
        _views.Add(new(view));
        view.SourceChanged += (_, _) => Refresh(view);
        view.IsMutedChanged += (_, _) =>
        {
            if (_states.TryGetValue(view, out var state) && state.Forced && !view.IsMuted) Refresh(view);
        };
        Refresh(view);
    }

    public void SetMuted(bool muted)
    {
        _muted = muted;
        for (var index = _views.Count - 1; index >= 0; index--)
        {
            if (!_views[index].TryGetTarget(out var view)) { _views.RemoveAt(index); continue; }
            try { Refresh(view); }
            catch (Exception ex) when (ex is InvalidOperationException or System.Runtime.InteropServices.COMException)
            { _views.RemoveAt(index); }
        }
    }

    public void Refresh(CoreWebView2 view)
    {
        if (!_states.TryGetValue(view, out var state)) return;
        if (_muted)
        {
            if (!state.Forced) state.PreviousMute = view.IsMuted;
            state.Forced = true;
            if (!view.IsMuted) view.IsMuted = true;
        }
        else if (state.Forced)
        {
            state.Forced = false;
            view.IsMuted = state.PreviousMute;
        }
    }

    private sealed class State { public bool Forced; public bool PreviousMute; }
}
