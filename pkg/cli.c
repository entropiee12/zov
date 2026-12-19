/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "cli.h"
#include "archive.h"
#include "admin.h"
#include "build_run_cli.h"
#include "download.h"
#include "git.h"
#include "integrity.h"
#include "init_add.h"
#include "project_cli.h"
#include "platform.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
#include <process.h>
#include <sys/stat.h>
#include <windows.h>
#define pkg_getpid _getpid
#define pkg_rename rename
#else
#include <dirent.h>
#include <unistd.h>
#define pkg_getpid getpid
#define pkg_rename rename
#endif

#define PKG_CLI_PATH_CAP 4096

typedef struct FetchContext {
    PkgLock prior;
    int prior_loaded;
    int cache_loaded;
    int offline;
    char cache_root[4096];
} FetchContext;

static int path_exists(const char *path);
static int regular_file_exists(const char *path);

static int cli_error(PkgError *error, PkgErrorCode code, const char *message)
{
    memset(error, 0, sizeof(*error));
    error->code = code;
    snprintf(error->message, sizeof(error->message), "%s", message);
    return -1;
}

static void print_pkg_help(void)
{
    puts("usage: zov pkg <command> [options]");
    puts("");
    puts("commands:");
    puts("  init [dir]       initialize a new zov package via zovc init");
    puts("  install PATH     build and install an executable package");
    puts("  fetch [--offline] fetch remote dependencies and write zov.lock");
    puts("  add <name> ...   add a dependency (--git, --url, --path)");
    puts("  check            run type/borrow checking via zovc check");
    puts("  build            build the project via zovc build");
    puts("  run              build and run via zovc run");
    puts("  tree             display resolved dependency graph");
    puts("  lock [--offline] alias for fetch");
    puts("  toolchain        manage zovc toolchains (status, list, install)");
    puts("  version          print version information");
    puts("  help             display this help message");
}

static const char *user_home_or_temp(void)
{
    const char *home = getenv("HOME");
    if (home && *home)return home;
#ifdef _WIN32
    home = getenv("TEMP");
    return home && *home ? home : ".";
#else
    return "/tmp";
#endif
}

static int cache_root(FetchContext *ctx, PkgError *error)
{
    const char *home = getenv("ZOV_HOME");
    const char *suffix = "/cache";
    char cwd[4096];
    int n;
    if (!home || !*home) {
        home = user_home_or_temp();
        suffix = "/.zov/cache";
    }
    if (zov_path_is_absolute(home)) {
        n = snprintf(ctx->cache_root, sizeof(ctx->cache_root), "%s%s", home, suffix);
    } else {
        if (!zov_realpath(".", cwd))
            return cli_error(error, PKG_ERROR_IO, "cannot resolve working directory");
        n = snprintf(ctx->cache_root, sizeof(ctx->cache_root), "%s/%s%s", cwd, home, suffix);
    }
    if (n < 0 || (size_t)n >= sizeof(ctx->cache_root))
        return cli_error(error, PKG_ERROR_VALUE, "package cache path is too long");
    return 0;
}

