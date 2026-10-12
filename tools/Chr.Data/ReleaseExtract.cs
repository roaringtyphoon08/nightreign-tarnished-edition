using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;
using Andre.Core;
using Andre.Core.Util;
using Andre.Formats;
using SoulsFormats;

// A bounded list of original archive assets. No full archive dump, output overwrite,
// dictionary download, private inputs, or scripts in the request.
internal static class ReleaseExtract
{
    public static int Run(string[] args)
    {
        var game=args[1] switch {"ER"=>Game.ER,"NR"=>Game.NR,_=>throw new ArgumentException("Unknown game")};
        var root=Path.GetFullPath(args[2]);var request=Path.GetFullPath(args[3]);var output=Path.GetFullPath(args[4]);
        foreach(var p in new[]{root,request,output})DummyFaceImport.NoReparse(p);
        if(Directory.Exists(output)||File.Exists(output)||output.Equals(root,StringComparison.OrdinalIgnoreCase)||output.StartsWith(root+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))throw new IOException("Choose fresh output outside game");
        if(new FileInfo(request).Length>1024*1024)throw new InvalidDataException("Extraction request too large");
        using var document=JsonDocument.Parse(File.ReadAllBytes(request));
        var wanted=new Dictionary<string,string>(StringComparer.Ordinal);
        foreach(var item in document.RootElement.EnumerateArray())
        {
            var path=item.GetProperty("path").GetString()!;var hash=item.GetProperty("sha256").GetString()!;
            if(!Regex.IsMatch(path,@"^[a-z0-9_/-]+\.[a-z0-9_.]+$")||path.StartsWith('/')||path.Split('/').Any(p=>p.Length==0||p==".."||p==".")||!Regex.IsMatch(hash,"^[a-f0-9]{64}$")||!wanted.TryAdd(path,hash))throw new InvalidDataException("Invalid extraction request");
        }
        if(wanted.Count is 0 or >2048)throw new InvalidDataException("Invalid extraction count");
        var dictionary=new BhdDictionary(string.Join('\n',wanted.Keys.Select(p=>"/"+p)),BHD5.Game.EldenRing);
        var found=new HashSet<string>();Directory.CreateDirectory(output);
        foreach(var archive in BinderArchive.FindBHDs(root,game))
        {
            DummyFaceImport.NoReparse(archive);var data=Path.ChangeExtension(archive,".bdt");DummyFaceImport.NoReparse(data);
            var header=BHD5.Read(BinderArchive.DecryptSlow(archive,game),BHD5.Game.EldenRing);
            using var stream=File.OpenRead(data);
            foreach(var entry in header.Buckets.SelectMany(b=>b))
            {
                dictionary.GetPath(entry.FileNameHash,out var original);if(original==null)continue;
                var path=original.Replace('\\','/').TrimStart('/').ToLowerInvariant();if(!wanted.TryGetValue(path,out var expected))continue;
                if(!found.Add(path))throw new InvalidDataException("Duplicate original archive path: "+path);
                var bytes=entry.ReadFile(stream);
                if(Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant()!=expected)throw new InvalidDataException("Original asset differs: "+path);
                var target=Path.Combine(output,path);DummyFaceImport.NoReparse(target);Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                using var dest=new FileStream(target,FileMode.CreateNew,FileAccess.Write,FileShare.None);dest.Write(bytes);
            }
        }
        if(found.Count!=wanted.Count)throw new InvalidDataException("Required original assets missing: "+string.Join(", ",wanted.Keys.Except(found)));
        Console.WriteLine($"Verified and extracted {found.Count} original {args[1]} assets");return 0;
    }
}
