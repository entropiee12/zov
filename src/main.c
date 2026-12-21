#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#include "driver.h"
#include "analysis.h"
#include "zov_version.h"
#include "cimport.h"
#include "../pkg/pkg.h"
#include "../pkg/cli.h"
#include "../pkg/init.h"
#include "parser.h"
#include "modules.h"
#include "diag.h"
#include "sema.h"
#include "borrow.h"
#include "codegen.h"
#include "platform.h"
#include "native_elf.h"
#include "native_macho.h"
#include "native_coff.h"

#ifndef _WIN32
#include <sys/wait.h>
#endif
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#ifdef _WIN32
#define ZOV_DEFAULT_OUT "a.exe"
#define ZOV_EXE_SUFFIX ".exe"
#define ZOV_SHQ "\""
#else
#define ZOV_DEFAULT_OUT "a.out"
#define ZOV_EXE_SUFFIX ""
#define ZOV_SHQ "'"
#endif

#ifndef ZOV_BOOTSTRAP
static int dispatch_pkg(int argc, char **argv)
{
    /* Only an explicit compiler override delegates package initialization. */
    if (!getenv("ZOVC") && !(argc >= 2 && !strcmp(argv[1], "init"))) {
        char self[4096];
        char resolved[4096];
        const char *exe = argv[0];
        ssize_t n = zov_executable_path(self, sizeof(self));
        if (n > 0)
            exe = self;
        if (zov_realpath(exe, resolved))exe = resolved;
        zov_setenv("ZOVC", exe);
    }
    int local_lock_rc = pkg_native_fetch_lock(argc, argv);
    if (local_lock_rc >= 0)return local_lock_rc;
    fprintf(stderr, "zov pkg: unknown command '%s'\n", argv[1]);
    return 2;
}

static int dispatch_tool(char **argv, const char *tool_name)
{
#ifdef _WIN32
    char tool[64];
    snprintf(tool, sizeof(tool), "%s.exe", tool_name);
#else
    const char *tool = tool_name;
#endif
    argv[0] = (char *)tool;
    int status = zov_run_argv(tool, argv);
    if (status == 127)
        fprintf(stderr, "zov: cannot find %s; install it and add its bin directory to PATH\n",
                tool_name);
    else if (status < 0)
        fprintf(stderr, "zov: could not start %s\n", tool_name);
    return status < 0 ? 1 : status;
}

static int dispatch_doc(char **argv)
{
    return dispatch_tool(argv, "zovdoc");
}

static int dispatch_fmt(char **argv)
{
    return dispatch_tool(argv, "zovfmt");
}

static int dispatch_lint(char **argv)
{
    return dispatch_tool(argv, "zovlint");
}
#endif

static char *read_file(const char *path, size_t *length)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        failure("cannot open '%s'", path);
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        failure("cannot seek '%s'", path);
        fclose(f);
        return NULL;
    }
    long n = ftell(f);
    if (n < 0) {
        failure("cannot stat '%s'", path);
        fclose(f);
        return NULL;
    }
    rewind(f);
    char *buf = malloc((size_t)n + 1);
    if (!buf) {
        failure("out of memory");
        fclose(f);
        return NULL;
    }
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) {
        failure("short read on '%s'", path);
        free(buf);
        fclose(f);
        return NULL;
    }
    buf[n] = '\0';
    if (length)
        *length = (size_t)n;
    fclose(f);
    return buf;
}

/* ---- workspace subcommands ---- */

typedef struct CliPkg {
    char name[128];
    char path[512];
} CliPkg;

static void copy_clamped(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap)
        n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static int parse_cli_pkg(const char *arg, CliPkg *out)
{
    const char *eq = strchr(arg, '=');
    if (!eq)
        return 0;
    size_t n = (size_t)(eq - arg);
    if (n >= sizeof(out->name))
        return 0;
    memcpy(out->name, arg, n);
    out->name[n] = '\0';
    copy_clamped(out->path, sizeof(out->path), eq + 1);
    return 1;
}

static void parse_ver(const char *s, int *maj, int *min, int *pat)
{
    *maj = *min = *pat = 0;
    if (!s)return;
    *maj = atoi(s);
    const char *d1 = strchr(s, '.');
    if (d1) {
        *min = atoi(d1 + 1);
        const char *d2 = strchr(d1 + 1, '.');
        if (d2)
            *pat = atoi(d2 + 1);
    }
}

