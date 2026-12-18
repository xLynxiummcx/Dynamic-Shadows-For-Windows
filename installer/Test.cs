using System;
using System.IO;
using System.Linq;
using System.Reflection;

class InstallerTest {
    static void Check(bool ok) { if (!ok) throw new Exception("Installer check failed"); }
    static void Main(string[] args) {
        var method = Assembly.LoadFile(Path.GetFullPath(args[0])).GetType("Setup").GetMethod("Install",BindingFlags.Static|BindingFlags.NonPublic);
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
            File.WriteAllText(shadow,"rollback");
            File.WriteAllText(loader,"different");
            try {
                run(s=>{File.WriteAllText(loader,"concurrent change");return true;});
                throw new Exception("Concurrent change ignored");
            } catch (TargetInvocationException e) { Check(e.InnerException is IOException); }
            Check(File.ReadAllText(shadow)=="rollback" && File.ReadAllText(loader)=="concurrent change");
            Check(File.ReadAllText(mods+"/Other.ini")=="keep");
            Console.WriteLine("Installer checks passed");
        } finally {
            if (Path.GetDirectoryName(root)==Path.GetFullPath("out") && Path.GetFileName(root).StartsWith("setup-test-"))
                Directory.Delete(root,true);
        }
    }
}
