// Goose compiler — `goose build` (docs/design/packages.md §6): the C the
// compiler wrote, the runtime object and the native modules' response files,
// compiled and linked into an executable by the toolchain of toolchain.h.
// Intermediates live under GOOSE_HOME; the executable lands beside the root
// source unless -o says otherwise.
#pragma once

// The generated target table (src/targets.h, one translation unit of its
// definitions): src/main.cpp includes that table before this header,
// because RuntimeObject names the target in its cache key. A target
// profile, pointed at and read through that pointer.
struct TargetSpec;

namespace goose {

// In main.cpp: the runtime's text hash, the runtime object's C, and a path's directory.
string RuntimeVersion();
string RuntimeObjectSource();
string DirOf(const string &path);

// In main.cpp: the freestanding artifacts of one target, found through
// GOOSE_LIBC_PATH/GOOSE_LIBC_CRT0/GOOSE_LIBC_INCLUDE, the paths this build
// was configured with, or beside the compiler. `target` names the profile
// the artifacts must carry, null for this host's. A found crt0.o or archive
// of a different e_machine is a refusal, not a fallback: `err` then says
// which file and the values. False when anything is missing or wrong.
bool FindGsLibc(string &archive, string &crt0, string &include,
                const TargetSpec *target, string &err);

struct BuildOptions {
    bool debug = false;       // --debug: GS_DEBUG=1, debug information, no C optimization
    bool verbose = false;     // -v: print every command and what it prints
    bool dryrun = false;      // --dry-run: print the commands and run nothing
    bool standalone = false;  // --standalone: no runtime object
    bool shared = false;      // --shared: build a self-contained shared library
    bool freestanding = false;   // --freestanding: static, no libc, libgs_c only
    const TargetSpec *target = nullptr;  // --target: the freestanding target to
                                         // build for; null asks for this host's.
    string exe;               // -o: the executable/library; "" puts it beside the root source
};

inline string AbsolutePath(const string &path) {
    std::error_code ec;
    auto abs = filesystem::absolute(filesystem::path(path), ec);
    return ec ? path : abs.lexically_normal().string();
}

// The directory of the C compiler's own headers (stddef.h, stdarg.h, ...),
// which -nostdinc hides otherwise: what `<cc> -print-file-name=include`
// names. "" when the compiler could not say, or names no such directory.
inline string CompilerIncludeDir(const string &cc) {
    ProcessResult r = RunProcess({ cc, "-print-file-name=include" });
    if (!r.started || r.code != 0) return "";
    string dir;
    for (auto c : r.output)
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') dir += c;
    return PathExists(dir) ? dir : "";
}

// What a freestanding runtime object was built for: the contents of
// libgs_c.a and every header under its include directory. A change to
// either rebuilds the object rather than reusing one built for the old
// library. `target` names whose library, null for this host's. "" when
// the artifacts cannot be found or are not the target's, with that
// reason in `err`.
inline string FreestandingRuntimeHash(string &err, const TargetSpec *target = nullptr) {
    string archive, crt0, include, text, blob;
    if (!FindGsLibc(archive, crt0, include, target, err)) return "";
    if (!LoadFile(archive, text)) return "";
    Append(blob, archive, "\n", text);
    vector<string> headers;
    std::error_code ec;
    for (filesystem::recursive_directory_iterator it(filesystem::path(include), ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code fec;
        if (it->is_regular_file(fec) && it->path().extension() == ".h")
            headers.push_back(it->path().string());
    }
    std::sort(headers.begin(), headers.end());
    for (auto &h : headers) {
        if (!LoadFile(h, text)) return "";
        Append(blob, h, "\n", text);
    }
    return Hex8(blob);
}

// GOOSE_HOME/build/prog/<stem>-<hash of the root's absolute path>/: where a
// program's C, objects and logs go.
inline string ProgramBuildDir(const string &rootfile) {
    auto abs = AbsolutePath(rootfile);
    #ifdef _WIN32
        for (auto &c : abs) c = (char)tolower((unsigned char)c);   // One directory per file, however spelled.
    #endif
    return cat(GooseHome(), "/build/prog/", PathStem(rootfile), "-", Hex8(abs));
}

// Runs the toolchain's commands, printing them as -v and --dry-run ask, and
// a failed one with what it printed.
struct Builder {
    const Toolchain &tc;
    const BuildOptions &opts;
    FILE *msgs;

    // The target of the freestanding build: --target as carried by opts.
    // The driver always resolves one before building (main.cpp's gate),
    // so the fallback is the table's flat target - the profile of the
    // program flags every caller used before --target existed.
    const TargetSpec *FsTarget() const {
        return opts.target ? opts.target : FindTargetSpec(GS_FLAT_TARGET);
    }

    // The compile flags of both styles: optimization, or debug information
    // and none of it, then the toolchain's own cflags. Defines go into the C
    // itself (main.cpp), never here.
    // The freestanding flags are the target's program set
    // (src/targets.json: program_cflags) - what a program linked with
    // libgs_c and no CRT, libc or libgcc must be compiled with, the
    // per-arch additions (-fcf-protection=none on x86-64,
    // -mno-outline-atomics on aarch64) included. The toolchain's own
    // cflags do not apply there: they are the hosted profile's.
    vector<string> CFlags() const {
        if (opts.freestanding) {
            vector<string> f;
            for (auto p = FsTarget()->program_cflags; *p; ++p) f.push_back(*p);
            f.push_back(opts.debug ? "-O0" : "-O2");
            if (opts.debug) f.push_back("-g");
            return f;
        }
        vector<string> f;
        if (tc.style == "msvc") {
            f = { "/nologo" };
            if (opts.debug) f.push_back("/Od"), f.push_back("/Zi");
            else f.push_back("/O2");
        } else if (opts.debug) {
            f = { "-O0", "-g" };
        } else {
            f = { "-O2" };
        }
        for (auto &c : tc.cflags) f.push_back(c);
        return f;
    }

    // The system libraries a program links beyond the C library, in the cc
    // style: none on Windows, where they live in the C runtime, and none in
    // the freestanding profile, which links libgs_c.a alone.
    vector<string> SystemLibs() const {
        if (opts.freestanding) return {};
        #ifdef _WIN32
            return {};
        #else
            if (tc.style == "msvc") return {};
            vector<string> libs = { "-lm", "-pthread" };
            #ifdef __linux__
                // dlopen, for the runtime's dynamic externs: in libdl before
                // glibc 2.34, and in libc since, where the archive left
                // behind is empty.
                libs.push_back("-ldl");
            #endif
            return libs;
        #endif
    }

    // Adds the freestanding profile's headers to `argv`: -nostdinc, the
    // internal include directory of the selected compiler, then libgs_c's
    // own POSIX headers, of the target this build is for. Also names the
    // crt0 and the archive a link takes, when the caller asks for them.
    // False, after saying why, when the library is not where FindGsLibc
    // looks, is not of the target's architecture, or the compiler cannot
    // name its include directory.
    bool FreestandingIncludes(vector<string> &argv, string *crt0 = nullptr,
                              string *archive = nullptr) const {
        string a, c, include, err;
        if (!FindGsLibc(a, c, include, opts.target, err)) {
            ProgressPrint(cat("cannot build the freestanding profile: ",
                              err.empty() ? "no libgs_c for this host" : err, "\n"));
            return false;
        }
        auto internal = CompilerIncludeDir(tc.cc);
        if (internal.empty()) {
            ProgressPrint(cat("cannot find the internal include directory of ", tc.cc, "\n"));
            return false;
        }
        argv.push_back("-nostdinc");
        argv.push_back("-isystem");
        argv.push_back(internal);
        argv.push_back("-isystem");
        argv.push_back(include);
        if (crt0) *crt0 = c;
        if (archive) *archive = a;
        return true;
    }

    // Runs `argv`, `what` being what it does ("compiling the runtime"), with
    // its output kept in `logfile`. False when it failed, after saying so.
    bool Run(const vector<string> &argv, const string &what, const string &logfile) const {
        if (opts.dryrun || opts.verbose) fprintf(msgs, "%s\n", CommandLineText(argv).c_str());
        if (opts.dryrun) return true;
        fflush(msgs);
        ProcessResult r;
        {
            ProgressStep step(what);
            r = RunProcess(argv, "", opts.verbose);
        }
        if (!logfile.empty()) WriteFileMakingDirs(logfile, r.output);
        if (r.started && r.code == 0) return true;
        auto msg = cat(what, " failed", r.started ? cat(" (exit ", r.code, ")") : string(), ":\n    ",
                       CommandLineText(argv), "\n");
        if (!opts.verbose) msg += r.output;
        if (!logfile.empty())
            Append(msg, msg.back() == '\n' ? "" : "\n", "(the output is in ", logfile, ")");
        ProgressPrint(msg);
        return false;
    }

    // A system library by name, as the style's linker takes it.
    string LibFlag(const string &lib) const {
        return tc.style == "msvc" ? cat(lib, ".lib") : cat("-l", lib);
    }

    // Compiles the C file `src` to the object `obj`, with `extra` flags
    // (a package's includes and defines) after the usual ones.
    bool CompileObject(const string &src, const string &obj, const string &what,
                       const string &logfile, const vector<string> &extra = {}) const {
        vector<string> argv = { tc.cc };
        for (auto &f : CFlags()) argv.push_back(f);
        if (opts.freestanding && !FreestandingIncludes(argv)) return false;
        for (auto &f : extra) argv.push_back(f);
        if (tc.style == "msvc") {
            argv.push_back("/c");
            argv.push_back(src);
            argv.push_back(cat("/Fo:", obj));
            if (opts.debug) argv.push_back(cat("/Fd:", obj, ".pdb"));
        } else {
            argv.push_back("-c");
            argv.push_back(src);
            argv.push_back("-o");
            argv.push_back(obj);
        }
        return Run(argv, what, logfile);
    }

    // Links `objects` and the system libraries `libs` (LibFlag spellings)
    // into the shared library `out`, with `builddir` taking the
    // intermediates: a package's JIT library.
    bool LinkShared(const vector<string> &objects, const vector<string> &libs, const string &out,
                    const string &builddir, const string &logfile, const string &what) const {
        vector<string> argv = { tc.cc };
        if (tc.style == "msvc") {
            argv.push_back("/nologo");
            argv.push_back("/LD");
            argv.push_back(cat("/Fe:", out));
            argv.push_back(cat("/Fo:", builddir, "/"));
            for (auto &o : objects) argv.push_back(o);
            for (auto &l : libs) argv.push_back(l);
        } else {
            argv.push_back("-shared");
            for (auto &o : objects) argv.push_back(o);
            argv.push_back("-o");
            argv.push_back(out);
            for (auto &l : libs) argv.push_back(l);
            for (auto &l : SystemLibs()) argv.push_back(l);
        }
        return Run(argv, what, logfile);
    }

    // Compiles `src` and links it with `objects` and the response files
    // `rsps` into `exe`, with `builddir` taking the intermediates: an
    // executable, or with --shared a shared library, whose C holds the
    // runtime (a shared build is standalone) and whose package objects are
    // position independent already (native.h).
    bool Link(const string &src, const vector<string> &objects, const vector<string> &rsps,
              const string &exe, const string &builddir, const string &logfile) const {
        vector<string> argv = { tc.cc };
        for (auto &f : CFlags()) argv.push_back(f);
        if (opts.freestanding) {
            // No CRT, libc or libgcc: crt0.o starts the program at _start,
            // libgs_c.a serves it, and --gc-sections drops what it never
            // reaches. `-static -no-pie` make a fixed-address executable
            // with no interpreter and no NEEDED entry; the set is the
            // target's program_link_flags (src/targets.json).
            string crt0, archive;
            if (!FreestandingIncludes(argv, &crt0, &archive)) return false;
            for (auto p = FsTarget()->program_link_flags; *p; ++p)
                argv.push_back(*p);
            argv.push_back(src);
            for (auto &o : objects) argv.push_back(o);
            argv.push_back(crt0);
            argv.push_back(archive);
            argv.push_back("-o");
            argv.push_back(exe);
            for (auto &r : rsps) argv.push_back(cat("@", r));
            return Run(argv, cat("building ", exe), logfile);
        }
        if (tc.style == "msvc") {
            if (opts.shared) argv.push_back("/LD");
            else argv.push_back("/F67108864");
            argv.push_back(cat("/Fe:", exe));
            argv.push_back(cat("/Fo:", builddir, "/"));
            if (opts.debug) argv.push_back(cat("/Fd:", builddir, "/", PathStem(exe), ".pdb"));
            argv.push_back(src);
            for (auto &o : objects) argv.push_back(o);
            for (auto &r : rsps) argv.push_back(cat("@", r));
        } else {
            if (opts.shared) {
                // Not on Windows, where clang rejects the flag for its
                // target (the code is position independent regardless).
                #ifndef _WIN32
                    argv.push_back("-fPIC");
                #endif
                argv.push_back("-shared");
            } else {
                #ifdef _WIN32
                    auto r = opts.dryrun ? ProcessResult {} : RunProcess({ tc.cc, "-dumpmachine" });
                    argv.push_back(r.output.find("msvc") != string::npos
                                       ? "-Wl,/STACK:67108864"
                                       : "-Wl,--stack,67108864");
                #elif defined(__APPLE__)
                    argv.push_back("-Wl,-stack_size,0x4000000");
                #endif
            }
            argv.push_back(src);
            for (auto &o : objects) argv.push_back(o);
            argv.push_back("-o");
            argv.push_back(exe);
            for (auto &r : rsps) argv.push_back(cat("@", r));
            for (auto &l : SystemLibs()) argv.push_back(l);
        }
        return Run(argv, cat("building ", exe), logfile);
    }
};

// The runtime object for this toolchain and configuration, compiled from
// `goose --emit-runtime`'s C on first use: GOOSE_HOME/build/runtime/<runtime
// hash>/<toolchain id>-<config>/goose_runtime.o. "" when it could not be
// built, after the builder said why.
inline string RuntimeObject(const Builder &b) {
    auto config = cat(b.tc.id, "-", b.opts.debug ? "debug" : "release");
    if (b.opts.freestanding) {
        // The profile, the target and the library it links make a
        // different object: one compiled with the freestanding flags and
        // against that target's libgs_c headers. The target's name is in
        // the key, so two targets never share an object whatever their
        // contents, and the library's contents are in it too: a rebuilt
        // archive or an edited header is never paired with an object
        // built for the old one.
        string err;
        auto hash = FreestandingRuntimeHash(err, b.opts.target);
        if (hash.empty()) {
            ProgressPrint(cat("cannot hash the freestanding library: ",
                              err.empty() ? "libgs_c.a and its headers are unreadable" : err, "\n"));
            return "";
        }
        config += cat("-", b.opts.target ? b.opts.target->name : "host", "-fs", hash);
    }
    auto dir = cat(GooseHome(), "/build/runtime/", RuntimeVersion(), "/", config);
    auto obj = cat(dir, "/goose_runtime.", b.tc.style == "msvc" ? "obj" : "o");
    if (PathExists(obj) && !b.opts.dryrun) return obj;
    auto src = cat(dir, "/goose_runtime.c");
    auto log = cat(dir, "/cc.log");
    if (b.opts.dryrun) {
        b.CompileObject(src, obj, "compiling the runtime", log);
        return obj;
    }
    std::error_code ec;
    filesystem::create_directories(filesystem::path(dir), ec);
    if (ec) throw CompileError { cat("cannot create ", dir, ": ", ec.message()) };
    // Every first build shares these paths. Wait before writing the source
    // or invoking the compiler, then recheck what the previous builder left.
    FileLock lock(cat(dir, "/build.lock"), "waiting for another goose compiling the runtime");
    if (PathExists(obj)) return obj;
    ProgressStep step(cat("compiling the runtime for ", b.tc.desc), true);
    if (!WriteFileMakingDirs(src, RuntimeObjectSource()))
        throw CompileError { cat("cannot write ", src) };
    // A failed or interrupted compiler may leave a partial object. Only a
    // successful compile publishes the name readers use, by atomic rename.
    auto tmp = cat(dir, "/goose_runtime.tmp.", b.tc.style == "msvc" ? "obj" : "o");
    filesystem::remove(filesystem::path(tmp), ec);
    if (ec) throw CompileError { cat("cannot remove ", tmp, ": ", ec.message()) };
    if (!b.CompileObject(src, tmp, "compiling the runtime", log)) return "";
    ec = RenamePath(tmp, obj);
    if (ec) throw CompileError { cat("cannot publish ", obj, ": ", ec.message()) };
    return obj;
}

// What `goose build` does once the compiler has written the program's C to
// `cfile` in `builddir`: finds the runtime object for the toolchain `tc`,
// which built the native parts whose response files are `nativersps`
// (native.h and builtin.h, found by the caller) in link order, a package's
// before the packages it requires and the program's own C first of all, and
// links the executable, or with --shared the shared library (lib<stem>.so,
// lib<stem>.dylib or <stem>.dll), named by -o, the program's sidecar
// (`output`) or the root file. The exit code.
inline int BuildExecutable(const string &rootfile, const string &cfile, const string &builddir,
                           const Toolchain &tc, const BuildOptions &opts, FILE *msgs,
                           const vector<string> &nativersps, const string &output) {
    if (opts.freestanding && !nativersps.empty()) {
        fprintf(msgs, "freestanding cannot link a native package\n");
        return 1;
    }
    Builder b { tc, opts, msgs };
    vector<string> objects;
    if (!opts.standalone) {
        auto obj = RuntimeObject(b);
        if (obj.empty()) return 1;
        objects.push_back(obj);
    }
    auto exe = opts.exe;
    if (exe.empty()) {
        auto stem = output.empty() ? PathStem(rootfile) : output;
        if (opts.shared) {
            #ifdef _WIN32
                exe = cat(DirOf(rootfile), stem, ".dll");
            #elif defined(__APPLE__)
                exe = cat(DirOf(rootfile), "lib", stem, ".dylib");
            #else
                exe = cat(DirOf(rootfile), "lib", stem, ".so");
            #endif
        } else {
            exe = cat(DirOf(rootfile), stem);
            #ifdef _WIN32
                if (exe.size() < 4 || exe.compare(exe.size() - 4, 4, ".exe") != 0) exe += ".exe";
            #endif
        }
    }
    if (!opts.dryrun) {
        std::error_code ec;
        auto exedirpath = filesystem::path(exe).parent_path();
        if (!exedirpath.empty()) filesystem::create_directories(exedirpath, ec);
    }
    if (!b.Link(cfile, objects, nativersps, exe, builddir, cat(builddir, "/cc.log"))) return 1;
    if (!opts.dryrun) fprintf(msgs, "built %s\n", exe.c_str());
    return 0;
}

}  // namespace goose