static int path_is_directory(const char *path)
{
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES
           && (attributes & FILE_ATTRIBUTE_DIRECTORY)
           && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    struct stat st;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static int parent_is_directory(const char *path)
{
#ifdef _WIN32
    return path_is_directory(path);
#else
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static int ensure_directory_tree(const char *path)
{
    char copy[PKG_CLI_PATH_CAP];
    size_t length = strlen(path);
    if (!length || length >= sizeof(copy))return 0;
    memcpy(copy, path, length + 1);
    for (size_t i = 1; i < length; ++i) {
        if (copy[i] != '/' && copy[i] != '\\')continue;
#ifdef _WIN32
        if (i == 2 && copy[1] == ':')continue;
#endif
        char saved = copy[i];
        copy[i] = '\0';
        if (*copy && zov_mkdir(copy, 0700) != 0
            && (errno != EEXIST || !parent_is_directory(copy))) {
            copy[i] = saved;
            return 0;
        }
        copy[i] = saved;
    }
    if (zov_mkdir(copy, 0700) == 0)return 1;
    return errno == EEXIST && path_is_directory(copy);
}

static int cache_subpath(const FetchContext *ctx, const char *name,
                         char *out, size_t cap)
{
    int n = snprintf(out, cap, "%s/%s", ctx->cache_root, name);
    return n >= 0 && (size_t)n < cap;
}

static void normalize_sha256(const char *input, char output[65])
{
    for (size_t i = 0; i < 64; ++i) {
        char c = input[i];
        output[i] = c >= 'A' && c <= 'F' ? (char)(c - 'A' + 'a') : c;
    }
    output[64] = '\0';
}

static int cache_file_valid(const char *path, const char *expected)
{
    char actual[65], normalized[65];
    normalize_sha256(expected, normalized);
    return pkg_sha256_file(path, actual) && strcmp(actual, normalized) == 0;
}

static int package_root_path(const char *final, const char *relative,
                             char *out, size_t cap)
{
    int n = !strcmp(relative, ".") ? snprintf(out, cap, "%s", final)
             : snprintf(out, cap, "%s/%s", final, relative);
    return n >= 0 && (size_t)n < cap;
}

static int package_root_relative(const char *stage, const char *package_root,
                                 char *relative, size_t relative_cap)
{
    size_t root_len = strlen(stage);
    if (!strcmp(stage, package_root)) {
        if (relative_cap < 2)return 0;
        strcpy(relative, ".");
    } else {
        if (strncmp(package_root, stage, root_len)
            || package_root[root_len] != '/')return 0;
        size_t len = strlen(package_root + root_len + 1);
        if (len >= relative_cap)return 0;
        memcpy(relative, package_root + root_len + 1, len + 1);
    }
    return 1;
}

static int remove_tree(const char *path)
{
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    if (attributes == INVALID_FILE_ATTRIBUTES)return errno == ENOENT;
    if ((attributes & FILE_ATTRIBUTE_READONLY)
        && !SetFileAttributesA(path, attributes & ~FILE_ATTRIBUTE_READONLY))
        return 0;
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT)
        || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
        return (attributes & FILE_ATTRIBUTE_DIRECTORY)
               ? RemoveDirectoryA(path) != 0 : DeleteFileA(path) != 0;
    char pattern[PKG_CLI_PATH_CAP];
    if (snprintf(pattern, sizeof(pattern), "%s/*", path)
        >= (int)sizeof(pattern))return 0;
    WIN32_FIND_DATAA data;
    HANDLE handle = FindFirstFileA(pattern, &data);
    if (handle != INVALID_HANDLE_VALUE) {
        do {
            if (!strcmp(data.cFileName, ".") || !strcmp(data.cFileName, ".."))
                continue;
            char child[PKG_CLI_PATH_CAP];
            if (snprintf(child, sizeof(child), "%s/%s", path,
                         data.cFileName) >= (int)sizeof(child)
                || !remove_tree(child)) {
                FindClose(handle);
                return 0;
            }
        } while (FindNextFileA(handle, &data));
        FindClose(handle);
    }
    return RemoveDirectoryA(path) != 0;
#else
    struct stat st;
    if (lstat(path, &st) != 0)return errno == ENOENT;
    if (!S_ISDIR(st.st_mode))return unlink(path) == 0;
    DIR *dir = opendir(path);
    if (!dir)return 0;
    struct dirent *entry;
    int ok = 1;
    while ((entry = readdir(dir)) != NULL) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        char child[PKG_CLI_PATH_CAP];
        if (snprintf(child, sizeof(child), "%s/%s", path, entry->d_name)
            >= (int)sizeof(child) || !remove_tree(child)) {
            ok = 0;
            break;
        }
    }
    closedir(dir);
    return ok && rmdir(path) == 0;
#endif
}

