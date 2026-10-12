using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

// A private non-rasterizing torso resource. Native animation/link data remains
// intact; the independent FC/FG resources supply visible appearance.
internal static class WorldTorsoCarrier
{
    internal const int ArmorId = 6100100, ModelId = 9101;
    internal sealed record Plan(string SourceSha256, string HighSha256, string LowSha256,
        string CollisionSha256, string CollisionReport, ulong RegulationVersion);
    internal sealed record IndexSpan(int Offset, int Bytes, int Count, int Width);
    internal static int I32(byte[] b,int o)=>BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(o,4));
    internal static void Require(bool b,string text)=>CustomStatPatcher.Require(b,text);
    internal static readonly string[] Masks = Enumerable.Range(48,33).Select(x=>"invisibleFlag"+x)
        .Concat(Enumerable.Range(0,96).Select(x=>$"invisibleFlag_SexVer{x:00}")).ToArray();
    internal static Plan ReadPlan(byte[] bytes)
    {
        using var d=JsonDocument.Parse(bytes);var p=d.RootElement;
        CustomStatPatcher.Keys(p,"kind","formatVersion","sourceSha256","highSha256","lowSha256","collisionSha256","collisionReport","regulationVersion");
        Require(p.GetProperty("kind").GetString()=="world-torso-carrier"&&p.GetProperty("formatVersion").GetInt32()==1,"Unsupported carrier plan");
        string Hash(string n){var h=p.GetProperty(n).GetString()!;Require(h.Length==64&&h.All(c=>c is >= '0' and <= '9' or >= 'a' and <= 'f'),"Invalid hash");return h;}
        return new(Hash("sourceSha256"),Hash("highSha256"),Hash("lowSha256"),Hash("collisionSha256"),p.GetProperty("collisionReport").GetString()!,p.GetProperty("regulationVersion").GetUInt64());
    }
    internal static List<IndexSpan> IndexSpans(byte[] bytes)
    {
        Require(bytes.Length>=128&&bytes.AsSpan(0,8).SequenceEqual(new byte[]{70,76,86,69,82,0,76,0})&&I32(bytes,8)==0x20021,"Only little-endian NR FLVER20021 supported");
        int Count(int o){int n=I32(bytes,o);Require(n>=0&&n<=100000,"Invalid FLVER count");return n;}
        int data=I32(bytes,12),dataBytes=I32(bytes,16);
        Require(data>=128&&data<=bytes.Length&&dataBytes>=0&&(long)data+dataBytes<=bytes.Length,"Invalid FLVER data extent");
        long table=128L+64L*Count(20)+32L*Count(24)+128L*Count(28)+48L*Count(32);
        int sets=Count(80);Require(sets>0&&table+32L*sets<=data,"Invalid FLVER face-set table");
        var spans=new List<IndexSpan>();
        for(int i=0;i<sets;i++)
        {
            int at=checked((int)table+32*i),n=I32(bytes,at+8),offset=I32(bytes,at+12),width=I32(bytes,at+24);
            if(width==0)width=bytes[72];
            Require(width is 16 or 32 && n>0 && offset>=0,"Unsupported/empty index buffer");
            int size=checked(n*(width/8));long end=(long)data+offset+size;
            Require(end<=bytes.Length&&end<=(long)data+dataBytes&&I32(bytes,at+16)==size&&I32(bytes,at+20)==0&&I32(bytes,at+28)==0,"Invalid index extent");
            spans.Add(new(checked(data+offset),size,n,width));
        }
        var ordered=spans.OrderBy(x=>x.Offset).ToArray();
        for(int i=1;i<ordered.Length;i++)Require((long)ordered[i-1].Offset+ordered[i-1].Bytes<=ordered[i].Offset,"Overlapping indices");
        return spans;
    }
    internal static byte[] Degenerate(byte[] source)
    {
        var spans=IndexSpans(source);var parsed=FLVER2.Read(source);
        Require(parsed.Nodes.Count==245&&parsed.Meshes.Count==19&&parsed.Meshes.All(m=>m.Vertices.Count>0&&m.FaceSets.Count>0),"Expected accepted prototype torso rig and nonempty meshes");
        var faceSets=parsed.Meshes.SelectMany(m=>m.FaceSets).ToArray();
        Require(faceSets.Length==spans.Count&&faceSets.Select(x=>x.Indices.Count).SequenceEqual(spans.Select(x=>x.Count)),"Raw index table disagrees with format reader");
        var output=source.ToArray();foreach(var span in spans)Array.Clear(output,span.Offset,span.Bytes);
        VerifyGeometry(source,output);return output;
    }
    internal static void VerifyGeometry(byte[] source,byte[] output)
    {
        Require(output.Length==source.Length,"Geometry size changed");var spans=IndexSpans(source);var restored=output.ToArray();
        foreach(var s in spans){Require(output.AsSpan(s.Offset,s.Bytes).IndexOfAnyExcept((byte)0)<0,"Nondegenerate indices");source.AsSpan(s.Offset,s.Bytes).CopyTo(restored.AsSpan(s.Offset,s.Bytes));}
        Require(restored.AsSpan().SequenceEqual(source),"Changed bytes outside index buffers");
        var a=FLVER2.Read(source);var b=FLVER2.Read(output);
        Require(a.Meshes.Count==b.Meshes.Count&&a.Nodes.Count==b.Nodes.Count&&a.Skeletons.BaseSkeleton.Count==b.Skeletons.BaseSkeleton.Count,"Model containers changed");
        for(int i=0;i<a.Meshes.Count;i++)
        {Require(a.Meshes[i].Vertices.Count==b.Meshes[i].Vertices.Count&&a.Meshes[i].VertexBuffers.Count==b.Meshes[i].VertexBuffers.Count,"Native mesh allocation shape changed");
         for(int j=0;j<a.Meshes[i].FaceSets.Count;j++)Require(b.Meshes[i].FaceSets[j].Indices.Count==a.Meshes[i].FaceSets[j].Indices.Count&&b.Meshes[i].FaceSets[j].Indices.All(x=>x==0),"Invalid degenerate mesh");}
    }
    internal static byte[] Binder(byte[] source,string gender="m")
    {
        Require(gender is "m" or "f","Unsupported carrier resource gender");
        var b=BND4.Read(source);Require(b.Files.Count==3&&b.Files.Count(f=>f.Name.EndsWith(".flver"))==1&&b.Files.Count(f=>f.Name.EndsWith(".tpf"))==1&&b.Files.Count(f=>f.Name.EndsWith(".anibnd"))==1,"Expected prototype model/texture/native animation binder");
        string Name(string s)=>s.Replace("bd_m_9100",$"bd_{gender}_9101",StringComparison.OrdinalIgnoreCase);
        foreach(var f in b.Files){Require(f.Name.Contains("bd_m_9100",StringComparison.OrdinalIgnoreCase),"Unexpected donor name");if(f.Name.EndsWith(".flver"))f.Bytes=Degenerate(f.Bytes.ToArray());f.Name=Name(f.Name);}
        var result=b.Write();var check=BND4.Read(result);var old=BND4.Read(source);
        Require(check.Version==old.Version&&check.Format==old.Format&&check.BigEndian==old.BigEndian&&check.BitBigEndian==old.BitBigEndian&&check.Unicode==old.Unicode&&check.Extended==old.Extended&&check.Unk04==old.Unk04&&check.Unk05==old.Unk05&&check.Files.Count==old.Files.Count,"Binder header changed");
        for(int i=0;i<old.Files.Count;i++){var a=old.Files[i];var z=check.Files[i];Require(a.ID==z.ID&&a.Flags==z.Flags&&z.Name==Name(a.Name),"Binder identity changed");if(a.Name.EndsWith(".flver"))VerifyGeometry(a.Bytes.ToArray(),z.Bytes.ToArray());else Require(a.Bytes.Span.SequenceEqual(z.Bytes.Span),"Animation/texture payload changed");}
        return result;
    }
    internal static (byte[] Protector,byte[] Init) Tables(byte[] protector,byte[] init,string assets,ulong version)
    {
        var p=CustomStatPatcher.Exact(protector,assets,"EquipParamProtector",version);var q=CustomStarterPatcher.Init(init);
        Require(p.ParamdefDataVersion==6&&p[6000100]!=null&&p[5000100]!=null&&p[ArmorId]==null,"Unsupported/occupied carrier armor row");
        Require(p.Rows.All(r=>Convert.ToInt32(r["equipModelId"].Value)!=ModelId),"Carrier model ID already referenced");
        var donor=p[6000100];Require(Convert.ToInt32(donor["equipModelId"].Value)==9100,"Unexpected donor model");
        Require(q[51000]!=null&&CustomStatPatcher.Payload(q[51000])[0xde]==11&&new[]{0x1c,0x20,0x24,0x28}.All(x=>I32(CustomStatPatcher.Payload(q[51000]),x)==-1),"Expected modular hero11 preset51000");
        Require(donor.Cells.Where(c=>c.Def.InternalName.StartsWith("invisibleFlag",StringComparison.Ordinal)).Select(c=>c.Def.InternalName).ToHashSet().SetEquals(Masks),"Unexpected visibility mask schema");
        var row=new PARAM.Row(donor){ID=ArmorId};foreach(var c in row.Cells)if(c.Value is byte[] b)c.Value=b.ToArray();
        row["equipModelId"].Value=Convert.ChangeType(ModelId,row["equipModelId"].Value.GetType());
        foreach(var name in Masks)row[name].Value=Convert.ChangeType(0,row[name].Value.GetType());
        p.Rows.Add(row);p.Rows.Sort((a,b)=>a.ID.CompareTo(b.ID));
        var data=CustomStatPatcher.Payload(q[51000]).ToArray();BinaryPrimitives.WriteInt32LittleEndian(data.AsSpan(0x20,4),ArmorId);q[51000]["payload"].Value=data;
        var result=(p.Write(),q.Write());VerifyTables(protector,init,result.Item1,result.Item2,assets,version);return result;
    }
    internal static void VerifyTables(byte[] oldProtector,byte[] oldInit,byte[] newProtector,byte[] newInit,string assets,ulong version)
    {
        var a=CustomStatPatcher.Opaque(oldProtector);var b=CustomStatPatcher.Opaque(newProtector);CustomStatPatcher.Header(a,b);
        Require(b.Rows.Count==a.Rows.Count+1&&a.Rows.Select(r=>r.ID).SequenceEqual(b.Rows.Where(r=>r.ID!=ArmorId).Select(r=>r.ID)),"Armor row set/order changed");
        foreach(var r in a.Rows)Require(b[r.ID]!=null&&r.Name==b[r.ID].Name&&CustomStatPatcher.Payload(r).AsSpan().SequenceEqual(CustomStatPatcher.Payload(b[r.ID])),"Original protector changed");
        var typed=CustomStatPatcher.Exact(newProtector,assets,"EquipParamProtector",version);var donor=typed[6000100];var carrier=typed[ArmorId];
        foreach(var c in donor.Cells){object expected=c.Value;var n=c.Def.InternalName;if(n=="equipModelId")expected=Convert.ChangeType(ModelId,c.Value.GetType());else if(Masks.Contains(n))expected=Convert.ChangeType(0,c.Value.GetType());Require(CustomStatPatcher.Equal(expected,carrier[n].Value),"Carrier changed unsupported field "+n);}
        a=CustomStarterPatcher.Init(oldInit);b=CustomStarterPatcher.Init(newInit);CustomStatPatcher.Header(a,b);Require(a.Rows.Select(r=>r.ID).SequenceEqual(b.Rows.Select(r=>r.ID)),"Preset rows changed");
        foreach(var r in a.Rows){var expected=CustomStatPatcher.Payload(r).ToArray();if(r.ID==51000)BinaryPrimitives.WriteInt32LittleEndian(expected.AsSpan(0x20,4),ArmorId);Require(r.Name==b[r.ID].Name&&expected.AsSpan().SequenceEqual(CustomStatPatcher.Payload(b[r.ID])),"Other preset data changed");}
    }
    public static int Run(string[] args)
    {
        var root=Path.GetFullPath(Directory.GetCurrentDirectory());var game=Path.GetFullPath(args[1]);var assets=Path.GetFullPath(args[2]);var source=Path.GetFullPath(args[3]);var planPath=Path.GetFullPath(args[4]);var output=Path.GetFullPath(args[5]);
        foreach(var path in new[]{game,assets,source,planPath,output})CustomStatPatcher.NoLinks(path);
        Require(output.StartsWith(Path.Combine(root,"local")+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)&&!Directory.Exists(output)&&!File.Exists(output)&&!output.StartsWith(source+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase),"Fresh local output outside source required");
        var planBytes=File.ReadAllBytes(planPath);var plan=ReadPlan(planBytes);var reg=File.ReadAllBytes(Path.Combine(source,"mod/regulation.bin"));
        var hi=File.ReadAllBytes(Path.Combine(source,"mod/parts/bd_m_9100.partsbnd.dcx"));var lo=File.ReadAllBytes(Path.Combine(source,"mod/parts/bd_m_9100_l.partsbnd.dcx"));
        Require(CustomStatPatcher.Hash(reg)==plan.SourceSha256&&CustomStatPatcher.Hash(hi)==plan.HighSha256&&CustomStatPatcher.Hash(lo)==plan.LowSha256,"Source pins mismatch");
        var collisionPath=Path.GetFullPath(plan.CollisionReport);CustomStatPatcher.NoLinks(collisionPath);var collisionBytes=File.ReadAllBytes(collisionPath);Require(CustomStatPatcher.Hash(collisionBytes)==plan.CollisionSha256,"Collision report pin mismatch");
        var partNames=(from gender in new[]{"m","f"} from lod in new[]{"","_l"} select $"bd_{gender}_9101{lod}.partsbnd.dcx").ToArray();
        using(var collision=JsonDocument.Parse(collisionBytes)){var c=collision.RootElement;Require(c.GetProperty("totalEntries").GetInt32()==32245&&c.GetProperty("matches").GetArrayLength()==0&&c.GetProperty("looseMatches").GetArrayLength()==0,"Native collision refusal");Require(c.GetProperty("targets").EnumerateArray().Select(x=>x.GetProperty("path").GetString()).ToHashSet().SetEquals(partNames.Select(n=>"/parts/"+n)),"Wrong collision targets");foreach(var ar in c.GetProperty("archives").EnumerateArray()){var n=ar.GetProperty("archive").GetString()!;Require(!Path.IsPathRooted(n)&&!n.Split('/','\\').Contains(".."),"Invalid archive path");Require(CustomStatPatcher.Hash(File.ReadAllBytes(Path.Combine(game,n)))==ar.GetProperty("bhdSha256").GetString(),"Installed archive changed");}}
        foreach(var part in partNames)Require(!File.Exists(Path.Combine(source,"mod/parts",part))&&!File.Exists(Path.Combine(game,"parts",part)),"Carrier loose/package collision");
        CustomStatPatcher.Configure(game);var binder=SFUtil.DecryptNightreignRegulation(reg);Require(ulong.Parse(binder.Version)==plan.RegulationVersion,"Regulation version mismatch");
        var original=binder.Files.ToDictionary(f=>f.ID,f=>(f.Name,f.Flags,Bytes:f.Bytes.ToArray()));var p=CustomStatPatcher.Find(binder,"EquipParamProtector");var q=CustomStatPatcher.Find(binder,"CharaInitParam");
        var changed=Tables(p.Bytes.ToArray(),q.Bytes.ToArray(),assets,plan.RegulationVersion);p.Bytes=changed.Protector;q.Bytes=changed.Init;
        var result=SFUtil.EncryptNightreignRegulation(binder,SHA256.HashData(planBytes)[..16]);var check=SFUtil.DecryptNightreignRegulation(result);
        Require(check.Version==binder.Version&&check.Format==binder.Format&&check.BigEndian==binder.BigEndian&&check.BitBigEndian==binder.BitBigEndian&&check.Unicode==binder.Unicode&&check.Extended==binder.Extended&&check.Unk04==binder.Unk04&&check.Unk05==binder.Unk05&&check.Files.Select(f=>f.ID).SequenceEqual(binder.Files.Select(f=>f.ID)),"Regulation binder header changed");
        foreach(var f in check.Files){var old=original[f.ID];Require(f.Name==old.Name&&f.Flags==old.Flags&&f.Bytes.Span.SequenceEqual(f.ID==p.ID?changed.Protector:f.ID==q.ID?changed.Init:old.Bytes),"Unexpected regulation change");}
        var high=Binder(hi);var low=Binder(lo);var femaleHigh=Binder(hi,"f");var femaleLow=Binder(lo,"f");
        Require(CustomStatPatcher.Hash(File.ReadAllBytes(Path.Combine(source,"mod/regulation.bin")))==plan.SourceSha256&&File.ReadAllBytes(planPath).AsSpan().SequenceEqual(planBytes),"Source changed during conversion");
        Directory.CreateDirectory(Path.Combine(output,"mod/parts"));File.WriteAllBytes(Path.Combine(output,"mod/regulation.bin"),result);File.WriteAllBytes(Path.Combine(output,"mod/parts/bd_m_9101.partsbnd.dcx"),high);File.WriteAllBytes(Path.Combine(output,"mod/parts/bd_m_9101_l.partsbnd.dcx"),low);File.WriteAllBytes(Path.Combine(output,"mod/parts/bd_f_9101.partsbnd.dcx"),femaleHigh);File.WriteAllBytes(Path.Combine(output,"mod/parts/bd_f_9101_l.partsbnd.dcx"),femaleLow);File.WriteAllBytes(Path.Combine(output,"plan.json"),planBytes);
        var proof=new{kind="world-torso-attachment-carrier",schemaVersion=1,armorId=ArmorId,modelId=ModelId,presetId=51000,heroId=11,sourcePath=source,plan,planSha256=CustomStatPatcher.Hash(planBytes),outputSha256=CustomStatPatcher.Hash(result),highSha256=CustomStatPatcher.Hash(high),lowSha256=CustomStatPatcher.Hash(low),femaleHighSha256=CustomStatPatcher.Hash(femaleHigh),femaleLowSha256=CustomStatPatcher.Hash(femaleLow),invisibleFields=Masks,animationAndTextureByteExact=true,nonIndexFlverBytesExact=true,originalProtectorRowsExact=true,onlyPresetByteRange=new[]{0x20,0x24},limits=new[]{"Requires scoped native body-slot selection for already-created save actors","Both resource genders retain the same known native 245-node donor rig, animation and texture payload; only internal resource names differ","Degenerate geometry retains nonempty model buffers; actual native attachment provider creation requires playtest","Does not establish mouth/eye correction","Private local extracted donor data, not distributable game assets"}};
        File.WriteAllText(Path.Combine(output,"verification.json"),JsonSerializer.Serialize(proof,new JsonSerializerOptions{WriteIndented=true})+"\n");Console.WriteLine("Verified private torso carrier6100100/model9101 delta: "+output);return 0;
    }
}
