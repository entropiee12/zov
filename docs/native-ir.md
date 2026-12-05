# Native IR verifier foundation

This internal IR covers i32 constants, arithmetic and comparisons, direct calls, and explicit block terminators. Block zero is the entry. Value IDs in each block start with function parameters, followed by typed block parameters and then instruction results. Function parameters are available in every block. To carry other values across blocks, each jump or conditional branch edge supplies an ordered list of values available in its source block. The verifier checks both edges of a conditional against their respective destination parameter counts and types. Entry block zero takes no block parameters.

Comparisons produce booleans for branches. Calls take up to six i32 arguments and produce i32. The verifier checks function and block structure, argument counts, value availability and types, and control-flow targets. It does not prove arithmetic safety or validate source-level semantics. Frontend lowering must enforce the subset and its overflow policy before generating these operations.

The checked AST lowering API accepts hosted programs containing local i32 functions. Each body is a return or a terminal if/else. It supports parameter references, direct calls, i32 comparisons, and integer constants and constant arithmetic when every intermediate result fits in i32. Other forms produce a diagnostic with the source span. The returned program has passed the verifier. The x86-64 emitter lays out the verified program's functions in IR order and
resolves internal calls directly in the machine bytes. The layout table keeps
function offsets and sizes paired with the IR's names and visibility for the
ELF writer. Object emission, executable linking, and the native CLI are
tracked in ENT-38.