static int semver_ge(const char *cur, const char *req)
{
    int cmaj, cmin, cpat;
    int rmaj, rmin, rpat;
    parse_ver(cur, &cmaj, &cmin, &cpat);
    parse_ver(req, &rmaj, &rmin, &rpat);
    if (cmaj != rmaj)return cmaj > rmaj;
    if (cmin != rmin)return cmin > rmin;
    return cpat >= rpat;
}

static void check_edition(const char *ed)
{
    if (ed && ed[0]) {
        if (strcmp(ed, "2026") != 0) {
            diag_fatal_global("E0903", "unsupported edition '%s'; supported editions: 2026", ed);
        }
    }
}

static int cmd_project(const char *dir, int release, int test_mode,
                       int run_argc, char *const *run_argv, int check_only,
                       const char *cli_edition,
                       CliPkg *cli_pkgs, size_t cli_pkgs_len);

static void mkdirs(char *path)
{
    for (char *p = path + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            zov_mkdir(path, 0755);
            *p = '/';
        }
    }
    zov_mkdir(path, 0755);
}

/* Execute with an argv vector so program arguments remain literal. */
static int run_program(const char *path, int argc, char *const *argv)
{
    char **args = calloc((size_t)argc + 2, sizeof(*args));
    if (!args) {
        fprintf(stderr, "zovc: cannot allocate program arguments\n");
        return 1;
    }
    args[0] = (char *)path;
    for (int i = 0; i < argc; ++i)args[i + 1] = argv[i];
    int status = zov_run_argv(path, args);
    free(args);
    return status < 0 ? 1 : status;
}

