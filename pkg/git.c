/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "git.h"

#include "platform.h"

#include <ctype.h>
#include <errno.h>
#include <git2.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
#include <process.h>
#include <io.h>
#include <windows.h>
#define pkg_getpid _getpid
#else
#include <dirent.h>
#include <unistd.h>
#define pkg_getpid getpid
#endif

#define PKG_GIT_PATH_CAP 2048

static void pkg_error_set(PkgError *error, PkgErrorCode code,
                          const char *message);

/* Some packaged libgit2 builds do not use the host's trust-store defaults.
 * In particular, Homebrew OpenSSL may look under its own prefix while macOS
 * exposes its CA bundle at /etc/ssl/cert.pem. Honor explicit CA file/directory
 * overrides first, and use that system bundle as the macOS fallback. */
static int configure_git_tls(PkgError *error)
{
#ifndef _WIN32
    const char *cafile = getenv("GIT_SSL_CAINFO");
    const char *capath = getenv("GIT_SSL_CAPATH");
    if (!cafile || !*cafile)cafile = getenv("SSL_CERT_FILE");
    if (!capath || !*capath)capath = getenv("SSL_CERT_DIR");
    if ((cafile && *cafile) || (capath && *capath)) {
        if ((cafile && *cafile && access(cafile, R_OK) != 0)
            || (capath && *capath
                && (access(capath, R_OK | X_OK) != 0))) {
            pkg_error_set(error, PKG_ERROR_VALUE,
                          "configured Git CA certificate location is unavailable");
            return -1;
        }
        if (git_libgit2_opts(GIT_OPT_SET_SSL_CERT_LOCATIONS,
                             cafile, capath) != 0)
            return -1;
        return 0;
    }
#ifdef __APPLE__
    if (access("/etc/ssl/cert.pem", R_OK) == 0
        && git_libgit2_opts(GIT_OPT_SET_SSL_CERT_LOCATIONS,
                            "/etc/ssl/cert.pem", NULL) != 0)
        return -1;
#endif
#else
    (void)error;
#endif
    return 0;
}

static void pkg_error_set(PkgError *error, PkgErrorCode code, const char *message)
{
    if (!error)return;
    error->code = code;
    error->line = 0;
    (void)snprintf(error->message, sizeof(error->message), "%s", message);
}

static int copy_path(char *dst, size_t cap, const char *src)
{
    size_t len = strlen(src);
    if (!cap || len >= cap)return 0;
    memcpy(dst, src, len + 1);
    return 1;
}

static int mkdirs(const char *path)
{
    char tmp[PKG_GIT_PATH_CAP];
    size_t len = strlen(path);
    if (!len || len >= sizeof(tmp))return 0;
    memcpy(tmp, path, len + 1);
    for (size_t i = 1; i < len; i++) {
        if (tmp[i] != '/' && tmp[i] != '\\')continue;
#ifdef _WIN32
        if (i == 2 && tmp[1] == ':')continue;
#endif
        char saved = tmp[i];
        tmp[i] = '\0';
        if (*tmp && zov_mkdir(tmp, 0755) != 0 && errno != EEXIST) {
            tmp[i] = saved;
            return 0;
        }
        tmp[i] = saved;
    }
    if (zov_mkdir(tmp, 0755) != 0 && errno != EEXIST)return 0;
    return 1;
}

/* HTTP userinfo and URL queries can contain secrets. SSH URLs may
 * include a username but may not carry an embedded password. */
static int scheme_is(const char *source, size_t len, const char *expected)
{
    if (strlen(expected) != len)return 0;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)source[i];
        if (c >= 'A' && c <= 'Z')c = (unsigned char)(c - 'A' + 'a');
        if (c != (unsigned char)expected[i])return 0;
    }
    return 1;
}

