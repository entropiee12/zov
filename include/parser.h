/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef ZOV_PARSER_H
#define ZOV_PARSER_H

#include "ast.h"

void parse_program(const char *src, const char *file, Program *prog);

void parse_program_view(const char *src, const char *file, Program *prog, FILE *view);
void parse_program_view_v2(const char *src, const char *file, Program *prog,
                           FILE *view);
size_t parse_program_view_v3(const char *src, const char *file, Program *prog,
                             FILE *view);
size_t parse_program_view_v4(const char *src, const char *file, Program *prog,
                             FILE *view);

#endif /* ZOV_PARSER_H */
