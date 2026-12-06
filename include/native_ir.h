/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_NATIVE_IR_H
#define ZOV_NATIVE_IR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { NIR_I32, NIR_BOOL } NirType;

typedef struct {
    const char *file;
    size_t line;
    size_t column;
} NirSourceLocation;

typedef enum {
    NIR_CONST_I32, NIR_ADD_I32, NIR_SUB_I32, NIR_MUL_I32,
    NIR_LT_I32, NIR_EQ_I32, NIR_CALL, NIR_LOAD_LOCAL_I32, NIR_STORE_LOCAL_I32
} NirOpcode;

enum { NIR_MAX_ARGS = 6 };

/* Values are numbered from zero. Function parameters come first, local slots
 * are not values, then block parameters and prior instruction results follow. */
typedef struct {
    NirOpcode opcode;
    int32_t immediate;
    size_t local_index;
    size_t callee;
    const char *external_name; /* Non-NULL for a direct C ABI call. */
    size_t args[NIR_MAX_ARGS];
    size_t arg_count;
    NirSourceLocation source;
} NirInstruction;

typedef enum { NIR_RETURN, NIR_JUMP, NIR_BRANCH } NirTermKind;

typedef struct {
    size_t target;
    const size_t *args;
    size_t arg_count;
} NirEdge;

typedef struct {
    NirTermKind kind;
    size_t value;
    NirEdge next;
    NirEdge otherwise;
    NirSourceLocation source;
} NirTerminator;

typedef struct {
    const NirType *parameter_types;
    size_t parameter_count;
    const NirInstruction *instructions;
    size_t instruction_count;
    NirTerminator end;
} NirBlock;

typedef struct {
    size_t parameter_count;
    size_t local_count;
    const NirBlock *blocks;
    size_t block_count;
    const char *name; /* Optional for synthetic IR. */
    bool exported;   /* Source visibility. The driver identifies main by name. */
    NirSourceLocation source;
} NirFunction;

/* Shared code layout and unresolved call relocation records for native targets.
 * Relocation offsets follow the target object format's call-record convention. */
typedef struct {
    size_t offset;
    size_t length;
} NirNativeFunction;

typedef struct {
    size_t offset;
    const char *symbol; /* External target requiring a linker relocation. */
} NirNativeRelocation;

/* All functions take i32 parameters and return i32 in this subset. */
typedef struct {
    const NirFunction *functions;
    size_t function_count;
} NirProgram;

typedef struct {
    size_t function, block, instruction;
    const char *message;
} NirError;

/* SIZE_MAX in a location field means that level does not apply. */
bool nir_verify(const NirProgram *program, NirError *error);

typedef enum { NIR_OPT_NONE, NIR_OPT_BASIC } NirOptLevel;

/* Apply only transformations that preserve checked i32 semantics. */
bool nir_optimize(NirProgram *program, NirOptLevel level, NirError *error);

#endif
