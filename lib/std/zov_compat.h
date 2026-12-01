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

#ifndef ZOV_COMPAT_H
#define ZOV_COMPAT_H

#if defined(__GNUC__)
#define ZOV_COMPAT_FN static __attribute__((unused))
#else
#define ZOV_COMPAT_FN static
#endif

#include <sys/types.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <sys/stat.h>
#include <windows.h>
#else
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#ifdef _WIN32
/* Native MinGW programs do not inherit MSYS's /tmp mount.  Keep the
 * standard library's conventional temporary path working in either
 * environment without changing the meaning of other Windows paths. */
ZOV_COMPAT_FN const char *zov_native_path(char *buf, size_t cap,
                                          const char *path)
{
    if (strncmp(path, "/tmp", 4) != 0
        || (path[4] != '\0' && path[4] != '/' && path[4] != '\\'))
        return path;
    char tmp[1024];
    DWORD n = GetTempPathA((DWORD)sizeof(tmp), tmp);
    if (n == 0 || n >= sizeof(tmp))
        return path;
    while (n > 0 && (tmp[n - 1] == '/' || tmp[n - 1] == '\\'))
        tmp[--n] = '\0';
    int written = snprintf(buf, cap, "%s%s", tmp, path + 4);
    return written >= 0 && (size_t)written < cap ? buf : path;
}
#endif

/* Preserve URLs on POSIX.  Native Windows Git/curl builds need the MSYS
 * temporary mount spelled as a drive-qualified file URL instead.  Plain
 * POSIX paths are already understood by MSYS children, so only the
 * file:///tmp form needs the drive letter inserted. */
ZOV_COMPAT_FN const char *zov_native_file_url(char *buf, size_t cap,
                                              const char *url)
{
#ifdef _WIN32
    if (strncmp(url, "file:///tmp", 11) != 0
        || (url[11] != '\0' && url[11] != '/' && url[11] != '\\'))
        return url;
    char native[1024];
    DWORD n = GetTempPathA((DWORD)sizeof(native), native);
    if (n == 0 || n >= sizeof(native))
        return url;
    while (n > 0 && (native[n - 1] == '/' || native[n - 1] == '\\'))
        native[--n] = '\0';
    for (char *p = native; *p; p++) {
        if (*p == '\\')
            *p = '/';
    }
    int written = snprintf(buf, cap, "file:/%s%s", native, url + 4);
    return written >= 0 && (size_t)written < cap ? buf : url;
#else
    (void)buf;
    (void)cap;
    return url;
#endif
}

ZOV_COMPAT_FN FILE *zov_fopen(const char *path, const char *mode)
{
#ifdef _WIN32
    char native[1024];
    path = zov_native_path(native, sizeof(native), path);
#endif
    return fopen(path, mode);
}

ZOV_COMPAT_FN int zov_access(const char *path, int mode)
{
#ifdef _WIN32
    char native[1024];
    path = zov_native_path(native, sizeof(native), path);
    return _access(path, mode);
#else
    return access(path, mode);
#endif
}

ZOV_COMPAT_FN DIR *zov_opendir(const char *path)
{
#ifdef _WIN32
    char native[1024];
    path = zov_native_path(native, sizeof(native), path);
#endif
    return opendir(path);
}

ZOV_COMPAT_FN int zov_rename(const char *oldpath, const char *newpath)
{
#ifdef _WIN32
    char old_native[1024];
    char new_native[1024];
    oldpath = zov_native_path(old_native, sizeof(old_native), oldpath);
    newpath = zov_native_path(new_native, sizeof(new_native), newpath);
#endif
    return rename(oldpath, newpath);
}

#ifdef _WIN32
/* spawnvp concatenates argv into a Windows command line.  Quote each
 * argument using the CRT's backslash rules so whitespace remains within
 * the argument instead of becoming a separator. */
ZOV_COMPAT_FN char *zov_quote_arg(const char *arg)
{
    size_t cap = 3;
    const char *p = arg;
    while (*p) {
        if (*p == '\\') {
            size_t n = 0;
            while (p[n] == '\\')
                n++;
            cap += n;
            if (p[n] == '"' || p[n] == '\0')
                cap += n;
            p += n;
        } else {
            if (*p == '"')
                cap++;
            cap++;
            p++;
        }
    }
    char *quoted = malloc(cap);
    if (!quoted)
        return NULL;
    char *dst = quoted;
    *dst++ = '"';
    p = arg;
    while (*p) {
        if (*p == '\\') {
            size_t n = 0;
            while (p[n] == '\\')
                n++;
            size_t out_n = (p[n] == '"' || p[n] == '\0') ? 2 * n : n;
            for (size_t i = 0; i < out_n; i++)
                *dst++ = '\\';
            p += n;
        } else {
            if (*p == '"')
                *dst++ = '\\';
            *dst++ = *p++;
        }
    }
    *dst++ = '"';
    *dst = '\0';
    return quoted;
}
#endif

/* Run a program and wait for it, returning its exit status, 128 + signal
 * on POSIX, or a negative value when creation/waiting fails. */