static int load_prior_lock(FetchContext *ctx, PkgError *error)
{
    if (ctx->prior_loaded)return 0;
    struct stat st;
    if (stat("zov.lock", &st) == 0) {
        if (!S_ISREG(st.st_mode))
            return cli_error(error, PKG_ERROR_IO,
                             "zov.lock must be a regular file");
        if (pkg_lock_load(&ctx->prior, "zov.lock", error) != 0)return -1;
    } else if (errno != ENOENT) {
        return cli_error(error, PKG_ERROR_IO, "cannot inspect zov.lock");
    }
    ctx->prior_loaded = 1;
    return 0;
}

static int load_fetch_context(FetchContext *ctx, PkgError *error)
{
    if (ctx->cache_loaded)return 0;
    if (load_prior_lock(ctx, error) != 0)return -1;
    if (cache_root(ctx, error) != 0)return -1;
    if (path_exists(ctx->cache_root) && !path_is_directory(ctx->cache_root))
        return cli_error(error, PKG_ERROR_IO,
                         "package cache root is not a safe directory");
    ctx->cache_loaded = 1;
    return 0;
}

static int path_exists(const char *path)
{
#ifdef _WIN32
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st;
    return lstat(path, &st) == 0;
#endif
}

static int regular_file_exists(const char *path)
{
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES
           && !(attributes & FILE_ATTRIBUTE_DIRECTORY)
           && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    struct stat st;
    return lstat(path, &st) == 0 && S_ISREG(st.st_mode);
#endif
}

static int package_manifest_exists(const char *package_root)
{
    char manifest[PKG_CLI_PATH_CAP];
    if (snprintf(manifest, sizeof(manifest), "%s/zov.toml", package_root)
        >= (int)sizeof(manifest))return 0;
    return regular_file_exists(manifest);
}

static int reserve_stage(const char *tar_root, const char *digest,
                         char *stage, size_t stage_cap)
{
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        int n = snprintf(stage, stage_cap, "%s/.stage-%s-%ld-%u", tar_root,
                         digest, (long)pkg_getpid(), attempt);
        if (n < 0 || (size_t)n >= stage_cap)return 0;
        if (zov_mkdir(stage, 0700) == 0)return 1;
        if (errno != EEXIST)return 0;
    }
    return 0;
}

