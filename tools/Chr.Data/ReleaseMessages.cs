using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

internal static class ReleaseMessages
{
    static string Hash(byte[] b)=>Convert.ToHexString(SHA256.HashData(b)).ToLowerInvariant();
    public static int Run(string[] args)
    {
        var game=Path.GetFullPath(args[1]);var kind=args[2];var output=Path.GetFullPath(args[3]);var paths=args.Skip(4).Select(Path.GetFullPath).ToArray();
        if(kind is not ("menu" or "item"))throw new ArgumentException("Select menu or item");
        foreach(var p in paths.Append(game).Append(output))DummyFaceImport.NoReparse(p);
        if(Directory.Exists(output)||File.Exists(output)||output.Equals(game,StringComparison.OrdinalIgnoreCase)||output.StartsWith(game+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))throw new IOException("Choose fresh output outside game");
        using var stream=typeof(ReleaseMessages).Assembly.GetManifestResourceStream("Tarnished.ReleaseMessages."+kind)!;
        using var doc=JsonDocument.Parse(stream);var plan=doc.RootElement;var pins=plan.GetProperty("sources").EnumerateArray().ToArray();
        if(paths.Length!=pins.Length)throw new ArgumentException("Wrong source count");
        var raw=paths.Select(File.ReadAllBytes).ToArray();for(int i=0;i<raw.Length;i++)if(Hash(raw[i])!=pins[i].GetProperty("sha256").GetString())throw new InvalidDataException("Text source differs: "+i);
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly,(name,_,_)=>name.StartsWith("oo2core_")?NativeLibrary.Load(Path.Combine(game,name)):IntPtr.Zero);Directory.SetCurrentDirectory(game);
        var sources=raw.Select(b=>BND4.Read(b)).ToArray();var target=BND4.Read(raw[0]);
        foreach(var change in plan.GetProperty("changes").EnumerateArray())
        {
            var f=target.Files.Single(v=>v.ID==change.GetProperty("file").GetInt32());var table=FMG.Read(f.Bytes);
            var remove=change.GetProperty("remove").EnumerateArray().Select(v=>v.GetInt32()).ToHashSet();table.Entries.RemoveAll(e=>remove.Contains(e.ID));
            foreach(var edit in change.GetProperty("edits").EnumerateArray())
            {
                int id=edit.GetProperty("id").GetInt32();string? text;
                if(edit.TryGetProperty("source",out var source))text=FMG.Read(sources[source.GetInt32()].Files.Single(v=>v.ID==edit.GetProperty("file").GetInt32()).Bytes).Entries.Single(e=>e.ID==edit.GetProperty("entry").GetInt32()).Text;
                else text=edit.GetProperty("text").GetString();
                var entry=table.Entries.SingleOrDefault(e=>e.ID==id);if(entry==null)table.Entries.Add(new(table,id,text));else entry.Text=text;
            }
            table.Entries.Sort((a,b)=>a.ID.CompareTo(b.ID));f.Bytes=table.Write();
            if(Hash(f.Bytes.ToArray())!=change.GetProperty("sha256").GetString())throw new InvalidDataException("Rebuilt text table differs: "+f.ID);
        }
        var encoded=target.Write();if(Hash(encoded)!=plan.GetProperty("outputSha256").GetString())throw new InvalidDataException("Rebuilt text bundle differs");
        var folder=Path.Combine(output,"mod","msg","engus");Directory.CreateDirectory(folder);File.WriteAllBytes(Path.Combine(folder,kind+"_dlc01.msgbnd.dcx"),encoded);
        Console.WriteLine(kind+" messages reconstructed exactly against accepted227");return 0;
    }
    public static int Inspect(string[] args)
    {
        var game=Path.GetFullPath(args[1]);var targetPath=Path.GetFullPath(args[2]);var output=Path.GetFullPath(args[3]);var paths=args.Skip(4).Select(Path.GetFullPath).ToArray();
        if(File.Exists(output))throw new IOException("Fresh report required");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly,(name,_,_)=>name.StartsWith("oo2core_")?NativeLibrary.Load(Path.Combine(game,name)):IntPtr.Zero);Directory.SetCurrentDirectory(game);
        var binders=paths.Select(BND4.Read).ToArray();var target=BND4.Read(targetPath);
        var texts=new Dictionary<string,(int Source,int File,int Id)>();
        for(int s=0;s<binders.Length;s++)foreach(var f in binders[s].Files)foreach(var e in FMG.Read(f.Bytes).Entries)
            if(e.Text!=null)texts.TryAdd(e.Text,(s,f.ID,e.ID));
        var changes=new List<object>();var literals=new HashSet<string>();
        foreach(var f in target.Files)
        {
            var original=binders[0].Files.Single(x=>x.ID==f.ID);if(original.Bytes.Span.SequenceEqual(f.Bytes.Span))continue;
            var before=FMG.Read(original.Bytes);var after=FMG.Read(f.Bytes);var old=before.Entries.ToDictionary(e=>e.ID,e=>e.Text);
            var edits=new List<object>();
            foreach(var e in after.Entries)
            {
                if(old.TryGetValue(e.ID,out var previous)&&previous==e.Text)continue;
                if(e.Text!=null&&texts.TryGetValue(e.Text,out var from))edits.Add(new{id=e.ID,source=from.Source,file=from.File,entry=from.Id});
                else {edits.Add(new{id=e.ID,text=e.Text});if(e.Text!=null)literals.Add(e.Text);}
            }
            changes.Add(new{file=f.ID,sha256=Hash(f.Bytes.ToArray()),remove=old.Keys.Except(after.Entries.Select(e=>e.ID)),edits});
        }
        File.WriteAllText(output,JsonSerializer.Serialize(new{schemaVersion=1,sources=paths.Select(p=>new{path=p,sha256=Hash(File.ReadAllBytes(p))}),outputSha256=Hash(File.ReadAllBytes(targetPath)),changes,literals},new JsonSerializerOptions{WriteIndented=true}));
        Console.WriteLine($"{changes.Count} modified text tables; {literals.Count} distinct literal strings need provenance review");return 0;
    }
}
