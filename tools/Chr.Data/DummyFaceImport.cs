using System.Buffers.Binary;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using SoulsFormats;

// Original offline converter; copyrighted input/output bytes stay in local/.
internal static class DummyFaceImport
{
    internal const string NrExe = "9545e8732919bb6a63904cb73223641b3c4f9a67869be5722612acca413e8b3a";
    private const string ErExe = "1a3547101327f65d0c76da2f9190ac0aa66871ea42bae2aecc61e11a8b597891";
    private static readonly string[] Pins = [
        "20d17f060999852addb351b36fbc4b4cec176f94fc5adc2cfac6d7a08b0374fd",
        "25e98fdd52eb01e958e0196935969a2c4ab9f44599d029290e7378c49d0a05a8",
        "74437ed9b800ffc590a4a65426bbd3dec44b6799571d81e9a018ebd6ef44814d",
        "68e26bd11f1f7f9d9803a70b5219a0f13a734105ec9042eff488030fa3dd4934"];
    internal static readonly string[] Names = Enumerable.Range(1,15).Select(i=>$"MENU_DummyFace_{i:00}").ToArray();
    internal static void Require(bool condition,string message) { if(!condition) throw new InvalidDataException(message); }
    internal static string Sha(byte[] bytes)=>Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
    internal static string Header(TPF t)=>$"{t.Platform}/{t.Encoding}/{t.Flag2}/{t.Compression}";
    internal static string Texture(TPF.Texture t)=>JsonSerializer.Serialize(new {
        t.Name,t.Platform,t.Format,t.Type,t.Mipmaps,t.Flags1,t.Header,t.FloatStruct,
        byteCount=t.Bytes.Length,sha256=Sha(t.Bytes)},new JsonSerializerOptions{IncludeFields=true});

