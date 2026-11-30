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
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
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

#include "frontend.h"
#include "diag.h"
#include "token.h"

struct ZovFrontendCursor {
    Lexer lexer;
    const char *source;
    const char *previous_end;
    size_t source_len;
    Token current;
    int has_current;
    int yielded_eof;
    int failed;
    DiagTrap trap;
};

static const char *token_kind_name(TokenKind kind);

int zov_frontend_api_version(void)
{
    return ZOV_FRONTEND_API_VERSION;
}

ZovFrontendCursor *zov_frontend_cursor_new(const char *source,
                                           const char *file)
{
    if (!source || !file)
        return NULL;
    ZovFrontendCursor *cursor = calloc(1, sizeof(*cursor));
    if (!cursor)
        return NULL;
    cursor->source = source;
    cursor->source_len = strlen(source);
    cursor->previous_end = source;
    lex_init_tooling(&cursor->lexer, source, file);
    return cursor;
}

void zov_frontend_cursor_free(ZovFrontendCursor *cursor)
{
    free(cursor);
}

int zov_frontend_cursor_next(ZovFrontendCursor *cursor,
                             ZovFrontendToken *out)
{
    if (!cursor || !out || cursor->failed || cursor->yielded_eof)
        return 0;

    if (!cursor->has_current) {
        diag_trap_push(&cursor->trap);
        if (setjmp(cursor->trap.env) != 0) {
            diag_trap_pop(&cursor->trap);
            cursor->failed = 1;
            return 0;
        }
        lex_next(&cursor->lexer);
        diag_trap_pop(&cursor->trap);
        cursor->current = cursor->lexer.tok;
        cursor->has_current = 1;
    }

    Token *token = &cursor->current;
    out->kind = token_kind_name(token->kind);
    out->start_offset = (size_t)(token->start - cursor->source);
    out->end_offset = (size_t)(token->end - cursor->source);
    out->leading_trivia_start =
        (size_t)(cursor->previous_end - cursor->source);
    out->leading_trivia_end = out->start_offset;
    out->line = token->span.line;
    out->column = token->span.col;
    cursor->previous_end = token->end;

    if (token->kind == TK_EOF) {
        cursor->yielded_eof = 1;
    } else {
        cursor->has_current = 0;
    }
    return 1;
}

int zov_frontend_cursor_diagnostic(const ZovFrontendCursor *cursor,
                                   ZovFrontendDiagnostic *out)
{
    if (!cursor || !out || !cursor->failed)
        return 0;
    const Diagnostic *d = &cursor->trap.diagnostic;
    size_t start = cursor->source_len;
    if (d->primary.src_ptr >= cursor->source
        && d->primary.src_ptr <= cursor->source + cursor->source_len)
        start = (size_t)(d->primary.src_ptr - cursor->source);
    size_t end = start + (d->primary.len > 0 ? (size_t)d->primary.len : 0);
    if (end > cursor->source_len)
        end = cursor->source_len;
    out->file = d->primary.file;
    out->code = d->code;
    out->message = d->message;
    out->start_offset = start;
    out->end_offset = end;
    out->line = d->primary.line > 0 ? (size_t)d->primary.line : 1;
    out->column = d->primary.col > 0 ? (size_t)d->primary.col : 1;
    return 1;
}

static const char *token_kind_name(TokenKind kind)
{
    switch (kind) {
    case TK_EOF: return "eof";
    case TK_IDENT: return "ident";
    case TK_INT: return "int";
    case TK_FLOAT: return "float";
    case TK_STR: return "string";
    case TK_CHAR: return "character";
    case TK_FN: return "fn";
    case TK_LET: return "let";
    case TK_MUT: return "mut";
    case TK_TYPE: return "type";
    case TK_STRUCT: return "struct";
    case TK_ENUM: return "enum";
    case TK_MATCH: return "match";
    case TK_CASE: return "case";
    case TK_IF: return "if";
    case TK_ELSE: return "else";
    case TK_FOR: return "for";
    case TK_WHILE: return "while";
    case TK_RETURN: return "return";
    case TK_BREAK: return "break";
    case TK_CONTINUE: return "continue";
    case TK_DEFER: return "defer";
    case TK_USE: return "use";
    case TK_AS: return "as";
    case TK_EXPORT: return "export";
    case TK_NULLABLE: return "nullable";
    case TK_NULL: return "null";
    case TK_TRUE: return "true";
    case TK_FALSE: return "false";
    case TK_RESOURCE: return "resource";
    case TK_IN: return "in";
    case TK_TEST: return "test";
    case TK_ORELSE: return "orelse";
    case TK_VOID: return "void";
    case TK_I8: return "i8";
    case TK_I16: return "i16";
    case TK_I32: return "i32";
    case TK_I64: return "i64";
    case TK_ISIZE: return "isize";
    case TK_U8: return "u8";
    case TK_U16: return "u16";
    case TK_U32: return "u32";
    case TK_U64: return "u64";
    case TK_USIZE: return "usize";
    case TK_F32: return "f32";
    case TK_F64: return "f64";
    case TK_BOOL: return "bool";
    case TK_CHAR_KW: return "char";
    case TK_STR_KW: return "str";
    case TK_COLONCOLON: return "::";
    case TK_FATARROW: return "=>";
    case TK_DOTDOT: return "..";
    case TK_EQ: return "==";
    case TK_NEQ: return "!=";
    case TK_LE: return "<=";
    case TK_GE: return ">=";
    case TK_ANDAND: return "&&";
    case TK_OROR: return "||";
    case TK_QUESTION: return "?";
    case TK_BANG: return "!";
    case TK_PLUS: return "+";
    case TK_MINUS: return "-";
    case TK_STAR: return "*";
    case TK_SLASH: return "/";
    case TK_PERCENT: return "%";
    case TK_LT: return "<";
    case TK_GT: return ">";
    case TK_ASSIGN: return "=";
    case TK_LPAREN: return "(";
    case TK_RPAREN: return ")";
    case TK_LBRACE: return "{";
    case TK_RBRACE: return "}";
    case TK_LBRACKET: return "[";
    case TK_RBRACKET: return "]";
    case TK_COMMA: return ",";
    case TK_SEMI: return ";";
    case TK_COLON: return ":";
    case TK_AMP: return "&";
    case TK_DOT: return ".";
    case TK_PIPE: return "|";
    case TK_CARET: return "^";
    case TK_TILDE: return "~";
    case TK_SHL: return "<<";
    case TK_SHR: return ">>";
    case TK_PLUS_EQ: return "+=";
    case TK_MINUS_EQ: return "-=";
    case TK_STAR_EQ: return "*=";
    case TK_SLASH_EQ: return "/=";
    case TK_PERCENT_EQ: return "%=";
    case TK_AMP_EQ: return "&=";
    case TK_PIPE_EQ: return "|=";
    case TK_CARET_EQ: return "^=";
    case TK_SHL_EQ: return "<<=";
    case TK_SHR_EQ: return ">>=";
    }
    return "unknown";
}
