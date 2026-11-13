using System; using System.IO; using System.Linq;
using LibOrbisPkg.PFS; using LibOrbisPkg.PKG; using LibOrbisPkg.SFO;
class P {
  static void Scan(FSDir d, string fs) {
    var names = Directory.EnumerateFileSystemEntries(fs).Select(Path.GetFileName).ToList();
    names.Sort(StringComparer.Ordinal);
    foreach (var n in names) {
      var p = Path.Combine(fs, n);
      if (Directory.Exists(p)) { var k = new FSDir { name = n, Parent = d }; d.Dirs.Add(k); Scan(k, p); }
      else if (File.Exists(p)) d.Files.Add(new FSFile(p) { name = n, Parent = d });
    }
  }
  static int Main(string[] a) {
    if (a.Length > 0 && a[0] == "--validate") {   // LibOrbisPkg's own validator + extraction of the inner PFS
      Pkg pkg; int bad = 0;
      using (var f = File.OpenRead(a[1])) {
        pkg = new PkgReader(f).ReadPkg();
        foreach (var v in new PkgValidator(pkg).Validations(f)) {
          var r = v.Validate();
          if (r == PkgValidator.ValidationResult.Fail) bad++;
          Console.WriteLine($"[{r}] {v.Type} {v.Name} @0x{v.Location:X}");
        }
      }
      var ekpfs = LibOrbisPkg.Util.Crypto.ComputeKeys(pkg.Header.content_id, new string('0', 32), 1);
      var mmf = System.IO.MemoryMappedFiles.MemoryMappedFile.CreateFromFile(a[1], FileMode.Open, null, 0, System.IO.MemoryMappedFiles.MemoryMappedFileAccess.Read);
      using (var acc = mmf.CreateViewAccessor((long)pkg.Header.pfs_image_offset, (long)pkg.Header.pfs_image_size, System.IO.MemoryMappedFiles.MemoryMappedFileAccess.Read)) {
        var outer = new PfsReader(acc, pkg.Header.pfs_flags, ekpfs);
        var inner = new PfsReader(new PFSCReader(outer.GetFile("pfs_image.dat").GetView()));
        var buf = new byte[0x10000];
        foreach (var f in inner.GetAllFiles()) {
          var path = Path.Combine(a[2], f.FullName.Substring(1));
          Directory.CreateDirectory(Path.GetDirectoryName(path));
          var view = f.GetView(); long pos = 0, size = f.size;
          using (var o = File.Create(path)) while (size > 0) { int n = (int)Math.Min(size, buf.Length); view.Read(pos, buf, 0, n); o.Write(buf, 0, n); pos += n; size -= n; }
          Console.WriteLine($"file {f.FullName} {f.size}");
        }
      }
      return bad;
    }
    var root = new FSDir(); Scan(root, a[0]);
    for (int i = 3; i < a.Length; i++) {
      var eq = a[i].IndexOf('='); var tgt = a[i].Substring(0, eq); var src = a[i].Substring(eq + 1);
      if (src.EndsWith(":z")) src = src.Substring(0, src.Length - 2);
      var parts = tgt.Split('/'); var d = root;
      for (int j = 0; j < parts.Length - 1; j++) {
        var k = d.Dirs.FirstOrDefault(x => x.name == parts[j]);
        if (k == null) { k = new FSDir { name = parts[j], Parent = d }; d.Dirs.Add(k); }
        d = k;
      }
      var fn = parts[parts.Length - 1]; var ex = d.Files.FindIndex(x => x.name == fn);
      var nf = new FSFile(src) { name = fn, Parent = d };
      if (ex >= 0) d.Files[ex] = nf; else d.Files.Add(nf);
    }
    ParamSfo sfo; using (var s = File.OpenRead(Path.Combine(a[0], "sce_sys/param.sfo"))) sfo = ParamSfo.FromStream(s);
    long t = long.Parse(a[2]); var ts = new DateTime(1970, 1, 1).AddSeconds(t);
    var props = new PkgProperties {
      ContentId = sfo["CONTENT_ID"].ToString(), Passcode = new string('0', 32), VolumeType = LibOrbisPkg.GP4.VolumeType.pkg_ps4_app,
      TimeStamp = ts, CreationDate = ts, UseCreationTime = false, EntitlementKey = null, RootDir = root };
    using (var fs = File.Create(a[1])) new PkgBuilder(props).Write(fs, s => { });
    return 0;
  }
}