    internal static void ValidatePlaceholder(TPF.Texture t)
    {
        var d=t.Bytes;
        Require(t.Platform==TPF.TPFPlatform.PC && t.Format==0 && t.Type==TPF.TexType.Texture && t.Mipmaps==1 && t.Header==null,"Unsupported placeholder metadata");
        Require(d.Length==136 && d.AsSpan(0,4).SequenceEqual("DDS "u8) &&
            BinaryPrimitives.ReadUInt32LittleEndian(d.AsSpan(4,4))==124 &&
            BinaryPrimitives.ReadUInt32LittleEndian(d.AsSpan(12,4))==4 &&
            BinaryPrimitives.ReadUInt32LittleEndian(d.AsSpan(16,4))==4 &&
            BinaryPrimitives.ReadUInt32LittleEndian(d.AsSpan(28,4))==1 &&
            d.AsSpan(84,4).SequenceEqual("DXT1"u8),"Unsupported placeholder DDS; expected original4x4 DXT1 single mip");
    }
    internal static TPF Merge(TPF native,TPF guest)
    {
        Require(native.Platform==TPF.TPFPlatform.PC && guest.Platform==TPF.TPFPlatform.PC &&
            native.Encoding==1 && guest.Encoding==1 && native.Flag2==3 && guest.Flag2==3,"Unsupported TPF header");
        Require(native.Textures.Count==17 && guest.Textures.Count==42,"Unexpected source texture counts");
        foreach(var t in new[]{native,guest})
            Require(t.Textures.Select(x=>x.Name).Distinct(StringComparer.OrdinalIgnoreCase).Count()==t.Textures.Count,"Duplicate texture name");
        var existing=native.Textures.Select(t=>t.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var added=new List<TPF.Texture>();
        foreach(var name in Names)
        {
            Require(!existing.Contains(name),"Placeholder name collides with native texture");
            var candidates=guest.Textures.Where(t=>t.Name==name).ToArray();
            Require(candidates.Length==1,"Missing exact placeholder "+name);
            ValidatePlaceholder(candidates[0]); added.Add(candidates[0]);
        }
        return new TPF {Platform=native.Platform,Encoding=native.Encoding,Flag2=native.Flag2,
            Compression=native.Compression,Textures=native.Textures.Concat(added).ToList()};
    }
    internal static void Verify(TPF native,TPF guest,TPF output)
    {
        Require(Header(output)==Header(native) && output.Textures.Count==32,"Output header/count changed");
        Require(output.Textures.Select(t=>t.Name).Distinct(StringComparer.OrdinalIgnoreCase).Count()==32,"Output duplicate names");
        for(int i=0;i<17;i++) Require(Texture(native.Textures[i])==Texture(output.Textures[i]),"Original texture/order changed "+i);
        for(int i=0;i<15;i++) Require(Texture(guest.Textures.Single(t=>t.Name==Names[i]))==Texture(output.Textures[17+i]),"Imported record differs "+Names[i]);
    }
    internal static void NoReparse(string path)
    {
        for(string? p=Path.GetFullPath(path);p!=null;p=Path.GetDirectoryName(p))
            if((File.Exists(p)||Directory.Exists(p)) && (File.GetAttributes(p)&FileAttributes.ReparsePoint)!=0) throw new IOException("Reparse path refused: "+p);
    }
    internal static void Destination(string output,string local)
    {
        Require(Path.GetFullPath(output).StartsWith(Path.GetFullPath(local)+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase),"Output must be under project local/");
        NoReparse(output); Require(!File.Exists(output)&&!Directory.Exists(output),"Fresh output required");
    }
    private static string Repository()
    {
        for(var d=new DirectoryInfo(Directory.GetCurrentDirectory());d!=null;d=d.Parent)
            if(File.Exists(Path.Combine(d.FullName,"tools/Chr.Data/Chr.Data.csproj")))return d.FullName;
        throw new IOException("Run from project workspace");
    }
    private static byte[] Pinned(string path,string expected)
    {
        NoReparse(path); var bytes=File.ReadAllBytes(path); Require(Sha(bytes)==expected,"Unsupported source hash: "+path); return bytes;
    }
    private static void Fresh(string path,byte[] bytes) { using var f=new FileStream(path,FileMode.CreateNew,FileAccess.Write,FileShare.None); f.Write(bytes); }
    public static int Run(string[] args)
    {
        Require(args.Length==8,"dummy-face-import <NR-game> <ER-game> <ER-high> <ER-low> <NR-high> <NR-low> <fresh-local-output>");
        var repo=Repository(); var local=Path.Combine(repo,"local");
        string nr=Path.GetFullPath(args[1]),er=Path.GetFullPath(args[2]),output=Path.GetFullPath(args[7]);
        Destination(output,local);
        Pinned(Path.Combine(nr,"nightreign.exe"),NrExe); Pinned(Path.Combine(er,"eldenring.exe"),ErExe);
        var paths=args.Skip(3).Take(4).Select(Path.GetFullPath).ToArray();
        Require(paths.Distinct(StringComparer.OrdinalIgnoreCase).Count()==4,"Four distinct source files required");
        foreach(var p in paths)Require(p.StartsWith(local+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase),"Sources must be extracted privately under local/");
        var bytes=paths.Select((p,i)=>Pinned(p,Pins[i])).ToArray();
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly,(name,_,_)=>name.StartsWith("oo2core_",StringComparison.Ordinal)?NativeLibrary.Load(Path.Combine(nr,name)):IntPtr.Zero);
        Directory.SetCurrentDirectory(nr);
        var outputs=new List<byte[]>();var checks=new List<string>();
        for(int quality=0;quality<2;quality++)
        {
            var guest=TPF.Read(bytes[quality]);var native=TPF.Read(bytes[quality+2]);
            // Keep independent original snapshots because SoulsFormats writes can normalize metadata.
            var merged=Merge(TPF.Read(bytes[quality+2]),TPF.Read(bytes[quality]));
            var encoded=merged.Write(); var roundtrip=TPF.Read(encoded);
            Verify(native,guest,roundtrip); outputs.Add(encoded);
            checks.Add($"{(quality==0?"high":"low")}: 17 existing records and 15 imported records preserve order, all metadata and DDS bytes after DCX roundtrip");
        }
        Destination(output,local); Directory.CreateDirectory(output); NoReparse(output);
        Directory.CreateDirectory(Path.Combine(output,"mod/menu"));
        string[] targets=["mod/menu/05_dummy_h.tpf.dcx","mod/menu/05_dummy_l.tpf.dcx"];
        for(int i=0;i<2;i++){Fresh(Path.Combine(output,targets[i]),outputs[i]);Verify(TPF.Read(bytes[i+2]),TPF.Read(bytes[i]),TPF.Read(File.ReadAllBytes(Path.Combine(output,targets[i]))));}
        string[] archivePaths=["/menu/hi/05_dummy.tpf.dcx","/menu/low/05_dummy.tpf.dcx","/menu/05_dummy_h.tpf.dcx","/menu/05_dummy_l.tpf.dcx"];
        string[] sourceCode=["tools/Chr.Data/DummyFaceImport.cs","tools/Chr.Data/DummyFaceImportTests.cs","tools/Chr.Data/Program.cs","vendor/Smithbox/src/Andre/SoulsFormats/SoulsFormats/Formats/TPF/TPF.cs"];
        var manifest=new {
            kind="creator-similar-face-placeholder-textures",schemaVersion=1,executableSha256=NrExe,erExecutableSha256=ErExe,
            sourceFiles=paths.Select((p,i)=>new {path=p,sha256=Pins[i],archive="Data0",archivePath=archivePaths[i]}),
            files=targets.Select((p,i)=>new {path=p,sha256=Sha(outputs[i]),bytes=outputs[i].Length,nativeTextures=17,addedTextures=15,totalTextures=32}),
            selectorNames=Names,nativeTextureCounts=new[]{17,17},addedTextures=15,validationChecks=checks,
            sourceCodePins=sourceCode.Select(p=>new {path=p,sha256=Sha(File.ReadAllBytes(Path.Combine(repo,p)))}),
            textures=Enumerable.Range(0,2).Select(q=>new {quality=q==0?"high":"low",records=TPF.Read(bytes[q]).Textures.Where(t=>Names.Contains(t.Name)).Select(t=>new {name=t.Name,format=t.Format,width=4,height=4,fourCC="DXT1",mips=1,bytes=t.Bytes.Length,sha256=Sha(t.Bytes)})}),
            limitations=new[]{"Placeholder assets only; native replacement registration and thumbnail rendering remain unverified","Original high/low DDS data retained; GFX128x128 declaration is not a request to resize the original4x4 placeholder"}
        };
        Fresh(Path.Combine(output,"manifest.json"),JsonSerializer.SerializeToUtf8Bytes(manifest,new JsonSerializerOptions{WriteIndented=true}));
        Console.WriteLine($"Dummy face import verified: two32-texture packs,15 original placeholders each; {output}"); return 0;
    }
}