static int extract_url_package(FetchContext *ctx, const PkgDep *dep,
                               char *package_dir, size_t package_dir_cap,
                               PkgError *error)
{
    char download_root[PKG_CLI_PATH_CAP], tar_root[PKG_CLI_PATH_CAP];
    char archive_path[PKG_CLI_PATH_CAP], final[PKG_CLI_PATH_CAP];
    char digest[65];
    if (!cache_subpath(ctx, "dl", download_root, sizeof(download_root))
        || !cache_subpath(ctx, "tar", tar_root, sizeof(tar_root))) {
        return cli_error(error, PKG_ERROR_VALUE,
                         "archive cache path is too long");
    }
    if (!ensure_directory_tree(download_root)
        || !ensure_directory_tree(tar_root))
        return cli_error(error, PKG_ERROR_IO,
                         "cannot create package archive cache directories");
    normalize_sha256(dep->sha256, digest);
    if (snprintf(archive_path, sizeof(archive_path), "%s/%s",
                 download_root, digest) >= (int)sizeof(archive_path)
        || snprintf(final, sizeof(final), "%s/%s", tar_root, digest)
        >= (int)sizeof(final))
        return cli_error(error, PKG_ERROR_VALUE,
                         "archive cache path is too long");
    if (ctx->offline) {
        if (!regular_file_exists(archive_path)
            || !cache_file_valid(archive_path, dep->sha256))
            return cli_error(error, PKG_ERROR_IO,
                             "verified URL archive is missing from the offline cache");
    } else if (pkg_download_verified(dep->url, dep->sha256, download_root,
                                     archive_path, sizeof(archive_path),
                                     error) != 0) {
        return -1;
    }

    if (path_exists(final) && !path_is_directory(final))
        return cli_error(error, PKG_ERROR_IO,
                         "archive cache path is not a safe directory");

    char stage[PKG_CLI_PATH_CAP], stage_package_root[PKG_CLI_PATH_CAP];
    char root_relative[PKG_CLI_PATH_CAP];
    if (!reserve_stage(tar_root, digest, stage, sizeof(stage)))
        return cli_error(error, PKG_ERROR_IO,
                         "cannot reserve a private archive extraction directory");
    if (pkg_archive_extract_tar_gz(archive_path, stage, stage_package_root,
                                   sizeof(stage_package_root), error) != 0) {
        (void)remove_tree(stage);
        return -1;
    }
    if (!package_manifest_exists(stage_package_root)) {
        (void)remove_tree(stage);
        return cli_error(error, PKG_ERROR_VALUE,
                         "URL archive does not contain a regular zov.toml package manifest");
    }
    if (!package_root_relative(stage, stage_package_root, root_relative,
                               sizeof(root_relative))) {
        (void)remove_tree(stage);
        return cli_error(error, PKG_ERROR_VALUE,
                         "cannot record package archive root");
    }

    char backup[PKG_CLI_PATH_CAP] = "";
    if (path_exists(final)) {
        int moved = 0;
        for (unsigned attempt = 0; attempt < 100; ++attempt) {
            int n = snprintf(backup, sizeof(backup), "%s/.old-%s-%ld-%u",
                             tar_root, digest, (long)pkg_getpid(), attempt);
            if (n < 0 || (size_t)n >= sizeof(backup))break;
            if (pkg_rename(final, backup) == 0) {
                moved = 1;
                break;
            }
            int rename_error = errno;
            if (rename_error != EEXIST
#ifdef _WIN32
                && !(rename_error == EACCES && path_exists(backup))
#endif
                )break;
        }
        if (!moved) {
            (void)remove_tree(stage);
            return cli_error(error, PKG_ERROR_IO,
                             "cannot replace an invalid archive cache entry");
        }
    }
    if (pkg_rename(stage, final) != 0) {
        int saved_errno = errno;
        if (backup[0])(void)pkg_rename(backup, final);
        (void)remove_tree(stage);
        char message[256];
        snprintf(message, sizeof(message), "cannot publish extracted archive: %s",
                 strerror(saved_errno));
        return cli_error(error, PKG_ERROR_IO, message);
    }
    if (backup[0])(void)remove_tree(backup);
    if (!package_root_path(final, root_relative, package_dir,
                           package_dir_cap)
        || !package_manifest_exists(package_dir)) {
        return cli_error(error, PKG_ERROR_VALUE,
                         "resolved archive package path is invalid");
    }
    return 0;
}

static int fetch_remote(const PkgDep *dep, const char *parent_id,
                        const char *dependency_id, const char *declaring_dir,
                        char *package_dir, size_t package_dir_cap,
                        char *commit, size_t commit_cap, void *context,
                        PkgError *error)
{
    FetchContext *ctx = context;
    const char *pin = NULL;
    char git_root[PKG_CLI_PATH_CAP];
    (void)declaring_dir;
    if (load_fetch_context(ctx, error) != 0)return -1;
    if (dep->source_type == PKG_DEP_SOURCE_URL)
        return extract_url_package(ctx, dep, package_dir,
                                   package_dir_cap, error);
    if (dep->source_type != PKG_DEP_SOURCE_GIT)
        return cli_error(error, PKG_ERROR_VALUE,
                         "native fetch and lock support path, Git and URL dependencies");
    if (ctx->prior.schema_version == 1) {
        for (size_t i = 0; i < ctx->prior.packages.len; i++) {
            const PkgLockEntry *entry = &ctx->prior.packages.items[i];
            if (entry->source_type == PKG_DEP_SOURCE_GIT
                && !strcmp(entry->parent_id, parent_id)
                && !strcmp(entry->id, dependency_id)
                && !strcmp(entry->git, dep->git)
                && !strcmp(entry->rev, dep->rev)) {
                pin = entry->commit;
                break;
            }
        }
    }
    if (!cache_subpath(ctx, "git", git_root, sizeof(git_root)))
        return cli_error(error, PKG_ERROR_VALUE,
                         "Git cache path is too long");
    return pkg_git_fetch(dep, git_root, pin, ctx->offline,
                         package_dir, package_dir_cap, commit, commit_cap, error);
}

