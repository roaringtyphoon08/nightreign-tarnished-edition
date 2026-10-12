using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

internal static class ReleaseMaterials
{
    static string Hash(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
    static string Stem(string path) => Path.GetFileNameWithoutExtension(path.Replace('\\','/'));
    static string Prefix(string path) => path[..(Math.Max(path.LastIndexOf('/'),path.LastIndexOf('\\'))+1)];
    public static int Run(string[] args)
    {
        var game=Path.GetFullPath(args[1]);var output=Path.GetFullPath(args[2]);var paths=args.Skip(3).Select(Path.GetFullPath).ToArray();
        foreach(var p in paths.Append(game).Append(output))DummyFaceImport.NoReparse(p);
        if(Directory.Exists(output)||File.Exists(output)||output.StartsWith(game+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)||output.Equals(game,StringComparison.OrdinalIgnoreCase))throw new IOException("Choose fresh output outside the game");
        using var stream=typeof(ReleaseMaterials).Assembly.GetManifestResourceStream("Tarnished.ReleaseMaterials")!;
        using var doc=JsonDocument.Parse(stream);var plan=doc.RootElement;var pins=plan.GetProperty("sources").EnumerateArray().ToArray();
        var raw=paths.Select(File.ReadAllBytes).ToArray();
        for(int i=0;i<4;i++)if(Hash(raw[i])!=pins[i].GetProperty("sha256").GetString())throw new InvalidDataException("Material input differs at source "+i);
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly,(name,_,_)=>name.StartsWith("oo2core_",StringComparison.Ordinal)?NativeLibrary.Load(Path.Combine(game,name)):IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
        var sources=raw.Select(b=>BND4.Read(b)).ToArray();var target=BND4.Read(raw[0]);
        if(target.Files.Count!=plan.GetProperty("nativeEntries").GetInt32())throw new InvalidDataException("Native material count differs");
        foreach(var row in plan.GetProperty("entries").EnumerateArray())
        {
            int s=row.GetProperty("source").GetInt32(),i=row.GetProperty("index").GetInt32();string op=row.GetProperty("operation").GetString()!;
            var bytes=Transform(sources,s,i,op);
            if(Hash(bytes)!=row.GetProperty("sha256").GetString())throw new InvalidDataException("Material transformation differs: "+row.GetProperty("stem").GetString());
            var source=sources[s].Files[i];bool nativePrefix=op=="hair"||op=="accessory"||op.StartsWith("body:");
            var template=nativePrefix?sources[0].Files.Single(f=>Stem(f.Name)=="P[HR_A_0101]_PCHair"):source;
            var name=Prefix(template.Name)+row.GetProperty("stem").GetString()+".matbin";
            target.Files.Add(new BinderFile(template.Flags,row.GetProperty("id").GetInt32(),name,bytes){CompressionType=template.CompressionType});
        }
        var encoded=target.Write();if(Hash(encoded)!=plan.GetProperty("outputSha256").GetString())throw new InvalidDataException("Reconstructed material bundle differs from accepted227");
        var destination=Path.Combine(output,"mod","material");Directory.CreateDirectory(destination);
        File.WriteAllBytes(Path.Combine(destination,"allmaterial.matbinbnd.dcx"),encoded);
        Console.WriteLine($"Reconstructed {target.Files.Count} materials; exact accepted227 hash verified");return 0;
    }
    static byte[] Transform(BND4[] sources,int s,int i,string operation)
    {
        var f=sources[s].Files[i]; if(operation=="copy")return f.Bytes.ToArray();
        var m=MATBIN.Read(f.Bytes);
        if(operation=="plainShader")m.ShaderPath=m.ShaderPath[..^10]+".spx";
        else if(operation=="hair")m=HairMaterialsProbe.Adapt(m,MATBIN.Read(sources[0].Files.Single(v=>Stem(v.Name)=="P[HR_A_0101]_PCHair").Bytes),Stem(f.Name));
        else if(operation=="accessory")
        {
            var prototype=MATBIN.Read(sources[0].Files.Single(v=>Stem(v.Name)=="P[FG_A_5001]_Leather").Bytes);
            if(m.Params.Count!=25||prototype.Params.Count!=24||m.Params.Single(p=>p.Name=="g_GX_PrimCullNone").Value is not false)throw new InvalidDataException("Accessory schema differs");
            var original=m.Params.ToDictionary(p=>p.Name);
            m.Params=prototype.Params.Select(p=>{var q=original[p.Name];if(p.Key!=q.Key||p.Type!=q.Type)throw new InvalidDataException("Accessory ABI differs");return q;}).ToList();
            m.ShaderPath=prototype.ShaderPath;m.SourcePath=Prefix(prototype.SourcePath)+Stem(f.Name)+".matxml";
            foreach(var sampler in m.Samplers)sampler.Path=Path.GetFileName(sampler.Path.Replace('\\','/'));
        }
        else if(operation.StartsWith("body:"))
        {
            using var stream=typeof(ReleaseMaterials).Assembly.GetManifestResourceStream("Tarnished.ReleaseBodies")!;
            using var doc=JsonDocument.Parse(stream);var plan=doc.RootElement;
            var a=plan.GetProperty("materialAliases").EnumerateArray().Single(v=>v.GetProperty("aliasName").GetString()==operation[5..]);
            if(Stem(f.Name)!=a.GetProperty("nativeName").GetString()||Hash(f.Bytes.ToArray())!=a.GetProperty("nativePayloadSha256").GetString())throw new InvalidDataException("Body prototype differs");
            m.Key=a.GetProperty("sourceErKey").GetUInt32();m.SourcePath=operation[5..]+".matxml";
            foreach(var sampler in m.Samplers)sampler.Path=plan.GetProperty("textureAliases").EnumerateArray().Single(t=>t.GetProperty("sourceName").GetString()==Stem(sampler.Path)).GetProperty("aliasName").GetString()+".tif";
            if(operation.EndsWith("]_BodyHair"))m.Params.Single(p=>p.Name=="g_GX_bDisableShadowCasting").Value=true;
        }
        else throw new InvalidDataException("Unknown material operation");
        return m.Write();
    }
    // Private read-only provenance analysis. Its output is not a release recipe.
    public static int Inspect(string[] args)
    {
        var game=Path.GetFullPath(args[1]);var target=Path.GetFullPath(args[2]);var output=Path.GetFullPath(args[3]);
        var paths=args.Skip(4).Select(Path.GetFullPath).ToArray();
        if(File.Exists(output))throw new IOException("Choose new report");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly,(name,_,_)=>name.StartsWith("oo2core_",StringComparison.Ordinal)?NativeLibrary.Load(Path.Combine(game,name)):IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
        var sources=paths.Select(p=>BND4.Read(p)).ToArray();var result=BND4.Read(target);
        var candidates=new Dictionary<string,(int Source,int Index,string Operation)>();
        for(int s=0;s<sources.Length;s++)for(int i=0;i<sources[s].Files.Count;i++)
        {
            var bytes=sources[s].Files[i].Bytes.ToArray();candidates.TryAdd(Hash(bytes),(s,i,"copy"));
            var m=MATBIN.Read(bytes);
            if(m.ShaderPath.EndsWith("_cloth.spx",StringComparison.OrdinalIgnoreCase))
            {m.ShaderPath=m.ShaderPath[..^10]+".spx";candidates.TryAdd(Hash(m.Write()),(s,i,"plainShader"));}
            string stem=Stem(sources[s].Files[i].Name);
            string? op=s>0&&stem.StartsWith("P[HR_A_01")&&MATBIN.Read(bytes).Params.Count==46&&Path.GetFileName(MATBIN.Read(bytes).ShaderPath.Replace('\\','/'))=="P[ChrCustomize][Hair].spx"?"hair":
                s>0&&stem=="P[FG_A_5010]_Fabric"?"accessory":
                s==0&&stem=="P[FC_M_0000]_Hair"?"body:P[CHR_FC_065]_BodyHair_Base":
                s==0&&stem=="P[FC_M_0000]_Hair_Plane2"?"body:P[CHR_FC_065]_BodyHair":null;
            if(op!=null)candidates.TryAdd(Hash(Transform(sources,s,i,op)),(s,i,op));
        }
        var rows=new List<object>();var missing=new List<object>();
        foreach(var f in result.Files)
        {
            string hash=Hash(f.Bytes.ToArray());
            if(candidates.TryGetValue(hash,out var c))rows.Add(new{f.ID,f.Name,flags=(int)f.Flags,compression=f.CompressionType.ToString(),source=c.Source,index=c.Index,operation=c.Operation,sha256=hash});
            else
            {
                var related=sources.SelectMany((b,s)=>b.Files.Select((v,i)=>(v,s,i))).Where(t=>Stem(t.v.Name)==Stem(f.Name)).Select(t=>new{source=t.s,index=t.i,material=MATBIN.Read(t.v.Bytes)}).ToArray();
                missing.Add(new{f.ID,f.Name,sha256=hash,material=MATBIN.Read(f.Bytes),related});
            }
        }
        File.WriteAllText(output,JsonSerializer.Serialize(new{sources=paths.Select(p=>new{path=p,sha256=Hash(File.ReadAllBytes(p))}),targetSha256=Hash(File.ReadAllBytes(target)),matched=rows,missing},new JsonSerializerOptions{WriteIndented=true,IncludeFields=true}));
        Console.WriteLine($"Materials: {rows.Count} identified, {missing.Count} require explicit transformations");return 0;
    }
}

