using System.Security.Cryptography;
using SoulsFormats;

internal static class ReleaseTorso
{
    // Intermediate invisible carriers; native and Executor dummies are added next.
    public static int Run(string[] args)
    {
        var game=Path.GetFullPath(args[1]);var source=Path.GetFullPath(args[2]);var output=Path.GetFullPath(args[3]);
        if (Directory.Exists(output)||File.Exists(output)||output.StartsWith(game+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))throw new IOException("Choose fresh output outside the game");
        var bytes=File.ReadAllBytes(source);
        if(Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant()!="91699ca9e87c77517da187121ac2cd8b8f59f0d20505c361b6adec07bddafecc")throw new InvalidDataException("Unexpected reconstructed torso donor");
        Directory.SetCurrentDirectory(game);
        var folder=Path.Combine(output,"mod","parts");Directory.CreateDirectory(folder);
        foreach(var gender in new[]{"m","f"})
        {
            var result=WorldTorsoCarrier.Binder(bytes,gender);
            foreach(var low in new[]{"","_l"})File.WriteAllBytes(Path.Combine(folder,$"bd_{gender}_9101{low}.partsbnd.dcx"),result);
        }
        foreach(var low in new[]{"","_l"})File.WriteAllBytes(Path.Combine(folder,$"bd_m_9100{low}.partsbnd.dcx"),bytes);
        Console.WriteLine("Reconstructed six intermediate torso carrier files");return 0;
    }
}
