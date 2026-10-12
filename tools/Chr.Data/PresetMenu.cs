using System.Text.Json;
using SoulsFormats;

// preset-menu <game> <source-package> <fresh-output>
internal static class PresetMenu
{
    const string Talk="script/talk/m10_00_00_00.talkesdbnd.dcx",Text="msg/engus/menu_dlc01.msgbnd.dcx";
    const long Group=2147483644,Root=60000;
    const int T=900800000,Pending=10008448,Slot=10008449,Save=10008452,ResultFlag=10008453,Occupied=10008456;
    static readonly JsonSerializerOptions Json=new(){IncludeFields=true,WriteIndented=true};
    static U Clone<U>(U x)=>JsonSerializer.Deserialize<U>(JsonSerializer.Serialize(x,Json),Json)!;
    static byte[] Imm(int x)=>x is >=-64 and <=63?[(byte)(x+64)]:[0x82,..BitConverter.GetBytes(x)];
    static byte[] Int(int x)=>[..Imm(x),0xA1];
    public static int Run(string[] args)
    {
        var game=Path.GetFullPath(args[1]);var source=Path.GetFullPath(args[2]);var output=Path.GetFullPath(args[3]);
        if(Directory.Exists(output)||output.StartsWith(game,StringComparison.OrdinalIgnoreCase))throw new IOException("Fresh output outside game required");
        System.Runtime.InteropServices.NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly,(name,_,_)=>name.StartsWith("oo2core_")?System.Runtime.InteropServices.NativeLibrary.Load(Path.Combine(game,name)):IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
        var talk=BND4.Read(Path.Combine(source,"mod",Talk));var file=talk.Files.Single(f=>f.Name.EndsWith("t615001000.esd"));
        var esd=ESD.Read(file.Bytes);var g=esd.StateGroups[Group];
        if(g[101].EntryCommands.Count!=7||g[104].Conditions.Count!=7||g.Keys.Any(k=>k>=Root))throw new InvalidDataException("Unexpected Change Garb menu");
        var original=g.ToDictionary(p=>p.Key,p=>JsonSerializer.Serialize(p.Value,Json));
        var binder=BND4.Read(Path.Combine(source,"mod",Text));var msg=binder.Files.Single(f=>f.ID==33);var fmg=FMG.Read(msg.Bytes);
        var texts=new Dictionary<int,string>{{T,"Tarnished presets"},{T+1,"Load full character"},{T+2,"Save current character"},{T+3,"Confirm save / overwrite"},{T+4,"Load (weapons on next spawn)"},{T+5,"Cancel"},{T+6,"Continue"},
            {T+100,"Preset saved"},{T+101,"Preset loaded"},{T+102,"This preset slot is empty"},{T+103,"Preset unavailable. Try again."}};
        byte[] Result(int n)=>[0x57,0x84,0xA6,..Imm(n),0x95,0xA1];
        byte[] Flag(int n,int v)=>[..Imm(15),..Imm(n),0x85,0xA6,..Imm(v),0x95,0xA1];
        ESD.CommandCall Entry(int slot,int text)=>new(1,149,Int(slot),Int(text),Int(-1),Int(0),Int(0));
        ESD.CommandCall BitsEntry(int slot,int text,int flag,int count){var bytes=new List<byte>(Imm(text));for(int b=0;b<count;++b)bytes.AddRange([..Imm(15),..Imm(flag+b),0x85,0xA6,..Imm(1<<b),0x8F,0x8C]);bytes.Add(0xA1);return new(1,149,Int(slot),bytes.ToArray(),Int(-1),Int(0),Int(0));}
        ESD.CommandCall Set(int f,int v)=>new(1,11,Int(f),Int(v));
        void List(long b,List<ESD.CommandCall> entries,List<(int,long)> choices,long back){
            g[b]=new();g[b].EntryCommands.Add(new(1,110));g[b].EntryCommands.Add(new(1,20));g[b].Conditions.Add(new(b+1,Int(1)));
            g[b+1]=new();g[b+1].EntryCommands.AddRange(entries);g[b+1].Conditions.Add(new(b+2,Int(1)));
            g[b+2]=new();g[b+2].EntryCommands.Add(new(1,76,Int(0)));g[b+2].Conditions.Add(new(b+3,Int(1)));
            g[b+3]=Clone(g[103]);g[b+3].Conditions[0].TargetState=b+4;
            g[b+4]=new();foreach(var (id,to) in choices)g[b+4].Conditions.Add(new(to,Result(id)));g[b+4].Conditions.Add(new(back,Int(1)));
        }
        g[101].EntryCommands.Insert(6,Entry(7,T));g[104].Conditions.Insert(6,new(Root-1,Result(7)));
        g[Root-1]=new();g[Root-1].Conditions.Add(new(Root,Flag(10008061,1)));g[Root-1].Conditions.Add(new(Root-10,Int(1)));
        List(Root-10,[Entry(1,T+103),Entry(99,T+6)],[],100);
        g[Root-20]=new();g[Root-20].EntryCommands.Add(Set(Pending,0));g[Root-20].Conditions.Add(new(Root-10,Int(1)));
        var slots=new List<ESD.CommandCall>();var targets=new List<(int,long)>();
        for(int i=0;i<8;++i){texts[T+20+i*2]=$"Slot {i+1} — Empty";texts[T+21+i*2]=$"Slot {i+1} — Saved";slots.Add(BitsEntry(i+1,T+20+i*2,Occupied+i,1));targets.Add((i+1,Root+100+i*100));}
        slots.Add(Entry(99,20000009));List(Root,slots,targets,100);
        for(int i=0;i<8;++i){long b=Root+100+i*100;
            List(b,[Entry(1,T+1),Entry(2,T+2),Entry(99,20000009)],[(1,b+10),(2,b+20)],Root);
            List(b+10,[Entry(1,T+4),Entry(99,T+5)],[(1,b+30)],b);
            List(b+20,[Entry(1,T+3),Entry(99,T+5)],[(1,b+31)],b);
            for(int save=0;save<2;++save){var s=new ESD.State();for(int bit=0;bit<3;++bit)s.EntryCommands.Add(Set(Slot+bit,(i>>bit)&1));s.EntryCommands.Add(Set(Save,save));s.EntryCommands.Add(Set(Pending,1));s.Conditions.Add(new(b+32,Int(1)));g[b+30+save]=s;}
            g[b+32]=new();g[b+32].Conditions.Add(new(b+40,Flag(Pending,0)));
            g[b+32].Conditions.Add(new(Root-20,[0x82,0x67,0,0,0,0x84,0xA6,0x80,..BitConverter.GetBytes(45.0f),0x94,0xA1]));
            List(b+40,[BitsEntry(1,T+100,ResultFlag,2),Entry(99,T+6)],[(1,Root)],Root);
        }
        foreach(var t in texts){if(fmg.Entries.Any(e=>e.ID==t.Key))throw new InvalidDataException("Preset text collision");fmg.Entries.Add(new(fmg,t.Key,t.Value));}
        foreach(var old in original)if(old.Key!=101&&old.Key!=104&&JsonSerializer.Serialize(g[old.Key],Json)!=old.Value)throw new InvalidDataException("Existing menu modified");
        fmg.Entries.Sort((a,b)=>a.ID.CompareTo(b.ID));msg.Bytes=fmg.Write();file.Bytes=esd.Write();
        foreach(var path in new[]{Talk,Text})Directory.CreateDirectory(Path.GetDirectoryName(Path.Combine(output,"mod",path))!);
        talk.Write(Path.Combine(output,"mod",Talk));binder.Write(Path.Combine(output,"mod",Text));
        var check=ESD.Read(BND4.Read(Path.Combine(output,"mod",Talk)).Files.Single(f=>f.Name.EndsWith("t615001000.esd")).Bytes).StateGroups[Group];
        foreach(var p in g)if(JsonSerializer.Serialize(check[p.Key],Json)!=JsonSerializer.Serialize(p.Value,Json))throw new InvalidDataException("Preset ESD round-trip mismatch");
        foreach(var state in check.Values)foreach(var c in state.Conditions)if(c.TargetState.HasValue&&!check.ContainsKey(c.TargetState.Value))throw new InvalidDataException("Missing state target");
        File.WriteAllText(Path.Combine(output,"preset-menu-verification.json"),JsonSerializer.Serialize(new{slots=8,fullCharacter=true,states=g.Count,newStates=g.Count-original.Count,texts=texts.Count,roundTrip=true,existingMenusPreserved=true},Json));
        Console.WriteLine($"Eight full-character presets: {g.Count-original.Count} new states; round-trip and existing menus verified");return 0;
    }
}
