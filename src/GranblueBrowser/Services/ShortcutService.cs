using System.Runtime.InteropServices;
using System.Text.Json;
using GranblueBrowser.Models;
using Windows.System;

namespace GranblueBrowser.Services;

public static class ShortcutService
{
    public static string BuildBrowserScript(AppSettings settings)
    {
        var gestures = settings.ShortcutBindings
            .Where(x => x.Action != ShortcutActions.BossKey)
            .Select(x => Normalize(x.Gesture))
            .Where(x => x.Length > 0).ToArray();
        var json = JsonSerializer.Serialize(gestures);
        return $$"""
        (() => {
          const configured = new Set({{json}});
          const mods = e => [e.ctrlKey ? 'Ctrl' : '', e.altKey ? 'Alt' : '', e.shiftKey ? 'Shift' : ''].filter(Boolean);
          const send = (e, gesture) => {
            if (!configured.has(gesture)) return;
            e.preventDefault();
            e.stopImmediatePropagation();
            chrome.webview.postMessage('grancypher:shortcut:' + gesture);
          };
          addEventListener('keydown', e => {
            if (e.repeat || ['Control','Alt','Shift','Meta'].includes(e.key)) return;
            if (e.target instanceof Element && e.target.closest('input, textarea, select, [contenteditable]')) return;
            const codeKey = e.code.startsWith('Digit') ? e.code.slice(5) :
              e.code.startsWith('Key') ? e.code.slice(3) : null;
            const key = e.key === 'ArrowLeft' ? 'Left' : e.key === 'ArrowRight' ? 'Right' :
              e.key === 'ArrowUp' ? 'Up' : e.key === 'ArrowDown' ? 'Down' :
              codeKey || (e.key.length === 1 ? e.key.toUpperCase() : e.key);
            send(e, [...mods(e), key].join('+'));
          }, true);
        })();
        """;
    }

    public static string FromKey(VirtualKey key)
    {
        var name = key.ToString();
        if (name.StartsWith("Number", StringComparison.Ordinal)) name = name[6..];
        return WithModifiers(name);
    }

    public static string WithModifiers(string key)
    {
        var parts = new List<string>();
        if (Pressed(0x11)) parts.Add("Ctrl");
        if (Pressed(0x12)) parts.Add("Alt");
        if (Pressed(0x10)) parts.Add("Shift");
        parts.Add(key);
        return string.Join('+', parts);
    }

    public static string Normalize(string? gesture)
    {
        if (string.IsNullOrWhiteSpace(gesture)) return string.Empty;
        var parts = gesture.Split('+', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length == 0) return string.Empty;
        var key = parts[^1];
        var mouse = key.Replace(" ", "", StringComparison.Ordinal).ToLowerInvariant();
        key = mouse switch
        {
            "mouse1" or "mousebutton1" or "leftbutton" => "Mouse1",
            "mouse2" or "mousebutton2" or "rightbutton" => "Mouse2",
            "mouse3" or "mousebutton3" or "middlebutton" => "Mouse3",
            "mouse4" or "mousebutton4" or "xbutton1" => "Mouse4",
            "mouse5" or "mousebutton5" or "xbutton2" => "Mouse5",
            _ => key
        };
        if (key.StartsWith("Arrow", StringComparison.OrdinalIgnoreCase)) key = key[5..];
        if (key.Length == 1) key = key.ToUpperInvariant();
        return string.Join('+', new[] { "Ctrl", "Alt", "Shift" }
            .Where(m => parts[..^1].Any(p => p.Equals(m, StringComparison.OrdinalIgnoreCase)))
            .Append(key));
    }

    public static bool TryValidate(IReadOnlyList<ShortcutBindingEntry> bindings, out string error)
    {
        var normalized = bindings.Select(x => Normalize(x.Gesture)).Where(s => s.Length > 0).ToArray();
        if (normalized.Length != normalized.Distinct(StringComparer.OrdinalIgnoreCase).Count())
        {
            error = "快捷键冲突：同一组合不能绑定多个功能。";
            return false;
        }
        foreach (var gesture in normalized)
        {
            var parts = gesture.Split('+');
            var key = parts[^1];
            if (!IsMouseGesture(gesture) &&
                !TryGetHotkey(gesture, out _, out _) &&
                !Enum.TryParse<VirtualKey>(key, true, out _))
            {
                error = $"无法识别快捷键：{gesture}";
                return false;
            }
            if (key is "LeftWindows" or "RightWindows" || gesture.Equals("Alt+Tab", StringComparison.OrdinalIgnoreCase))
            {
                error = "该组合由系统保留。";
                return false;
            }
        }
        foreach (var boss in bindings.Where(x => x.Action == ShortcutActions.BossKey).Select(x => Normalize(x.Gesture)))
        {
            if (boss.Length > 0 && (!TryGetHotkey(boss, out var modifiers, out _) || modifiers == 0))
            {
                error = "全局老板键需要至少一个修饰键，且仅支持键盘组合键；鼠标侧键可用于其他功能。";
                return false;
            }
        }
        error = string.Empty;
        return true;
    }

    public static bool TryGetHotkey(string gesture, out uint modifiers, out uint key)
    {
        modifiers = 0;
        key = 0;
        if (IsMouseGesture(gesture)) return false;
        var parts = Normalize(gesture).Split('+');
        if (parts.Length == 0) return false;
        foreach (var part in parts[..^1])
            modifiers |= part switch { "Ctrl" => 0x2u, "Alt" => 0x1u, "Shift" => 0x4u, _ => 0u };
        var name = parts[^1];
        if (name.Length == 1 && char.IsLetterOrDigit(name[0])) key = name[0];
        else if (Enum.TryParse<VirtualKey>(name, true, out var vk)) key = (uint)vk;
        return key != 0;
    }

    public static bool IsMouseGesture(string gesture) =>
        Normalize(gesture).Split('+')[^1] is "Mouse1" or "Mouse2" or "Mouse3" or "Mouse4" or "Mouse5";

    private static bool Pressed(int key) => (GetAsyncKeyState(key) & 0x8000) != 0;

    [DllImport("user32.dll")]
    private static extern short GetAsyncKeyState(int key);
}
