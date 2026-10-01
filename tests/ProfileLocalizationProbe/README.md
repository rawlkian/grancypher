# Profile and localization probe

Run `dotnet run --project tests/ProfileLocalizationProbe -c Release -- D:\GranblueBrowser`.

Uses an isolated temporary directory, never real accounts. Checks profile creation,
name validation, duplicate detection, default protection, simultaneous instances,
cross-process deletion protection, direct settings removal, optional account data
folder removal, default-profile cache sharing, optional exclusive cache deletion,
and protection of shared data, other profiles and the app directory.
It links the production localization catalog, verifies all three translations and
format placeholders, tests dynamic messages, and audits static XAML labels.
Test data is retained in the reported temporary folder for diagnosis.