/* build (and optionally run) a zov.toml project */
static int cmd_project(const char *dir, int release, int test_mode,
                       int run_argc, char *const *run_argv, int check_only,
                       const char *cli_edition,
                       CliPkg *cli_pkgs, size_t cli_pkgs_len)
{
    char toml[600];
    snprintf(toml, sizeof(toml), "%s/zov.toml", dir);
    Pkg pkg;
    PkgError pkg_error;
    if (pkg_load(&pkg, toml, &pkg_error) != 0) {
        if (pkg_error.line > 0)
            fprintf(stderr, "zovc: manifest error: %s:%zu: %s\n",
                    toml, pkg_error.line, pkg_error.message);
        else
            fprintf(stderr, "zovc: manifest error: %s\n",
                    pkg_error.message[0] ? pkg_error.message : toml);
        return 1;
    }

    const char *ed = (cli_edition && cli_edition[0]) ? cli_edition : pkg.edition;
    check_edition(ed);

    if (pkg.min_zovc[0]) {
        if (!semver_ge(ZOV_VERSION_STRING, pkg.min_zovc)) {
            fprintf(stderr, "zovc: manifest error: package requires zovc >= %s, "
                    "but active compiler is %s; please update zovc or "
                    "run 'zov pkg toolchain'\n", pkg.min_zovc,
                    ZOV_VERSION_STRING);
            pkg_free(&pkg);
            return 1;
        }
    }

    for (size_t i = 0; i < cli_pkgs_len; i++) {
        PkgDep *existing = pkg_find_dep(&pkg, cli_pkgs[i].name);
        if (existing) {
            snprintf(existing->path, sizeof(existing->path), "%s", cli_pkgs[i].path);
            existing->source_type = PKG_DEP_SOURCE_PATH;
        } else {
            PkgDep d;
            memset(&d, 0, sizeof(d));
            snprintf(d.name, sizeof(d.name), "%s", cli_pkgs[i].name);
            d.source_type = PKG_DEP_SOURCE_PATH;
            snprintf(d.path, sizeof(d.path), "%s", cli_pkgs[i].path);
            da_push(&pkg.deps, d);
        }
    }

#ifndef ZOV_BOOTSTRAP
    /* Use only the existing lock and cache. Explicit --pkg mappings take
     * precedence and do not require a fetched package or a manifest. */
    size_t omit_cap = cli_pkgs_len + pkg.deps.len, omit_count = 0;
    const char **omit = omit_cap ? calloc(omit_cap, sizeof(*omit)) : NULL;
    char (*omit_names)[sizeof(pkg.deps.items[0].name)] =
        omit_cap ? calloc(omit_cap, sizeof(*omit_names)) : NULL;
    if (omit_cap && (!omit || !omit_names)) {
        fprintf(stderr, "zovc: out of memory\n");
        free(omit);
        free(omit_names);
        pkg_free(&pkg);
        return 1;
    }
    for (size_t i = 0; i < cli_pkgs_len; ++i) {
        snprintf(omit_names[omit_count], sizeof(*omit_names), "%s", cli_pkgs[i].name);
        omit[omit_count] = omit_names[omit_count];
        omit_count++;
    }
    /* Compiler mappings also accept standalone files and absolute paths.
     * These need no package manifest and retain their existing behavior. */
    for (size_t i = 0; i < pkg.deps.len; ++i) {
        const PkgDep *dep = &pkg.deps.items[i];
        if (dep->source_type != PKG_DEP_SOURCE_PATH)continue;
        char child_manifest[1024];
        int n = snprintf(child_manifest, sizeof(child_manifest), "%s/%s/zov.toml",
                         pkg.dir, dep->path);
        if (zov_path_is_absolute(dep->path) || n < 0
            || (size_t)n >= sizeof(child_manifest) || access(child_manifest, F_OK) != 0) {
            snprintf(omit_names[omit_count], sizeof(*omit_names), "%s", dep->name);
            omit[omit_count] = omit_names[omit_count];
            omit_count++;
        }
    }
    PkgLock cached = {0};
    int cached_rc = pkg_native_resolve_cached(toml, omit, omit_count,
                                              &cached, &pkg_error);
    if (cached_rc < 0) {
        fprintf(stderr, "zovc: error: %s\n", pkg_error.message);
        free(omit);
        free(omit_names);
        pkg_free(&pkg);
        return 1;
    }
    if (cached_rc == 0) {
        for (size_t i = 0; i < cached.packages.len; ++i) {
            PkgLockEntry *entry = &cached.packages.items[i];
            size_t j;
            for (j = 0; j < omit_count; ++j)
                if (!strcmp(omit[j], entry->name))break;
            if (j < omit_count)continue;
            PkgDep *dep = pkg_find_dep(&pkg, entry->name);
            if (!dep) {
                PkgDep added = {0};
                snprintf(added.name, sizeof(added.name), "%s", entry->name);
                da_push(&pkg.deps, added);
                dep = &pkg.deps.items[pkg.deps.len - 1];
            }
            if (strlen(entry->resolved_dir) >= sizeof(dep->path)) {
                fprintf(stderr, "zovc: error: package path is too long for '%s'\n",
                        entry->name);
                free(omit);
                free(omit_names);
                pkg_lock_free(&cached);
                pkg_free(&pkg);
                return 1;
            }
            strcpy(dep->path, entry->resolved_dir);
            dep->source_type = PKG_DEP_SOURCE_PATH;
        }
        pkg_lock_free(&cached);
    }
    free(omit);
    free(omit_names);
#endif

    for (size_t i = 0; i < pkg.deps.len; i++) {
        PkgDep *d = &pkg.deps.items[i];
        if (d->path[0] != '\0')
            continue;
        if (d->source_type == PKG_DEP_SOURCE_GIT
            || d->source_type == PKG_DEP_SOURCE_URL) {
            fprintf(stderr, "zovc: error: dependency '%s' has no cached lock pin. "
                    "Run 'zov pkg fetch' or map it locally with --pkg\n", d->name);
            pkg_free(&pkg);
            return 1;
        }
    }

    for (size_t i = 0; i < pkg.include_dirs.len; i++)
        cimport_add_include_dir(pkg.include_dirs.items[i]);
    char entry[1024];
    snprintf(entry, sizeof(entry), "%s/%s", pkg.dir, pkg.entry);
    char *src = read_file(entry, NULL);
    if (!src) {
        fprintf(stderr, "zovc: cannot open entry '%s'\n", entry);
        pkg_free(&pkg);
        return 1;
    }
    Program prog = {0};
    prog.freestanding = pkg.freestanding;
    prog.debug = !release;
    parse_program(src, entry, &prog);
    modules_load(&prog, entry, &pkg);
    sema_check(&prog, test_mode);
    borrow_check(&prog);
    if (check_only) {
        /* frontend only: no codegen, no lock, no target dir writes */
        free(src);
        pkg_free(&pkg);
        return 0;
    }
    char target[600];
    snprintf(target, sizeof(target), "%s/target", pkg.dir);
    mkdirs(target);
    char out[900];
    if (test_mode)
        snprintf(out, sizeof(out), "%s/%s_tests%s", target, pkg.name,
                 ZOV_EXE_SUFFIX);
    else if (pkg.freestanding)
        /* kernel objects link via the platform's own linker scripts */
        snprintf(out, sizeof(out), "%s/%s.o", target, pkg.name);
    else
        snprintf(out, sizeof(out), "%s/%s%s", target, pkg.name,
                 ZOV_EXE_SUFFIX);
    char std_include[1024];
    if (modules_std_root(std_include, sizeof(std_include)))
        da_push(&pkg.include_dirs, strdup(std_include));
    char *c_src = codegen_generate_mode(&prog, test_mode);
    int rc = driver_compile_ex(c_src, out, 0, release, pkg.links.items,
                               pkg.links.len, pkg.include_dirs.items,
                               pkg.include_dirs.len, pkg.freestanding);
    free(c_src);
    free(src);
    if (rc != 0) {
        pkg_free(&pkg);
        return rc;
    }
    if (test_mode) {
        int st = run_program(out, 0, NULL);
        pkg_free(&pkg);
        return st;
    }
    printf("built %s\n", out);
    if (run_argv != NULL) {
        int st = run_program(out, run_argc, run_argv);
        pkg_free(&pkg);
        return st;
    }
    pkg_free(&pkg);
    return 0;
}