ZOV_COMPAT_FN int zov_proc_run(const char *prog, char *const *argv)
{
#ifdef _WIN32
    size_t argc = 0;
    while (argv[argc])
        argc++;
    char **quoted = malloc((argc + 1) * sizeof(*quoted));
    if (!quoted)
        return -1;
    for (size_t i = 0; i < argc; i++) {
        quoted[i] = zov_quote_arg(argv[i]);
        if (!quoted[i]) {
            while (i > 0)
                free(quoted[--i]);
            free(quoted);
            return -1;
        }
    }
    quoted[argc] = NULL;
    int rc = (int)_spawnvp(_P_WAIT, prog, (const char * const *)quoted);
    for (size_t i = 0; i < argc; i++)
        free(quoted[i]);
    free(quoted);
    return rc;
#else
    extern char **environ;
    pid_t pid;
    if (posix_spawnp(&pid, prog, NULL, NULL, argv, environ) != 0)
        return -1;
    int status = 0;
    if (waitpid(pid, &status, 0) < 0)
        return -1;
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return -1;
#endif
}

ZOV_COMPAT_FN int zov_setenv(const char *name, const char *value)
{
#ifdef _WIN32
    return _putenv_s(name, value);
#else
    return setenv(name, value, 1);
#endif
}

ZOV_COMPAT_FN int zov_unsetenv(const char *name)
{
#ifdef _WIN32
    return _putenv_s(name, "");
#else
    return unsetenv(name);
#endif
}

ZOV_COMPAT_FN void zov_usleep(unsigned int usecs)
{
#ifdef _WIN32
    Sleep((usecs + 999u) / 1000u);
#else
    usleep(usecs);
#endif
}

ZOV_COMPAT_FN int zov_fs_mkdir(const char *path, int mode)
{
#ifdef _WIN32
    char native[1024];
    (void)mode;
    path = zov_native_path(native, sizeof(native), path);
    return _mkdir(path);
#else
    return mkdir(path, (mode_t)mode);
#endif
}

ZOV_COMPAT_FN int zov_fs_rmdir(const char *path)
{
#ifdef _WIN32
    char native[1024];
    path = zov_native_path(native, sizeof(native), path);
    return _rmdir(path);
#else
    return rmdir(path);
#endif
}

ZOV_COMPAT_FN ssize_t zov_read(int fd, void *buf, size_t count)
{
    return read(fd, buf, count);
}

ZOV_COMPAT_FN char *zov_getcwd(char *buf, size_t cap)
{
#ifdef _WIN32
    if (!_getcwd(buf, (int)cap))
        return NULL;
    char tmp[1024];
    DWORD n = GetTempPathA((DWORD)sizeof(tmp), tmp);
    if (n > 0 && n < sizeof(tmp)) {
        while (n > 0 && (tmp[n - 1] == '/' || tmp[n - 1] == '\\'))
            tmp[--n] = '\0';
        if (_stricmp(buf, tmp) == 0) {
            if (cap < 5)
                return NULL;
            strcpy(buf, "/tmp");
        }
    }
    return buf;
#else
    return getcwd(buf, cap);
#endif
}

ZOV_COMPAT_FN FILE *zov_popen(const char *cmd, const char *mode)
{
#ifdef _WIN32
    return _popen(cmd, mode);
#else
    return popen(cmd, mode);
#endif
}

ZOV_COMPAT_FN int zov_pclose(FILE *stream)
{
#ifdef _WIN32
    return _pclose(stream);
#else
    return pclose(stream);
#endif
}

ZOV_COMPAT_FN int zov_system_exit(const char *cmd)
{
    int status = system(cmd);
#ifdef _WIN32
    return status;
#else
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return -1;
#endif
}

ZOV_COMPAT_FN ssize_t zov_readlink(const char *path, void *buf, size_t cap)
{
#ifdef _WIN32
    (void)path;
    (void)buf;
    (void)cap;
    return -1;
#else
    return readlink(path, buf, cap);
#endif
}

ZOV_COMPAT_FN int zov_chdir(const char *path)
{
#ifdef _WIN32
    char native[1024];
    path = zov_native_path(native, sizeof(native), path);
    return _chdir(path);
#else
    return chdir(path);
#endif
}

ZOV_COMPAT_FN int zov_close(int fd)
{
#ifdef _WIN32
    return _close(fd);
#else
    return close(fd);
#endif
}

ZOV_COMPAT_FN int zov_unlink(const char *path)
{
#ifdef _WIN32
    char native[1024];
    path = zov_native_path(native, sizeof(native), path);
    return _unlink(path);
#else
    return unlink(path);
#endif
}

ZOV_COMPAT_FN int zov_mkstemp(char *templ)
{
#ifdef _WIN32
    if (!_mktemp(templ))
        return -1;
    return _open(templ, _O_CREAT | _O_EXCL | _O_RDWR, _S_IREAD | _S_IWRITE);
#else
    return mkstemp(templ);
#endif
}

#endif /* ZOV_COMPAT_H */
