using System.Globalization;
using System.Text;
Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
CultureInfo.CurrentCulture=CultureInfo.InvariantCulture;
Console.OutputEncoding=new UTF8Encoding(false);
try {
    return args.Length==0?1:args[0] switch {
        "release-extract" when args.Length==5=>ReleaseExtract.Run(args),
        "release-armor-piece" when args.Length==8=>ReleaseArmorPiece.Run(args),
        "cloth-verbatim" when args.Length==6=>ClothVerbatim.Run(args),
        "add-dummies" when args.Length==5=>AddDummies.Run(args),
        "executor-attachment" when args.Length==5=>ExecutorAttachment.Run(args),
        "repair-weapon-storage" when args.Length==4=>ExecutorAttachment.RepairStorage(args),
        "repair-inactive-attachments" when args.Length==5=>ExecutorAttachment.RepairInactive(args),
        "port-armor" when args.Length==6=>ArmorPrototype.Run(args),
        "release-torso" when args.Length==4=>ReleaseTorso.Run(args),
        "release-ui" when args.Length==5=>ReleaseUi.Run(args),
        "release-materials" when args.Length==7=>ReleaseMaterials.Run(args),
        "release-messages" when args.Length>=8=>ReleaseMessages.Run(args),
        "release-talk-base" when args.Length==6=>ReleaseTalkBase.Run(args),
        "armor-menu-tree" when args.Length==6=>ArmorMenuTree.Run(args),
        "debug-menu" when args.Length==4=>DebugMenu.Run(args),
        "stats-menu" when args.Length==5=>StatsMenu.Run(args),
        "weapon-menu" when args.Length==7=>LoadoutMenu.RunMenu(args),
        "everdark-menu" when args.Length==5=>EverdarkMenu.Run(args),
        "preset-menu" when args.Length==4=>PresetMenu.Run(args),
        "release-regulation" when args.Length==7=>ReleaseRegulation.Run(args),
        "release-morph-inputs" when args.Length==7=>ReleaseMorphInputs.Run(args),
        "release-appearance-reference" when args.Length==6=>ReleaseAppearanceReference.Run(args),
        "hks-patch" when args.Length==7=>HksPatch.Run(args),
        "hks-startup-bridge" when args.Length==3=>HksStartupBridge.Run(args),
        "hks-parry-cleanup" when args.Length==3=>HksParryCleanup.Run(args),
        _=>throw new ArgumentException("Unknown release command or incorrect argument count")
    };
}catch(Exception e){Console.Error.WriteLine(e.Message);return 1;}
