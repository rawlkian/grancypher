# Profile manager probe

Runs the production WinUI profile manager and its production application resources against isolated temporary profiles. It checks full selection and clearing, active/default profile protection, creation through the actual dialog followed by the launch callback, default badges after an active profile becomes default, renaming through the actual dialog while preserving data and identity, and confirmed batch deletion through the actual dialog. It captures Chinese light/dark and English layouts under `artifacts/profile-manager-probe`.

Run from the workspace root:

```powershell
dotnet run --project tests/ProfileManagerProbe -r win-x64
```

The launch callback records profile identities instead of starting real browser processes. No installed profile data or account cookies are read or changed. Default startup selection and persistence are covered by `tests/ProfileLocalizationProbe`.

The real add and rename dialogs also reject duplicate labels with inline errors. Retrying with a unique label succeeds and creation launches only once.

Batch deletion also covers an exclusive cache inside a profile folder and a cache shared by two selected profiles. The cache deletion checkbox starts unchecked; selecting it removes the nested exclusive cache while retaining the shared cache, even after both of its profiles have been deleted.
