using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

internal static class ReleaseUi
{
    public static int Run(string[] args)
    {
        var game=Path.GetFullPath(args[1]);var er=Path.GetFullPath(args[2]);var nr=Path.GetFullPath(args[3]);var output=Path.GetFullPath(args[4]);
        foreach(var path in new[]{game,er,nr,output})DummyFaceImport.NoReparse(path);
        if(Directory.Exists(output)||File.Exists(output)||new[]{game,er,nr}.Any(p=>output.Equals(p,StringComparison.OrdinalIgnoreCase)||output.StartsWith(p+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)))throw new IOException("Choose fresh output outside all source folders");
        using var stream=typeof(ReleaseUi).Assembly.GetManifestResourceStream("Tarnished.ReleaseUi")!;
        using var doc=JsonDocument.Parse(stream);var plan=doc.RootElement;
        if(plan.GetProperty("schemaVersion").GetInt32()!=1)throw new InvalidDataException("Unsupported UI plan");
        string Hash(byte[] bytes)=>Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
        byte[] Read(string root,string name){var path=Path.Combine(root,name);DummyFaceImport.NoReparse(path);return File.ReadAllBytes(path);}
        foreach(var pair in new[]{(Root:er,Key:"er"),(Root:nr,Key:"nr")})
            foreach(var pin in plan.GetProperty(pair.Key).EnumerateObject())
                if(Hash(Read(pair.Root,pin.Name))!=pin.Value.GetString())throw new InvalidDataException("Required UI source differs: "+pin.Name);
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly,(name,_,_)=>name.StartsWith("oo2core_",StringComparison.Ordinal)?NativeLibrary.Load(Path.Combine(game,name)):IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
        var folder=Path.Combine(output,"mod","menu");Directory.CreateDirectory(folder);
        void Write(string name,byte[] bytes)
        {
            if(Hash(bytes)!=plan.GetProperty("outputs").GetProperty("menu/"+name).GetString())throw new InvalidDataException("Reconstructed UI differs from accepted227: "+name);
            File.WriteAllBytes(Path.Combine(folder,name),bytes);
        }
        foreach(var (sourceQuality,targetQuality) in new[]{("hi","h"),("low","l")})
        {
            var textures=TPF.Read(Read(nr,$"menu/01_common_{targetQuality}.tpf.dcx"));
            foreach(var source in new[]{"01_common","03_chrmake"})
                foreach(var texture in TPF.Read(Read(er,$"menu/{sourceQuality}/{source}.tpf.dcx")).Textures)
                    if(!textures.Textures.Any(t=>t.Name.Equals(texture.Name,StringComparison.OrdinalIgnoreCase)))textures.Textures.Add(texture);
            Write($"01_common_{targetQuality}.tpf.dcx",textures.Write());
            var layouts=BND4.Read(Read(nr,$"menu/01_common_{targetQuality}.sblytbnd.dcx"));
            foreach(var file in BND4.Read(Read(er,$"menu/{sourceQuality}/01_common.sblytbnd.dcx")).Files)
            {
                if(layouts.Files.Any(f=>Path.GetFileName(f.Name).Equals(Path.GetFileName(file.Name),StringComparison.OrdinalIgnoreCase)))continue;
                file.ID=layouts.Files.Max(f=>f.ID)+1;layouts.Files.Add(file);
            }
            Write($"01_common_{targetQuality}.sblytbnd.dcx",layouts.Write());
            var native=TPF.Read(Read(nr,$"menu/05_dummy_{targetQuality}.tpf.dcx"));
            var guest=TPF.Read(Read(er,$"menu/{sourceQuality}/05_dummy.tpf.dcx"));
            var merged=DummyFaceImport.Merge(TPF.Read(Read(nr,$"menu/05_dummy_{targetQuality}.tpf.dcx")),guest);
            var encoded=merged.Write();DummyFaceImport.Verify(native,guest,TPF.Read(encoded));
            Write($"05_dummy_{targetQuality}.tpf.dcx",encoded);
        }
        Console.WriteLine("Verified all six merged UI files against accepted227");return 0;
    }
}
