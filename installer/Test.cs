using System;
using System.IO;
using System.Linq;
using System.Reflection;

class InstallerTest {
    static void Check(bool ok) { if (!ok) throw new Exception("Installer check failed"); }
    static void Main(string[] args) {
        var method = Assembly.LoadFile(Path.GetFullPath(args[0])).GetType("Setup").GetMethod("Install",BindingFlags.Static|BindingFlags.NonPublic);
        var checkVersion = method.DeclaringType.GetMethod("SupportsGameVersion",BindingFlags.Static|BindingFlags.NonPublic);
        Func<string,bool> supports = value => (bool)checkVersion.Invoke(null,new object[]{value});
        foreach (string value in new[]{"1.26.50","1.26.50.0","1.26.60","1.26.71.1","1.26.100","1.27.0"})
            Check(supports(value));
        foreach (string value in new[]{"1.26.49.999","1.26.5","1.25.100","1.26","unknown","",null})
            Check(!supports(value));
        Check(method.Module.Assembly.GetManifestResourceNames().OrderBy(x=>x).SequenceEqual(new[]{"DynamicShadows.dll","WINHTTP.dll"}));
        string root = Directory.CreateDirectory(Path.GetFullPath("out/setup-test-" + Guid.NewGuid().ToString("N"))).FullName;
        string backups = root + "/backups", mods = root + "/mods", shadow = mods + "/DynamicShadows.dll", companion = mods + "/CustomBuffers11.dll", loader = root + "/WINHTTP.dll";
        Func<Func<string,bool>,string> run = confirm => (string)method.Invoke(null,new object[]{root,backups,confirm});
        try {
            try { run(s=>true); throw new Exception("Missing game accepted"); }
            catch (TargetInvocationException e) { Check(e.InnerException is IOException); }
            File.WriteAllText(root + "/Minecraft.Windows.exe","mock");
            Check(run(s=>false)==null && !Directory.Exists(mods));
            run(s=>true);
            Check(File.ReadAllBytes(loader).SequenceEqual(File.ReadAllBytes(args[1])));
            Check(File.ReadAllBytes(shadow).SequenceEqual(File.ReadAllBytes(args[2])) && !File.Exists(companion));
            Check(run(s=>{ throw new Exception("Unexpected rewrite"); }).Contains("up to date"));
            File.WriteAllText(mods + "/Other.ini","keep");
            File.WriteAllText(companion,"leave untouched");
            File.WriteAllText(shadow,"old");
            run(s=>true);
            Check(File.ReadAllText(Directory.GetFiles(backups,"DynamicShadows.dll",SearchOption.AllDirectories).Single())=="old");
            Check(File.ReadAllText(companion)=="leave untouched");
            Check(Directory.GetFiles(backups,"CustomBuffers11.dll",SearchOption.AllDirectories).Length==0);
            // The loader was unchanged at review time. Detect a subsequent
            // change before declaring success and restore the old mod.
            File.WriteAllText(shadow,"before verification");
            try {
                run(s=>{ File.WriteAllText(loader,"changed after review"); return true; });
                throw new Exception("Unverified loader accepted");
            } catch (TargetInvocationException e) { Check(e.InnerException is IOException); }
            Check(File.ReadAllText(shadow)=="before verification" && File.ReadAllText(loader)=="changed after review");
            File.WriteAllText(shadow,"rollback");
            File.WriteAllText(loader,"different");
            try {
                run(s=>{File.WriteAllText(loader,"concurrent change");return true;});
                throw new Exception("Concurrent change ignored");
            } catch (TargetInvocationException e) { Check(e.InnerException is IOException); }
            Check(File.ReadAllText(shadow)=="rollback" && File.ReadAllText(loader)=="concurrent change");
            Check(File.ReadAllText(mods+"/Other.ini")=="keep");
            var removal = method.DeclaringType.GetMethod("RemoveMod",BindingFlags.Static|BindingFlags.NonPublic);
            Func<Func<string,bool>,string> remove = confirm => (string)removal.Invoke(null,new object[]{root,backups,confirm});
            Check(remove(s=>false)==null && File.ReadAllText(shadow)=="rollback");
            try {
                remove(s=>{File.WriteAllText(shadow,"newer");return true;});
                throw new Exception("Concurrent mod change ignored");
            } catch (TargetInvocationException e) { Check(e.InnerException is IOException); }
            Check(File.ReadAllText(shadow)=="newer");
            File.WriteAllText(root+"/DynamicShadows.ini","settings");
            Check(remove(s=>s.Contains(@"mods\DynamicShadows.dll")).Contains("was removed"));
            Check(!File.Exists(shadow) && File.ReadAllText(loader)=="concurrent change");
            Check(File.ReadAllText(companion)=="leave untouched" && File.ReadAllText(mods+"/Other.ini")=="keep");
            Check(File.ReadAllText(root+"/DynamicShadows.ini")=="settings");
            Check(Directory.GetFiles(backups,"DynamicShadows.dll",SearchOption.AllDirectories).Any(f=>File.ReadAllText(f)=="newer"));
            Check(remove(s=>{throw new Exception("Unexpected removal");}).Contains("not installed"));
            run(s=>true);
            Check(File.ReadAllBytes(shadow).SequenceEqual(File.ReadAllBytes(args[2])));
            Console.WriteLine("Installer checks passed");
        } finally {
            if (Path.GetDirectoryName(root)==Path.GetFullPath("out") && Path.GetFileName(root).StartsWith("setup-test-"))
                Directory.Delete(root,true);
        }
    }
}
