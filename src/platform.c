/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 entropiee and contributors
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef _WIN32
#define _XOPEN_SOURCE 700
#define _POSIX_C_SOURCE 200809L
#endif

#include "platform.h"

#include <errno.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <process.h>
#include <stdlib.h>
/* The compatibility header also supplies private host wrappers whose
 * names overlap this file's public platform functions. */
#define zov_setenv zov_compat_setenv
#define zov_popen zov_compat_popen
#define zov_pclose zov_compat_pclose
#include "../lib/std/zov_compat.h"
#undef zov_setenv
#undef zov_popen
#undef zov_pclose
#else
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <stdlib.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#elif defined(__FreeBSD__) || defined(__DragonFly__) || defined(__NetBSD__)
#include <sys/param.h>
#include <sys/sysctl.h>
#endif

ssize_t zov_executable_path(char *buf, size_t cap)
{
    if (!buf || cap == 0)
        return -1;
#ifdef _WIN32
    DWORD n = GetModuleFileNameA(NULL, buf, (DWORD)cap);
    if (n == 0 || (size_t)n >= cap)
        return -1;
    buf[n] = '\0';
    return (ssize_t)n;
#elif defined(__APPLE__)
    uint32_t size = (uint32_t)cap;
    if (_NSGetExecutablePath(buf, &size) != 0)
        return -1;
    return (ssize_t)strlen(buf);
#elif defined(__FreeBSD__) || defined(__DragonFly__) || defined(__NetBSD__)
    int mib[4];
    size_t len = cap;
    mib[0] = CTL_KERN;
#if defined(__NetBSD__)
    mib[1] = KERN_PROC_ARGS;
    mib[2] = getpid();
    mib[3] = KERN_PROC_PATHNAME;
#else
    mib[1] = KERN_PROC;
    mib[2] = KERN_PROC_PATHNAME;
    mib[3] = -1;
#endif
    if (sysctl(mib, 4, buf, &len, NULL, 0) != 0)
        return -1;
    if (len == 0 || len > cap)
        return -1;
    buf[len - 1] = '\0';
    return (ssize_t)strlen(buf);
#elif defined(__OpenBSD__)
    ssize_t n = readlink("/proc/curproc/file", buf, cap - 1);
    if (n >= 0)
        buf[n] = '\0';
    return n;
#else
    ssize_t n = readlink("/proc/self/exe", buf, cap - 1);
    if (n >= 0)
        buf[n] = '\0';
    return n;
#endif
}

int zov_setenv(const char *name, const char *value)
{
#ifdef _WIN32
    return getenv(name) ? 0 : _putenv_s(name, value);
#else
    return setenv(name, value, 0);
#endif
}

int zov_replace_env(const char *name, const char *value)
{
#ifdef _WIN32
    return _putenv_s(name, value);
#else
    return setenv(name, value, 1);
#endif
}

#ifndef _WIN32
static int executable_file(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode) && access(path, X_OK) == 0;
}
#endif

int zov_command_available(const char *command)
{
    if (!command || !*command)return 0;
#ifdef _WIN32
    /* Probe the CRT's current directory and PATH, without adding the
     * executable and system directories searched by SearchPathA. Only
     * availability matters here; _spawnvp still selects the actual file. */
    static const char *const suffixes[] = {".com", ".exe", ".bat", ".cmd"};
    const char *base = command;
    for (const char *p = command; *p; ++p)
        if (*p == '/' || *p == '\\' || *p == ':')base = p + 1;
    if (!*base)return 0;
    int explicit_extension = strchr(base, '.') != NULL;
    char candidate[32768];
    char resolved[32768];
    for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); ++i) {
        int n = snprintf(candidate, sizeof(candidate), "%s%s", command,
                         explicit_extension ? "" : suffixes[i]);
        if (n < 0 || (size_t)n >= sizeof(candidate))return 0;
        const char *path = candidate;
        if (base == command) {
            if (_searchenv_s(candidate, "PATH", resolved, sizeof(resolved)) != 0)
                resolved[0] = '\0';
            path = resolved;
        }
        DWORD attrs = GetFileAttributesA(path);
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY))return 1;
        if (explicit_extension)break;
    }
    return 0;
#else
    if (strchr(command, '/'))return executable_file(command);
    const char *dir = getenv("PATH");
    char defaults[4096];
    if (!dir) {
        size_t n = confstr(_CS_PATH, defaults, sizeof(defaults));
        if (!n || n > sizeof(defaults))return 0;
        dir = defaults;
    }
    size_t length = strlen(command);
    char *path = malloc(strlen(dir) + length + 2);
    if (!path)return 0;
    int found = 0;
    for (;;) {
        size_t n = strcspn(dir, ":");
        /* Empty PATH entries designate the working directory. */
        if (n) {
            memcpy(path, dir, n);
            path[n] = '/';
        }
        memcpy(path + (n ? n + 1 : 0), command, length + 1);
        found = executable_file(path);
        if (found || !dir[n])break;
        dir += n + 1;
    }
    free(path);
    return found;
