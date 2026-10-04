using System.Security.Cryptography;

namespace GranblueBrowser.Services;

internal static class HostCaptureIdentity
{
    internal const string PublicKey = "MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEAuoMvWIVnX1KzrfY8JL6oKsL+g0tkhl11z994iJ8kDZm6ndoMkVZz6r4AD9o4VXbFuIfZlj6eLbhfVdgwRHEgluAdihTw0O8x5sKSMyX59vI0ekMtuTntUcfv+Y/6BCsFpg2PaKDmFEq1P2CW1mHaOMStkRh3gmT3BWZevRNozDqLWn0ybeySl7qx+2B0oSxazCXz1rYh00LpYo3zq1q8MHWCfa5Z2MzVjtO4iS8IoFASh9D7pc3AskJrTLTW+0z/YQ006mx3DrJLsyT326LCnhxml/Ft4bdPUEPtM2bDuhyjGsScqDCzSQnFiR/DZHKNMz6GU1csyskGozeOBClsdQIDAQAB";
    internal static readonly string ExtensionId = string.Concat(SHA256.HashData(Convert.FromBase64String(PublicKey)).Take(16)
        .SelectMany(b => new[] { (char)('a' + (b >> 4)), (char)('a' + (b & 15)) }));
}
