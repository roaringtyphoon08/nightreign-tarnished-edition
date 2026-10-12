using System.Buffers.Binary;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

// Original offline adapter. Adds qualified missing definitions to a private NR
// binder copy; never overwrites existing material entries or copies shaders.
internal static class HairMaterialsProbe
{
    private const string PlanSha = "4e512ff3bf23bfa37c4fce1cd49d09d43c310d28ee3ee802507b2efd4b938c90";
    private const string NrExe = "9545e8732919bb6a63904cb73223641b3c4f9a67869be5722612acca413e8b3a";
    private const string NrMainSha = "8ff7b67e10a7cb9d01d915c8e8ea9d43e06127d220a62eab903ec13115768ab3";
    private const string PrototypeSha = "c848b1ec2577c05448a9e05ecb548a0a30812c7a56c27f1ab4b233b0634474f6";
    private const string Shader = "P[ChrCustomize][Hair].spx";

    public static int Run(string[] args)
    {
        Require(args.Length == 4, "hair-materials <NR-game-dir> <pinned-plan.json> <fresh-local-output>");
        string repo = FindRepository(), local = Path.Combine(repo,"local");
        string game = Path.GetFullPath(args[1]), planPath = Path.GetFullPath(args[2]), output = Path.GetFullPath(args[3]);
        Inside(output,local); NoReparse(output); Require(!Directory.Exists(output) && !File.Exists(output),"Fresh output required");
        Inside(planPath,local); NoReparse(planPath); NoReparse(game);
        Require(Hash(File.ReadAllBytes(Path.Combine(game,"nightreign.exe"))) == NrExe,"Installed executable differs");
        var planRaw = Pinned(planPath,PlanSha); using var document = JsonDocument.Parse(planRaw); var plan = document.RootElement;
        Require(plan.GetProperty("schemaVersion").GetInt32() == 1,"Plan schema differs");
        Require(plan.GetProperty("nrMainSha256").GetString() == NrMainSha && plan.GetProperty("prototypeSha256").GetString() == PrototypeSha,"Prototype/source plan differs");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly,(name,_,_) => name.StartsWith("oo2core_",StringComparison.Ordinal) ? NativeLibrary.Load(Path.Combine(game,name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
        var binders = new Dictionary<string,BND4>(StringComparer.OrdinalIgnoreCase);
        var nrNames = new HashSet<string>(StringComparer.OrdinalIgnoreCase); var nrKeys = new HashSet<uint>();
        foreach(var source in plan.GetProperty("sourceBinders").EnumerateArray())
        {
            string path = Path.GetFullPath(source.GetProperty("path").GetString()!); Inside(path,local); NoReparse(path);
            var binder = BND4.Read(Pinned(path,source.GetProperty("sha256").GetString()!));
            Require(binder.Files.Count == source.GetProperty("entryCount").GetInt32(),"Source material inventory differs");
            Require(binders.TryAdd(path,binder),"Duplicate material source binder");
            if(source.GetProperty("game").GetString() != "NR")continue;
            foreach(var file in binder.Files)
            {
                nrNames.Add(Leaf(file.Name));
                if(file.Bytes.Length >= 36 && file.Bytes.Span[..4].SequenceEqual(new byte[]{77,65,66,0}))
                    nrKeys.Add(BinaryPrimitives.ReadUInt32LittleEndian(file.Bytes.Span.Slice(32,4)));
            }
        }
        Require(binders.Count == 10,"Require complete qualified ER/NR main/DLC/devpatch inventory");
        string mainPath = Path.GetFullPath(plan.GetProperty("nrMainPath").GetString()!);
        var basis = binders[mainPath]; var original = basis.Files.Select(f => f.Clone()).ToArray();
        var prototypeFile = basis.Files.Single(f => Leaf(f.Name).Equals(plan.GetProperty("prototypeName").GetString(),StringComparison.OrdinalIgnoreCase));
        Require(Hash(prototypeFile.Bytes.Span) == PrototypeSha,"Native material prototype differs");
        var prototype = MATBIN.Read(prototypeFile.Bytes); ValidatePrototype(prototype);
        int nextId = checked(basis.Files.Max(f => f.ID)+1); var added = new List<object>(); var allKeys = new HashSet<uint>();
        var materials = plan.GetProperty("materials").EnumerateArray().ToArray();
        Require(materials.Length == 29,"Expected exactly29 missing qualified hair definitions");
        var ordered = materials.OrderBy(m=>m.GetProperty("stem").GetString(),StringComparer.OrdinalIgnoreCase).ToArray();
        foreach(var item in ordered)
        {
            string stem = item.GetProperty("stem").GetString()!;
            Require(stem.StartsWith("P[HR_A_01",StringComparison.Ordinal) && !stem.Contains('/') && !stem.Contains((char)92) && !stem.Contains(".."),"Unsupported target material name");
            Require(nrNames.Add(stem+".matbin"),"Material already exists in native main/DLC/devpatch");
            var source = binders[Path.GetFullPath(item.GetProperty("sourceBinderPath").GetString()!)].Files.Single(f => f.Name == item.GetProperty("sourceEntryName").GetString());
            Require(Hash(source.Bytes.Span) == item.GetProperty("sourceEntrySha256").GetString(),"Source entry differs");
            var guest = MATBIN.Read(source.Bytes);
            Require(guest.Key == item.GetProperty("sourceKey").GetUInt32() && !nrKeys.Contains(guest.Key) && allKeys.Add(guest.Key),"Opaque material key collision");
            var adapted = Adapt(guest,prototype,stem); var encoded = adapted.Write(); var roundtrip = MATBIN.Read(encoded);
            Require(MaterialDescription(adapted) == MaterialDescription(roundtrip),"Adapted material roundtrip differs");
            string name = Prefix(prototypeFile.Name)+stem+".matbin";
            var entry = new BinderFile(prototypeFile.Flags,nextId++,name,encoded){CompressionType=prototypeFile.CompressionType};
            basis.Files.Add(entry);
            added.Add(new { entry.ID,entry.Name,sourceSha256=Hash(source.Bytes.Span),outputSha256=Hash(encoded),
                outputBytes=encoded.Length,preservedOpaqueKey=guest.Key,shaderPath=roundtrip.ShaderPath,
                parameterCount=roundtrip.Params.Count,droppedLegacyParameter="g_GX_PrimCullNone",
                retainedNativeClothMatching=roundtrip.Params.Single(p=>p.Name=="GXFT_ClothMatching").Value,
                samplerTextureLeaves=roundtrip.Samplers.Select(s=>s.Path),otherSourceValuesPreserved=true });
        }
        var refusals = SelfChecks(MATBIN.Read(binders[Path.GetFullPath(ordered[0].GetProperty("sourceBinderPath").GetString()!)].Files.Single(f=>f.Name==ordered[0].GetProperty("sourceEntryName").GetString()).Bytes),prototype);
        var outputBytes = basis.Write(); var check = BND4.Read(outputBytes);
        Require(check.Files.Count == original.Length+29 && Header(check) == Header(basis),"Binder inventory/header changed unexpectedly");
        for(int index=0;index<original.Length;index++)
        {
            var before=original[index];var after=check.Files[index];
            Require(before.ID==after.ID && before.Name==after.Name && before.Flags==after.Flags && before.CompressionType==after.CompressionType && before.Bytes.Span.SequenceEqual(after.Bytes.Span),"Existing native material changed");
        }
        for(int index=original.Length;index<check.Files.Count;index++)
            Require(check.Files[index].ID==original.Max(f=>f.ID)+1+index-original.Length,"New material ID order differs");
        Directory.CreateDirectory(output); string relative="material/allmaterial.matbinbnd.dcx";
        Directory.CreateDirectory(Path.Combine(output,"material")); using(var stream=new FileStream(Path.Combine(output,relative),FileMode.CreateNew)){stream.Write(outputBytes);}
        var report = new {kind="private-hair-material-nr-abi-adapter",schemaVersion=1,planSha256=PlanSha,
            sourceMainSha256=NrMainSha,prototypeSha256=PrototypeSha,originalEntryCount=original.Length,
            outputEntryCount=check.Files.Count,outputSha256=Hash(outputBytes),outputBytes=outputBytes.Length,
            existingEntryPayloadIdNameFlagsAndOrderUnchanged=true,binderHeaderPreserved=true,added,refusalChecks=refusals,
            design="New definitions use the45-parameter native Hair schema, native ShaderPath/path roots and ClothMatching value. Preserve original common values, sampler texture leaves and opaqueKey; drop only qualified false legacyPrimCullNone.",
            unresolved=new[]{"Native material appearance, GX/cloth behavior and texture resolution need in-game verification.","Original opaqueKey differs across every matching ER/NR name; preservation is a collision-checked design, not key parity.","Observed native numeric ranges are not proven hard shader bounds. All values validated against scalar/vector encodings; AlphaRef constrained0..255.","P[FC_F_0000]_SSStest absent in bothgames. No material invented; HR0100/0101 authored bodymesh mask behavior remains unverified.","No shader bytecode copied, existing native entry replaced, or game/save file overwritten."}};
        using(var stream=new FileStream(Path.Combine(output,"manifest.json"),FileMode.CreateNew)){JsonSerializer.Serialize(stream,report,new JsonSerializerOptions{WriteIndented=true});}
        Console.WriteLine($"Prepared29 new hair materials; preserved{original.Length} native entries; {refusals.Count} refusal checks. SHA256 {Hash(outputBytes)}");
        return 0;
    }

    internal static MATBIN Adapt(MATBIN source,MATBIN prototype,string stem)
    {
        ValidatePrototype(prototype); Require(Leaf(source.ShaderPath)==Shader,"Different shader family");
        Require(source.Params.Count==46 && source.Params.Select(p=>p.Name).Distinct().Count()==46,"ER parameter inventory differs");
        var lookup=source.Params.ToDictionary(p=>p.Name,StringComparer.Ordinal);
        var legacy=lookup["g_GX_PrimCullNone"];
        Require(legacy.Type==MATBIN.ParamType.Bool && legacy.Key==1910244989 && legacy.Value is false,"Unqualified legacy raster parameter");
        foreach(var native in prototype.Params)
        {
            Require(lookup.TryGetValue(native.Name,out var guest) && guest.Type==native.Type && guest.Key==native.Key,"Common native parameter type/key missing or different");
            ValidValue(guest!);
        }
        Require(source.Samplers.Count==3,"Sampler inventory differs");
        for(int index=0;index<3;index++)Require(source.Samplers[index].Type==prototype.Samplers[index].Type && source.Samplers[index].Key==prototype.Samplers[index].Key && source.Samplers[index].Unk14==prototype.Samplers[index].Unk14,"Native sampler ABI differs");
        var result=new MATBIN{ShaderPath=prototype.ShaderPath,SourcePath=Prefix(prototype.SourcePath)+stem+".matxml",Key=source.Key};
        result.Params=prototype.Params.Select(native=>CloneParam(native.Name=="GXFT_ClothMatching"?native:lookup[native.Name])).ToList();
        result.Samplers=source.Samplers.Select(s=>new MATBIN.Sampler{Type=s.Type,Path=Leaf(s.Path),Key=s.Key,Unk14=s.Unk14}).ToList();
        return result;
    }

    private static void ValidatePrototype(MATBIN prototype)
    {
        Require(prototype.ShaderPath==Shader && prototype.Params.Count==45 && prototype.Params.Select(p=>p.Name).Distinct().Count()==45 && prototype.Samplers.Count==3,"Native prototype schema differs");
        Require(!prototype.Params.Any(p=>p.Name=="g_GX_PrimCullNone"),"Legacy parameter in native prototype");
        var cloth=prototype.Params.Single(p=>p.Name=="GXFT_ClothMatching");
        Require(cloth.Type==MATBIN.ParamType.Bool && cloth.Key==2035025598 && cloth.Value is true,"Native cloth matching differs");
        foreach(var parameter in prototype.Params)ValidValue(parameter);
    }

    private static void ValidValue(MATBIN.Param parameter)
    {
        bool valid=parameter.Type switch {
            MATBIN.ParamType.Bool=>parameter.Value is bool,
            MATBIN.ParamType.Int=>parameter.Value is int,
            MATBIN.ParamType.Int2=>parameter.Value is int[] values && values.Length==2,
            MATBIN.ParamType.Float=>parameter.Value is float value && float.IsFinite(value),
            MATBIN.ParamType.Float2=>Floats(parameter.Value,2),MATBIN.ParamType.Float3=>Floats(parameter.Value,3),
            MATBIN.ParamType.Float4=>Floats(parameter.Value,4),MATBIN.ParamType.Float5=>Floats(parameter.Value,5),_=>false};
        Require(valid,"Invalid parameter value encoding");
        if(parameter.Name=="g_AlphaRef")Require(parameter.Value is int[] alpha && alpha.Length==2 && alpha.All(v=>v>=0 && v<=255),"AlphaRef outside8-bit domain");
    }
    private static bool Floats(object value,int length)=>value is float[] array && array.Length==length && array.All(float.IsFinite);
    private static MATBIN.Param CloneParam(MATBIN.Param p)=>new(){Name=p.Name,Type=p.Type,Key=p.Key,Value=p.Value is Array array?array.Clone():p.Value};
    private static List<string> SelfChecks(MATBIN source,MATBIN prototype)
    {
        var results=new List<string>();
        void Refuses(string name,Action<MATBIN> mutate)
        {
            var copy=MATBIN.Read(source.Write());mutate(copy);bool refused=false;
            try{Adapt(copy,prototype,"P[HR_A_0116]_PCHair");}catch(Exception e)when(e is InvalidDataException or KeyNotFoundException){refused=true;}
            Require(refused,"Refusal check failed: "+name);results.Add(name);
        }
        Refuses("wrong-shader-family",m=>m.ShaderPath="wrong.spx");
        Refuses("missing-parameter",m=>m.Params.RemoveAt(0));
        Refuses("duplicate-parameter",m=>m.Params[0].Name=m.Params[1].Name);
        Refuses("parameter-key-mismatch",m=>m.Params[0].Key^=1);
        Refuses("invalid-boolean-value",m=>m.Params.First(p=>p.Type==MATBIN.ParamType.Bool).Value=1);
        Refuses("nonfinite-float-value",m=>m.Params.First(p=>p.Type==MATBIN.ParamType.Float).Value=float.NaN);
        Refuses("bad-vector-shape",m=>m.Params.First(p=>p.Type==MATBIN.ParamType.Float3).Value=new float[2]);
        Refuses("unsafe-alpha-range",m=>m.Params.Single(p=>p.Name=="g_AlphaRef").Value=new int[]{256,55});
        Refuses("unsupported-legacy-cull-true",m=>m.Params.Single(p=>p.Name=="g_GX_PrimCullNone").Value=true);
        Refuses("sampler-key-mismatch",m=>m.Samplers[0].Key^=1);
        Refuses("sampler-type-mismatch",m=>m.Samplers[0].Type="wrong");
        return results;
    }
    private static string MaterialDescription(MATBIN m)=>JsonSerializer.Serialize(new{m.ShaderPath,m.SourcePath,m.Key,parameters=m.Params.Select(p=>new{p.Name,p.Type,p.Key,p.Value}),samplers=m.Samplers.Select(s=>new{s.Type,s.Path,s.Key,s.Unk14})},new JsonSerializerOptions{IncludeFields=true});
    private static string Header(BND4 b)=>JsonSerializer.Serialize(new{b.Version,b.Format,b.Unk04,b.Unk05,b.BigEndian,b.BitBigEndian,b.Unicode,b.Extended,b.Compression});
    private static string Leaf(string value)=>value.Replace((char)92,'/').Split('/').Last();
    private static string Prefix(string value){int index=Math.Max(value.LastIndexOf('/'),value.LastIndexOf((char)92));return index<0?"":value[..(index+1)];}
    private static string Hash(ReadOnlySpan<byte> value)=>Convert.ToHexString(SHA256.HashData(value)).ToLowerInvariant();
    private static byte[] Pinned(string path,string digest){var data=File.ReadAllBytes(path);Require(data.Length<=128*1024*1024 && Hash(data)==digest,"Source hash differs");return data;}
    private static void Require(bool condition,string message){if(!condition)throw new InvalidDataException(message);}
    private static void Inside(string path,string root)=>Require(path.StartsWith(Path.GetFullPath(root)+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase),"Path escapes project-local work");
    private static void NoReparse(string path){for(string? current=Path.GetFullPath(path);current!=null;current=Path.GetDirectoryName(current)){if(File.Exists(current)||Directory.Exists(current))Require((File.GetAttributes(current)&FileAttributes.ReparsePoint)==0,"Reparse path refused");}}
    private static string FindRepository(){for(var d=new DirectoryInfo(AppContext.BaseDirectory);d!=null;d=d.Parent)if(File.Exists(Path.Combine(d.FullName,"tools","Chr.Data","Chr.Data.csproj")))return d.FullName;throw new DirectoryNotFoundException("Project root unavailable");}
}