typedef struct CachedResolveContext {
    FetchContext fetch;
    int saw_remote;
    int invalid_lock;
} CachedResolveContext;

static int resolve_cached_remote(const PkgDep *dep, const char *parent_id,
                                 const char *id, const char *declaring_dir,
                                 char *directory, size_t directory_cap,
                                 char *commit, size_t commit_cap, void *context,
                                 PkgError *error)
{
    CachedResolveContext *state = context;
    FetchContext *ctx = &state->fetch;
    const PkgLockEntry *pin = NULL;
    (void)declaring_dir;
    state->saw_remote = 1;
    if (state->invalid_lock)
        return cli_error(error, PKG_ERROR_IO,
                         "cannot read canonical zov.lock; run zov pkg fetch after migrating it");
    for (size_t i = 0; i < ctx->prior.packages.len; ++i) {
        const PkgLockEntry *entry = &ctx->prior.packages.items[i];
        if (entry->source_type != dep->source_type
            || strcmp(entry->parent_id, parent_id) || strcmp(entry->id, id))
            continue;
        if (dep->source_type == PKG_DEP_SOURCE_GIT
            && !strcmp(entry->git, dep->git) && !strcmp(entry->rev, dep->rev))
            pin = entry;
        else if (dep->source_type == PKG_DEP_SOURCE_URL) {
            char url[sizeof(entry->url)], digest[65], locked_digest[65];
            normalize_sha256(dep->sha256, digest);
            normalize_sha256(entry->sha256, locked_digest);
            if (pkg_lock_redact_url(dep->url, url, sizeof(url))
                && !strcmp(entry->url, url) && !strcmp(digest, locked_digest))
                pin = entry;
        }
        break;
    }
    if (!pin)
        return cli_error(error, PKG_ERROR_IO,
                         "dependency has no matching lock pin; run zov pkg fetch");
    if (!ctx->cache_loaded) {
        if (cache_root(ctx, error) != 0)return -1;
        ctx->cache_loaded = 1;
    }
    char root[PKG_CLI_PATH_CAP];
    if (dep->source_type == PKG_DEP_SOURCE_GIT) {
        if (!cache_subpath(ctx, "git", root, sizeof(root)))
            return cli_error(error, PKG_ERROR_VALUE, "Git cache path is too long");
        return pkg_git_fetch(dep, root, pin->commit, 1, directory,
                             directory_cap, commit, commit_cap, error);
    }
    return extract_url_package(ctx, dep, directory, directory_cap, error);
}

int pkg_native_resolve_cached(const char *manifest, const char *const *omit,
                              size_t omit_count, PkgLock *lock, PkgError *error)
{
    char full[PKG_CLI_PATH_CAP], dir[PKG_CLI_PATH_CAP], path[PKG_CLI_PATH_CAP];
    CachedResolveContext state = {0};
    struct stat st;
    if (!zov_realpath(manifest, full))return 1;
    zov_path_dirname(full, dir, sizeof(dir));
    if (snprintf(path, sizeof(path), "%s/zov.lock", dir) >= (int)sizeof(path))
        return cli_error(error, PKG_ERROR_VALUE, "lockfile path is too long");
    if (stat(path, &st) == 0) {
        PkgError ignored;
        if (!S_ISREG(st.st_mode)
            || pkg_lock_load(&state.fetch.prior, path, &ignored) != 0
            || state.fetch.prior.schema_version != 1) {
            state.invalid_lock = 1;
            pkg_lock_free(&state.fetch.prior);
        }
    } else if (errno != ENOENT) {
        state.invalid_lock = 1;
    }
    state.fetch.offline = 1;
    int result = pkg_resolve_except(full, resolve_cached_remote, &state, omit,
                                    omit_count, lock, error);
    if (!state.saw_remote) {
        pkg_lock_free(lock);
        result = 1;
    } else if (result == 0) {
        result = pkg_lock_validate_compiler_aliases(lock, error);
    }
    pkg_lock_free(&state.fetch.prior);
    if (result != 0)pkg_lock_free(lock);
    return result;
}

