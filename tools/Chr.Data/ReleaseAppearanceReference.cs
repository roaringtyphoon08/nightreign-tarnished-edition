using System.Runtime.InteropServices;
using System.Security.Cryptography;
using SoulsFormats;

internal static class ReleaseAppearanceReference
{
    static string Hash(byte[] b)=>Convert.ToHexString(SHA256.HashData(b)).ToLowerInvariant();
    public static int Run(string[] args)
    {
        var game=Path.GetFullPath(args[1]);var er=Path.GetFullPath(args[2]);var defs=Path.GetFullPath(args[3]);var skeleton=Path.GetFullPath(args[4]);var output=Path.GetFullPath(args[5]);
        foreach(var p in new[]{game,er,defs,skeleton,output})DummyFaceImport.NoReparse(p);
        if(Directory.Exists(output)||File.Exists(output)||output.Equals(game,StringComparison.OrdinalIgnoreCase)||output.StartsWith(game+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))throw new IOException("Choose fresh output outside game");
        if(Hash(File.ReadAllBytes(er))!="766521f9508de3a3532df61c45a1c2d93340f1ff7ed8306ab20df761712ca2ab"||Hash(File.ReadAllBytes(skeleton))!="a6cb778338e2387ab944fe923413fd072d59e6bdcd2dfc02328f2e55e2aa87f0")throw new InvalidDataException("Reference source differs");
        NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly,(n,_,_)=>n.StartsWith("oo2core_")?NativeLibrary.Load(Path.Combine(game,n)):IntPtr.Zero);Directory.SetCurrentDirectory(game);
        var reg=SFUtil.DecryptERRegulation(File.ReadAllBytes(er));var pface=PARAM.Read(reg.Files.Single(f=>Path.GetFileName(f.Name.Replace('\\','/'))=="FaceParam.param").Bytes);
        var faceDefinition=Path.Combine(defs,"Defs","FaceParam.xml");DummyFaceImport.NoReparse(faceDefinition);
        if(Hash(File.ReadAllBytes(faceDefinition))!="44728971f1579a30a37f38d870f96114cebc2f4d6580c561b62e03d9d31bee26")throw new InvalidDataException("Face schema differs");
        if(!pface.ApplyParamdefCarefully(PARAMDEF.XmlDeserialize(faceDefinition,true).GetFilteredParamdefForRegulationVersion(ulong.Parse(reg.Version))))throw new InvalidDataException("Face schema differs");
        var row=pface[1000];var face=new byte[288];"FACE"u8.CopyTo(face);BitConverter.GetBytes(4).CopyTo(face,4);BitConverter.GetBytes(288).CopyTo(face,8);
        string[] selectors=["face_partsId","hair_partsId","eye_partsId","eyebrow_partsId","beard_partsId","accessories_partsId","decal_partsId","eyelash_partsId"];
        for(int i=0;i<selectors.Length;i++)BitConverter.GetBytes(Convert.ToInt32(row[selectors[i]].Value)).CopyTo(face,12+4*i);
        void Sequence(int offset,IEnumerable<string> fields){foreach(var field in fields)face[offset++]=Convert.ToByte(row[field].Value);}
        var names=row.Cells.Select(c=>c.Def.InternalName).ToList();
        void Range(int offset,string first,string last)=>Sequence(offset,names.Skip(names.IndexOf(first)).Take(names.IndexOf(last)-names.IndexOf(first)+1));
        Sequence(0x2c,new[]{"age","gender","caricatureGeometry","caricatureTexture"}.Concat(Enumerable.Range(0,61).Select(i=>$"faceGeoData{i:00}")).Concat(Enumerable.Range(0,36).Select(i=>$"faceTexData{i:00}")).Concat(Enumerable.Range(0,26).Select(i=>$"faceGeoAsymData{i:00}")));
        Range(0xac,"chrBodyScaleHead","chrBodyScaleLLeg");Range(0xb3,"skin_color_R","face_lipColor_B");Range(0xd1,"decal_posX","decal_mirror");Range(0xda,"body_hair","body_hairColor_B");Range(0xde,"eyeR_irisColor_R","eyeL_irisDistance");Range(0xf6,"hair_color_R","hair_whiteDensity");Range(0xfc,"beard_color_R","beard_whiteDensity");Range(0x102,"eyebrow_color_R","eyebrow_whiteDensity");Range(0x108,"eyelash_color_R","eyelash_color_B");Range(0x10b,"accessories_color_R","accessories_color_B");
        if(Hash(face)!="376dd4ded50701a4f3cc96fb0f2b05b28dd20a7aa0759fc1350ab21be4b1921d")throw new InvalidDataException("Rebuilt Warrior appearance differs");
        var model=FLVER2.Read(BND4.Read(skeleton).Files.Single(f=>f.Name.Replace('\\','/').EndsWith("/c0000.flver",StringComparison.OrdinalIgnoreCase)).Bytes);
        string[] boneNames=["R_eyeA","L_eyeA","R_eyeB","L_eyeB","Jaw","Lips_Lower"];var bytes=new byte[360];face.CopyTo(bytes,0);
        for(int i=0;i<6;i++)
        {
            var node=model.Nodes[80+i];if(node.Name!=boneNames[i]||node.ParentIndex!=(i==5?84:79))throw new InvalidDataException("Facial hierarchy differs");
            float[] values=[node.Translation.X,node.Translation.Y,node.Translation.Z];
            for(int j=0;j<3;j++){if(!float.IsFinite(values[j]))throw new InvalidDataException("Nonfinite reference");BitConverter.GetBytes(values[j]).CopyTo(bytes,288+i*12+j*4);}
        }
        if(Hash(bytes)!="d077d4d730791992bccfe7919edf7999e2565065577e3ac2b1f8ea6d17a9d6ee")throw new InvalidDataException("Rebuilt appearance reference differs");
        Directory.CreateDirectory(Path.Combine(output,"natives"));File.WriteAllBytes(Path.Combine(output,"natives","appearance-reference.bin"),bytes);
        Console.WriteLine("Generated Warrior and facial rest references from original files: "+Hash(bytes));return 0;
    }
}
