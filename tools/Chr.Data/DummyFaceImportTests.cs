using System.Buffers.Binary;
using SoulsFormats;

// Synthetic DDS blocks only. No extracted game data is embedded in these tests.
internal static class DummyFaceImportTests
{
    private static TPF.Texture Texture(string name,byte fill)
    {
        var d=new byte[136]; "DDS "u8.CopyTo(d);
        void U(int offset,uint value)=>BinaryPrimitives.WriteUInt32LittleEndian(d.AsSpan(offset,4),value);
        U(4,124);U(8,0x81007);U(12,4);U(16,4);U(20,8);U(28,1);U(76,32);U(80,4);
        "DXT1"u8.CopyTo(d.AsSpan(84));U(108,0x1000);d.AsSpan(128).Fill(fill);
        return new TPF.Texture(name,0,0,d,TPF.TPFPlatform.PC);
    }
    private static (TPF native,TPF guest) Fixture()
    {
        var native=new TPF();var guest=new TPF();
        for(int i=0;i<17;i++)native.Textures.Add(Texture("Native_"+i,(byte)(i+1)));
        foreach(var (name,i) in DummyFaceImport.Names.Select((n,i)=>(n,i)))guest.Textures.Add(Texture(name,(byte)(i+71)));
        for(int i=15;i<42;i++)guest.Textures.Add(Texture("Unused_"+i,(byte)(i+71)));
        return(native,guest);
    }
    public static int Run()
    {
        int checks=0;
        void Check(bool c,string label){DummyFaceImport.Require(c,label);checks++;}
        void Refuse(Action action,string label){try{action();}catch(InvalidDataException){checks++;return;}throw new Exception("Accepted "+label);}
        var (n,g)=Fixture();var original=n.Textures.Select(DummyFaceImport.Texture).ToArray();
        var m=DummyFaceImport.Merge(n,g); Check(n.Textures.Count==17 && g.Textures.Count==42,"Inputs not extended");
        var decoded=TPF.Read(m.Write());DummyFaceImport.Verify(n,g,decoded);checks+=32;
        Check(original.SequenceEqual(n.Textures.Select(DummyFaceImport.Texture)),"Native input remains unchanged");
        Check(decoded.Textures.Skip(17).Select(t=>t.Name).SequenceEqual(DummyFaceImport.Names),"Selected exact names/order");
        Check(!decoded.Textures.Any(t=>t.Name.StartsWith("Unused_")),"No unrelated ER textures imported");
        foreach(var t in decoded.Textures.Skip(17)){DummyFaceImport.ValidatePlaceholder(t);checks++;}
        void RejectFixture(Action<TPF,TPF> edit,string label){var(freshN,freshG)=Fixture();edit(freshN,freshG);Refuse(()=>DummyFaceImport.Merge(freshN,freshG),label);}
        RejectFixture((a,b)=>a.Textures.RemoveAt(0),"native count");
        RejectFixture((a,b)=>b.Textures.RemoveAt(0),"guest count");
        RejectFixture((a,b)=>b.Textures[0].Name="WrongName","missing name");
        RejectFixture((a,b)=>b.Textures[15].Name=b.Textures[0].Name.ToLowerInvariant(),"case-insensitive guest duplicate");
        RejectFixture((a,b)=>a.Textures[1].Name=a.Textures[0].Name,"native duplicate");
        RejectFixture((a,b)=>a.Textures[0].Name=DummyFaceImport.Names[0],"native collision");
        RejectFixture((a,b)=>b.Textures[0].Bytes[16]=8,"DDS dimensions");
        RejectFixture((a,b)=>b.Textures[0].Bytes[84]=(byte)'X',"DDS FourCC");
        RejectFixture((a,b)=>b.Textures[0].Bytes=new byte[12],"short DDS");
        RejectFixture((a,b)=>b.Textures[0].Mipmaps=2,"mips");
        RejectFixture((a,b)=>b.Textures[0].Format=1,"format");
        RejectFixture((a,b)=>b.Encoding=0,"encoding");
        RejectFixture((a,b)=>a.Flag2=2,"native header");
        var tampered=TPF.Read(m.Write());tampered.Textures[0].Bytes[128]^=1;
        Refuse(()=>DummyFaceImport.Verify(n,g,tampered),"native payload mutation");
        tampered=TPF.Read(m.Write());tampered.Textures[17].Flags1=1;
        Refuse(()=>DummyFaceImport.Verify(n,g,tampered),"import metadata mutation");
        tampered=TPF.Read(m.Write());tampered.Textures.Reverse();
        Refuse(()=>DummyFaceImport.Verify(n,g,tampered),"record reorder");
        var local=Path.GetFullPath("local");
        Refuse(()=>DummyFaceImport.Destination(Path.GetFullPath("dist/refused"),local),"outside local");
        Refuse(()=>DummyFaceImport.Destination(local,local),"local root");
        Refuse(()=>DummyFaceImport.Destination(Path.Combine(local,"../outside"),local),"traversal");
        Console.WriteLine($"DummyFaceImport synthetic checks passed: {checks}");return 0;
    }
}