static int dispatch_init(int argc, char **argv)
{
    const char *compiler = getenv("ZOVC");
    if (!zov_command_available(compiler))
        return pkg_native_init_add(argc, argv);

    const char *dir = argc >= 3 ? argv[2] : ".";
    char *args[] = {(char *)"zovc", (char *)"init", (char *)dir, NULL};
    int status = zov_run_argv(compiler, args);
    return status < 0 ? 1 : status;
}

static int native_project_command(int argc, char **argv,
                                  const char *compiler_override,
                                  int write_lock)
{
    struct stat st;
    PkgLock lock = {0};
    FetchContext ctx = {0};
    Pkg pkg = {0};
    PkgError error = {0};
    const char *command, *compiler, *home;
    int result = 1, offline = 0, release = 0;
    int is_fetch, is_lock, is_tree, is_check, is_build, is_run;
    const char **run_args = NULL, **package_dirs = NULL;
    int run_argc = 0;

    if (!argv)return -1;
    if (argc < 2 || !argv[1]) {
        print_pkg_help();
        return 0;
    }
    command = argv[1];
    is_fetch = !strcmp(command, "fetch");
    is_lock = !strcmp(command, "lock");
    is_tree = !strcmp(command, "tree");
    is_check = !strcmp(command, "check");
    is_build = !strcmp(command, "build");
    is_run = !strcmp(command, "run");
    if (!compiler_override
        && (is_build || is_run || is_check || !strcmp(command, "install")
            || !strcmp(command, "toolchain") || !strcmp(command, "version")
            || !strcmp(command, "--version") || !strcmp(command, "-V"))
        && !zov_command_available(getenv("ZOVC"))) {
        char self[PKG_CLI_PATH_CAP];
        if (zov_executable_path(self, sizeof(self)) <= 0
            || zov_replace_env("ZOVC", self) != 0) {
            fprintf(stderr, "zov pkg: cannot determine compiler path\n");
            return 1;
        }
    }
    if (!is_fetch && !is_lock && !is_tree && !is_check && !is_build
        && !is_run) {
        if (!strcmp(command, "init"))return dispatch_init(argc, argv);
        if (!strcmp(command, "add"))
            return pkg_native_init_add(argc, argv);
        if (!strcmp(command, "install"))
            return pkg_admin_install(argc - 2, argv + 2, getenv("ZOVC"));
        if (!strcmp(command, "toolchain")) {
            static char home_buffer[PKG_CLI_PATH_CAP];
            home = getenv("ZOV_HOME");
            if (!home || !*home) {
                int n = snprintf(home_buffer, sizeof(home_buffer),
                                 "%s/.zov", user_home_or_temp());
                if (n < 0 || (size_t)n >= sizeof(home_buffer)) {
                    fprintf(stderr, "zov pkg: toolchain home path is too long\n");
                    return 1;
                }
                home = home_buffer;
            }
            return pkg_admin_toolchain(argc - 2, argv + 2, home,
                                       getenv("ZOVC"));
        }
        if (!strcmp(command, "version") || !strcmp(command, "--version")
            || !strcmp(command, "-V")) {
            char *version_argv[] = {(char *)"zovc", (char *)"--version", NULL};
            compiler = getenv("ZOVC");
            if (!compiler || !*compiler)compiler = "zovc";
            int status = zov_run_argv(compiler, version_argv);
            if (status != 0)fprintf(stderr, "zov: compiler version unavailable\n");
            return status < 0 ? 1 : status;
        }
        if (!strcmp(command, "help") || !strcmp(command, "--help")
            || !strcmp(command, "-h")) {
            print_pkg_help();
            return 0;
        }
        return -1;
    }

    int forwarding = 0;
    for (int i = 2; i < argc; ++i) {
        if (is_run && !forwarding && !strcmp(argv[i], "--")) {
            forwarding = 1;
            continue;
        }
        if (!forwarding && !strcmp(argv[i], "--offline"))offline = 1;
        else if (!forwarding && !is_fetch && !is_lock && !strcmp(argv[i], "--release"))
            release = 1;
        else if (is_run) {
            const char **grown = realloc(run_args,
                                         (size_t)(run_argc + 1) * sizeof(*grown));
            if (!grown) {
                fprintf(stderr, "zov pkg: out of memory\n");
                free(run_args);
                return 1;
            }
            run_args = grown;
            run_args[run_argc++] = argv[i];
        } else if (is_fetch || is_lock) {
            fprintf(stderr, "usage: zov pkg %s [--offline]\n", command);
            return 1;
        }
    }
    if (stat("zov.toml", &st) != 0 && errno == ENOENT) {
        free(run_args);
        return -1;
    }
    ctx.offline = offline;

    if (load_prior_lock(&ctx, &error) != 0) {
        fprintf(stderr, "zov pkg: error: %s\n", error.message);
        goto done;
    }
    if (ctx.prior.schema_version == 0 && ctx.prior.packages.len > 0) {
        fprintf(stderr,
                "zov pkg: error: zov.lock uses a legacy format whose pins "
                "cannot be reused safely; pin each Git dependency to its "
                "locked commit in zov.toml, retain each URL dependency's "
                "sha256, then move the legacy zov.lock and run zov pkg fetch "
                "to create a version 1 lockfile\n");
        goto done;
    }

    if (is_fetch || is_lock) {
        if (pkg_resolve("zov.toml", fetch_remote, &ctx, &lock, &error) != 0
            || pkg_lock_write_atomic(&lock, "zov.lock", &error) != 0) {
            fprintf(stderr, "zov pkg: error: %s\n", error.message);
        } else {
            printf("zov pkg: resolved %zu dependencies, updated zov.lock\n",
                   lock.packages.len);
            result = 0;
        }
        pkg_lock_free(&lock);
        pkg_lock_free(&ctx.prior);
        free(run_args);
        return result;
    }

    if (pkg_load(&pkg, "zov.toml", &error) != 0) {
        fprintf(stderr, "zov pkg: error: cannot read or parse zov.toml\n");
        goto done;
    }
    if (pkg_resolve("zov.toml", fetch_remote, &ctx, &lock, &error) != 0) {
        fprintf(stderr, "zov pkg: error: %s\n", error.message);
        goto done;
    }

    if (lock.packages.len) {
        package_dirs = calloc(lock.packages.len, sizeof(*package_dirs));
        if (!package_dirs) {
            fprintf(stderr, "zov pkg: out of memory\n");
            goto done;
        }
        for (size_t i = 0; i < lock.packages.len; ++i)
            package_dirs[i] = lock.packages.items[i].resolved_dir;
    }
    if (!is_tree
        && pkg_lock_validate_compiler_aliases(&lock, &error) != 0) {
        fprintf(stderr, "zov pkg: error: %s\n", error.message);
        goto done;
    }
    if (write_lock && pkg_lock_write_atomic(&lock, "zov.lock", &error) != 0) {
        fprintf(stderr, "zov pkg: error: %s\n", error.message);
        goto done;
    }
    if (is_tree) {
        pkg_native_project_print_tree(stdout, &pkg, &lock, package_dirs);
        result = 0;
    } else if (is_check) {
        result = pkg_native_project_check(&pkg, &lock, package_dirs, release);
    } else {
        result = pkg_native_build_run(command, compiler_override
                                     ? compiler_override : getenv("ZOVC"),
                                      &pkg, &lock, package_dirs,
                                      release, run_argc, run_args);
    }
done:
    pkg_lock_free(&lock);
    pkg_lock_free(&ctx.prior);
    pkg_free(&pkg);
    free(package_dirs);
    free(run_args);
    return result;
}

int pkg_native_fetch_lock(int argc, char **argv)
{
    return native_project_command(argc, argv, NULL, 1);
}

int pkg_native_install_build(const char *compiler)
{
    char *args[] = {(char *)"zov", (char *)"build", (char *)"--offline",
                    (char *)"--release", NULL};
    int status = native_project_command(4, args, compiler, 0);
    return status < 0 ? 1 : status;
}