static int source_has_credentials(const char *source)
{
    const char *scheme = strstr(source, "://");
    if (!scheme)return 0;
    const char *authority = scheme + 3;
    const char *end = authority + strcspn(authority, "/?#");
    const char *at = memchr(authority, '@', (size_t)(end - authority));
    size_t scheme_len = (size_t)(scheme - source);
    int ssh = scheme_is(source, scheme_len, "ssh")
              || scheme_is(source, scheme_len, "git+ssh")
              || scheme_is(source, scheme_len, "ssh+git");
    return (at && (!ssh || memchr(authority, ':', (size_t)(at - authority))))
           || strpbrk(end, "?#") != NULL;
}

static int valid_oid_text(const char *text)
{
    size_t len = text ? strlen(text) : 0;
    if (len != GIT_OID_HEXSZ && len != 64)return 0;
    for (size_t i = 0; i < len; i++)
        if (!isxdigit((unsigned char)text[i]))return 0;
    return 1;
}

static void normalize_oid_text(char *text)
{
    for (; *text; ++text)
        if (*text >= 'A' && *text <= 'F')*text = (char)(*text - 'A' + 'a');
}

static int set_git_error(PkgError *error, const char *operation)
{
    const git_error *last = git_error_last();
    char message[256];
    (void)snprintf(message, sizeof(message), "%s: %s", operation,
                   last && last->message ? last->message : "libgit2 failed");
    pkg_error_set(error, PKG_ERROR_IO, message);
    return -1;
}

static int repo_origin_matches(git_repository *repo, const char *url)
{
    git_remote *remote = NULL;
    int result = 0;
    if (git_remote_lookup(&remote, repo, "origin") == 0) {
        const char *remote_url = git_remote_url(remote);
        result = remote_url && strcmp(remote_url, url) == 0;
    }
    git_remote_free(remote);
    return result;
}

static int resolve_selector(git_object **out, git_repository *repo,
                            const char *selector)
{
    if (git_revparse_single(out, repo, selector) == 0)return 0;
    char remote_ref[256];
    const char *branch = selector;
    if (strncmp(selector, "refs/heads/", 11) == 0)branch = selector + 11;
    if (strncmp(selector, "refs/remotes/", 13) == 0)return -1;
    if (snprintf(remote_ref, sizeof(remote_ref), "refs/remotes/origin/%s",
                 branch) >= (int)sizeof(remote_ref))return -1;
    return git_revparse_single(out, repo, remote_ref);
}

static int cache_index_checks_all_files(git_repository *repo)
{
    git_index *index = NULL;
    if (git_repository_index(&index, repo) != 0)return 0;
    int ok = 1;
    for (size_t i = 0; i < git_index_entrycount(index); ++i) {
        const git_index_entry *entry = git_index_get_byindex(index, i);
        if (!entry || (entry->flags & GIT_INDEX_ENTRY_VALID)
            || (entry->flags_extended & GIT_INDEX_ENTRY_SKIP_WORKTREE)) {
            ok = 0;
            break;
        }
    }
    git_index_free(index);
    return ok;
}

static int cached_checkout(const char *path, const char *url,
                           const char *expected, char *commit,
                           size_t commit_cap)
{
    git_repository *repo = NULL;
    git_reference *head = NULL;
    git_object *object = NULL;
    int ok = 0;
    if (git_repository_open(&repo, path) != 0
        || !repo_origin_matches(repo, url)
        || git_repository_head_detached(repo) != 1
        || !cache_index_checks_all_files(repo)
        || git_repository_head(&head, repo) != 0
        || git_reference_peel(&object, head, GIT_OBJECT_COMMIT) != 0)
        goto done;
    git_status_options status_options;
    git_status_list *status = NULL;
    memset(&status_options, 0, sizeof(status_options));
    status_options.version = GIT_STATUS_OPTIONS_VERSION;
    status_options.show = GIT_STATUS_SHOW_INDEX_AND_WORKDIR;
    status_options.flags |= GIT_STATUS_OPT_INCLUDE_UNTRACKED
                            | GIT_STATUS_OPT_RECURSE_UNTRACKED_DIRS
                            | GIT_STATUS_OPT_INCLUDE_IGNORED
                            | GIT_STATUS_OPT_RECURSE_IGNORED_DIRS;
    if (git_status_list_new(&status, repo, &status_options) != 0
        || git_status_list_entrycount(status) != 0) {
        git_status_list_free(status);
        goto done;
    }
    git_status_list_free(status);
    const git_oid *oid = git_object_id(object);
    char text[65]; /* 64 hexadecimal digits for SHA-256 plus NUL. */
    if (!oid || !git_oid_tostr(text, sizeof(text), oid)
        || (expected && strcmp(text, expected) != 0)
        || !copy_path(commit, commit_cap, text))goto done;
    ok = 1;
done:
    git_object_free(object);
    git_reference_free(head);
    git_repository_free(repo);
    return ok;
}

