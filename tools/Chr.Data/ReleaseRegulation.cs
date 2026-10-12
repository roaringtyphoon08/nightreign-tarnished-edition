using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

internal static class ReleaseRegulation
{
    static string Hash(byte[] b)=>Convert.ToHexString(SHA256.HashData(b)).ToLowerInvariant();
    static string Leaf(string s)=>Path.GetFileNameWithoutExtension(s.Replace('\\','/'));
    static PARAM Opaque(BinderFile f)
    {
        var p=PARAM.Read(f.Bytes);var def=new PARAMDEF{ParamType=p.ParamType,DataVersion=p.ParamdefDataVersion};
        def.Fields.Add(new PARAMDEF.Field(def,PARAMDEF.DefType.dummy8,"payload"){ArrayLength=(int)p.DetectedSize});p.ApplyParamdef(def);return p;
    }
    static int Distance(byte[] a,byte[] b){int n=0;for(int i=0;i<a.Length;i++)if(a[i]!=b[i])n++;return n;}
    static bool Equal(object a,object b)=>JsonSerializer.Serialize(a)==JsonSerializer.Serialize(b);
    public static int Run(string[] args)
    {
        var game=Path.GetFullPath(args[1]);var original=Path.GetFullPath(args[2]);var nrDefs=Path.GetFullPath(args[3]);var er=Path.GetFullPath(args[4]);var erDefs=Path.GetFullPath(args[5]);var output=Path.GetFullPath(args[6]);
        foreach(var p in new[]{game,original,nrDefs,er,erDefs,output})DummyFaceImport.NoReparse(p);
        if(Directory.Exists(output)||File.Exists(output)||output.Equals(game,StringComparison.OrdinalIgnoreCase)||output.StartsWith(game+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))throw new IOException("Fresh output outside game required");
        using var stream=typeof(ReleaseRegulation).Assembly.GetManifestResourceStream("Tarnished.ReleaseRegulation")!;using var doc=JsonDocument.Parse(stream);var plan=doc.RootElement;
        var nrRaw=File.ReadAllBytes(original);var erRaw=File.ReadAllBytes(er);
        if(Hash(nrRaw)!=plan.GetProperty("nrSha256").GetString()||Hash(erRaw)!=plan.GetProperty("erSha256").GetString())throw new InvalidDataException("Original regulation differs");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly,(n,_,_)=>n.StartsWith("oo2core_")?NativeLibrary.Load(Path.Combine(game,n)):IntPtr.Zero);Directory.SetCurrentDirectory(game);
        var binder=SFUtil.DecryptNightreignRegulation(nrRaw);var guest=SFUtil.DecryptERRegulation(erRaw);
        foreach(var table in plan.GetProperty("tables").EnumerateArray())
        {
            string name=table.GetProperty("name").GetString()!;var file=binder.Files.Single(f=>Leaf(f.Name)==name);bool typed=table.GetProperty("typed").GetBoolean();
            string schema=Path.Combine(nrDefs,"Defs",name+".xml");DummyFaceImport.NoReparse(schema);
            if(Hash(File.ReadAllBytes(schema))!=table.GetProperty("definitionSha256").GetString())throw new InvalidDataException("Parameter schema differs: "+name);
            var param=typed?PARAM.Read(file.Bytes):Opaque(file);
            if(typed&&!param.ApplyParamdefCarefully(PARAMDEF.XmlDeserialize(schema,true).GetFilteredParamdefForRegulationVersion(ulong.Parse(binder.Version))))throw new InvalidDataException("Parameter schema incompatible");
            var originals=param.Rows.ToDictionary(r=>r.ID);PARAM? erParam=null;
            if(table.GetProperty("rows").EnumerateArray().Any(r=>r.GetProperty("changes").EnumerateArray().Any(c=>c.TryGetProperty("source",out _))))
            {
                erParam=PARAM.Read(guest.Files.Single(f=>Leaf(f.Name)==name).Bytes);string es=Path.Combine(erDefs,"Defs",name+".xml");DummyFaceImport.NoReparse(es);
                if(!erParam.ApplyParamdefCarefully(PARAMDEF.XmlDeserialize(es,true).GetFilteredParamdefForRegulationVersion(ulong.Parse(guest.Version))))throw new InvalidDataException("ER parameter schema incompatible");
            }
            foreach(var edit in table.GetProperty("rows").EnumerateArray())
            {
                int id=edit.GetProperty("id").GetInt32();var row=new PARAM.Row(originals[edit.GetProperty("donor").GetInt32()]){ID=id,Name=edit.GetProperty("name").GetString()};
                foreach(var cell in row.Cells)if(cell.Value is byte[] b)cell.Value=b.ToArray();
                foreach(var change in edit.GetProperty("changes").EnumerateArray())
                    if(!typed)((byte[])row["payload"].Value)[change.GetProperty("offset").GetInt32()]=change.GetProperty("value").GetByte();
                    else
                    {
                        var cell=row[change.GetProperty("field").GetString()!];
                        if(change.TryGetProperty("source",out _))cell.Value=Convert.ChangeType(erParam![change.GetProperty("row").GetInt32()][change.GetProperty("sourceField").GetString()!].Value,cell.Value.GetType());
                        else cell.Value=JsonSerializer.Deserialize(change.GetProperty("value").GetRawText(),cell.Value.GetType())!;
                    }
                int index=param.Rows.FindIndex(r=>r.ID==id);if(index<0)param.Rows.Add(row);else param.Rows[index]=row;
            }
            var lookup=param.Rows.ToDictionary(r=>r.ID);param.Rows=table.GetProperty("order").EnumerateArray().Select(v=>lookup[v.GetInt32()]).ToList();
            file.Bytes=param.Write();if(Hash(file.Bytes.ToArray())!=table.GetProperty("sha256").GetString())throw new InvalidDataException("Reconstructed table differs: "+name);
        }
        var encoded=SFUtil.EncryptNightreignRegulation(binder,Convert.FromHexString(plan.GetProperty("iv").GetString()!));
        if(Hash(encoded)!=plan.GetProperty("outputSha256").GetString())throw new InvalidDataException("Reconstructed regulation differs from accepted227");
        Directory.CreateDirectory(Path.Combine(output,"mod"));File.WriteAllBytes(Path.Combine(output,"mod","regulation.bin"),encoded);
        Console.WriteLine("Regulation reconstructed exactly against accepted227");return 0;
    }
    public static int Inspect(string[] args)
    {
        var game=Path.GetFullPath(args[1]);var original=Path.GetFullPath(args[2]);var target=Path.GetFullPath(args[3]);var nrDefs=Path.GetFullPath(args[4]);var er=Path.GetFullPath(args[5]);var erDefs=Path.GetFullPath(args[6]);var output=Path.GetFullPath(args[7]);
        if(File.Exists(output))throw new IOException("Fresh report required");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly,(n,_,_)=>n.StartsWith("oo2core_")?NativeLibrary.Load(Path.Combine(game,n)):IntPtr.Zero);Directory.SetCurrentDirectory(game);
        var nr=SFUtil.DecryptNightreignRegulation(File.ReadAllBytes(original));var dst=SFUtil.DecryptNightreignRegulation(File.ReadAllBytes(target));var guest=SFUtil.DecryptERRegulation(File.ReadAllBytes(er));
        var tables=new List<object>();
        foreach(var f in dst.Files)
        {
            var source=nr.Files.Single(v=>v.Name==f.Name);if(source.Bytes.Span.SequenceEqual(f.Bytes.Span))continue;
            string name=Leaf(f.Name);var a=Opaque(source);var b=Opaque(f);var raws=a.Rows.ToDictionary(r=>r.ID,r=>(byte[])r["payload"].Value);
            var pa=PARAM.Read(source.Bytes);var pb=PARAM.Read(f.Bytes);string schema=Path.Combine(nrDefs,"Defs",name+".xml");
            var def=PARAMDEF.XmlDeserialize(schema,true).GetFilteredParamdefForRegulationVersion(ulong.Parse(nr.Version));bool typed=pa.ApplyParamdefCarefully(def)&&pb.ApplyParamdefCarefully(def);
            PARAM? erParam=null;
            var erFile=guest.Files.SingleOrDefault(v=>Leaf(v.Name)==name);
            if(erFile!=null&&File.Exists(Path.Combine(erDefs,"Defs",name+".xml")))
            {erParam=PARAM.Read(erFile.Bytes);var ed=PARAMDEF.XmlDeserialize(Path.Combine(erDefs,"Defs",name+".xml"),true).GetFilteredParamdefForRegulationVersion(ulong.Parse(guest.Version));if(!erParam.ApplyParamdefCarefully(ed))erParam=null;}
            var edits=new List<object>();
            foreach(var row in b.Rows)
            {
                var wanted=(byte[])row["payload"].Value;
                if(raws.TryGetValue(row.ID,out var old)&&old.AsSpan().SequenceEqual(wanted)&&a[row.ID].Name==row.Name)continue;
                int donor=old!=null?row.ID:raws.MinBy(p=>Distance(p.Value,wanted)).Key;
                var changes=new List<object>();
                if(typed)
                {
                    var erRow=name=="EquipParamProtector"?erParam?.Rows.SingleOrDefault(r=>r.ID==row.ID-7000000):null;
                    foreach(var cell in pb[row.ID].Cells)
                    {
                        string field=cell.Def.InternalName;var previous=pa[donor][field].Value;if(Equal(previous,cell.Value))continue;
                        var from=erRow?.Cells.SingleOrDefault(c=>c.Def.InternalName==field);
                        if(from!=null&&Equal(from.Value,cell.Value))changes.Add(new{field,source="ER",row=erRow!.ID,sourceField=field});
                        else changes.Add(new{field,value=cell.Value});
                    }
                }
                else for(int i=0;i<wanted.Length;i++)if(raws[donor][i]!=wanted[i])changes.Add(new{offset=i,value=wanted[i]});
                edits.Add(new{id=row.ID,donor,name=row.Name,changes});
            }
            tables.Add(new{name,typed,definitionSha256=Hash(File.ReadAllBytes(schema)),sha256=Hash(f.Bytes.ToArray()),rows=edits,order=b.Rows.Select(r=>r.ID),remove=a.Rows.Select(r=>r.ID).Except(b.Rows.Select(r=>r.ID))});
            Console.WriteLine($"{name}: {edits.Count} rows, typed={typed}");
        }
        File.WriteAllText(output,JsonSerializer.Serialize(new{schemaVersion=1,nrSha256=Hash(File.ReadAllBytes(original)),erSha256=Hash(File.ReadAllBytes(er)),outputSha256=Hash(File.ReadAllBytes(target)),iv=Convert.ToHexString(File.ReadAllBytes(target).AsSpan(0,16)),tables},new JsonSerializerOptions{WriteIndented=true}));return 0;
    }
}
