using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;
using SoulsFormats;

// Fixed recipes and hashes, no bundled geometry or private build paths.
internal static class ReleaseBodies
{
    public static int Run(string[] args)
    {
        string game = Plain(args[1]), er = Plain(args[2]), native = Plain(args[3]), male = Plain(args[4]), common = Plain(args[5]), output = Plain(args[6]);
        if (Directory.Exists(output) || File.Exists(output) || Inside(output, game) || Inside(output, er)) throw new IOException("Choose fresh output outside the games and source assets");
        using var stream = typeof(ReleaseBodies).Assembly.GetManifestResourceStream("Tarnished.ReleaseBodies")!;
        using var doc = JsonDocument.Parse(stream); var plan = doc.RootElement;
        if (plan.GetProperty("schemaVersion").GetInt32() != 1) throw new InvalidDataException("Unsupported body plan");
        Check(Path.Combine(game, "nightreign.exe"), Text(plan,"nrExeSha256"));
        var nativeBytes = Read(native, Text(plan,"nrControlSha256"));
        var maleBytes = Read(male, Text(plan,"baselineMaleBodySha256"));
        var commonBytes = Read(common, Text(plan,"sourceSharedTexturesSha256"));
        var records = plan.GetProperty("sourceRecords").EnumerateArray().ToArray();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        if (records.Length != 24) throw new InvalidDataException("Incomplete body inventory");
        foreach (var record in records)
        {
            string part = Text(record,"part"), source = Text(record,"source");
            if (!Regex.IsMatch(part,"^fc_[mf]_0[01]0[012](_l)?$") || !seen.Add(part) || source != "parts/"+part+".partsbnd.dcx") throw new InvalidDataException("Invalid body inventory");
            Check(Plain(Path.Combine(er, source)), Text(record,"sourceSha256"));
        }
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) => name.StartsWith("oo2core_",StringComparison.Ordinal) ? NativeLibrary.Load(Path.Combine(game,name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
        var aliases = plan.GetProperty("materialAliases").EnumerateArray().ToDictionary(x=>Text(x,"nativeName"), x=>Text(x,"aliasName"), StringComparer.OrdinalIgnoreCase);
        var textures = plan.GetProperty("textureAliases").EnumerateArray().ToArray();
        var folder = Path.Combine(output,"mod","parts"); Directory.CreateDirectory(folder);
        foreach (var record in records)
        {
            string part = Text(record,"part"); bool low = record.GetProperty("lowDetail").GetBoolean(); string stem = low ? part[..^2] : part;
            var source = BND4.Read(Read(Path.Combine(er,Text(record,"source")),Text(record,"sourceSha256")));
            var original = source.Files.Single(f=>f.ID==200);
            if (Hash(original.Bytes.Span) != Text(record,"sourceFlverSha256")) throw new InvalidDataException("Source geometry differs");
            var sourceModel = FLVER2.Read(original.Bytes);
            var target = BND4.Read(stem=="fc_m_0000" ? maleBytes : nativeBytes);
            var model = FLVER2.Read(target.Files.Single(f=>f.Name.EndsWith(".flver",StringComparison.OrdinalIgnoreCase)).Bytes);
            if (stem!="fc_m_0000") model=Program.RetargetBody(sourceModel,model,new List<object>());
            foreach (var material in model.Materials)
                if (aliases.TryGetValue(Path.GetFileNameWithoutExtension(material.MTD.Replace('\\','/')),out var alias)) material.MTD=alias+".matxml";
            var tpf=TPF.Read(source.Files.Single(f=>f.ID==100).Bytes);
            foreach (var row in textures)
            {
                var texture=TPF.Read(commonBytes).Textures.Single(t=>t.Name==Text(row,"sourceName"));
                if (Hash(texture.Bytes)!=Text(row,"sha256") || texture.Format!=row.GetProperty("Format").GetByte()) throw new InvalidDataException("Source body-hair texture differs");
                texture.Name=Text(row,"aliasName")+(low?"_l":""); tpf.Textures.Add(texture);
            }
            var modelFile=target.Files.Single(f=>f.Name.EndsWith(".flver",StringComparison.OrdinalIgnoreCase));
            var textureFile=target.Files.Single(f=>f.Name.EndsWith(".tpf",StringComparison.OrdinalIgnoreCase));
            modelFile.Bytes=model.Write();Program.Verify(model,FLVER2.Read(modelFile.Bytes));textureFile.Bytes=tpf.Write();
            target.Files.RemoveAll(f=>f.ID!=modelFile.ID && f.ID!=textureFile.ID);
            foreach (var file in target.Files)
                foreach (string old in new[]{"bd_m_5000","fc_m_0000"}) file.Name=file.Name.Replace(old,part,StringComparison.OrdinalIgnoreCase);
            var bytes=target.Write();
            if (Hash(bytes)!=Text(record,"outputSha256")) throw new InvalidDataException("Reconstructed body differs from accepted227: "+part);
            File.WriteAllBytes(Path.Combine(folder,part+".partsbnd.dcx"),bytes);
        }
        Console.WriteLine("Verified all24 creator bodies against accepted227");return 0;
    }
    private static string Text(JsonElement row,string key)=>row.GetProperty(key).GetString()!;
    private static string Hash(ReadOnlySpan<byte> bytes)=>Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
    private static void Check(string path,string hash) { using var f=File.OpenRead(Plain(path));if(Convert.ToHexString(SHA256.HashData(f)).ToLowerInvariant()!=hash)throw new InvalidDataException("Unsupported source asset: "+Path.GetFileName(path)); }
    private static byte[] Read(string path,string hash) {var bytes=File.ReadAllBytes(Plain(path));if(Hash(bytes)!=hash)throw new InvalidDataException("Unsupported source asset: "+Path.GetFileName(path));return bytes;}
    private static bool Inside(string path,string root)=>path.Equals(root,StringComparison.OrdinalIgnoreCase)||path.StartsWith(root.TrimEnd(Path.DirectorySeparatorChar)+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase);
    private static string Plain(string path) { var full=Path.GetFullPath(path);for(string? p=full;p!=null;p=Path.GetDirectoryName(p))if((File.Exists(p)||Directory.Exists(p))&&(File.GetAttributes(p)&FileAttributes.ReparsePoint)!=0)throw new IOException("Linked paths are not supported");return full; }
}