static void remove_tree(const char *path)
{
    struct stat st;
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    if (attributes == INVALID_FILE_ATTRIBUTES)return;
    if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        if (attributes & FILE_ATTRIBUTE_DIRECTORY)(void)RemoveDirectoryA(path);
        else (void)DeleteFileA(path);
        return;
    }
    if (stat(path, &st) != 0)return;
#else
    if (lstat(path, &st) != 0)return;
#endif
    if (!S_ISDIR(st.st_mode)) {
        (void)remove(path);
        return;
    }
    /* libgit2 checkouts contain only controlled files, but recurse without
     * following symlinks; the top-level staging path is private to this call. */
#ifdef _WIN32
    char pattern[PKG_GIT_PATH_CAP];
    (void)snprintf(pattern, sizeof(pattern), "%s/*", path);
    struct _finddata_t entry;
    intptr_t handle = _findfirst(pattern, &entry);
    if (handle != -1) {
        do {
            if (strcmp(entry.name, ".") && strcmp(entry.name, "..")) {
                char child[PKG_GIT_PATH_CAP];
                if (snprintf(child, sizeof(child), "%s/%s", path,
                             entry.name) < (int)sizeof(child))
                    remove_tree(child);
            }
        } while (_findnext(handle, &entry) == 0);
        _findclose(handle);
    }
#else
    /* dirent is used only in this native package manager adapter. */
    DIR *dir = opendir(path);
    if (dir) {
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
                continue;
            char child[PKG_GIT_PATH_CAP];
            if (snprintf(child, sizeof(child), "%s/%s", path,
                         entry->d_name) < (int)sizeof(child))
                remove_tree(child);
        }
        closedir(dir);
    }
#endif
    (void)remove(path);
}

static int cache_path_exists(const char *path)
{
#ifdef _WIN32
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st;
    return lstat(path, &st) == 0;
#endif
}

