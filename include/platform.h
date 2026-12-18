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

#ifndef ZOV_PLATFORM_H
#define ZOV_PLATFORM_H

#include <stddef.h>
#include <sys/types.h>
#include <stdio.h>

#ifdef _WIN32
/* MinGW's pclose returns the child exit status directly. */
#ifndef WIFEXITED
#define WIFEXITED(status) ((status) != -1)
#endif
#ifndef WEXITSTATUS
#define WEXITSTATUS(status) (status)
#endif
#endif

/* Return the running executable's path length and NUL-terminate buf, or -1. */
ssize_t zov_executable_path(char *buf, size_t cap);

/* setenv(..., 0) on POSIX; the native Windows equivalent otherwise. */
int zov_setenv(const char *name, const char *value);

/* Replace an existing value, including an empty one. */
int zov_replace_env(const char *name, const char *value);

/* Check an executable path or search for a bare command without running it. */
int zov_command_available(const char *command);

/* POSIX mkdir(path, mode); Windows ignores mode. */
int zov_mkdir(const char *path, unsigned mode);

/* realpath on POSIX, _fullpath on Windows. */
char *zov_realpath(const char *path, char *resolved);

/* Nonzero when path is absolute: POSIX "/..." or Windows "C:/" and "C:\". */
int zov_path_is_absolute(const char *path);

/* Copy the directory portion of path into dst, or "." when path has none.
 * Accepts both separator styles and strips trailing separators. */
void zov_path_dirname(const char *path, char *dst, size_t cap);

/* C compiler used for generated code; ZOV_CC overrides the default "cc". */
const char *zov_cc(void);

/* popen/pclose on POSIX, _popen/_pclose on Windows. */
FILE *zov_popen(const char *cmd, const char *mode);
int zov_pclose(FILE *stream);

/* Run an executable, forwarding a space-separated argument string. */
int zov_run_executable(const char *path, const char *args);

/* Run an executable with an argv vector, preserving argument boundaries. */
int zov_run_argv(const char *path, char *const argv[]);

/* Native temporary directory for generated executables. */
const char *zov_tmp_dir(void);

#endif /* ZOV_PLATFORM_H */
