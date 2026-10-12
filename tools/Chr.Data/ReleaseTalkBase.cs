using System.Runtime.InteropServices;
using System.Text.Json;
using SoulsFormats;

internal static class ReleaseTalkBase
{
    static readonly JsonSerializerOptions Json=new(){IncludeFields=true};
    static T Clone<T>(T value)=>JsonSerializer.Deserialize<T>(JsonSerializer.Serialize(value,Json),Json)!;
    static byte[] Int(int n)=>n is >=-64 and <=63?[(byte)(n+64),0xA1]:[0x82,..BitConverter.GetBytes(n),0xA1];
    public static int Run(string[] args)
    {
        var game=Path.GetFullPath(args[1]);var nr=Path.GetFullPath(args[2]);var er=Path.GetFullPath(args[3]);var menu=Path.GetFullPath(args[4]);var output=Path.GetFullPath(args[5]);
        foreach(var p in new[]{game,nr,er,menu,output})DummyFaceImport.NoReparse(p);
        if(Directory.Exists(output)||File.Exists(output)||output.Equals(game,StringComparison.OrdinalIgnoreCase)||output.StartsWith(game+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))throw new IOException("Fresh output outside game required");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly,(name,_,_)=>name.StartsWith("oo2core_")?NativeLibrary.Load(Path.Combine(game,name)):IntPtr.Zero);Directory.SetCurrentDirectory(game);
        var binder=BND4.Read(nr);var f=binder.Files.Single(v=>v.Name.EndsWith("t615001000.esd"));var esd=ESD.Read(f.Bytes);var group=esd.StateGroups[2147483644];
        if(group.Count!=8||group[0].Conditions.Single().TargetState!=2||group[1].EntryCommands.Single().CommandID!=167||group[6].EntryCommands.Single().CommandID!=167)throw new InvalidDataException("Native garb layout differs");
        var choices=ESD.Read(binder.Files.Single(v=>v.Name.EndsWith("t100401000.esd")).Bytes).StateGroups[2147483610];
        var creator=ESD.Read(BND4.Read(er).Files.Single(v=>v.Name.EndsWith("t608001110.esd")).Bytes).StateGroups[2147483613];
        if(!creator[1].EntryCommands.Single(c=>c.CommandBank==1&&c.CommandID==81).Arguments.Single().SequenceEqual(Int(1)))throw new InvalidDataException("Creator mode differs");
        group[0].Conditions.Single().TargetState=100;
        group[100]=Clone(choices[1]);group[100].Conditions.Single().TargetState=101;
        group[101]=Clone(choices[2]);group[101].Conditions.Single().TargetState=102;
        group[101].EntryCommands[0].Arguments[1]=Int(900000100);group[101].EntryCommands[1].Arguments[1]=Int(900000101);
        var leave=Clone(group[101].EntryCommands[1]);leave.Arguments[0]=Int(99);leave.Arguments[1]=Int(20000009);group[101].EntryCommands.Add(leave);
        group[102]=Clone(choices[3]);group[102].Conditions.Single().TargetState=103;
        group[103]=Clone(choices[4]);group[103].Conditions.Single().TargetState=104;
        group[104]=Clone(choices[5]);var one=group[104].Conditions[0];
        if(!one.Evaluator.SequenceEqual(new byte[]{0x57,0x84,0xA6,0x41,0x95,0xA1}))throw new InvalidDataException("Choice expression differs");
        one.TargetState=2;var two=Clone(one);two.Evaluator[3]=0x42;two.TargetState=105;group[104].Conditions.Insert(1,two);group[104].Conditions[^1].TargetState=7;
        group[105]=Clone(creator[1]);group[105].Conditions.Single().TargetState=106;group[106]=Clone(creator[9]);group[106].Conditions.Single().TargetState=7;
        f.Bytes=esd.Write();var folder=Path.Combine(output,"mod","script","talk");Directory.CreateDirectory(folder);binder.Write(Path.Combine(folder,"m10_00_00_00.talkesdbnd.dcx"));
        folder=Path.Combine(output,"mod","msg","engus");Directory.CreateDirectory(folder);File.Copy(menu,Path.Combine(folder,"menu_dlc01.msgbnd.dcx"));
        Console.WriteLine("Created base garb routing from original game scripts");return 0;
    }
}
