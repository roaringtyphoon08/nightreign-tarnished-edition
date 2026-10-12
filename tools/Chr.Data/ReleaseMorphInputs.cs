using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

internal static class ReleaseMorphInputs
{
    static string Hash(byte[] b)=>Convert.ToHexString(SHA256.HashData(b)).ToLowerInvariant();
    public static int Run(string[] args)
    {
        var game=Path.GetFullPath(args[1]);var parts=Path.GetFullPath(args[2]);var facegen=Path.GetFullPath(args[3]);var regulation=Path.GetFullPath(args[4]);var defs=Path.GetFullPath(args[5]);var output=Path.GetFullPath(args[6]);
        foreach(var p in new[]{game,parts,facegen,regulation,defs,output})DummyFaceImport.NoReparse(p);
        if(Directory.Exists(output)||File.Exists(output)||new[]{game,parts,defs}.Any(p=>output.Equals(p,StringComparison.OrdinalIgnoreCase)||output.StartsWith(p+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)))throw new IOException("Choose fresh output outside sources");
        using var stream=typeof(ReleaseMorphInputs).Assembly.GetManifestResourceStream("Tarnished.ReleaseGeometry")!;using var doc=JsonDocument.Parse(stream);var plan=doc.RootElement;
        var sources=plan.GetProperty("records").EnumerateArray().GroupBy(r=>r.GetProperty("part").GetString()).Select(g=>g.First()).ToArray();
        foreach(var row in sources){var p=Path.Combine(parts,row.GetProperty("source").GetString()!);DummyFaceImport.NoReparse(p);if(Hash(File.ReadAllBytes(p))!=row.GetProperty("sourceSha256").GetString())throw new InvalidDataException("Morph source differs: "+row.GetProperty("part").GetString());}
        string schema=Path.Combine(defs,"Defs","FaceRangeParam.xml");DummyFaceImport.NoReparse(schema);
        if(Hash(File.ReadAllBytes(facegen))!=plan.GetProperty("facegenSha256").GetString()||Hash(File.ReadAllBytes(regulation))!=plan.GetProperty("erRegulationSha256").GetString()||Hash(File.ReadAllBytes(schema))!=plan.GetProperty("rangeDefinitionSha256").GetString())throw new InvalidDataException("Face control source differs");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly,(n,_,_)=>n.StartsWith("oo2core_")?NativeLibrary.Load(Path.Combine(game,n)):IntPtr.Zero);Directory.SetCurrentDirectory(game);
        Directory.CreateDirectory(output);
        foreach(var row in sources)
        {
            var binder=BND4.Read(Path.Combine(parts,row.GetProperty("source").GetString()!));var folder=Path.Combine(output,row.GetProperty("part").GetString()!);Directory.CreateDirectory(folder);
            foreach(var ext in new[]{".egm",".tri",".flver2tri"})
            {
                var file=binder.Files.Single(f=>f.Name.EndsWith(ext,StringComparison.OrdinalIgnoreCase));
                File.WriteAllBytes(Path.Combine(folder,Path.GetFileName(file.Name.Replace('\\','/'))),file.Bytes.ToArray());
            }
        }
        var ctl=BND4.Read(facegen).Files.Single(f=>Path.GetFileName(f.Name.Replace('\\','/')).Equals("si.ctl",StringComparison.OrdinalIgnoreCase));File.WriteAllBytes(Path.Combine(output,"si.ctl"),ctl.Bytes.ToArray());
        var reg=SFUtil.DecryptERRegulation(File.ReadAllBytes(regulation));var param=PARAM.Read(reg.Files.Single(f=>f.Name.Replace('\\','/').EndsWith("/FaceRangeParam.param")||f.Name=="FaceRangeParam.param").Bytes);
        if(!param.ApplyParamdefCarefully(PARAMDEF.XmlDeserialize(schema,true).GetFilteredParamdefForRegulationVersion(ulong.Parse(reg.Version))))throw new InvalidDataException("Face range schema incompatible");
        File.WriteAllText(Path.Combine(output,"ranges.json"),JsonSerializer.Serialize(new[]{1,2}.Select(id=>new{id,fields=param[id].Cells.ToDictionary(c=>c.Def.InternalName,c=>c.Value)})));
        Console.WriteLine($"Prepared {sources.Length} original morph sets and coefficient inputs; no player data read");return 0;
    }
}