#endif
}

int zov_mkdir(const char *path, unsigned mode)
{
#ifdef _WIN32
    (void)mode;
    return _mkdir(path);
#else
    return mkdir(path, (mode_t)mode);
#endif
}

char *zov_realpath(const char *path, char *resolved)
{
#ifdef _WIN32
    return _fullpath(resolved, path, _MAX_PATH);
#else
    return realpath(path, resolved);
#endif
}

int zov_path_is_absolute(const char *path)
{
    if (!path || !path[0])
        return 0;
    if (path[0] == '/')
        return 1;
#ifdef _WIN32
    /* drive-qualified: e.g. C:/dir or C:\dir */
    if (path[0] && path[1] == ':')
        return 1;
#endif
    return 0;
}

void zov_path_dirname(const char *path, char *dst, size_t cap)
{
    if (!path || !path[0]) {
        snprintf(dst, cap, ".");
        return;
    }
    size_t n = strlen(path);
    while (n > 1 && (path[n - 1] == '/' || path[n - 1] == '\\'))
        n--;
    size_t cut = 0;
    for (size_t i = 0; i < n; i++) {
        if (path[i] == '/' || path[i] == '\\')
            cut = i;
    }
    if (cut == 0 && path[0] == '/') {
        snprintf(dst, cap, "/");
        return;
    }
    if (cut == 0) {
        snprintf(dst, cap, ".");
        return;
    }
    if (cut == 2 && path[1] == ':') { /* drive root, e.g. "C:\\" */
        snprintf(dst, cap, "%.*s", 3, path);
        return;
    }
    snprintf(dst, cap, "%.*s", (int)cut, path);
}

const char *zov_cc(void)
{
    const char *cc = getenv("ZOV_CC");
    return cc && *cc ? cc : "cc";
}

FILE *zov_popen(const char *cmd, const char *mode)
{
#ifdef _WIN32
    return _popen(cmd, mode);
#else
    return popen(cmd, mode);
#endif
}

int zov_pclose(FILE *stream)
{
#ifdef _WIN32
    return _pclose(stream);
#else
    return pclose(stream);
#endif
}

int zov_run_executable(const char *path, const char *args)
{
#ifdef _WIN32
    /* Spawn directly: cmd.exe cannot execute a "./"-prefixed command. */
    char *argv[64];
    char *owned[64];
    int argc = 0;
    int nowned = 0;
    argv[argc++] = (char *)"zov-run";
    if (args && args[0]) {
        char *buf = malloc(strlen(args) + 1);
        if (!buf)
            return -1;
        strcpy(buf, args);
        for (char *tok = strtok(buf, " \t"); tok && argc < 62;
             tok = strtok(NULL, " \t")) {
            if (strpbrk(tok, " \t")) {
                size_t n = strlen(tok) + 4;
                char *quoted = malloc(n);
                if (!quoted)
                    break;
                snprintf(quoted, n, "\"%s\"", tok);
                argv[argc] = quoted;
                owned[nowned++] = quoted;
            } else {
                argv[argc] = tok;
            }
            argc++;
        }
    }
    argv[argc] = NULL;
    int rc = (int)_spawnvp(_P_WAIT, path, (const char * const *)argv);
    for (int i = 0; i < nowned; i++)
        free(owned[i]);
    return rc;
#else
    char cmd[8192];
    if (args && args[0])
        snprintf(cmd, sizeof(cmd), "'%s' %s", path, args);
    else
        snprintf(cmd, sizeof(cmd), "'%s'", path);
    int status = system(cmd);
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    return -1;
#endif
}

int zov_run_argv(const char *path, char *const argv[])
{
#ifdef _WIN32
    int status = zov_proc_run(path, argv);
    return status < 0 ? 127 : status;
#else
    pid_t child = fork();
    if (child < 0)
        return -1;
    if (child == 0) {
        execvp(path, argv);
        _exit(errno == ENOENT ? 127 : 126);
    }
    int status;
    while (waitpid(child, &status, 0) < 0) {
        if (errno == EINTR)
            continue;
        return -1;
    }
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return 1;
#endif
}

const char *zov_tmp_dir(void)
{
#ifdef _WIN32
    static char dir[1024];
    DWORD n = GetTempPathA((DWORD)sizeof(dir), dir);
    if (n > 0 && n < sizeof(dir))
        return dir;
    return ".";
#else
    return "/tmp";
#endif
}
