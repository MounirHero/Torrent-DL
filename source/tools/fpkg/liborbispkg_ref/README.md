Reference harness: LibOrbisPkg's own PkgBuilder / PkgValidator / PfsReader on .NET 8, to compare pp_pkg_build byte for byte.
    git clone https://github.com/maxton/LibOrbisPkg ; dotnet build -c Release -o out -p:LIBORBISPKG_SRC=<LibOrbisPkg>/LibOrbisPkg
    out/lopref <app_dir> ref.pkg <time> [target=source[:z] ...]       # same tree order as pp_pkg_build (ordinal names)
    out/lopref --validate <pkg> <extract_dir>                         # validator + inner PFS extraction
