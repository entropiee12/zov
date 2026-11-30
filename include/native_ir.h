#ifndef ZOV_NATIVE_IR_H
#define ZOV_NATIVE_IR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { NIR_I32, NIR_BOOL } NirType;

typedef enum {
    NIR_CONST_I32, NIR_ADD_I32, NIR_SUB_I32, NIR_LT_I32, NIR_EQ_I32, NIR_CALL
} NirOpcode;

enum { NIR_MAX_ARGS = 6 };

/* Values are numbered from zero. Function parameters come first, followed
 * by results of preceding instructions in the current block. */
typedef struct {
    NirOpcode opcode;
    int32_t immediate;
    size_t callee;
    size_t args[NIR_MAX_ARGS];
    size_t arg_count;
} NirInstruction;

typedef enum { NIR_RETURN, NIR_JUMP, NIR_BRANCH } NirTermKind;

typedef struct {
    NirTermKind kind;
    size_t value;
    size_t target;
    size_t false_target;
} NirTerminator;

typedef struct {
    const NirInstruction *instructions;
    size_t instruction_count;
    NirTerminator end;
} NirBlock;

typedef struct {
    size_t parameter_count;
    const NirBlock *blocks;
    size_t block_count;
} NirFunction;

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

#endif