static void usage(const char *prog)
{
    fprintf(stderr,
            "usage: %s [options] file.zov\n"
            "options:\n"
            "  --backend=native  experimental Linux / macOS / Windows native backend\n"
            "  --emit-obj   write an ELF, Mach-O, or PE/COFF object\n"
            "  --native-opt=0|1  select none or basic native IR optimization\n"
            "  --debug-info  emit native DWARF line info (not on Windows yet)\n"
            "  --emit-c     print generated ISO C99 to stdout\n"
            "  --check      run the frontend only, exit 0/1 with "
            "diagnostics\n"
            "  --analysis-v1  emit checked variable references with --check\n"
            "  --freestanding  bare-metal build: no hosted libc, kernel "
            "entry\n"
            "  --release    use the system cc pipe even with libtcc\n"
            "  --version    print the compiler version\n"
            "  explain <CODE>     explain a diagnostic code\n"
            "  diagnostics        list every diagnostic code\n"
            "  doc <options>     generate API documentation with zovdoc\n"
            "  -o <path>    output executable path (default " ZOV_DEFAULT_OUT ")\n",
            prog);
}

int zov_syntax_view(int version, const char *input_path,
                    const char *output_path);

int main(int argc, char **argv)
{
    if (argc >= 3 && strcmp(argv[1], "syntax") == 0) {
        int version = strcmp(argv[2], "--view-v1") == 0 ? 1
            : strcmp(argv[2], "--view-v2") == 0 ? 2
            : strcmp(argv[2], "--view-v3") == 0 ? 3
            : strcmp(argv[2], "--view-v4") == 0 ? 4 : 0;
        const char *input_path = NULL;
        const char *output_path = NULL;
        if (!version) {
            fprintf(stderr, "usage: %s syntax "
                    "--view-v1|--view-v2|--view-v3|--view-v4 "
                    "[--input PATH] [--output PATH]\n", argv[0]);
            return 2;
        }
        for (int i = 3; i < argc; i++) {
            if (strcmp(argv[i], "--input") == 0 && i + 1 < argc
                && !input_path) {
                input_path = argv[++i];
            } else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc
                       && !output_path) {
                output_path = argv[++i];
            } else {
                fprintf(stderr, "usage: %s syntax "
                        "--view-v1|--view-v2|--view-v3|--view-v4 "
                        "[--input PATH] [--output PATH]\n", argv[0]);
                return 2;
            }
        }
        if (input_path && output_path && strcmp(input_path, output_path) == 0) {
            fprintf(stderr, "zov syntax: input and output paths must differ\n");
            return 2;
        }
        return zov_syntax_view(version, input_path, output_path);
    }
#ifndef ZOV_BOOTSTRAP
    const char *base = strrchr(argv[0], '/');
#ifdef _WIN32
    const char *backslash = strrchr(argv[0], '\\');
    if (backslash && (!base || backslash > base))
        base = backslash;
#endif
    base = base ? base + 1 : argv[0];
#ifdef _WIN32
    char *exe_ext = strrchr(base, '.');
    if (exe_ext && strcmp(exe_ext, ".exe") == 0)
        *exe_ext = '\0';
#endif
    if (argc >= 2 && strcmp(argv[1], "pkg") == 0)
        return dispatch_pkg(argc - 1, argv + 1);
    if (argc >= 2 && strcmp(argv[1], "doc") == 0)
        return dispatch_doc(argv + 1);
    if (argc >= 2 && strcmp(argv[1], "fmt") == 0)
        return dispatch_fmt(argv + 1);
    if (argc >= 2 && strcmp(argv[1], "lint") == 0)
        return dispatch_lint(argv + 1);