int pkg_git_fetch(const PkgDep *dep, const char *cache_root,
                  const char *locked_commit, int offline,
                  char *package_dir, size_t package_dir_cap,
                  char *commit, size_t commit_cap, PkgError *error)
{
    git_repository *repo = NULL;
    git_remote *origin = NULL;
    git_object *target = NULL;
    git_checkout_options checkout;
    char identity[65], parent[PKG_GIT_PATH_CAP], final[PKG_GIT_PATH_CAP];
    char staging[PKG_GIT_PATH_CAP] = "";
    char oid_text[65];
    char locked_oid[65] = "";
    git_oid identity_oid, resolved;
    int initialized = 0, staging_reserved = 0, result = -1;

    memset(&checkout, 0, sizeof(checkout));
    checkout.version = GIT_CHECKOUT_OPTIONS_VERSION;
    if (error)memset(error, 0, sizeof(*error));
    if (!dep || dep->source_type != PKG_DEP_SOURCE_GIT || !dep->git[0]
        || !cache_root || !*cache_root || !package_dir || !commit
        || !package_dir_cap || !commit_cap) {
        pkg_error_set(error, PKG_ERROR_VALUE, "invalid Git fetch arguments");
        return -1;
    }
    if (source_has_credentials(dep->git)) {
        pkg_error_set(error, PKG_ERROR_VALUE,
                      "Git source URLs cannot contain credentials, query strings or fragments");
        return -1;
    }
    if (locked_commit && *locked_commit && !valid_oid_text(locked_commit)) {
        pkg_error_set(error, PKG_ERROR_VALUE, "locked Git commit is not a full object ID");
        return -1;
    }
    if (offline && (!locked_commit || !*locked_commit)) {
        pkg_error_set(error, PKG_ERROR_VALUE, "offline Git fetch requires a pinned commit");
        return -1;
    }
    if (git_libgit2_init() < 0)return set_git_error(error, "initialize libgit2");
    initialized = 1;
    if (!offline && configure_git_tls(error) != 0) {
        if (!error || error->code == PKG_ERROR_NONE)
            set_git_error(error, "configure Git TLS trust store");
        goto done;
    }
    if (git_odb_hash(&identity_oid, dep->git, strlen(dep->git),
                     GIT_OBJECT_BLOB) != 0) {
        set_git_error(error, "hash Git source identity");
        goto done;
    }
    git_oid_tostr(identity, sizeof(identity), &identity_oid);
    if (snprintf(parent, sizeof(parent), "%s/%s", cache_root, identity)
        >= (int)sizeof(parent)) {
        pkg_error_set(error, PKG_ERROR_VALUE, "Git cache path is too long");
        goto done;
    }
    if (!offline && !mkdirs(parent)) {
        pkg_error_set(error, PKG_ERROR_IO, "cannot create Git cache directory");
        goto done;
    }
    if (locked_commit && *locked_commit) {
        memcpy(locked_oid, locked_commit, strlen(locked_commit) + 1);
        normalize_oid_text(locked_oid);
        memcpy(oid_text, locked_oid, strlen(locked_oid) + 1);
    } else {
        oid_text[0] = '\0';
    }
    if (oid_text[0] && !valid_oid_text(oid_text)) {
        pkg_error_set(error, PKG_ERROR_VALUE,
                      "Git cache keys require a resolved full object ID");
        goto done;
    }
    if (oid_text[0]
        && snprintf(final, sizeof(final), "%s/%s", parent, oid_text)
        >= (int)sizeof(final)) {
        pkg_error_set(error, PKG_ERROR_VALUE, "Git checkout path is too long");
        goto done;
    }
    if (offline) {
        if (!cached_checkout(final, dep->git, oid_text, commit,
                             commit_cap)) {
            pkg_error_set(error, PKG_ERROR_IO,
                          "pinned Git checkout is missing or has the wrong source");
            goto done;
        }
        if (!copy_path(package_dir, package_dir_cap, final)) {
            pkg_error_set(error, PKG_ERROR_VALUE, "Git package path output is too small");
            goto done;
        }
        result = 0;
        goto done;
    }
    if (oid_text[0] && cached_checkout(final, dep->git, oid_text, commit,
                                       commit_cap)) {
        if (!copy_path(package_dir, package_dir_cap, final)) {
            pkg_error_set(error, PKG_ERROR_VALUE, "Git package path output is too small");
            goto done;
        }
        result = 0;
        goto done;
    }
    /* Reserve a unique private staging directory. Never delete a path that
     * another concurrent fetch may already be using. */
    {
        unsigned attempt;
        int reserved = 0;
        for (attempt = 0; attempt < 100; ++attempt) {
            if (snprintf(staging, sizeof(staging), "%s/.stage-%ld-%lu-%u", parent,
                         (long)pkg_getpid(), (unsigned long)time(NULL), attempt)
                >= (int)sizeof(staging)) {
                pkg_error_set(error, PKG_ERROR_VALUE, "Git staging path is too long");
                goto done;
            }
            if (zov_mkdir(staging, 0700) == 0) {
                reserved = 1;
                staging_reserved = 1;
                break;
            }
            if (errno != EEXIST)break;
        }
        if (!reserved) {
            pkg_error_set(error, PKG_ERROR_IO, "cannot reserve unique Git staging path");
            goto done;
        }
    }
    if (git_clone(&repo, dep->git, staging, NULL) != 0) {
        set_git_error(error, "clone Git dependency");
        goto done;
    }
    if (git_remote_lookup(&origin, repo, "origin") != 0
        || git_remote_fetch(origin, NULL, NULL, "zov package fetch") != 0) {
        set_git_error(error, "fetch Git dependency");
        goto done;
    }
    if (locked_commit && *locked_commit) {
        if (git_oid_fromstr(&resolved, locked_commit) != 0
            || git_object_lookup(&target, repo, &resolved, GIT_OBJECT_COMMIT) != 0) {
            set_git_error(error, "resolve locked Git commit");
            goto done;
        }
    } else {
        const char *selector = dep->rev[0] ? dep->rev : "HEAD";
        if (resolve_selector(&target, repo, selector) != 0) {
            set_git_error(error, "resolve requested Git revision");
            goto done;
        }
        git_object *commit_object = NULL;
        if (git_object_peel(&commit_object, target, GIT_OBJECT_COMMIT) != 0) {
            set_git_error(error, "resolve revision to a commit");
            git_object_free(commit_object);
            goto done;
        }
        git_object_free(target);
        target = commit_object;
    }
    git_object *commit_target = NULL;
    if (git_object_peel(&commit_target, target, GIT_OBJECT_COMMIT) != 0) {
        set_git_error(error, "resolve checkout commit");
        goto done;
    }
    git_object_free(target);
    target = commit_target;
    const git_oid *target_oid = git_object_id(target);
    if (!target_oid || !git_oid_tostr(oid_text, sizeof(oid_text), target_oid)) {
        pkg_error_set(error, PKG_ERROR_IO, "libgit2 returned an invalid commit ID");
        goto done;
    }
    if (!valid_oid_text(oid_text)) {
        pkg_error_set(error, PKG_ERROR_IO, "resolved Git commit ID has unsupported length");
        goto done;
    }
    if (locked_oid[0] && strcmp(oid_text, locked_oid) != 0) {
        pkg_error_set(error, PKG_ERROR_CONFLICT, "resolved Git commit differs from lock");
        goto done;
    }
    if (git_repository_set_head_detached(repo, target_oid) != 0) {
        set_git_error(error, "detach Git checkout");
        goto done;
    }
    checkout.checkout_strategy = GIT_CHECKOUT_SAFE;
    if (git_checkout_tree(repo, target, &checkout) != 0) {
        set_git_error(error, "checkout Git commit");
        goto done;
    }
    if (git_reset(repo, target, GIT_RESET_HARD, NULL) != 0) {
        set_git_error(error, "index Git checkout");
        goto done;
    }
    if (snprintf(final, sizeof(final), "%s/%s", parent, oid_text)
        >= (int)sizeof(final)) {
        pkg_error_set(error, PKG_ERROR_VALUE, "Git checkout path is too long");
        goto done;
    }
    git_object_free(target);
    target = NULL;
    git_remote_free(origin);
    origin = NULL;
    git_repository_free(repo);
    repo = NULL;
    if (cache_path_exists(final)
        && !cached_checkout(final, dep->git, oid_text, commit, commit_cap)) {
        pkg_error_set(error, PKG_ERROR_CONFLICT,
                      "Git cache entry exists but failed validation; remove it before retrying");
        goto done;
    }
    if (rename(staging, final) != 0) {
        if (!cached_checkout(final, dep->git, oid_text, commit, commit_cap)) {
            pkg_error_set(error, PKG_ERROR_CONFLICT,
                          "Git cache entry exists but failed validation; remove it before retrying");
            goto done;
        }
        remove_tree(staging);
        staging_reserved = 0;
    } else {
        staging_reserved = 0;
    }
    if (!cached_checkout(final, dep->git, oid_text, commit, commit_cap)) {
        pkg_error_set(error, PKG_ERROR_IO, "published Git checkout failed validation");
        goto done;
    }
    if (!copy_path(package_dir, package_dir_cap, final)) {
        pkg_error_set(error, PKG_ERROR_VALUE, "Git package path output is too small");
        goto done;
    }
    result = 0;
done:
    git_object_free(target);
    git_remote_free(origin);
    git_repository_free(repo);
    if (result != 0 && staging_reserved)remove_tree(staging);
    if (initialized)git_libgit2_shutdown();
    return result;
}