#endif

    const char *file = NULL;
    const char *out = ZOV_DEFAULT_OUT;
    int emit_c = 0;
    bool native = false, object_only = false, explicit_output = false;
    int force_cc = 0;
    int test_mode = 0;
    int check_only = 0;
    bool analysis_view = false;
    int freestanding = 0;
    int release = 0;
    NirOptLevel native_opt_level = NIR_OPT_NONE;
    bool native_opt_explicit = false;
    bool native_debug_info = false;
    bool native_debug_explicit = false;
    const char *cli_edition = NULL;
    DA(CliPkg) cli_pkgs = {0};

    if (argc >= 2 && strcmp(argv[1], "init") == 0) {
        const char *dir = ".";
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "-C") == 0 && i + 1 < argc)
                dir = argv[++i];
            else if (argv[i][0] != '-')
                dir = argv[i];
        }
        return pkg_init(dir);
    }
    if (argc >= 2 && strcmp(argv[1], "explain") == 0) {
        if (argc < 3) {
            fprintf(stderr, "usage: zovc explain <CODE>\n");
            return 1;
        }
        return diag_print_explanation(argv[2]);
    }
    if (argc >= 2 && strcmp(argv[1], "diagnostics") == 0) {
        diag_list_codes(stdout);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "cc") == 0)
        return driver_run_cc(argc - 2, argv + 2);
    if (argc >= 2 && strcmp(argv[1], "build") == 0) {
        const char *dir = ".";
        int rel = 0;
        const char *edition = NULL;
        DA(CliPkg) pkgs = {0};
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "-C") == 0 && i + 1 < argc) {
                dir = argv[++i];
            } else if (strcmp(argv[i], "--release") == 0 || strcmp(argv[i], "--prod") == 0) {
                rel = 1;
            } else if (strcmp(argv[i], "--edition") == 0 && i + 1 < argc) {
                edition = argv[++i];
            } else if (strncmp(argv[i], "--edition=", 10) == 0) {
                edition = argv[i] + 10;
            } else if (strcmp(argv[i], "--pkg") == 0 && i + 1 < argc) {
                CliPkg cp;
                if (parse_cli_pkg(argv[++i], &cp))
                    da_push(&pkgs, cp);
            } else if (strncmp(argv[i], "--pkg=", 6) == 0) {
                CliPkg cp;
                if (parse_cli_pkg(argv[i] + 6, &cp))
                    da_push(&pkgs, cp);
            }
        }
        int rc = cmd_project(dir, rel, 0, 0, NULL, 0, edition, pkgs.items, pkgs.len);
        free(pkgs.items);
        return rc;
    }
    if (argc >= 2 && strcmp(argv[1], "run") == 0) {
        const char *target_file = NULL;
        const char *dir = ".";
        int rel = 0;
        const char *edition = NULL;
        DA(CliPkg) pkgs = {0};
        char **runargs = calloc((size_t)argc + 1, sizeof(*runargs));
        int run_argc = 0;
        int forwarding = 0;
        if (!runargs) {
            fprintf(stderr, "zovc: cannot allocate program arguments\n");
            return 1;
        }
        for (int i = 2; i < argc; i++) {
            if (forwarding) {
                runargs[run_argc++] = argv[i];
                continue;
            }
            if (strcmp(argv[i], "--") == 0) {
                forwarding = 1;
                continue;
            }
            if (strcmp(argv[i], "-C") == 0 && i + 1 < argc) {
                dir = argv[++i];
            } else if (strcmp(argv[i], "--release") == 0 || strcmp(argv[i], "--prod") == 0) {
                rel = 1;
            } else if (strcmp(argv[i], "--edition") == 0 && i + 1 < argc) {
                edition = argv[++i];
            } else if (strncmp(argv[i], "--edition=", 10) == 0) {
                edition = argv[i] + 10;
            } else if (strcmp(argv[i], "--pkg") == 0 && i + 1 < argc) {
                CliPkg cp;
                if (parse_cli_pkg(argv[++i], &cp))
                    da_push(&pkgs, cp);
            } else if (strncmp(argv[i], "--pkg=", 6) == 0) {
                CliPkg cp;
                if (parse_cli_pkg(argv[i] + 6, &cp))
                    da_push(&pkgs, cp);
            } else if (!target_file && strstr(argv[i], ".zov")) {
                target_file = argv[i];
            } else {
                runargs[run_argc++] = argv[i];
            }
        }
        if (target_file) {
            check_edition(edition);
            char tmpbin[128];
            snprintf(tmpbin, sizeof(tmpbin), "%s/zov_run_%d%s",
                     zov_tmp_dir(), (int)getpid(), ZOV_EXE_SUFFIX);
            char *src = read_file(target_file, NULL);
            if (!src) {
                fprintf(stderr, "zovc: cannot open '%s'\n", target_file);
                free(pkgs.items);
                free(runargs);
                return 1;
            }
            Program prog = {0};
            prog.debug = !rel;
            parse_program(src, target_file, &prog);
            Pkg fake_pkg = {0};
            for (size_t pi = 0; pi < pkgs.len; pi++) {
                PkgDep d = {0};
                snprintf(d.name, sizeof(d.name), "%s", pkgs.items[pi].name);
                d.source_type = PKG_DEP_SOURCE_PATH;
                snprintf(d.path, sizeof(d.path), "%s", pkgs.items[pi].path);
                da_push(&fake_pkg.deps, d);
            }
            modules_load(&prog, target_file, &fake_pkg);
            sema_check(&prog, 0);
            borrow_check(&prog);
            char std_include[1024];
            char *incdirs[1];
            size_t nincdirs = 0;
            if (modules_std_root(std_include, sizeof(std_include)))
                incdirs[nincdirs++] = std_include;
            char *c_src = codegen_generate_mode(&prog, 0);
            int rc = driver_compile_ex(c_src, tmpbin, 0, rel, NULL, 0,
                                       incdirs, nincdirs, 0);
            free(c_src);
            free(src);
            pkg_free(&fake_pkg);
            free(pkgs.items);
            if (rc != 0) {
                remove(tmpbin);
                free(runargs);
                return 1;
            }
            int st = run_program(tmpbin, run_argc, runargs);
            remove(tmpbin);
            free(runargs);
            return st;
        }
        int rc = cmd_project(dir, rel, 0, run_argc, runargs, 0, edition,
                             pkgs.items, pkgs.len);
        free(pkgs.items);
        free(runargs);
        return rc;
    }
    if (argc >= 2 && strcmp(argv[1], "check") == 0) {
        const char *dir = ".";
        const char *edition = NULL;
        DA(CliPkg) pkgs = {0};
        const char *target_file = NULL;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "-C") == 0 && i + 1 < argc) {
                dir = argv[++i];
            } else if (strcmp(argv[i], "--edition") == 0 && i + 1 < argc) {
                edition = argv[++i];
            } else if (strncmp(argv[i], "--edition=", 10) == 0) {
                edition = argv[i] + 10;
            } else if (strcmp(argv[i], "--pkg") == 0 && i + 1 < argc) {
                CliPkg cp;
                if (parse_cli_pkg(argv[++i], &cp))
                    da_push(&pkgs, cp);
            } else if (strncmp(argv[i], "--pkg=", 6) == 0) {
                CliPkg cp;
                if (parse_cli_pkg(argv[i] + 6, &cp))
                    da_push(&pkgs, cp);
            } else if (strstr(argv[i], ".zov")) {
                target_file = argv[i];
            }
        }
        if (target_file) {
            check_edition(edition);
            char *src = read_file(target_file, NULL);
            if (!src) {
                fprintf(stderr, "zovc: cannot open '%s'\n", target_file);
                free(pkgs.items);
                return 1;
            }
            Program prog = {0};
            prog.debug = 1;
            parse_program(src, target_file, &prog);
            Pkg fake_pkg = {0};
            for (size_t pi = 0; pi < pkgs.len; pi++) {
                PkgDep d = {0};
                snprintf(d.name, sizeof(d.name), "%s", pkgs.items[pi].name);
                d.source_type = PKG_DEP_SOURCE_PATH;
                snprintf(d.path, sizeof(d.path), "%s", pkgs.items[pi].path);
                da_push(&fake_pkg.deps, d);
            }
            modules_load(&prog, target_file, &fake_pkg);
            sema_check(&prog, 0);
            borrow_check(&prog);
            free(src);
            pkg_free(&fake_pkg);
            free(pkgs.items);
            return 0;
        } else {
            int rc = cmd_project(dir, 0, 0, 0, NULL, 1, edition, pkgs.items, pkgs.len);
            free(pkgs.items);
            return rc;
        }
    }
    if (argc >= 2 && strcmp(argv[1], "test") == 0) {
        if (argc >= 3 && strstr(argv[2], ".zov")) {
            file = argv[2];
            out = "./.zov-test-bin" ZOV_EXE_SUFFIX;
            test_mode = 1;
        } else {
            const char *dir = ".";
            const char *edition = NULL;
            DA(CliPkg) pkgs = {0};
            for (int i = 2; i < argc; i++) {
                if (strcmp(argv[i], "-C") == 0 && i + 1 < argc) {
                    dir = argv[++i];
                } else if (strcmp(argv[i], "--edition") == 0 && i + 1 < argc) {
                    edition = argv[++i];
                } else if (strncmp(argv[i], "--edition=", 10) == 0) {
                    edition = argv[i] + 10;
                } else if (strcmp(argv[i], "--pkg") == 0 && i + 1 < argc) {
                    CliPkg cp;
                    if (parse_cli_pkg(argv[++i], &cp))
                        da_push(&pkgs, cp);
                } else if (strncmp(argv[i], "--pkg=", 6) == 0) {
                    CliPkg cp;
                    if (parse_cli_pkg(argv[i] + 6, &cp))
                        da_push(&pkgs, cp);
                }
            }
            int rc = cmd_project(dir, 0, 1, 0, NULL, 0, edition, pkgs.items, pkgs.len);
            free(pkgs.items);
            return rc;
        }
    }

    if (argc >= 2 && (strcmp(argv[1], "--version") == 0
                      || strcmp(argv[1], "-V") == 0)) {
#ifndef ZOV_BOOTSTRAP
        printf("%s %s\n", strcmp(base, "zovc") == 0 ? "zovc" : "zov",
               ZOV_VERSION_STRING);
#else
        printf("zovc %s\n", ZOV_VERSION_STRING);
#endif
        return 0;
    }

    for (int i = file ? 2 : 1; i < argc; i++) {
        if (strcmp(argv[i], "--emit-c") == 0) {
            emit_c = 1;
        } else if (strcmp(argv[i], "--backend=native") == 0) {
            native = true;
        } else if (strcmp(argv[i], "--backend=c99") == 0) {
            native = false;
        } else if (strcmp(argv[i], "--emit-obj") == 0) {
            object_only = true;
        } else if (strcmp(argv[i], "--native-opt=0") == 0) {
            native_opt_level = NIR_OPT_NONE;
            native_opt_explicit = true;
        } else if (strcmp(argv[i], "--native-opt=1") == 0) {
            native_opt_level = NIR_OPT_BASIC;
            native_opt_explicit = true;
        } else if (strcmp(argv[i], "--debug-info") == 0) {
            native_debug_info = true;
            native_debug_explicit = true;
        } else if (strcmp(argv[i], "--no-debug-info") == 0) {
            native_debug_info = false;
            native_debug_explicit = true;
        } else if (strcmp(argv[i], "--test") == 0) {
            test_mode = 1;
        } else if (strcmp(argv[i], "--check") == 0) {
            check_only = 1;
        } else if (strcmp(argv[i], "--analysis-v1") == 0 && !analysis_view) {
            analysis_view = true;
        } else if (strcmp(argv[i], "--freestanding") == 0) {
            freestanding = 1;
        } else if (strcmp(argv[i], "--release") == 0
                   || strcmp(argv[i], "--prod") == 0) {
            release = 1;
            force_cc = 1;
        } else if (strcmp(argv[i], "--edition") == 0 && i + 1 < argc) {
            cli_edition = argv[++i];
        } else if (strncmp(argv[i], "--edition=", 10) == 0) {
            cli_edition = argv[i] + 10;
        } else if (strcmp(argv[i], "--pkg") == 0 && i + 1 < argc) {
            CliPkg cp;
            if (parse_cli_pkg(argv[++i], &cp))
                da_push(&cli_pkgs, cp);
        } else if (strncmp(argv[i], "--pkg=", 6) == 0) {
            CliPkg cp;
            if (parse_cli_pkg(argv[i] + 6, &cp))
                da_push(&cli_pkgs, cp);
        } else if (strcmp(argv[i], "-o") == 0) {
            if (++i >= argc) {
                usage(argv[0]);
                free(cli_pkgs.items);
                return 1;
            }
            out = argv[i];
            explicit_output = true;
        } else if (strcmp(argv[i], "-h") == 0
                   || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            free(cli_pkgs.items);
            return 0;
        } else if (argv[i][0] == '-' && argv[i][1] != '\0') {
            fprintf(stderr, "zovc: unknown option '%s'\n", argv[i]);
            usage(argv[0]);
            free(cli_pkgs.items);
            return 1;
        } else if (!file) {
            file = argv[i];
        } else if (strcmp(argv[i], file) != 0) {
            fprintf(stderr, "zovc: multiple input files are unsupported\n");
            free(cli_pkgs.items);
            return 1;
        }
    }
    if (!file) {
        usage(argv[0]);
        free(cli_pkgs.items);
        return 1;
    }

    if (analysis_view && (!check_only || emit_c || explicit_output)) {
        fprintf(stderr, "zovc: --analysis-v1 requires --check without --emit-c or -o\n");
        free(cli_pkgs.items);
        return 1;
    }

    if (!native_opt_explicit)
        native_opt_level = release ? NIR_OPT_BASIC : NIR_OPT_NONE;
    const char *native_error = NULL;
    if (object_only && !native)
        native_error = "--emit-obj requires --backend=native";
    else if (!native && (native_opt_explicit || native_debug_explicit))
        native_error = "native optimization and debug options require --backend=native";
    else if (native && (emit_c || test_mode || check_only || freestanding))
        native_error = "--backend=native requires hosted single-file compilation";
    else if (native && !native_elf_supported() && !native_macho_supported() &&
             !native_coff_supported())
        native_error = "--backend=native requires Linux x86-64/AArch64, macOS x86-64/ARM64, or Windows x86-64";
    if (native_error) {
        fprintf(stderr, "zovc: %s\n", native_error);
        free(cli_pkgs.items);
        return 1;
    }
    if (object_only && !explicit_output)
        out = "a.o";

    check_edition(cli_edition);

    size_t source_length = 0;
    char *src = read_file(file, &source_length);
    if (analysis_view && memchr(src, 0, source_length)) {
        fprintf(stderr, "zovc: unexpected NUL byte in analysis input\n");
        free(src);
        free(cli_pkgs.items);
        return 1;
    }
    Program prog = {0};
    prog.freestanding = freestanding;
    prog.debug = !release;
    parse_program(src, file, &prog);
    Pkg fake_pkg = {0};
    for (size_t pi = 0; pi < cli_pkgs.len; pi++) {
        PkgDep d = {0};
        snprintf(d.name, sizeof(d.name), "%s", cli_pkgs.items[pi].name);
        d.source_type = PKG_DEP_SOURCE_PATH;
        snprintf(d.path, sizeof(d.path), "%s", cli_pkgs.items[pi].path);
        da_push(&fake_pkg.deps, d);
    }
    modules_load(&prog, file, &fake_pkg);
    sema_check(&prog, test_mode || object_only);
    borrow_check(&prog);
    if (check_only) {
        int rc = 0;
        if (analysis_view &&
            (zov_analysis_write_view_v1(stdout, &prog, src, source_length)
             || fflush(stdout) != 0)) {
            fprintf(stderr, "zovc: failed to write analysis view\n");
            rc = 1;
        }
        free(src);
        pkg_free(&fake_pkg);
        free(cli_pkgs.items);
        return rc;
    }
    if (native) {
        int rc;
        if (native_elf_supported())
            rc = native_elf_compile(&prog, out, object_only,
                                    native_opt_level, native_debug_info);
        else if (native_macho_supported())
            rc = native_macho_compile(&prog, out, object_only,
                                      native_opt_level, native_debug_info);
        else
            rc = native_coff_compile(&prog, out, object_only,
                                     native_opt_level, native_debug_info);
        free(src);
        pkg_free(&fake_pkg);
        free(cli_pkgs.items);
        return rc;
    }
    char std_include[1024];
    char *incdirs[1];
    size_t nincdirs = 0;
    if (modules_std_root(std_include, sizeof(std_include)))
        incdirs[nincdirs++] = std_include;
    char *c_src = codegen_generate_mode(&prog, test_mode);
    int rc = driver_compile_ex(c_src, out, emit_c, force_cc, NULL, 0,
                               incdirs, nincdirs, freestanding);
    free(c_src);
    free(src);
    pkg_free(&fake_pkg);
    free(cli_pkgs.items);
    if (rc == 0 && test_mode && !emit_c) {
        char resolved[4096];
        const char *run = zov_realpath(out, resolved) ? resolved : out;
        int st = zov_run_executable(run, "");
        remove(out);
        return st >= 0 ? st : 1;
    }
    return rc;
}

